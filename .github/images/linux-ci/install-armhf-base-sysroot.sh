#!/usr/bin/env bash
set -euo pipefail

# shellcheck source=.github/scripts/armhf-ci-image-config.sh
. /usr/local/share/wsjtx-ci/armhf-ci-image-config.sh

chmod +x /usr/local/share/wsjtx-ci/normalize-armhf-sysroot-symlinks.sh
armhf_gcc_version_matches "$("$ARMHF_TOOLCHAIN_PREFIX/bin/$ARMHF_TARGET_TRIPLET-gcc" -dumpfullversion -dumpversion)"
test "$("$ARMHF_TOOLCHAIN_PREFIX/bin/$ARMHF_TARGET_TRIPLET-gcc" -dumpmachine)" = "$ARMHF_TARGET_TRIPLET"
# shellcheck source=.github/images/linux-ci/qt6-sdk-packages.sh
source /usr/local/share/wsjtx-ci/qt6-sdk-packages.sh
packages=("${ARMHF_SYSROOT_PACKAGES[@]}" "${QT6_SDK_PACKAGES[@]}")
package_csv="$(IFS=,; echo "${packages[*]}")"
mmdebstrap --variant=essential --architectures=armhf \
  --include="$package_csv" --skip=chroot/mount \
  "$ARMHF_DISTRO" "$ARMHF_SYSROOT" http://deb.debian.org/debian
/usr/local/share/wsjtx-ci/normalize-armhf-sysroot-symlinks.sh "$ARMHF_SYSROOT"
test -f "$ARMHF_SYSROOT/lib/arm-linux-gnueabihf/libc.so.6"
test -f "$ARMHF_SYSROOT/lib/ld-linux-armhf.so.3"
mkdir -p /opt/wsjtx-ci
# shellcheck disable=SC2016
dpkg-query --admindir="$ARMHF_SYSROOT/var/lib/dpkg" -W -f='${binary:Package}=${Version}\n' |
  LC_ALL=C sort -u \
  > /opt/wsjtx-ci/armhf-sysroot-packages.txt
test -s /opt/wsjtx-ci/armhf-sysroot-packages.txt
rm -rf "$ARMHF_SYSROOT/var/cache/apt/archives" "$ARMHF_SYSROOT/var/lib/apt/lists"
