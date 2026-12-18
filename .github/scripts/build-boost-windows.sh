#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 2 ]; then
  echo "Usage: build-boost-windows.sh WIN32_WINNT PREFIX" >&2
  exit 2
fi

win32_winnt="$1"
prefix="$2"
jobs="${CMAKE_BUILD_PARALLEL_LEVEL:-$(nproc)}"
if [[ ! "$jobs" =~ ^[1-9][0-9]*$ ]]; then
  echo "CMAKE_BUILD_PARALLEL_LEVEL must be a positive integer" >&2
  exit 2
fi
script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=.github/scripts/boost-version.sh
. "$script_dir/boost-version.sh"
version_underscores=${BOOST_VERSION//./_}
api_floor_flags="-D_WIN32_WINNT=${win32_winnt} -DWINVER=${win32_winnt} -DBOOST_USE_WINAPI_VERSION=${win32_winnt}"
install_prefix=$(cygpath -m "$prefix")

sha256_file() {
  if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$1" | awk '{print $1}'
  elif command -v shasum >/dev/null 2>&1; then
    shasum -a 256 "$1" | awk '{print $1}'
  else
    echo "No SHA-256 tool found; expected sha256sum or shasum" >&2
    return 1
  fi
}

curl -L --fail --retry 5 --retry-delay 10 -o boost.tar.bz2 "$BOOST_SOURCE_URL"
actual_sha256="$(sha256_file boost.tar.bz2)"
if [ "$actual_sha256" != "$BOOST_SOURCE_SHA256" ]; then
  echo "::error::Boost source SHA-256 mismatch" >&2
  echo "Expected: ${BOOST_SOURCE_SHA256}" >&2
  echo "Actual:   ${actual_sha256}" >&2
  exit 1
fi
tar -xjf boost.tar.bz2
cd "boost_${version_underscores}"
patch --batch --forward --fuzz=0 -p1 < "$script_dir/boost-log-queue.patch"

./bootstrap.sh --prefix="$install_prefix" --with-libraries=log
echo "Building and installing Boost..."
./b2 -d0 --with-log -j"$jobs" \
  toolset=gcc \
  variant=release \
  link=static \
  runtime-link=shared \
  threading=multi \
  cxxstd=11 \
  address-model=64 \
  --layout=tagged \
  cflags="${api_floor_flags}" \
  cxxflags="${api_floor_flags}" \
  install
echo "Boost build and installation complete."
