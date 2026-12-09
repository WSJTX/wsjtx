#!/usr/bin/env bash
set -euo pipefail

# Run inside a fresh target OS with only the candidate package, this script,
# and a writable log directory mounted from the build runner.
if [ "$#" -ne 4 ]; then
  echo "Usage: validate-linux-deb-install.sh DEB_PATH DISTRO ARCH LOG_DIR" >&2
  exit 2
fi

package=$1
distro=$2
arch=$3
log_dir=$4
case "$distro:$arch" in
  jammy:x86_64) os=ubuntu; deb_arch=amd64; elf_class='ELF 64-bit'; machine=x86-64 ;;
  bookworm:aarch64) os=debian; deb_arch=arm64; elf_class='ELF 64-bit'; machine='ARM aarch64' ;;
  bookworm:armhf|trixie:armhf) os=debian; deb_arch=armhf; elf_class='ELF 32-bit'; machine='ARM, EABI5' ;;
  *) echo "Unsupported clean DEB target: $distro $arch" >&2; exit 2 ;;
esac
case "$package:$log_dir" in
  /*:/*) ;;
  *) echo "Package and log directory must be absolute paths" >&2; exit 2 ;;
esac

unset LD_LIBRARY_PATH LD_PRELOAD LD_AUDIT QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH
unset QML_IMPORT_PATH QML2_IMPORT_PATH
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
mkdir -p "$log_dir"
exec > >(tee "$log_dir/clean-deb-install.log") 2>&1

# shellcheck source=/dev/null
source /etc/os-release
if [ "${ID:-}" != "$os" ] || [ "${VERSION_CODENAME:-}" != "$distro" ]; then
  echo "Container must be $os $distro; found ${ID:-unknown} ${VERSION_CODENAME:-unknown}"
  exit 1
fi
if [ "$(dpkg --print-architecture)" != "$deb_arch" ]; then
  echo "Container architecture must be $deb_arch"
  exit 1
fi
if [ "$(dpkg-deb -f "$package" Package)" != wsjtx ] ||
  [ "$(dpkg-deb -f "$package" Architecture)" != "$deb_arch" ]; then
  echo "Expected a $deb_arch wsjtx package: $package"
  exit 1
fi
if dpkg-query -W -f='${db:Status-Status}' wsjtx 2>/dev/null | awk '$0 == "installed" { found=1 } END { exit !found }'; then
  echo "WSJT-X must not be preinstalled in the clean validation container"
  exit 1
fi
dependencies=$(dpkg-deb -f "$package" Depends Pre-Depends Recommends)
if [[ "$dependencies" == *boost* ]]; then
  echo "Package declares a Boost runtime dependency: $dependencies"
  exit 1
fi

if [ "${WSJTX_BUILD_QT_MAJOR:-5}" = 6 ] && grep -Eiq 'libqt[56]|qt[56]-' <<< "$dependencies"; then
  echo "Bundled Qt package declares a system Qt dependency: $dependencies"
  exit 1
fi

export DEBIAN_FRONTEND=noninteractive
apt-get update
apt-get install --yes --no-install-recommends "$package" xvfb xauth binutils file

dpkg-query -L wsjtx > "$log_dir/installed-paths.txt"
elf_count=0
while IFS= read -r path; do
  case "${path##*/}" in
    libboost_*) echo "Unexpected installed Boost library: $path"; exit 1 ;;
  esac
  [ -f "$path" ] && [ ! -L "$path" ] || continue
  metadata=$(file -L -- "$path")
  [[ "$metadata" == *ELF* ]] || continue
  if [[ "$metadata" != *"$elf_class"*"$machine"* ]]; then
    echo "Installed package has a non-$arch ELF: $metadata"
    exit 1
  fi
  dynamic=$(readelf -dW -- "$path")
  if [[ "$dynamic" == *"Shared library: [libboost_"* ]]; then
    echo "Installed package imports Boost: $path"
    exit 1
  fi
  if [[ "$dynamic" == *"(NEEDED)"* ]]; then
    if ! resolved=$(ldd "$path" 2>&1); then
      printf '%s\n%s\n' "Dependency resolution failed for $path" "$resolved"
      exit 1
    fi
    printf '%s\n%s\n' "$path" "$resolved"
    if [ "${WSJTX_BUILD_QT_MAJOR:-5}" = 6 ]; then
      qt_libraries=$(awk '$1 ~ /^libQt[56]/ && $2 == "=>" { print $3 }' <<< "$resolved")
      if [ "$path" = /usr/lib/wsjtx/bin/wsjtx ] && [ -z "$qt_libraries" ]; then
        echo "Installed WSJT-X does not depend on the bundled Qt 6 runtime"
        exit 1
      fi
      if [ -n "$qt_libraries" ]; then
        while IFS= read -r qt_path; do
          qt_path=$(readlink -f "$qt_path")
          case "$qt_path" in
            /usr/lib/wsjtx/qt6/lib/libQt6*) ;;
            *) echo "Installed package resolves Qt outside its private Qt 6 runtime: $qt_path"; exit 1 ;;
          esac
        done <<< "$qt_libraries"
      fi
    fi
    case "$resolved" in
      *"not found"*|*"/opt/wsjtx/"*|*"/work/"*|*libboost_*)
        echo "Installed package has unresolved or build-environment dependencies: $path"
        exit 1
        ;;
    esac
  fi
  elf_count=$((elf_count + 1))
done < "$log_dir/installed-paths.txt"
if [ "$elf_count" -eq 0 ] || [ ! -x /usr/bin/wsjtx ]; then
  echo "Installed package contains no usable WSJT-X executable"
  exit 1
fi

smoke_home=$(mktemp -d)
trap 'rm -rf "$smoke_home"' EXIT
mkdir -p "$smoke_home/runtime"
chmod 700 "$smoke_home/runtime"
status=0
env -i PATH="$PATH" HOME="$smoke_home" XDG_RUNTIME_DIR="$smoke_home/runtime" \
  QT_QPA_PLATFORM=xcb \
  timeout --kill-after=5s 45s xvfb-run -a -s "-screen 0 1280x1024x24" \
  /usr/bin/wsjtx --startup-smoke-test --rig-name CI-DEB-STARTUP \
  > "$log_dir/deb-startup-smoke.log" 2>&1 || status=$?
cat "$log_dir/deb-startup-smoke.log"
if [ "$status" -ne 0 ]; then
  echo "Installed DEB startup smoke failed with status $status (124 means timeout)"
  exit 1
fi
if ! awk '/WSJT-X startup smoke test passed/ { found=1 } END { exit !found }' \
  "$log_dir/deb-startup-smoke.log"; then
  echo "Installed DEB exited without the startup-smoke success marker"
  exit 1
fi
echo "Clean $distro $arch installation and startup passed ($elf_count ELF files checked)"
