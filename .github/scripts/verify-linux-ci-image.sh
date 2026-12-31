#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 3 ]; then
  echo "Usage: verify-linux-ci-image.sh FLAVOR ARCH HAMLIB_REF" >&2
  exit 2
fi

expected_flavor=$1
requested_profile=${WSJTX_CI_IMAGE_PROFILE:-}
expected_arch=$2
expected_hamlib_ref=$3
manifest=${WSJTX_CI_IMAGE_MANIFEST:-/opt/wsjtx-ci/image.env}
image_prefix=${WSJTX_CI_PREFIX_OVERRIDE:-/opt/wsjtx}
hamlib_stream_available=false

config_dir=/usr/local/share/wsjtx-ci
if [ ! -f "$config_dir/linux-ci-image-config.sh" ]; then
  config_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" >/dev/null 2>&1 && pwd)"
fi
# shellcheck source=.github/scripts/linux-ci-image-config.sh
. "$config_dir/linux-ci-image-config.sh"
if [ "$expected_flavor" = tsan ]; then
  # shellcheck source=.github/scripts/tsan-linux-deps-config.sh
  . "$config_dir/tsan-linux-deps-config.sh"
fi

if [ ! -f "$manifest" ]; then
  echo "Linux CI image manifest not found: $manifest" >&2
  exit 1
fi

unset ccache_compatibility_id compiler_signature_sha256
# shellcheck disable=SC1090
. "$manifest"

require_equal() {
  local field=$1 expected=$2 actual=$3
  if [ "$actual" != "$expected" ]; then
    echo "Linux CI image $field mismatch: expected $expected, got $actual" >&2
    exit 1
  fi
}

require_sha256() {
  local field=$1 value=$2
  if [[ ! "$value" =~ ^[0-9a-f]{64}$ ]]; then
    echo "Linux CI image $field is not a SHA-256 value: ${value:-missing}" >&2
    exit 1
  fi
}

require_key_component() {
  local field=$1 value=$2
  if [[ ! "$value" =~ ^[A-Za-z0-9][A-Za-z0-9._-]*$ ]]; then
    echo "Linux CI image $field is not a safe cache-key component: ${value:-missing}" >&2
    exit 1
  fi
}

require_equal schema 1 "${schema:-}"
require_equal flavor "$expected_flavor" "${flavor:-}"
require_equal architecture "$expected_arch" "${architecture:-}"
require_equal hamlib_ref "$expected_hamlib_ref" "${hamlib_ref:-}"
require_equal fftw_version "$FFTW_VERSION" "${fftw_version:-}"
require_equal fftw_source_sha256 "$FFTW_SHA256" "${fftw_source_sha256:-}"
require_sha256 fftw_sha256 "${fftw_sha256:-}"
require_key_component generation "${generation:-}"

case "$expected_flavor" in
  normal)
    expected_compiler=gcc
    # shellcheck source=.github/scripts/linux-boost-config.sh
    . "$config_dir/linux-boost-config.sh"
    boost_prefix=$image_prefix/boost-static
    boost_version=$BOOST_VERSION
    require_equal hamlib_commit "$LINUX_HAMLIB_COMMIT" "${hamlib_commit:-}"
    profile=${requested_profile:-normal-noble}
    if [ -z "$requested_profile" ] && [ "$expected_arch" != x86_64 ]; then
      profile=normal-bookworm
    fi
    case "$profile:$expected_arch" in
      normal-noble:x86_64|normal-bookworm:aarch64) ;;
      normal-jammy:x86_64) expected_compiler=gcc-12 ;;
      *) echo "Unsupported image profile and architecture: $profile $expected_arch" >&2; exit 2 ;;
    esac
    if [ "$profile" = normal-jammy ]; then
      . "$config_dir/qt5-source-config.sh"
      # A promoted image may still carry the previous streaming pin.
      # Use the pin shipped alongside the verifier being run.
      # shellcheck source=.github/scripts/hamlib-streaming-config.sh
      . "$(dirname "${BASH_SOURCE[0]}")/hamlib-streaming-config.sh"
      HAMLIB_STREAM_PREFIX=$image_prefix/hamlib-stream
      require_equal image_profile normal-jammy "${image_profile:-}"
      require_equal os_id ubuntu "${os_id:-}"
      require_equal os_version 22.04 "${os_version:-}"
      require_equal glibc_version 2.35 "${glibc_version:-}"
      [[ "${cmake_version:-}" == 3.22.* ]] || { echo "Jammy requires system CMake 3.22" >&2; exit 1; }
      require_equal qt_version "$QT5_VERSION" "${qt_version:-}"
      require_equal qt_source_sha256 "$QT5_SOURCE_SHA256" "${qt_source_sha256:-}"
      require_sha256 qt_core_sha256 "${qt_core_sha256:-}"
    elif [ "${image_profile:-}" = normal-jammy ]; then
      echo "Jammy candidate cannot satisfy $profile" >&2
      exit 1
    fi
    test -f "$image_prefix/hamlib/lib/libhamlib.a"
    if [ "${WSJTX_CI_IMAGE_SKIP_RUNTIME_CHECKS:-false}" != true ]; then
      # shellcheck source=.github/scripts/linux-boost-validation.sh
      . "$config_dir/linux-boost-validation.sh"
      validate_linux_boost_archives "$boost_prefix" "$expected_arch" "$boost_version"
      qt_search_root=/usr
      if [ "$profile" = normal-jammy ]; then qt_search_root=$image_prefix/qt; fi
      qt_core_config="$(find "$qt_search_root" -path '*/cmake/Qt5Core/Qt5CoreConfig.cmake' -print -quit)"
      qt_multimedia_config="$(find "$qt_search_root" -path '*/cmake/Qt5Multimedia/Qt5MultimediaConfig.cmake' -print -quit)"
      qt_plugin="$(find "$qt_search_root" -path '*/plugins/platforms/*' -type f -print -quit)"
      test -n "$qt_core_config"
      test -n "$qt_multimedia_config"
      test -n "$qt_plugin"
      if [ "$profile" = normal-jammy ]; then
        require_equal qt_version "$QT5_VERSION" "$("$image_prefix/qt/bin/qmake" -query QT_VERSION)"
        require_equal qt_core_sha256 "$qt_core_sha256" "$(sha256sum "$image_prefix/qt/lib/libQt5Core.so.5" | awk '{print $1}')"
        . /etc/os-release
        require_equal os_version 22.04 "$VERSION_ID"
        require_equal glibc_version 2.35 "$(getconf GNU_LIBC_VERSION | awk '{print $2}')"
        require_equal cmake_version "$cmake_version" "$(cmake --version | awk 'NR == 1 {print $3}')"
      fi
    fi
    if [ "${WSJTX_BUILD_QT_MAJOR:-5}" = 6 ]; then
      if [ "$profile" = normal-jammy ]; then
        require_equal qt6_cmake_version "$JAMMY_CMAKE_VERSION" "${qt6_cmake_version:-}"
        qt6_cmake_bin="$image_prefix/cmake/bin"
        require_equal qt6_cmake_version "$qt6_cmake_version" "$("$qt6_cmake_bin/cmake" --version | awk 'NR == 1 {print $3}')"
        export PATH="$qt6_cmake_bin:$PATH"
      fi
      qt6_prefix="$image_prefix/qt6"
      require_equal qt6_version 6.12.1 "${qt6_version:-}"
      require_sha256 qt6_core_sha256 "${qt6_core_sha256:-}"
      require_equal qt6_version "$qt6_version" "$("$qt6_prefix/bin/qtpaths" --qt-version)"
      require_equal qt6_core_sha256 "$qt6_core_sha256" "$(sha256sum "$qt6_prefix/lib/libQt6Core.so.6" | awk '{print $1}')"
      test -f "$qt6_prefix/lib/cmake/Qt6Multimedia/Qt6MultimediaConfig.cmake"
      test -f "$qt6_prefix/plugins/platforms/libqxcb.so"
      test -f "$qt6_prefix/plugins/sqldrivers/libqsqlite.so"
    fi
    hamlib_prefix=$image_prefix/hamlib
    ;;
  tsan)
    expected_compiler=gcc-13
    profile=tsan-noble
    hamlib_prefix=$image_prefix/tsan/hamlib
    require_equal hamlib_commit "$TSAN_HAMLIB_COMMIT" "${hamlib_commit:-}"
    require_equal hamlib_patch_commit "$TSAN_HAMLIB_PATCH_COMMIT" "${hamlib_patch_commit:-}"
    require_equal qt_version "$TSAN_QT_VERSION" "${qt_version:-}"
    require_equal boost_version "$TSAN_BOOST_VERSION" "${boost_version:-}"
    "$config_dir/verify-tsan-deps-linux.sh" \
      "$image_prefix/tsan/qt" "$image_prefix/tsan/boost-static" "$image_prefix/tsan/hamlib"
    boost_config="$(find "$image_prefix/tsan/boost-static" -name BoostConfig.cmake -print -quit)"
    test -n "$boost_config"
    if [ "${WSJTX_CI_IMAGE_SKIP_RUNTIME_CHECKS:-false}" != true ]; then
      test -d "$image_prefix/tsan/qt/plugins"
      test -n "$(find "$image_prefix/tsan/qt/plugins" -type f -print -quit)"
    fi
    ;;
  *)
    echo "Unsupported Linux CI image flavor: $expected_flavor" >&2
    exit 2
    ;;
esac

if [ -n "${IMAGE_RECIPE_SHA256:-}" ]; then
  expected_recipe=$IMAGE_RECIPE_SHA256
else
  expected_recipe="$(.github/scripts/linux-ci-image-fingerprint.sh "$profile")"
fi
toolchain_recipe=$expected_recipe
recipe_match=true
if [ "${WSJTX_CI_IMAGE_ALLOW_RECIPE_MISMATCH:-false}" = true ] &&
   [ "${recipe_sha256:-}" != "$expected_recipe" ]; then
  echo "::warning::Linux CI image recipe fingerprint differs from this checkout; using the last known-good image generation" >&2
  if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
    {
      echo "### Linux CI image fallback"
      echo
      echo "This job used a previously promoted image while the dependency refresh was in progress."
      echo
      echo "- Image recipe in the image: \`${recipe_sha256:-missing}\`"
      echo "- Recipe in this checkout: \`$expected_recipe\`"
    } >> "$GITHUB_STEP_SUMMARY"
  fi
  toolchain_recipe=${recipe_sha256:-}
  recipe_match=false
else
  require_equal recipe_sha256 "$expected_recipe" "${recipe_sha256:-}"
fi
if [ "$profile" = normal-jammy ]; then
  if [ "$recipe_match" = true ]; then
    require_equal hamlib_stream_commit "$HAMLIB_STREAM_COMMIT" "${hamlib_stream_commit:-}"
  fi
  if [ "${hamlib_stream_commit:-}" = "$HAMLIB_STREAM_COMMIT" ]; then
    python3 "$config_dir/verify-hamlib-streaming.py" installed-dependency \
      "$HAMLIB_STREAM_PREFIX" "$HAMLIB_STREAM_COMMIT"
    hamlib_stream_available=true
  else
    echo "::warning::The fallback image lacks the requested Hamlib streaming revision" >&2
  fi
fi
require_equal compiler "$expected_compiler" "${compiler:-}"
test -n "${compiler:-}"
test -n "${compiler_version:-}"
test -n "${compiler_sha256:-}"
test -n "${compiler_target:-}"
test -n "${package_sha256:-}"
require_key_component toolchain_id "${toolchain_id:-}"
if [[ ! "${compiler_version:-}" =~ ^[0-9]+([.][0-9]+)*$ ]]; then
  echo "Linux CI image compiler_version is invalid: ${compiler_version:-missing}" >&2
  exit 1
fi
if [[ "$profile" = normal-bookworm || "$profile" = normal-jammy ]]; then
  require_equal compiler_major 12 "${compiler_version%%.*}"
fi
require_key_component compiler_target "${compiler_target:-}"
require_sha256 compiler_sha256 "${compiler_sha256:-}"
require_sha256 package_sha256 "${package_sha256:-}"
require_sha256 recipe_sha256 "${recipe_sha256:-}"

compiler_major=${compiler_version%%.*}
expected_ccache_compatibility_id="gcc${compiler_major}-v2"
verify_ccache_signature=false
if [ "$recipe_match" = true ]; then
  require_equal ccache_compatibility_id \
    "$expected_ccache_compatibility_id" "${ccache_compatibility_id:-}"
  require_key_component ccache_compatibility_id "$ccache_compatibility_id"
  require_sha256 compiler_signature_sha256 "${compiler_signature_sha256:-}"
  verified_ccache_compatibility_id=$ccache_compatibility_id
  verified_ccache_compiler_check="string:$compiler_signature_sha256"
  verify_ccache_signature=true
elif [ -z "${ccache_compatibility_id+x}" ] &&
     [ -z "${compiler_signature_sha256+x}" ]; then
  verified_ccache_compatibility_id=$toolchain_id
  verified_ccache_compiler_check=mtime
elif [ "${ccache_compatibility_id:-}" = "$expected_ccache_compatibility_id" ]; then
  require_key_component ccache_compatibility_id "$ccache_compatibility_id"
  require_sha256 compiler_signature_sha256 "${compiler_signature_sha256:-}"
  verified_ccache_compatibility_id=$ccache_compatibility_id
  verified_ccache_compiler_check="string:$compiler_signature_sha256"
  verify_ccache_signature=true
elif [[ "${ccache_compatibility_id:-}" =~ ^gcc${compiler_major}-v[1-9][0-9]*$ ]] &&
     [[ "${compiler_signature_sha256:-}" =~ ^[0-9a-f]{64}$ ]]; then
  verified_ccache_compatibility_id=$toolchain_id
  verified_ccache_compiler_check=mtime
else
  require_equal ccache_compatibility_id \
    "$expected_ccache_compatibility_id" "${ccache_compatibility_id:-}"
  require_sha256 compiler_signature_sha256 "${compiler_signature_sha256:-}"
fi

if [ "${WSJTX_CI_IMAGE_SKIP_RUNTIME_CHECKS:-false}" != true ]; then
  compiler_path="$(readlink -f "$(command -v "$compiler")")"
  require_equal dpkg_arch "$(dpkg --print-architecture)" "${dpkg_arch:-}"
  require_equal compiler_version "$compiler_version" "$($compiler -dumpfullversion -dumpversion)"
  require_equal compiler_target "$compiler_target" "$($compiler -dumpmachine)"
  require_equal compiler_sha256 "$compiler_sha256" "$(sha256sum "$compiler_path" | awk '{print $1}')"
  actual_package_sha256="$(dpkg-query -W -f='${binary:Package}=${Version}\n' | LC_ALL=C sort | sha256sum | awk '{print $1}')"
  require_equal package_sha256 "$package_sha256" "$actual_package_sha256"
  actual_fftw_sha256="$(sha256sum "$image_prefix/fftw/lib/libfftw3f.so.3" "$image_prefix/fftw/lib/libfftw3f_threads.so.3" | sha256sum | awk '{print $1}')"
  require_equal fftw_sha256 "$fftw_sha256" "$actual_fftw_sha256"
  toolchain_identity="$toolchain_recipe:$compiler_target:$compiler_sha256:$package_sha256:$fftw_sha256"
  toolchain_sha256="$(printf '%s' "$toolchain_identity" | sha256sum | awk '{print $1}')"
  require_equal toolchain_id "$toolchain_id" "gcc${compiler_version}-${expected_arch}-${toolchain_sha256:0:20}"

  if [ "$verify_ccache_signature" = true ]; then
    signature_helper="$config_dir/linux-ccache-compiler-signature.sh"
    if [ ! -x "$signature_helper" ]; then
      echo "Linux ccache compiler signature helper not found: $signature_helper" >&2
      exit 1
    fi
    signature_output="$("$signature_helper" "$compiler")"
    IFS=$'\t' read -r actual_compiler_version actual_compiler_target \
      actual_compiler_sha256 actual_ccache_compatibility_id \
      actual_compiler_signature_sha256 \
      <<< "$signature_output"
    require_equal compiler_version "$compiler_version" "$actual_compiler_version"
    require_equal compiler_target "$compiler_target" "$actual_compiler_target"
    require_equal compiler_sha256 "$compiler_sha256" "$actual_compiler_sha256"
    require_equal ccache_compatibility_id "$ccache_compatibility_id" \
      "$actual_ccache_compatibility_id"
    require_equal compiler_signature_sha256 "$compiler_signature_sha256" \
      "$actual_compiler_signature_sha256"
  fi
fi

if [ "${WSJTX_CI_IMAGE_SKIP_RUNTIME_CHECKS:-false}" != true ]; then
  smoke_dir="$(mktemp -d)"
  CC="$compiler" "$config_dir/build-fftw-smoke-linux.sh" \
    "$smoke_dir/fftw-smoke" "$image_prefix/fftw"
  LD_LIBRARY_PATH="$image_prefix/fftw/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    "$smoke_dir/fftw-smoke" "$FFTW_VERSION"
  cat > "$smoke_dir/CMakeLists.txt" <<'EOF'
cmake_minimum_required(VERSION 3.16)
project(wsjt_ci_image_smoke LANGUAGES CXX)

set(qt_package "Qt${WSJTX_BUILD_QT_MAJOR}")
find_package(${qt_package} REQUIRED COMPONENTS Core)
find_package(Boost REQUIRED COMPONENTS log_setup log)
find_package(PkgConfig REQUIRED)
set(PKG_CONFIG_USE_STATIC_LIBS TRUE)
pkg_check_modules(HAMLIB REQUIRED IMPORTED_TARGET hamlib)

add_executable(wsjt_ci_image_smoke main.cpp)
target_include_directories(wsjt_ci_image_smoke PRIVATE "${WSJTX_HAMLIB_PREFIX}/include")
target_link_libraries(wsjt_ci_image_smoke PRIVATE ${qt_package}::Core Boost::log_setup Boost::log PkgConfig::HAMLIB)
EOF
  cat > "$smoke_dir/main.cpp" <<'EOF'
#include <iostream>
#include <QCoreApplication>
#include <boost/log/trivial.hpp>
#include <hamlib/rig.h>

int main(int argc, char **argv)
{
  QCoreApplication application(argc, argv);
  std::cerr << "WSJT-X CI image standard streams initialized" << std::endl;
  BOOST_LOG_TRIVIAL(info) << "WSJT-X CI image smoke test";
  return 0;
}
EOF

  cmake_args=(
    -S "$smoke_dir"
    -B "$smoke_dir/build"
    -DCMAKE_BUILD_TYPE=Release
    "-DWSJTX_BUILD_QT_MAJOR=${WSJTX_BUILD_QT_MAJOR:-5}"
    "-DCMAKE_CXX_COMPILER=${CXX:-g++}"
    "-DWSJTX_HAMLIB_PREFIX=$hamlib_prefix"
  )
  if [ "$expected_flavor" = tsan ]; then
    cmake_args+=(
      "-DCMAKE_PREFIX_PATH=$image_prefix/tsan/qt;$image_prefix/tsan/boost-static;$image_prefix/tsan/hamlib"
      "-DBOOST_ROOT=$image_prefix/tsan/boost-static"
      "-DBoost_DIR=$image_prefix/tsan/boost-static/lib/cmake/Boost-$BOOST_VERSION"
      -DCMAKE_FIND_PACKAGE_PREFER_CONFIG=ON
      -DBoost_NO_BOOST_CMAKE=OFF
      -DBoost_USE_STATIC_LIBS=ON
      -DBoost_NO_SYSTEM_PATHS=ON
      -DCMAKE_CXX_FLAGS=-fsanitize=thread
      -DCMAKE_EXE_LINKER_FLAGS=-fsanitize=thread
    )
  else
    cmake_args+=(
      -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -ffunction-sections -fdata-sections"
      -DCMAKE_EXE_LINKER_FLAGS="-Wl,--gc-sections -Wl,--as-needed"
      "-DBOOST_ROOT=$boost_prefix"
      "-DBOOST_INCLUDEDIR=$boost_prefix/include"
      "-DBOOST_LIBRARYDIR=$boost_prefix/lib"
      -DBoost_USE_STATIC_LIBS=ON
      -DBoost_NO_SYSTEM_PATHS=ON
      "-DBoost_DIR=$boost_prefix/lib/cmake/Boost-$boost_version"
      -DCMAKE_FIND_PACKAGE_PREFER_CONFIG=ON
      -DBoost_NO_BOOST_CMAKE=OFF
    )
  fi
  if [ "${WSJTX_BUILD_QT_MAJOR:-5}" = 6 ]; then
    cmake_args+=("-DCMAKE_PREFIX_PATH=$qt6_prefix;$hamlib_prefix")
  elif [ "$profile" = normal-jammy ]; then
    cmake_args+=("-DCMAKE_PREFIX_PATH=$image_prefix/qt;$hamlib_prefix")
  fi
  export PKG_CONFIG_PATH="$hamlib_prefix/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
  cmake "${cmake_args[@]}"
  if [ "$expected_flavor" = normal ]; then
    validate_linux_boost_selection "$smoke_dir/build" "$boost_prefix"
  else
    # shellcheck source=.github/scripts/linux-boost-validation.sh
    . "$config_dir/linux-boost-validation.sh"
    validate_linux_boost_selection "$smoke_dir/build" "$image_prefix/tsan/boost-static"
  fi
  cmake --build "$smoke_dir/build" --parallel "$(nproc)"
  if [ "$expected_flavor" = normal ]; then
    env -u LD_LIBRARY_PATH -u LD_PRELOAD -u LD_AUDIT \
      "$smoke_dir/build/wsjt_ci_image_smoke"
  fi
  rm -rf "$smoke_dir"
fi

echo "Linux CI image: ${generation:-unknown} (${toolchain_id:-unknown}; ccache ${verified_ccache_compatibility_id:-unknown})"

if [ -n "${GITHUB_OUTPUT:-}" ]; then
  {
    printf 'generation=%s\n' "$generation"
    printf 'toolchain_id=%s\n' "$toolchain_id"
    printf 'ccache_compatibility_id=%s\n' "$verified_ccache_compatibility_id"
    printf 'ccache_compiler_check=%s\n' "$verified_ccache_compiler_check"
    printf 'recipe_match=%s\n' "$recipe_match"
    printf 'fftw_version=%s\n' "$FFTW_VERSION"
    printf 'fftw_prefix=%s\n' "$image_prefix/fftw"
    if [ "$expected_flavor" = normal ]; then
      if [ "${WSJTX_BUILD_QT_MAJOR:-5}" = 6 ]; then
        printf 'qt_prefix=%s\n' "$qt6_prefix"
        if [ "$profile" = normal-jammy ]; then
          printf 'qt6_cmake_bin=%s\n' "$qt6_cmake_bin"
        fi
      elif [ "$profile" = normal-jammy ]; then
        printf 'qt_prefix=%s\n' "$image_prefix/qt"
      fi
      if [ "$profile" = normal-jammy ]; then
        printf 'glibc_ceiling=2.35\n'
        if [ "$hamlib_stream_available" = true ]; then
          printf 'hamlib_stream_prefix=%s\n' "$HAMLIB_STREAM_PREFIX"
          printf 'hamlib_stream_commit=%s\n' "$HAMLIB_STREAM_COMMIT"
        fi
      fi
      printf 'hamlib_prefix=%s\n' "$hamlib_prefix"
      printf 'boost_prefix=%s\n' "$boost_prefix"
      printf 'boost_version=%s\n' "$boost_version"
    else
      printf 'qt_prefix=%s\n' "$image_prefix/tsan/qt"
      printf 'boost_prefix=%s\n' "$image_prefix/tsan/boost-static"
      printf 'hamlib_prefix=%s\n' "$image_prefix/tsan/hamlib"
    fi
  } >> "$GITHUB_OUTPUT"
fi
