#!/usr/bin/env bash
set -euo pipefail

phase=${1:-all}
if [ "$#" -gt 1 ]; then
  echo "Usage: install-armhf-sysroot.sh [all|sysroot|boost|fftw|hamlib|runtime]" >&2
  exit 2
fi

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" >/dev/null 2>&1 && pwd)"
# shellcheck source=.github/scripts/armhf-ci-image-config.sh
. /usr/local/share/wsjtx-ci/armhf-ci-image-config.sh

fftw_cflags="--sysroot=$ARMHF_SYSROOT -isystem $ARMHF_SYSROOT/usr/include/$ARMHF_TARGET_TRIPLET ${ARMHF_ABI_FLAGS[*]} -O3"
fftw_ldflags="--sysroot=$ARMHF_SYSROOT -B$ARMHF_SYSROOT/usr/lib/$ARMHF_TARGET_TRIPLET/ -L$ARMHF_SYSROOT/usr/lib/$ARMHF_TARGET_TRIPLET -Wl,-rpath-link,$ARMHF_SYSROOT/lib/$ARMHF_TARGET_TRIPLET"
# Libtool preserves the Debian start-file prefix in CC, but drops it from LDFLAGS.
fftw_cc="$ARMHF_TARGET_TRIPLET-gcc -B$ARMHF_SYSROOT/usr/lib/$ARMHF_TARGET_TRIPLET/"

install_sysroot() {
  if [ -x /usr/local/bin/install-armhf-base-sysroot ]; then
    /usr/local/bin/install-armhf-base-sysroot
  else
    bash "${script_dir}/install-armhf-base-sysroot.sh"
  fi
}

install_boost() {
  chmod +x /usr/local/share/wsjtx-ci/build-boost-linux.sh
  export PATH="$ARMHF_TOOLCHAIN_PREFIX/bin:$PATH"
  # shellcheck source=.github/scripts/linux-boost-config.sh
  . /usr/local/share/wsjtx-ci/linux-boost-config.sh
  CXX="$ARMHF_TARGET_TRIPLET-g++" CXXFLAGS="${ARMHF_ABI_FLAGS[*]}" \
    BOOST_SYSROOT="$ARMHF_SYSROOT" \
    /usr/local/share/wsjtx-ci/build-boost-linux.sh "$BOOST_VERSION" "$ARMHF_SYSROOT$LINUX_BOOST_PREFIX"
  # shellcheck source=.github/scripts/linux-boost-validation.sh
  . /usr/local/share/wsjtx-ci/linux-boost-validation.sh
  READELF="$ARMHF_TOOLCHAIN_PREFIX/bin/$ARMHF_TARGET_TRIPLET-readelf" \
    validate_linux_boost_archives "$ARMHF_SYSROOT$LINUX_BOOST_PREFIX" armhf "$BOOST_VERSION"
}

install_fftw() {
  chmod +x /usr/local/share/wsjtx-ci/build-fftw.sh
  export PATH="$ARMHF_TOOLCHAIN_PREFIX/bin:$PATH"
  : "${LINUX_FFTW_PREFIX:=/opt/wsjtx/fftw}"
  FFTW_ARCH=armhf CC="$fftw_cc" \
    CFLAGS="$fftw_cflags" LDFLAGS="$fftw_ldflags" DESTDIR="$ARMHF_SYSROOT" \
    /usr/local/share/wsjtx-ci/build-fftw.sh "$LINUX_FFTW_PREFIX" \
      --build=x86_64-pc-linux-gnu --host="$ARMHF_TARGET_TRIPLET"
}

install_hamlib() {
  chmod +x /usr/local/share/wsjtx-ci/build-hamlib-armhf-cross.sh
  export PATH="$ARMHF_TOOLCHAIN_PREFIX/bin:$PATH"
  mkdir -p /tmp/wsjtx-hamlib-build
  cd /tmp/wsjtx-hamlib-build
  /usr/local/share/wsjtx-ci/build-hamlib-armhf-cross.sh \
    "$LINUX_HAMLIB_COMMIT" "$ARMHF_SYSROOT" "$ARMHF_TOOLCHAIN_PREFIX"
  cd /
  rm -rf /tmp/wsjtx-hamlib-build
}

install_runtime() {
  chmod +x /usr/local/share/wsjtx-ci/build-fftw-smoke-linux.sh \
    /usr/local/share/wsjtx-ci/build-armhf-toolchain-smoke.sh
  export PATH="$ARMHF_TOOLCHAIN_PREFIX/bin:$PATH"
  : "${LINUX_FFTW_PREFIX:=/opt/wsjtx/fftw}"
  mkdir -p "$ARMHF_RUNTIME_PREFIX"
  cp -L "$ARMHF_SYSROOT$LINUX_FFTW_PREFIX"/lib/libfftw3f*.so* "$ARMHF_RUNTIME_PREFIX/"
  CC="$fftw_cc" CFLAGS="$fftw_cflags" LDFLAGS="$fftw_ldflags" \
    /usr/local/share/wsjtx-ci/build-fftw-smoke-linux.sh \
      /opt/wsjtx-ci/toolchain-smoke/fftw-smoke "$ARMHF_SYSROOT$LINUX_FFTW_PREFIX"
  for library in "${ARMHF_GCC_RUNTIME_LIBRARIES[@]}"; do
    if [ "$ARMHF_DISTRO" = bookworm ]; then
      source_path="$(armhf_sysroot_runtime_path "$library")"
    else
      source_path="$("$ARMHF_TOOLCHAIN_PREFIX/bin/$ARMHF_TARGET_TRIPLET-gcc" -print-file-name="$library")"
      test "$source_path" != "$library"
    fi
    cp -L "$source_path" "$ARMHF_RUNTIME_PREFIX/$library"
  done
  test "$("$ARMHF_TOOLCHAIN_PREFIX/bin/$ARMHF_TARGET_TRIPLET-gcc" -print-file-name=libquadmath.so.0)" = libquadmath.so.0
  /usr/local/share/wsjtx-ci/build-armhf-toolchain-smoke.sh \
    "$ARMHF_TOOLCHAIN_PREFIX" "$ARMHF_SYSROOT" /opt/wsjtx-ci/toolchain-smoke
  cp -L /usr/bin/qemu-arm-static "$ARMHF_QEMU_EXECUTABLE"
}

case "$phase" in
  sysroot) install_sysroot ;;
  boost) install_boost ;;
  fftw) install_fftw ;;
  hamlib) install_hamlib ;;
  runtime) install_runtime ;;
  all)
    chmod +x /usr/local/share/wsjtx-ci/*.sh
    install_sysroot
    install_boost
    install_fftw
    install_hamlib
    install_runtime
    ;;
  *)
    echo "Usage: install-armhf-sysroot.sh [all|sysroot|boost|fftw|hamlib|runtime]" >&2
    exit 2
    ;;
esac
