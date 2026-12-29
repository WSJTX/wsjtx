#!/usr/bin/env bash
set -euo pipefail

usage() {
  cat <<'USAGE'
Usage: build-qt-ads.sh --qt-major 5|6 --prefix PREFIX [options]

Builds and installs a static Qt-Advanced-Docking-System archive from the
checksum-pinned upstream source tarball.

Options:
  --qt-major MAJOR           Qt major version (5 or 6)
  --prefix PREFIX            CMake install prefix
  --qt-prefix PATH           Optional Qt prefix to prepend to CMAKE_PREFIX_PATH
  --deployment-target VER    macOS deployment target (e.g. 14.4)
  --arch ARCH                macOS architecture (arm64 or x86_64)
  --windows-api-floor HEX    Windows API floor (e.g. 0x0A00)
  --toolchain-file PATH      CMake toolchain file (for cross-builds)
  --staging-prefix PATH      CMake staging prefix (for sysroot cross-installs)
  --qt-host-path PATH        Native Qt host tools prefix (for cross-builds)
  --cxx-flags FLAGS          Extra C++ compiler flags
  --generator NAME           Explicit CMake generator (defaults to Ninja if available)
  --jobs N                   Parallel build jobs
  --archive PATH             Local tarball to verify instead of downloading
USAGE
}

qt_major=""
prefix=""
qt_prefix=""
deployment_target=""
arch=""
windows_api_floor=""
toolchain_file=""
staging_prefix=""
qt_host_path=""
extra_cxx_flags=""
generator=""
jobs=""
archive_override="${QT_ADS_SOURCE_ARCHIVE:-}"

while [ "$#" -gt 0 ]; do
  case "$1" in
    --qt-major) qt_major="$2"; shift 2 ;;
    --prefix) prefix="$2"; shift 2 ;;
    --qt-prefix) qt_prefix="$2"; shift 2 ;;
    --deployment-target) deployment_target="$2"; shift 2 ;;
    --arch) arch="$2"; shift 2 ;;
    --windows-api-floor) windows_api_floor="$2"; shift 2 ;;
    --toolchain-file) toolchain_file="$2"; shift 2 ;;
    --staging-prefix) staging_prefix="$2"; shift 2 ;;
    --qt-host-path) qt_host_path="$2"; shift 2 ;;
    --cxx-flags) extra_cxx_flags="$2"; shift 2 ;;
    --generator) generator="$2"; shift 2 ;;
    --jobs) jobs="$2"; shift 2 ;;
    --archive) archive_override="$2"; shift 2 ;;
    --help|-h) usage; exit 0 ;;
    *) echo "Unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

case "$qt_major" in
  5|6) ;;
  *) echo "build-qt-ads.sh requires --qt-major 5 or 6" >&2; exit 2 ;;
esac

if [ -z "$prefix" ]; then
  echo "build-qt-ads.sh requires --prefix" >&2
  exit 2
fi

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=.github/scripts/qt-ads-version.sh
. "$script_dir/qt-ads-version.sh"

host_os="$(uname -s)"
is_windows=false
case "$host_os" in
  MINGW*|MSYS*|CYGWIN*) is_windows=true ;;
esac

if [ -z "$jobs" ]; then
  if [ "$host_os" = "Darwin" ]; then
    jobs="$(sysctl -n hw.ncpu)"
  elif command -v nproc >/dev/null 2>&1; then
    jobs="$(nproc)"
  else
    jobs=4
  fi
fi

verify_sha256() {
  local expected=$1 file=$2 actual
  if command -v sha256sum >/dev/null 2>&1; then
    actual="$(sha256sum "$file" | awk '{print $1}')"
  else
    actual="$(shasum -a 256 "$file" | awk '{print $1}')"
  fi
  if [ "$actual" != "$expected" ]; then
    echo "Qt-ADS archive SHA-256 mismatch: expected $expected, got $actual" >&2
    return 1
  fi
}

to_cmake_path() {
  local path=$1
  if [ "$is_windows" = true ] && command -v cygpath >/dev/null 2>&1; then
    cygpath -am "$path"
  else
    printf '%s\n' "$path"
  fi
}

work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT

archive="$work/qt-ads-${QT_ADS_VERSION}.tar.gz"
if [ -n "$archive_override" ]; then
  cp -- "$archive_override" "$archive"
else
  curl --fail --location --retry 5 --retry-delay 10 "$QT_ADS_SOURCE_URL" -o "$archive"
fi
verify_sha256 "$QT_ADS_SOURCE_SHA256" "$archive"
tar -xzf "$archive" -C "$work"

source_dir="$work/Qt-Advanced-Docking-System-${QT_ADS_VERSION}"
if [ ! -f "$source_dir/CMakeLists.txt" ]; then
  echo "Expected Qt-ADS source directory not found: $source_dir" >&2
  exit 1
fi

build_dir="$work/build"
cmake_args=(
  -S "$(to_cmake_path "$source_dir")"
  -B "$(to_cmake_path "$build_dir")"
  -DBUILD_STATIC=ON
  -DBUILD_EXAMPLES=OFF
  -DQT_VERSION_MAJOR="$qt_major"
  -DCMAKE_BUILD_TYPE=Release
  -DCMAKE_INSTALL_PREFIX="$(to_cmake_path "$prefix")"
  -DCMAKE_INSTALL_LIBDIR=lib
)

if [ -n "$generator" ]; then
  cmake_args+=(-G "$generator")
elif command -v ninja >/dev/null 2>&1; then
  cmake_args+=(-G Ninja)
elif [ "$is_windows" = true ]; then
  cmake_args+=(-G "MSYS Makefiles")
fi

if [ "$is_windows" = false ]; then
  cmake_args+=(-DCMAKE_POSITION_INDEPENDENT_CODE=ON)
fi

if [ -n "$qt_prefix" ]; then
  cmake_args+=(-DCMAKE_PREFIX_PATH="$(to_cmake_path "$qt_prefix")")
  if [ "$qt_major" = 6 ]; then
    cmake_args+=(-DQt6_DIR="$(to_cmake_path "$qt_prefix")/lib/cmake/Qt6")
  fi
fi

if [ "$host_os" = "Darwin" ]; then
  if [ -n "$deployment_target" ]; then
    cmake_args+=(-DCMAKE_OSX_DEPLOYMENT_TARGET="$deployment_target")
  fi
  if [ -n "$arch" ]; then
    cmake_args+=(-DCMAKE_OSX_ARCHITECTURES="$arch")
  fi
fi

if [ -n "$toolchain_file" ]; then
  cmake_args+=(-DCMAKE_TOOLCHAIN_FILE="$(to_cmake_path "$toolchain_file")" -DWSJTX_QT_MAJOR="$qt_major")
fi
if [ -n "$staging_prefix" ]; then
  cmake_args+=(-DCMAKE_STAGING_PREFIX="$(to_cmake_path "$staging_prefix")")
fi
if [ -n "$qt_host_path" ]; then
  cmake_args+=(-DQT_HOST_PATH="$(to_cmake_path "$qt_host_path")")
fi

cxx_flags="$extra_cxx_flags"
if [ -n "$windows_api_floor" ]; then
  cxx_flags="${cxx_flags:+$cxx_flags }-D_WIN32_WINNT=${windows_api_floor} -DWINVER=${windows_api_floor}"
fi
if [ -n "$cxx_flags" ]; then
  cmake_args+=(-DCMAKE_CXX_FLAGS="$cxx_flags")
fi

cmake "${cmake_args[@]}"
cmake --build "$(to_cmake_path "$build_dir")" --parallel "$jobs"
cmake --install "$(to_cmake_path "$build_dir")"

install_root="${staging_prefix:-$prefix}"
lib_name="qtadvanceddocking-qt${qt_major}"
archive_path="${install_root}/lib/lib${lib_name}_static.a"
config_path="${install_root}/lib/cmake/${lib_name}/${lib_name}Config.cmake"
if [ ! -f "$archive_path" ]; then
  echo "Expected static Qt-ADS archive not found: $archive_path" >&2
  exit 1
fi
if [ ! -f "$config_path" ]; then
  echo "Expected Qt-ADS CMake config not found: $config_path" >&2
  exit 1
fi
echo "Installed Qt-ADS ${QT_ADS_VERSION} (Qt ${qt_major}) to ${install_root}"
