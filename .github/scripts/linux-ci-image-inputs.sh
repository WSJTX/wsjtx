#!/usr/bin/env bash

# Prints the files whose contents define a Linux CI image profile.
linux_ci_image_inputs() {
  local profile=$1
  local common=(
    .github/images/linux-ci/qt6-sdk-packages.sh
    .github/images/linux-ci/install-packages.sh
    .github/images/linux-ci/write-manifest.sh
    .github/scripts/linux-ci-image-fingerprint.sh
    .github/scripts/linux-ci-image-inputs.sh
    .github/scripts/linux-ci-image-config.sh
    .github/scripts/fftw-version.sh
    .github/scripts/build-fftw.sh
    .github/scripts/build-fftw-smoke-linux.sh
    .github/scripts/qt-ads-version.sh
    .github/scripts/build-qt-ads.sh
    .github/scripts/linux-boost-config.sh
    .github/scripts/boost-version.sh
    .github/scripts/build-boost-linux.sh
    .github/scripts/boost-log-queue.patch
    .github/scripts/linux-boost-validation.sh
    tests/dependencies/test_fftw_runtime.c
    .github/scripts/linux-ccache-compiler-signature.sh
    .github/scripts/run-apt-get.sh
    .github/scripts/verify-linux-ci-image.sh
  )

  local qt6_source=(
    .github/scripts/build-qt6.sh
    .github/scripts/qt6-source-modules.tsv
    .github/scripts/apply-qt6-security-patches.sh
    .github/scripts/qt6-security-patches.tsv
    .github/scripts/package-qt6-release-source.py
  )
  local path
  for path in .github/patches/qt6/*.patch .github/patches/qt6/security/*.patch; do
    if [ -f "$path" ]; then qt6_source+=("$path"); fi
  done
  case "$profile" in
    normal-noble)
      printf '%s\n' \
        "${common[@]}" \
        .github/images/linux-ci/Dockerfile.noble \
        .github/scripts/build-hamlib-linux.sh
      ;;
    normal-jammy)
      printf '%s\n' \
        "${common[@]}" \
        "${qt6_source[@]}" \
        .github/images/linux-ci/Dockerfile.jammy \
        .github/scripts/jammy-cmake-config.sh \
        .github/scripts/qt5-source-config.sh \
        .github/scripts/build-qt-linux.sh \
        .github/scripts/build-hamlib-linux.sh \
        .github/scripts/build-hamlib-streaming-linux.sh \
        .github/scripts/hamlib-streaming-config.sh \
        .github/scripts/verify-hamlib-streaming.py
      ;;
    normal-bookworm)
      printf '%s\n' \
        "${common[@]}" \
        "${qt6_source[@]}" \
        .github/images/linux-ci/Dockerfile.bookworm \
        .github/scripts/build-hamlib-linux.sh
      ;;
    armhf-cross-bookworm|armhf-cross-trixie)
      if [ "$profile" = armhf-cross-bookworm ]; then
        printf '%s\n' .github/images/linux-ci/Dockerfile.armhf-cross
      else
        printf '%s\n' .github/images/linux-ci/Dockerfile.armhf-cross-trixie
      fi
      printf '%s\n' \
        "${qt6_source[@]}" \
        .github/scripts/build-qt6-linux-armhf.sh \
        .github/cmake/armhf-toolchain.cmake \
        .github/images/linux-ci/qt6-sdk-packages.sh \
        .github/images/linux-ci/install-armhf-base-sysroot.sh \
        .github/images/linux-ci/install-armhf-sysroot.sh \
        .github/scripts/armhf-toolchain-config.sh \
        .github/scripts/armhf-ci-image-config.sh \
        .github/scripts/build-armhf-toolchain-smoke.sh \
        .github/scripts/build-hamlib-armhf-cross.sh \
        .github/scripts/linux-boost-config.sh \
        .github/scripts/boost-version.sh \
        .github/scripts/build-boost-linux.sh \
        .github/scripts/boost-log-queue.patch \
        .github/scripts/linux-boost-validation.sh \
        .github/scripts/linux-ccache-compiler-signature.sh \
        .github/scripts/linux-ci-image-config.sh \
        .github/scripts/fftw-version.sh \
        .github/scripts/build-fftw.sh \
        .github/scripts/build-fftw-smoke-linux.sh \
        .github/scripts/qt-ads-version.sh \
        .github/scripts/build-qt-ads.sh \
        tests/dependencies/test_fftw_runtime.c \
        .github/scripts/linux-ci-image-fingerprint.sh \
        .github/scripts/linux-ci-image-inputs.sh \
        .github/scripts/normalize-armhf-sysroot-symlinks.sh \
        .github/scripts/run-apt-get.sh \
        .github/scripts/verify-armhf-ci-image.sh \
        .github/scripts/write-armhf-ci-manifest.sh
      ;;
    armhf-runtime-bookworm|armhf-runtime-trixie)
      printf '%s\n' \
        .github/images/linux-ci/Dockerfile.armhf-runtime \
        .github/images/linux-ci/qt6-sdk-packages.sh \
        .github/images/linux-ci/install-armhf-runtime-packages.sh \
        .github/scripts/armhf-toolchain-config.sh \
        .github/scripts/armhf-ci-image-config.sh \
        .github/scripts/linux-ci-image-config.sh \
        .github/scripts/fftw-version.sh \
        .github/scripts/build-fftw.sh \
        .github/scripts/build-fftw-smoke-linux.sh \
        tests/dependencies/test_fftw_runtime.c \
        .github/scripts/linux-ci-image-fingerprint.sh \
        .github/scripts/linux-ci-image-inputs.sh \
        .github/scripts/run-apt-get.sh \
        .github/scripts/verify-armhf-ci-image.sh \
        .github/scripts/write-armhf-ci-manifest.sh
      ;;
    tsan-noble)
      printf '%s\n' \
        "${common[@]}" \
        .github/images/linux-ci/Dockerfile.noble \
        .github/scripts/tsan-toolchain-config.sh \
        .github/scripts/tsan-linux-deps-config.sh \
        .github/scripts/qt5-source-config.sh \
        .github/scripts/build-qt-tsan-linux.sh \
        .github/scripts/build-boost-tsan-linux.sh \
        .github/scripts/build-hamlib-tsan-linux.sh \
        .github/scripts/verify-tsan-deps-linux.sh
      ;;
    *)
      echo "Unsupported Linux CI image profile: $profile" >&2
      return 2
      ;;
  esac
}
