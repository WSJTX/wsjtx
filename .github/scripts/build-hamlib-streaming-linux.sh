#!/usr/bin/env bash
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=.github/scripts/hamlib-streaming-config.sh
. "$script_dir/hamlib-streaming-config.sh"

if [ "$#" -gt 1 ]; then
  echo "Usage: build-hamlib-streaming-linux.sh [WORK_ROOT]" >&2
  exit 2
fi

work_root=${1:-$PWD}
mkdir -p "$work_root"
source_dir=$work_root/hamlib-stream-src
rm -rf "$source_dir"
git init "$source_dir"
git -C "$source_dir" remote add origin "$HAMLIB_STREAM_REPOSITORY"
git -C "$source_dir" fetch --depth 1 origin "$HAMLIB_STREAM_COMMIT"
git -C "$source_dir" checkout --detach FETCH_HEAD
actual_commit="$(git -C "$source_dir" rev-parse HEAD)"
if [ "$actual_commit" != "$HAMLIB_STREAM_COMMIT" ]; then
  echo "Hamlib streaming source mismatch: expected $HAMLIB_STREAM_COMMIT, got $actual_commit" >&2
  exit 1
fi

cd "$source_dir"
./bootstrap
./configure \
  --prefix="$HAMLIB_STREAM_PREFIX" \
  --disable-shared --enable-static \
  --without-cxx-binding --without-readline --without-indi \
  CFLAGS="-g -O2 -fPIC -fdata-sections -ffunction-sections" \
  LDFLAGS="-Wl,--gc-sections"
python3 "$script_dir/verify-hamlib-streaming.py" dependency "$source_dir"
make -j"$(nproc)"
make install

mkdir -p "$HAMLIB_STREAM_PREFIX/share/wsjtx-ci"
printf '%s\n' "$actual_commit" > \
  "$HAMLIB_STREAM_PREFIX/share/wsjtx-ci/hamlib-streaming-commit"
python3 "$script_dir/verify-hamlib-streaming.py" installed-dependency \
  "$HAMLIB_STREAM_PREFIX" "$HAMLIB_STREAM_COMMIT"
