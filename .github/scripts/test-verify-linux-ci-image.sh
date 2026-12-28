#!/usr/bin/env bash
set -euo pipefail

fixture="$(mktemp -d)"
trap 'rm -rf "$fixture"' EXIT
mkdir -p "$fixture/prefix/hamlib/lib"
touch "$fixture/prefix/hamlib/lib/libhamlib.a"

# shellcheck source=.github/scripts/linux-ci-image-config.sh
. .github/scripts/linux-ci-image-config.sh
# shellcheck source=.github/scripts/tsan-linux-deps-config.sh
. .github/scripts/tsan-linux-deps-config.sh
recipe="$(.github/scripts/linux-ci-image-fingerprint.sh normal-noble)"
tsan_recipe="$(.github/scripts/linux-ci-image-fingerprint.sh tsan-noble)"
manifest="$fixture/image.env"
compiler=gcc
compiler_path="$(readlink -f "$(command -v "$compiler")")"
compiler_version="$($compiler -dumpfullversion -dumpversion)"
compiler_sha256="$(sha256sum "$compiler_path" | awk '{print $1}')"
compiler_target="$($compiler -dumpmachine)"
if command -v dpkg-query >/dev/null 2>&1; then
  package_sha256="$(dpkg-query -W -f='${binary:Package}=${Version}\n' | LC_ALL=C sort | sha256sum | awk '{print $1}')"
  toolchain_identity="$recipe:$compiler_target:$compiler_sha256:$package_sha256"
  toolchain_sha256="$(printf '%s' "$toolchain_identity" | sha256sum | awk '{print $1}')"
  toolchain_id="gcc${compiler_version}-x86_64-${toolchain_sha256:0:20}"
else
  package_sha256=0000000000000000000000000000000000000000000000000000000000000000
  toolchain_id=fixture
fi
compiler_major=${compiler_version%%.*}
ccache_compatibility_id="gcc${compiler_major}-v2"
compiler_signature_sha256=1111111111111111111111111111111111111111111111111111111111111111
fftw_sha256=2222222222222222222222222222222222222222222222222222222222222222

write_manifest() {
  local hamlib_commit=${1:-$LINUX_HAMLIB_COMMIT}
  local recipe_sha=${2:-$recipe}
  local include_ccache_identity=${3:-true}
  {
    echo "schema=1"
    echo "flavor=normal"
    echo "architecture=x86_64"
    echo "generation=build-20260818-1-1"
    echo "compiler=$compiler"
    echo "compiler_version=$compiler_version"
    echo "compiler_sha256=$compiler_sha256"
    echo "compiler_target=$compiler_target"
    echo "package_sha256=$package_sha256"
    echo "fftw_version=$FFTW_VERSION"
    echo "fftw_source_sha256=$FFTW_SHA256"
    echo "fftw_sha256=$fftw_sha256"
    echo "toolchain_id=$toolchain_id"
    if [ "$include_ccache_identity" = true ]; then
      echo "ccache_compatibility_id=$ccache_compatibility_id"
      echo "compiler_signature_sha256=$compiler_signature_sha256"
    fi
    echo "hamlib_ref=$LINUX_HAMLIB_REF"
    echo "hamlib_commit=$hamlib_commit"
    echo "recipe_sha256=$recipe_sha"
  } > "$manifest"
}

run_verify() {
  local allow_stale_image=${1:-false}
  local verify_arch=${2:-x86_64}
  WSJTX_CI_IMAGE_MANIFEST="$manifest" \
    WSJTX_CI_PREFIX_OVERRIDE="$fixture/prefix" \
    WSJTX_CI_IMAGE_SKIP_RUNTIME_CHECKS=true \
    WSJTX_CI_IMAGE_ALLOW_RECIPE_MISMATCH="$allow_stale_image" \
    .github/scripts/verify-linux-ci-image.sh normal "$verify_arch" "$LINUX_HAMLIB_REF"
}

write_manifest
run_verify >/dev/null

printf '%s\n' 'fftw_version=3.3.8' >> "$manifest"
if run_verify true >/dev/null 2>&1; then
  echo "Expected stale image allowance to reject an incompatible FFTW version" >&2
  exit 1
fi
write_manifest

output="$fixture/output"
GITHUB_OUTPUT="$output" run_verify >/dev/null
grep -qx 'recipe_match=true' "$output"
grep -qx "ccache_compatibility_id=$ccache_compatibility_id" "$output"
grep -qx "ccache_compiler_check=string:$compiler_signature_sha256" "$output"

write_manifest "$LINUX_HAMLIB_COMMIT" "$recipe" false
if run_verify >/dev/null 2>&1; then
  echo "Expected a current image without ccache identity fields to fail" >&2
  exit 1
fi

write_manifest
printf '%s\n' 'compiler_signature_sha256=invalid' >> "$manifest"
if run_verify >/dev/null 2>&1; then
  echo "Expected an invalid compiler signature to fail" >&2
  exit 1
fi

write_manifest 0000000000000000000000000000000000000000
if run_verify >/dev/null 2>&1; then
  echo "Expected a mismatched Hamlib commit to fail" >&2
  exit 1
fi

write_manifest "$LINUX_HAMLIB_COMMIT" 0000000000000000000000000000000000000000000000000000000000000000 false
if run_verify >/dev/null 2>&1; then
  echo "Expected a mismatched recipe fingerprint to fail" >&2
  exit 1
fi
if ! run_verify true >/dev/null 2>&1; then
  echo "Expected stale image allowance to accept a mismatched recipe fingerprint" >&2
  exit 1
fi
output="$fixture/stale-output"
GITHUB_OUTPUT="$output" run_verify true >/dev/null 2>&1
grep -qx 'recipe_match=false' "$output"
grep -qx "ccache_compatibility_id=$toolchain_id" "$output"
grep -qx 'ccache_compiler_check=mtime' "$output"

(
  recipe="$(.github/scripts/linux-ci-image-fingerprint.sh normal-bookworm)"
  compiler_version=12.2.0
  ccache_compatibility_id=gcc12-v2
  write_manifest
  echo 'architecture=aarch64' >> "$manifest"
  run_verify false aarch64 >/dev/null

  compiler_version=13.4.0
  ccache_compatibility_id=gcc13-v2
  write_manifest
  echo 'architecture=aarch64' >> "$manifest"
  if run_verify false aarch64 >"$fixture/bookworm-rejection" 2>&1; then
    echo "Expected Bookworm image verification to reject GCC 13" >&2
    exit 1
  fi
  grep -q 'compiler_major mismatch: expected 12, got 13' "$fixture/bookworm-rejection"

  write_manifest "$LINUX_HAMLIB_COMMIT" 0000000000000000000000000000000000000000000000000000000000000000 false
  echo 'architecture=aarch64' >> "$manifest"
  if run_verify true aarch64 >"$fixture/bookworm-rejection" 2>&1; then
    echo "Expected stale image allowance to reject Bookworm GCC 13" >&2
    exit 1
  fi
  grep -q 'compiler_major mismatch: expected 12, got 13' "$fixture/bookworm-rejection"
)

(
  . .github/scripts/qt5-source-config.sh
  . .github/scripts/hamlib-streaming-config.sh
  recipe="$(.github/scripts/linux-ci-image-fingerprint.sh normal-jammy)"
  compiler=gcc-12
  compiler_version=12.3.0
  ccache_compatibility_id=gcc12-v2
  stream_prefix="$fixture/prefix/hamlib-stream"
  mkdir -p "$stream_prefix/lib/pkgconfig" "$stream_prefix/bin" "$stream_prefix/share/wsjtx-ci"
  printf 'Name: Hamlib\nRequires.private: samplerate >= 0.1.9\nLibs: -lhamlib\n' > \
    "$stream_prefix/lib/pkgconfig/hamlib.pc"
  printf '!<arch>\n' > "$stream_prefix/lib/libhamlib.a"
  printf '%s\n' "$HAMLIB_STREAM_COMMIT" > \
    "$stream_prefix/share/wsjtx-ci/hamlib-streaming-commit"
  cat > "$stream_prefix/bin/rigctld" <<'EOF'
#!/bin/sh
echo stream-metadata-interval
EOF
  chmod +x "$stream_prefix/bin/rigctld"
  write_jammy_manifest() {
    write_manifest
    cat >> "$manifest" <<EOF
image_profile=normal-jammy
os_id=ubuntu
os_version=22.04
glibc_version=2.35
cmake_version=3.22.1
qt_version=$QT5_VERSION
qt_source_sha256=$QT5_SOURCE_SHA256
qt_core_sha256=$fftw_sha256
hamlib_stream_commit=$HAMLIB_STREAM_COMMIT
EOF
  }
  write_jammy_manifest
  WSJTX_CI_IMAGE_PROFILE=normal-jammy run_verify >/dev/null
  if WSJTX_CI_IMAGE_PROFILE=normal-jammy WSJTX_BUILD_QT_MAJOR=6 run_verify >"$fixture/qt6-cmake-rejection" 2>&1; then
    echo "Expected the Qt 6 build to reject a Jammy image without its pinned CMake" >&2
    exit 1
  fi
  grep -q 'qt6_cmake_version mismatch' "$fixture/qt6-cmake-rejection"
  if WSJTX_CI_IMAGE_PROFILE=normal-noble run_verify >/dev/null 2>&1; then
    echo "Expected the Noble profile to reject a Jammy image" >&2
    exit 1
  fi
  for invalid in qt_version=5.15.3 glibc_version=2.39 cmake_version=3.25.3 compiler_version=13.3.0 \
      hamlib_stream_commit=0000000000000000000000000000000000000000; do
    write_jammy_manifest
    echo "$invalid" >> "$manifest"
    if WSJTX_CI_IMAGE_PROFILE=normal-jammy run_verify >/dev/null 2>&1; then
      echo "Expected Jammy verification to reject $invalid" >&2
      exit 1
    fi
  done
  write_manifest
  if WSJTX_CI_IMAGE_PROFILE=normal-jammy run_verify >/dev/null 2>&1; then
    echo "Expected the Jammy profile to reject an image without Jammy provenance" >&2
    exit 1
  fi

  write_jammy_manifest
  sed '$d' "$manifest" > "$manifest.old"
  mv "$manifest.old" "$manifest"
  printf 'recipe_sha256=%064d\n' 0 >> "$manifest"
  output="$fixture/jammy-stale-output"
  GITHUB_OUTPUT="$output" WSJTX_CI_IMAGE_PROFILE=normal-jammy run_verify true >/dev/null 2>&1
  if grep -q '^hamlib_stream_prefix=' "$output"; then
    echo "Expected a pre-streaming fallback image to omit the prepared prefix" >&2
    exit 1
  fi
  printf 'hamlib_stream_commit=%040d\n' 1 >> "$manifest"
  printf '%040d\n' 1 > "$stream_prefix/share/wsjtx-ci/hamlib-streaming-commit"
  GITHUB_OUTPUT="$output" WSJTX_CI_IMAGE_PROFILE=normal-jammy run_verify true >/dev/null
  if grep -q '^hamlib_stream_\(prefix\|commit\)=' "$output"; then
    echo "Expected a fallback image with an older Hamlib pin to require a source build" >&2
    exit 1
  fi
)

tsan_config_dir="$fixture/tsan-config"
mkdir -p "$tsan_config_dir" "$fixture/prefix/tsan/boost-static/lib/cmake/Boost-$BOOST_VERSION"
cp .github/scripts/verify-linux-ci-image.sh \
  .github/scripts/linux-ccache-compiler-signature.sh \
  .github/scripts/linux-ci-image-config.sh \
  .github/scripts/fftw-version.sh \
  .github/scripts/boost-version.sh \
  .github/scripts/tsan-linux-deps-config.sh \
  .github/scripts/qt5-source-config.sh \
  "$tsan_config_dir/"
cp .github/scripts/linux-ci-image-fingerprint.sh "$tsan_config_dir/"
cat > "$tsan_config_dir/verify-tsan-deps-linux.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
EOF
chmod +x "$tsan_config_dir/verify-tsan-deps-linux.sh"
touch "$fixture/prefix/tsan/boost-static/lib/cmake/Boost-$BOOST_VERSION/BoostConfig.cmake"

tsan_manifest="$fixture/tsan-image.env"
cat > "$tsan_manifest" <<EOF
schema=1
flavor=tsan
architecture=x86_64
generation=build-20260818-1-1
compiler=gcc-13
compiler_version=$TSAN_GCC_VERSION
compiler_sha256=0000000000000000000000000000000000000000000000000000000000000000
compiler_target=fixture
package_sha256=0000000000000000000000000000000000000000000000000000000000000000
fftw_version=$FFTW_VERSION
fftw_source_sha256=$FFTW_SHA256
fftw_sha256=$fftw_sha256
toolchain_id=fixture
ccache_compatibility_id=gcc${TSAN_GCC_VERSION%%.*}-v2
compiler_signature_sha256=1111111111111111111111111111111111111111111111111111111111111111
hamlib_ref=$TSAN_HAMLIB_REF
hamlib_commit=$TSAN_HAMLIB_COMMIT
hamlib_patch_commit=$TSAN_HAMLIB_PATCH_COMMIT
qt_version=$TSAN_QT_VERSION
boost_version=$TSAN_BOOST_VERSION
recipe_sha256=$tsan_recipe
EOF
if ! WSJTX_CI_IMAGE_MANIFEST="$tsan_manifest" \
  WSJTX_CI_PREFIX_OVERRIDE="$fixture/prefix" \
  WSJTX_CI_IMAGE_SKIP_RUNTIME_CHECKS=true \
  IMAGE_RECIPE_SHA256="$tsan_recipe" \
  "$tsan_config_dir/verify-linux-ci-image.sh" \
    tsan x86_64 "$TSAN_HAMLIB_REF" >/dev/null; then
  echo "Expected TSan image verification to load its dependency configuration" >&2
  exit 1
fi

echo "verify-linux-ci-image.sh self-test passed"
