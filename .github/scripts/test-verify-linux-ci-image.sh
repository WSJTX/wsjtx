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
ccache_compatibility_id=leaked-id \
  compiler_signature_sha256="$compiler_signature_sha256" \
  GITHUB_OUTPUT="$output" run_verify true >/dev/null 2>&1
grep -qx 'recipe_match=false' "$output"
grep -qx "ccache_compatibility_id=$toolchain_id" "$output"
grep -qx 'ccache_compiler_check=mtime' "$output"

write_manifest "$LINUX_HAMLIB_COMMIT" 0000000000000000000000000000000000000000000000000000000000000000 true
output="$fixture/stale-v2-output"
GITHUB_OUTPUT="$output" run_verify true >/dev/null 2>&1
grep -qx 'recipe_match=false' "$output"
grep -qx "ccache_compatibility_id=$ccache_compatibility_id" "$output"
grep -qx "ccache_compiler_check=string:$compiler_signature_sha256" "$output"

write_manifest "$LINUX_HAMLIB_COMMIT" 0000000000000000000000000000000000000000000000000000000000000000 false
printf 'ccache_compatibility_id=\ncompiler_signature_sha256=\n' >> "$manifest"
if run_verify true >/dev/null 2>&1; then
  echo "Expected stale image with explicitly empty ccache identity fields to fail" >&2
  exit 1
fi

write_manifest "$LINUX_HAMLIB_COMMIT" 0000000000000000000000000000000000000000000000000000000000000000 false
printf 'ccache_compatibility_id=\n' >> "$manifest"
if run_verify true >/dev/null 2>&1; then
  echo "Expected stale image with explicitly empty ccache_compatibility_id to fail" >&2
  exit 1
fi

write_manifest "$LINUX_HAMLIB_COMMIT" 0000000000000000000000000000000000000000000000000000000000000000 false
printf 'compiler_signature_sha256=\n' >> "$manifest"
if run_verify true >/dev/null 2>&1; then
  echo "Expected stale image with explicitly empty compiler_signature_sha256 to fail" >&2
  exit 1
fi

write_manifest "$LINUX_HAMLIB_COMMIT" 0000000000000000000000000000000000000000000000000000000000000000 false
printf 'ccache_compatibility_id=%s\n' "$ccache_compatibility_id" >> "$manifest"
if run_verify true >/dev/null 2>&1; then
  echo "Expected stale image with ccache_compatibility_id but missing compiler signature to fail" >&2
  exit 1
fi

write_manifest "$LINUX_HAMLIB_COMMIT" 0000000000000000000000000000000000000000000000000000000000000000 true
printf 'compiler_signature_sha256=invalid\n' >> "$manifest"
if run_verify true >/dev/null 2>&1; then
  echo "Expected stale image with invalid compiler signature to fail" >&2
  exit 1
fi

write_manifest "$LINUX_HAMLIB_COMMIT" 0000000000000000000000000000000000000000000000000000000000000000 false
printf 'compiler_signature_sha256=%s\n' "$compiler_signature_sha256" >> "$manifest"
if run_verify true >/dev/null 2>&1; then
  echo "Expected stale image with compiler signature but missing ccache_compatibility_id to fail" >&2
  exit 1
fi

write_manifest "$LINUX_HAMLIB_COMMIT" 0000000000000000000000000000000000000000000000000000000000000000 true
printf 'ccache_compatibility_id=gcc999-v2\n' >> "$manifest"
if run_verify true >/dev/null 2>&1; then
  echo "Expected stale image with mismatched compiler major in ccache_compatibility_id to fail" >&2
  exit 1
fi

write_manifest "$LINUX_HAMLIB_COMMIT" 0000000000000000000000000000000000000000000000000000000000000000 true
printf 'ccache_compatibility_id=gcc%s-v3\n' "$compiler_major" >> "$manifest"
output="$fixture/stale-future-version-output"
GITHUB_OUTPUT="$output" run_verify true >/dev/null 2>&1
grep -qx 'recipe_match=false' "$output"
grep -qx "ccache_compatibility_id=$toolchain_id" "$output"
grep -qx 'ccache_compiler_check=mtime' "$output"

write_manifest
printf 'ccache_compatibility_id=gcc%s-v3\n' "$compiler_major" >> "$manifest"
if run_verify >/dev/null 2>&1; then
  echo "Expected a current image with an unsupported ccache compatibility version to fail" >&2
  exit 1
fi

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
  .github/scripts/tsan-toolchain-config.sh \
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

(
  runtime_bin="$fixture/runtime-bin"
  mkdir -p "$runtime_bin" "$fixture/prefix/fftw/lib" "$fixture/prefix/tsan/qt/plugins"
  touch "$fixture/prefix/tsan/qt/plugins/libqxcb.so"
  printf 'fftw3f\n' > "$fixture/prefix/fftw/lib/libfftw3f.so.3"
  printf 'fftw3f_threads\n' > "$fixture/prefix/fftw/lib/libfftw3f_threads.so.3"

  cat > "$runtime_bin/gcc-13" <<EOF
#!/usr/bin/env bash
case "\$1" in
  -dumpfullversion) echo "$TSAN_GCC_VERSION" ;;
  -dumpmachine) echo "x86_64-linux-gnu" ;;
  *) exit 2 ;;
esac
EOF
  cat > "$runtime_bin/dpkg" <<'EOF'
#!/usr/bin/env bash
echo amd64
EOF
  cat > "$runtime_bin/dpkg-query" <<'EOF'
#!/usr/bin/env bash
echo "base-files=1"
EOF
  cat > "$runtime_bin/cmake" <<'EOF'
#!/usr/bin/env bash
exit 0
EOF
  cat > "$runtime_bin/nproc" <<'EOF'
#!/usr/bin/env bash
echo 1
EOF
  chmod +x "$runtime_bin/gcc-13" "$runtime_bin/dpkg" "$runtime_bin/dpkg-query" \
    "$runtime_bin/cmake" "$runtime_bin/nproc"

  cat > "$tsan_config_dir/build-fftw-smoke-linux.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
cat > "$1" <<'INNER'
#!/bin/sh
exit 0
INNER
chmod +x "$1"
EOF
  cat > "$tsan_config_dir/linux-boost-validation.sh" <<'EOF'
validate_linux_boost_selection() { :; }
EOF
  chmod +x "$tsan_config_dir/build-fftw-smoke-linux.sh"

  runtime_compiler_path="$(readlink -f "$runtime_bin/gcc-13")"
  runtime_compiler_sha="$(sha256sum "$runtime_compiler_path" | awk '{print $1}')"
  runtime_pkg_sha="$(printf 'base-files=1\n' | sha256sum | awk '{print $1}')"
  runtime_fftw_sha="$(sha256sum "$fixture/prefix/fftw/lib/libfftw3f.so.3" "$fixture/prefix/fftw/lib/libfftw3f_threads.so.3" | sha256sum | awk '{print $1}')"
  stale_recipe=0000000000000000000000000000000000000000000000000000000000000000
  runtime_tc_sha="$(printf '%s' "$stale_recipe:x86_64-linux-gnu:$runtime_compiler_sha:$runtime_pkg_sha:$runtime_fftw_sha" | sha256sum | awk '{print $1}')"
  runtime_toolchain_id="gcc${TSAN_GCC_VERSION}-x86_64-${runtime_tc_sha:0:20}"
  runtime_compat_id="gcc${TSAN_GCC_VERSION%%.*}-v2"
  runtime_sig_sha=3333333333333333333333333333333333333333333333333333333333333333

  write_runtime_signature_helper() {
    local sig=$1
    cat > "$tsan_config_dir/linux-ccache-compiler-signature.sh" <<EOF
#!/usr/bin/env bash
printf '%s\t%s\t%s\t%s\t%s\n' \
  "$TSAN_GCC_VERSION" "x86_64-linux-gnu" "$runtime_compiler_sha" \
  "$runtime_compat_id" "$sig"
EOF
    chmod +x "$tsan_config_dir/linux-ccache-compiler-signature.sh"
  }

  write_runtime_manifest() {
    local include_v2=$1
    cat > "$tsan_manifest" <<EOF
schema=1
flavor=tsan
architecture=x86_64
generation=build-20260818-1-1
compiler=gcc-13
compiler_version=$TSAN_GCC_VERSION
compiler_sha256=$runtime_compiler_sha
compiler_target=x86_64-linux-gnu
dpkg_arch=amd64
package_sha256=$runtime_pkg_sha
fftw_version=$FFTW_VERSION
fftw_source_sha256=$FFTW_SHA256
fftw_sha256=$runtime_fftw_sha
toolchain_id=$runtime_toolchain_id
hamlib_ref=$TSAN_HAMLIB_REF
hamlib_commit=$TSAN_HAMLIB_COMMIT
hamlib_patch_commit=$TSAN_HAMLIB_PATCH_COMMIT
qt_version=$TSAN_QT_VERSION
boost_version=$TSAN_BOOST_VERSION
recipe_sha256=$stale_recipe
EOF
    if [ "$include_v2" = true ]; then
      printf 'ccache_compatibility_id=%s\ncompiler_signature_sha256=%s\n' \
        "$runtime_compat_id" "$runtime_sig_sha" >> "$tsan_manifest"
    fi
  }

  run_runtime_verify() {
    PATH="$runtime_bin:$PATH" \
      WSJTX_CI_IMAGE_MANIFEST="$tsan_manifest" \
      WSJTX_CI_PREFIX_OVERRIDE="$fixture/prefix" \
      WSJTX_CI_IMAGE_SKIP_RUNTIME_CHECKS=false \
      WSJTX_CI_IMAGE_ALLOW_RECIPE_MISMATCH=true \
      IMAGE_RECIPE_SHA256="$tsan_recipe" \
      "$tsan_config_dir/verify-linux-ci-image.sh" \
        tsan x86_64 "$TSAN_HAMLIB_REF"
  }

  write_runtime_manifest true
  write_runtime_signature_helper "$runtime_sig_sha"
  runtime_out="$fixture/runtime-stale-v2-output"
  GITHUB_OUTPUT="$runtime_out" run_runtime_verify >/dev/null 2>&1
  grep -qx 'recipe_match=false' "$runtime_out"
  grep -qx "ccache_compatibility_id=$runtime_compat_id" "$runtime_out"
  grep -qx "ccache_compiler_check=string:$runtime_sig_sha" "$runtime_out"

  write_runtime_signature_helper 4444444444444444444444444444444444444444444444444444444444444444
  if run_runtime_verify >/dev/null 2>&1; then
    echo "Expected runtime verification to reject a mismatched compiler signature on a stale v2 image" >&2
    exit 1
  fi

  rm -f "$tsan_config_dir/linux-ccache-compiler-signature.sh"
  if run_runtime_verify >/dev/null 2>&1; then
    echo "Expected runtime verification to fail closed when signature helper is missing for a stale v2 image" >&2
    exit 1
  fi

  write_runtime_manifest false
  runtime_legacy_out="$fixture/runtime-stale-legacy-output"
  GITHUB_OUTPUT="$runtime_legacy_out" run_runtime_verify >/dev/null 2>&1
  grep -qx 'recipe_match=false' "$runtime_legacy_out"
  grep -qx "ccache_compatibility_id=$runtime_toolchain_id" "$runtime_legacy_out"
  grep -qx 'ccache_compiler_check=mtime' "$runtime_legacy_out"

  for empty_fields in \
    $'ccache_compatibility_id=\ncompiler_signature_sha256=' \
    'ccache_compatibility_id=' \
    'compiler_signature_sha256='; do
    write_runtime_manifest false
    printf '%s\n' "$empty_fields" >> "$tsan_manifest"
    if run_runtime_verify >/dev/null 2>&1; then
      echo "Expected runtime verification to reject explicitly empty ccache fields on a stale image" >&2
      exit 1
    fi
  done
)

echo "verify-linux-ci-image.sh self-test passed"
