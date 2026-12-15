#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Log Windows Qt 6 environment fingerprint inputs and compute shadow cache keys
# (observability only; does not alter the active cache key).
set -euo pipefail

usage() {
  cat <<'USAGE'
Usage: windows-qt6-cache-shadow.sh [--windows-api-floor FLOOR]
                                   [--active-fingerprint SHA256]
                                   [--active-key KEY]
                                   [--recipe-hash SHA256]
                                   [--write-summary]
                                   [--summary PATH]
USAGE
}

windows_api_floor="0x0A00"
active_fingerprint=""
active_key=""
recipe_hash=""
write_summary=0
summary_path=""

while [ "$#" -gt 0 ]; do
  case "$1" in
    --windows-api-floor|--active-fingerprint|--active-key|--recipe-hash|--summary)
      if [ "$#" -lt 2 ]; then usage >&2; exit 2; fi
      case "$1" in
        --windows-api-floor) windows_api_floor="$2" ;;
        --active-fingerprint) active_fingerprint="$2" ;;
        --active-key) active_key="$2" ;;
        --recipe-hash) recipe_hash="$2" ;;
        --summary) summary_path="$2" ;;
      esac
      shift 2
      ;;
    --write-summary) write_summary=1; shift ;;
    --help|-h) usage; exit 0 ;;
    *) echo "Unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

sha256_stream() {
  if command -v sha256sum >/dev/null 2>&1; then
    sha256sum | awk '{print $1}'
  elif command -v shasum >/dev/null 2>&1; then
    shasum -a 256 | awk '{print $1}'
  else
    echo "No SHA-256 tool found; expected sha256sum or shasum" >&2
    return 1
  fi
}

query_pkg() {
  local pkg="$1"
  local line=""
  if line="$(pacman -Q "$pkg" 2>/dev/null)"; then
    printf '%s\n' "$line"
  else
    printf '%s <missing>\n' "$pkg"
  fi
}

# Strip trailing -pkgrel (e.g. 2.47-5 -> 2.47).
strip_pkgrel() {
  awk '{
    if ($2 == "<missing>") { print $1, $2; next }
    ver = $2
    sub(/-[^-]+$/, "", ver)
    print $1, ver
  }'
}

# Strip MinGW-w64 snapshot suffix and pkgrel (e.g. 14.0.0.r777.g38da246f8-2 -> 14.0.0).
strip_mingw_snapshot() {
  awk '{
    if ($2 == "<missing>") { print $1, $2; next }
    ver = $2
    sub(/-[^-]+$/, "", ver)
    sub(/\.r[0-9].*$/, "", ver)
    print $1, ver
  }'
}

gcc_version="$(gcc --version)"
gxx_version="$(g++ --version)"
gcc_machine="$(gcc -dumpmachine)"
dumpspecs_sha256="$(g++ -dumpspecs | sha256_stream)"
pacman_inventory="$(pacman -Q | LC_ALL=C sort)"
pacman_count="$(printf '%s\n' "$pacman_inventory" | awk 'NF { n++ } END { print n + 0 }')"

if [ -z "$active_fingerprint" ]; then
  active_fingerprint="$({ gcc --version && gcc -dumpmachine && pacman -Q; } | sha256_stream)"
fi

gcc_pkgs=(
  mingw-w64-ucrt-x86_64-gcc
  mingw-w64-ucrt-x86_64-libstdc++
  mingw-w64-ucrt-x86_64-libgcc
  mingw-w64-ucrt-x86_64-cc-libs
)
mingw_runtime_pkgs=(
  mingw-w64-ucrt-x86_64-crt
  mingw-w64-ucrt-x86_64-headers
  mingw-w64-ucrt-x86_64-winpthreads
  mingw-w64-ucrt-x86_64-libwinpthread
)
binutils_pkg="mingw-w64-ucrt-x86_64-binutils"
qt_runtime_pkgs=(
  mingw-w64-ucrt-x86_64-brotli
  mingw-w64-ucrt-x86_64-libb2
  mingw-w64-ucrt-x86_64-pcre2
  mingw-w64-ucrt-x86_64-zlib
  mingw-w64-ucrt-x86_64-zstd
)

b1_inputs="$(
  {
    printf 'schema=windows-qt6-shadow-b1-strict-v1\n'
    printf 'gcc_version=%s\n' "$(printf '%s\n' "$gcc_version" | head -n 1)"
    printf 'gxx_version=%s\n' "$(printf '%s\n' "$gxx_version" | head -n 1)"
    printf 'target=%s\n' "$gcc_machine"
    printf 'dumpspecs_sha256=%s\n' "$dumpspecs_sha256"
    for pkg in "${gcc_pkgs[@]}" "${mingw_runtime_pkgs[@]}" "$binutils_pkg" "${qt_runtime_pkgs[@]}"; do
      query_pkg "$pkg"
    done
    printf 'windows_api_floor=%s\n' "$windows_api_floor"
    printf 'epoch=1\n'
  }
)"

b2_inputs="$(
  {
    printf 'schema=windows-qt6-shadow-b2-abi-v1\n'
    printf 'gcc_version=%s\n' "$(printf '%s\n' "$gcc_version" | head -n 1)"
    printf 'gxx_version=%s\n' "$(printf '%s\n' "$gxx_version" | head -n 1)"
    printf 'target=%s\n' "$gcc_machine"
    printf 'dumpspecs_sha256=%s\n' "$dumpspecs_sha256"
    for pkg in "${gcc_pkgs[@]}" "${qt_runtime_pkgs[@]}"; do
      query_pkg "$pkg"
    done
    for pkg in "${mingw_runtime_pkgs[@]}"; do
      query_pkg "$pkg" | strip_mingw_snapshot
    done
    query_pkg "$binutils_pkg" | strip_pkgrel
    printf 'windows_api_floor=%s\n' "$windows_api_floor"
    printf 'epoch=1\n'
  }
)"

shadow_b1_fp="$(printf '%s\n' "$b1_inputs" | sha256_stream)"
shadow_b2_fp="$(printf '%s\n' "$b2_inputs" | sha256_stream)"

key_suffix=""
if [ -n "$recipe_hash" ]; then
  key_suffix="-$recipe_hash"
fi
active_key="${active_key:-qt6-windows-ucrt64-x86_64-${active_fingerprint}${key_suffix}}"
shadow_b1_key="qt6-windows-ucrt64-x86_64-winapi${windows_api_floor}-b1-${shadow_b1_fp}${key_suffix}"
shadow_b2_key="qt6-windows-ucrt64-x86_64-winapi${windows_api_floor}-b2-${shadow_b2_fp}${key_suffix}"

printf '::group::Windows Qt 6 environment fingerprint inputs (%s MSYS2 packages)\n' "$pacman_count"
printf '=== Shadow B1 (strict toolchain) inputs ===\n%s\n' "$b1_inputs"
printf '=== Shadow B2 (ABI boundary) inputs ===\n%s\n' "$b2_inputs"
printf '=== Full pacman -Q inventory (%s packages) ===\n%s\n' "$pacman_count" "$pacman_inventory"
printf '::endgroup::\n'

printf 'active_fingerprint=%s\n' "$active_fingerprint"
printf 'shadow_b1_fingerprint=%s\n' "$shadow_b1_fp"
printf 'shadow_b2_fingerprint=%s\n' "$shadow_b2_fp"
printf 'active_key=%s\n' "$active_key"
printf 'shadow_b1_key=%s\n' "$shadow_b1_key"
printf 'shadow_b2_key=%s\n' "$shadow_b2_key"

if [ "$write_summary" = 1 ]; then
  target_summary="${summary_path:-${GITHUB_STEP_SUMMARY:-}}"
  if [ -n "$target_summary" ]; then
    gcc_pkg_ver="$(query_pkg mingw-w64-ucrt-x86_64-gcc | awk '{print $2}')"
    crt_pkg_ver="$(query_pkg mingw-w64-ucrt-x86_64-crt | awk '{print $2}')"
    {
      echo "### Windows Qt 6 shadow cache keys (observability only)"
      echo
      echo "Active cache lookup behavior is unchanged. Shadow keys compare compiler and Qt runtime package inputs across runner updates."
      echo
      echo "| Strategy | Env fingerprint (12) | Full key |"
      echo "| --- | --- | --- |"
      printf '| Active (`pacman -Q`, %s pkgs) | `%s` | `%s` |\n' "$pacman_count" "${active_fingerprint:0:12}" "$active_key"
      printf '| Shadow B1 (strict toolchain) | `%s` | `%s` |\n' "${shadow_b1_fp:0:12}" "$shadow_b1_key"
      printf '| Shadow B2 (ABI boundary) | `%s` | `%s` |\n' "${shadow_b2_fp:0:12}" "$shadow_b2_key"
      echo
      printf 'Toolchain snapshot: `gcc=%s`, `crt=%s`, `target=%s`, `winapi=%s`.\n\n' \
        "$gcc_pkg_ver" "$crt_pkg_ver" "$gcc_machine" "$windows_api_floor"
    } >> "$target_summary"
  fi
fi
