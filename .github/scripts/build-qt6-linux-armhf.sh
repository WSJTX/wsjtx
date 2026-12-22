#!/usr/bin/env bash
set -euo pipefail

# Build matching host tools and target SDK from the same verified sources.
recipe="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source /usr/local/share/wsjtx-ci/armhf-ci-image-config.sh
host=/opt/wsjtx/qt6-host
prefix=/opt/wsjtx/qt6
target="$ARMHF_SYSROOT$prefix"
work=/tmp/wsjtx-armhf-qt6-build
jobs="${CMAKE_BUILD_PARALLEL_LEVEL:-$(nproc)}"
bash "$recipe/build-qt6.sh" --prefix "$host" --work-root "$work" \
  --release-security-fixes --pulse-device-fixes --clean-build-dirs --jobs "$jobs"
rm -rf "$work/build" "$work/archives"

while IFS=$'\t' read -r module checksum; do
  [[ -z "$module" || "$module" == \#* ]] && continue
  version=6.12.1
  source_dir="$work/sources/$module-everywhere-src-$version"
  options=()
  case "$module" in
    qtbase)
      options+=(
        -DBUILD_SHARED_LIBS=ON -DFEATURE_xcb=ON
        -DFEATURE_sql_sqlite=ON -DFEATURE_system_sqlite=OFF
        -DFEATURE_sql_mysql=OFF -DFEATURE_sql_psql=OFF
        -DINPUT_libmd4c=qt -DFEATURE_system_textmarkdownreader=OFF
      ) ;;
    qtmultimedia)
      options+=(-DFEATURE_ffmpeg=OFF -DFEATURE_gstreamer=OFF
                -DFEATURE_pulseaudio=ON -DFEATURE_pipewire=ON -DFEATURE_pipewire_symbolloader=ON) ;;
    qttools)
      options+=(
        -DFEATURE_assistant=OFF -DFEATURE_designer=OFF -DFEATURE_clang=OFF
        -DFEATURE_distancefieldgenerator=OFF -DFEATURE_linguist=ON
      ) ;;
  esac
  build_dir="$work/target/$module"
  cmake -S "$source_dir" -B "$build_dir" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$recipe/../cmake/armhf-toolchain.cmake" \
    -DWSJTX_QT_MAJOR=6 -DWSJT_ARMHF_DISTRO="$ARMHF_DISTRO" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" \
    -DCMAKE_STAGING_PREFIX="$target" -DCMAKE_PREFIX_PATH="$target" \
    -DQT_HOST_PATH="$host" -DQT_FORCE_BUILD_TOOLS=ON \
    -DQT_BUILD_TESTS=OFF -DQT_BUILD_EXAMPLES=OFF \
    -DCMAKE_DISABLE_FIND_PACKAGE_Qt6Qml=ON -DCMAKE_DISABLE_FIND_PACKAGE_Qt6Quick=ON \
    -DCMAKE_DISABLE_FIND_PACKAGE_Qt6QuickControls2=ON \
    "${options[@]}"
  cmake --build "$build_dir" --parallel "$jobs"
  cmake --install "$build_dir"
  rm -rf "$build_dir"
done < "$host/qt6-built-modules.tsv"

cp "$host"/qt6-{source-modules,built-modules,applied-patches}.tsv "$target/"
cp -a "$host/qt6-applied-patches" "$target/"
python3 "$recipe/package-qt6-release-source.py" verify-linux-audio --qt-prefix "$target"
{
  printf 'version=6.12.1\nplatform=Linux\narchitecture=armhf\ndistro=%s\ntime_bits=%s\n' \
    "$ARMHF_DISTRO" "$ARMHF_TIME_BITS"
  printf 'staging_prefix=%s\nhost_prefix=%s\n' "$target" "$host"
  printf 'recipe_sha256=%s\n' "$(sha256sum "$recipe/build-qt6-linux-armhf.sh" "$recipe/../cmake/armhf-toolchain.cmake" | sha256sum | awk '{print $1}')"
  "$ARMHF_TOOLCHAIN_PREFIX/bin/$ARMHF_TARGET_TRIPLET-g++" --version
  cmake --version
} > "$target/qt6-recipe-inputs.txt"
python3 "$recipe/package-qt6-release-source.py" sdk-licenses \
  --qt-prefix "$target" --sources "$work/sources"

# The validation image needs native SDK utilities and runtime files only.
runtime=/opt/wsjtx/armhf-qt6-runtime
mkdir -p "$runtime/lib"
cp -a "$target"/lib/libQt6*.so* "$runtime/lib/"
cp -a "$target"/{bin,plugins,translations,qt6-*} "$runtime/"
if [ -d "$target/sbom" ]; then
  cp -a "$target/sbom" "$runtime/"
fi
rm -rf "$work"
