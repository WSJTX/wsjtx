#!/usr/bin/env bash
set -euo pipefail

VERSION="${VERSION:?missing}"
ARCH="${ARCH:?missing}"
HAMLIB_BRANCH="${HAMLIB_BRANCH:?missing}"
WSJT_RELEASE_CHANNEL="${WSJT_RELEASE_CHANNEL:-}"
WSJT_PRERELEASE_NUMBER="${WSJT_PRERELEASE_NUMBER:-}"
ARMHF_BUILD_ONLY="${ARMHF_BUILD_ONLY:-false}"
case "$ARMHF_BUILD_ONLY" in
  true|false) ;;
  *) echo "ARMHF_BUILD_ONLY must be true or false" >&2; exit 2 ;;
esac
ARMHF_PACKAGE_ONLY="${ARMHF_PACKAGE_ONLY:-false}"
case "$ARMHF_PACKAGE_ONLY" in
  true|false) ;;
  *) echo "ARMHF_PACKAGE_ONLY must be true or false" >&2; exit 2 ;;
esac
if [ "$ARMHF_BUILD_ONLY" = true ] && [ "$ARMHF_PACKAGE_ONLY" = true ]; then
  echo "ARMHF build-only jobs must compile the full test suite" >&2
  exit 2
fi
if [ "$ARCH" != armhf ]; then
  echo "build-linux-armhf-cross.sh supports only arch=armhf" >&2
  exit 2
fi

unset GITHUB_TOKEN
cd /work
# shellcheck source=.github/scripts/armhf-ci-image-config.sh
source .github/scripts/armhf-ci-image-config.sh
# shellcheck source=.github/scripts/linux-artifact-validation.sh
source .github/scripts/linux-artifact-validation.sh
# shellcheck source=.github/scripts/linux-boost-validation.sh
source .github/scripts/linux-boost-validation.sh
# shellcheck source=.github/scripts/linux-boost-config.sh
source .github/scripts/linux-boost-config.sh
.github/scripts/verify-armhf-ci-image.sh cross-builder "$ARCH" "$HAMLIB_BRANCH"

export CC="$ARMHF_TOOLCHAIN_PREFIX/bin/$ARMHF_TARGET_TRIPLET-gcc"
export CXX="$ARMHF_TOOLCHAIN_PREFIX/bin/$ARMHF_TARGET_TRIPLET-g++"
export FC="$ARMHF_TOOLCHAIN_PREFIX/bin/$ARMHF_TARGET_TRIPLET-gfortran"
for compiler in "$CC" "$CXX" "$FC"; do
  version="$("$compiler" -dumpfullversion -dumpversion)"
  if ! armhf_gcc_version_matches "$version"; then
    echo "Expected GCC $ARMHF_GCC_VERSION, found $version at $compiler" >&2
    exit 1
  fi
done

export CCACHE_DIR="${CCACHE_DIR:-/work/.ccache-armhf}"
mkdir -p "$CCACHE_DIR"
ccache --zero-stats
READELF="$ARMHF_TOOLCHAIN_PREFIX/bin/$ARMHF_TARGET_TRIPLET-readelf" \
  validate_linux_boost_archives "$ARMHF_SYSROOT$LINUX_BOOST_PREFIX" "$ARCH" \
    "$BOOST_VERSION"
qt_major=${WSJTX_BUILD_QT_MAJOR:-5}
qt_args=(-DWSJTX_QT_MAJOR="$qt_major")
if [ "$qt_major" = 6 ]; then
  qt_prefix="$ARMHF_SYSROOT$ARMHF_QT6_PREFIX"
  metadata=/work/wsjtx-qt6-notices
  python3 .github/scripts/package-qt6-release-source.py notices \
    --version "$VERSION" --qt-prefix "$qt_prefix" --output "$metadata"
  qt_args+=(
    -DQt6_DIR="$qt_prefix/lib/cmake/Qt6"
    -DQT_HOST_PATH="$ARMHF_QT6_HOST_PREFIX"
    -DWSJT_QT_TARGET_PLUGINS_DIR="$qt_prefix/plugins"
    -DWSJT_QT_TARGET_TRANSLATIONS_DIR="$qt_prefix/translations"
    -DWSJTX_QT_RELEASE_METADATA_DIR="$metadata"
  )
fi
qt_ads_dir="$ARMHF_SYSROOT$LINUX_QT_ADS_PREFIX/lib/cmake/qtadvanceddocking-qt${qt_major}"
if [ ! -f "$qt_ads_dir/qtadvanceddocking-qt${qt_major}Config.cmake" ]; then
  ads_qt_args=()
  if [ "$qt_major" = 6 ]; then
    ads_qt_args=(--qt-prefix "$ARMHF_SYSROOT$ARMHF_QT6_PREFIX" --qt-host-path "$ARMHF_QT6_HOST_PREFIX")
  fi
  .github/scripts/build-qt-ads.sh \
    --qt-major "$qt_major" \
    "${ads_qt_args[@]}" \
    --prefix "$LINUX_QT_ADS_PREFIX" \
    --staging-prefix "$ARMHF_SYSROOT$LINUX_QT_ADS_PREFIX" \
    --toolchain-file /work/.github/cmake/armhf-toolchain.cmake
fi
started="$(date +%s)"
cmake -S . -B wsjtx-build \
  "${qt_args[@]}" \
  -D"qtadvanceddocking-qt${qt_major}_DIR=$qt_ads_dir" \
  -DBoost_USE_STATIC_LIBS=ON \
  -DBOOST_ROOT="$ARMHF_SYSROOT$LINUX_BOOST_PREFIX" \
  -DBOOST_INCLUDEDIR="$ARMHF_SYSROOT$LINUX_BOOST_PREFIX/include" \
  -DBOOST_LIBRARYDIR="$ARMHF_SYSROOT$LINUX_BOOST_PREFIX/lib" \
  -DBoost_DIR="$ARMHF_SYSROOT$LINUX_BOOST_PREFIX/lib/cmake/Boost-$BOOST_VERSION" \
  -DCMAKE_FIND_PACKAGE_PREFER_CONFIG=ON -DBoost_NO_BOOST_CMAKE=OFF \
  -DFFTW3_ROOT_DIR="$ARMHF_SYSROOT$LINUX_FFTW_PREFIX" \
  -DWSJT_FFTW_VERSION="$FFTW_VERSION" \
  -DWSJT_ARMHF_DISTRO="$ARMHF_DISTRO" \
  -DCMAKE_TOOLCHAIN_FILE=/work/.github/cmake/armhf-toolchain.cmake \
  -DCMAKE_C_COMPILER_LAUNCHER=ccache \
  -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
  -DWSJT_SKIP_MANPAGES=ON \
  -DWSJT_ENABLE_TESTS=ON \
  -DWSJT_ARMHF_PACKAGE_ONLY="$ARMHF_PACKAGE_ONLY" \
  -DWSJT_CAPTURE_QTTEST_REPORTS=ON \
  -DWSJT_FORTRAN_LIBRARY_VARIANTS=OPENMP_ONLY \
  -DWSJT_RELEASE_CHANNEL="$WSJT_RELEASE_CHANNEL" \
  -DWSJT_PRERELEASE_NUMBER="$WSJT_PRERELEASE_NUMBER" \
  -Wno-dev
validate_linux_boost_selection wsjtx-build "$ARMHF_SYSROOT$LINUX_BOOST_PREFIX"
cmake --build wsjtx-build --parallel "$(nproc)"
ended="$(date +%s)"
{
  printf 'started_epoch=%s\n' "$started"
  printf 'ended_epoch=%s\n' "$ended"
  printf 'duration_seconds=%s\n' "$((ended - started))"
} > wsjtx-build/armhf-cross-build-timing.env
ccache --show-stats

validate_linux_build_executables wsjtx-build "$ARCH"
.github/scripts/audit-armhf-cross-build.sh wsjtx-build
if [ "$ARMHF_BUILD_ONLY" = true ]; then
  echo "ARMHF build-only compilation and binary audits complete for version=$VERSION"
  exit 0
fi
echo "::group::Prepare ARMHF AppDir"
cmake --install wsjtx-build --strip --prefix /work/AppDir/usr
validate_linux_application_tree AppDir appdir "$ARCH"
echo "::endgroup::"
echo "ARMHF cross-build complete for version=$VERSION"
