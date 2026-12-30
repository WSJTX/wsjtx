#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Select the ABI-boundary B2 key for the Windows Qt SDK and report comparison keys.
set -euo pipefail

usage() {
  echo "Usage: windows-qt6-cache-key.sh --windows-api-floor FLOOR --recipe-hash SHA256 [--output PATH] [--summary PATH]"
}

windows_api_floor=""
recipe_hash=""
output=""
summary=""

while [ "$#" -gt 0 ]; do
  case "$1" in
    --windows-api-floor) windows_api_floor="${2:?}"; shift 2 ;;
    --recipe-hash) recipe_hash="${2:?}"; shift 2 ;;
    --output) output="${2:?}"; shift 2 ;;
    --summary) summary="${2:?}"; shift 2 ;;
    --help|-h) usage; exit 0 ;;
    *) usage >&2; exit 2 ;;
  esac
done
if [[ ! "$windows_api_floor" =~ ^0x[0-9a-fA-F]{4}$ || ! "$recipe_hash" =~ ^[0-9a-f]{64}$ ]]; then
  usage >&2
  exit 2
fi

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

gcc_version="$(gcc --version)"
gxx_version="$(g++ --version)"
gcc_machine="$(gcc -dumpmachine)"
dumpspecs_sha256="$(g++ -dumpspecs | sha256_stream)"
pacman_inventory="$(pacman -Q)"

# Read all required versions from the same snapshot, in B1 schema order.
toolchain="$(
  for name in gcc libstdc++ libgcc cc-libs crt headers winpthreads libwinpthread binutils; do
    pkg="mingw-w64-ucrt-x86_64-$name"
    awk -v pkg="$pkg" '$1 == pkg && NF == 2 {print; found = 1} END {exit !found}' <<< "$pacman_inventory" || {
      echo "Missing Windows Qt toolchain package: $pkg" >&2
      exit 1
    }
  done
)"

normalize_compiler_banner() {
  local line="${1%%[$'\r\n']*}"
  printf '%s\n' "$line" | sed -E 's/\(Rev[0-9]+, Built by MSYS2 project\)/(Built by MSYS2 project)/'
}

fingerprint() {
  local schema="$1"
  local gcc_banner="$2"
  local gxx_banner="$3"
  local packages="$4"
  {
    printf 'schema=%s\n' "$schema"
    printf 'gcc_version=%s\n' "$gcc_banner"
    printf 'gxx_version=%s\n' "$gxx_banner"
    printf 'target=%s\n' "$gcc_machine"
    printf 'dumpspecs_sha256=%s\n' "$dumpspecs_sha256"
    printf '%s\n' "$packages"
    printf 'windows_api_floor=%s\n' "$windows_api_floor"
    printf 'controlled_windows=1\n'
    printf 'epoch=1\n'
  } | sha256_stream
}

# B2 ignores MSYS2 packaging revisions across the toolchain and MinGW git snapshot suffixes.
b2_toolchain="$(awk '
  {sub(/-[^-]+$/, "", $2)}
  /-(crt|headers|winpthreads|libwinpthread) / {sub(/\.r[0-9].*$/, "", $2)}
  {print}
' <<< "$toolchain")"
b2_gcc_version="$(normalize_compiler_banner "$gcc_version")"
b2_gxx_version="$(normalize_compiler_banner "$gxx_version")"

prefix="qt6-windows-ucrt64-x86_64"
active_fingerprint="$(fingerprint windows-qt6-b2-abi-v3 "$b2_gcc_version" "$b2_gxx_version" "$b2_toolchain")"
active_key="$prefix-winapi$windows_api_floor-b2-$active_fingerprint-$recipe_hash"
if [ -n "$output" ]; then
  printf 'active_key=%s\n' "$active_key" >> "$output"
fi
printf 'active_fingerprint=%s\n' "$active_fingerprint"
printf 'active_key=%s\n' "$active_key"

# Preserve the original B1 shadow schema identifier for comparison with earlier runs.
shadow_b1_fp="$(fingerprint windows-qt6-shadow-b1-strict-v2 "${gcc_version%%[$'\r\n']*}" "${gxx_version%%[$'\r\n']*}" "$toolchain")"
shadow_b1_key="$prefix-winapi$windows_api_floor-b1-$shadow_b1_fp-$recipe_hash"
inventory_fp="$(printf '%s\n' "$gcc_version" "$gcc_machine" "$pacman_inventory" | sha256_stream)"
inventory_key="$prefix-$inventory_fp-$recipe_hash"
pacman_count="$(awk 'NF {n++} END {print n}' <<< "$pacman_inventory")"

printf '::group::Windows Qt 6 environment fingerprint inputs (%s MSYS2 packages)\n' "$pacman_count"
printf 'gcc=%s\ng++=%s\ntarget=%s\ndumpspecs_sha256=%s\n' "$gcc_version" "$gxx_version" "$gcc_machine" "$dumpspecs_sha256"
printf '=== Active B2 (ABI boundary) packages ===\n%s\n' "$b2_toolchain"
printf '=== Shadow B1 (strict toolchain) packages ===\n%s\n' "$toolchain"
printf '=== Full pacman -Q inventory (%s packages) ===\n%s\n' "$pacman_count" "$pacman_inventory"
printf '::endgroup::\n'
printf 'shadow_b1_fingerprint=%s\n' "$shadow_b1_fp"
printf 'shadow_b1_key=%s\n' "$shadow_b1_key"
printf 'inventory_fingerprint=%s\n' "$inventory_fp"
printf 'inventory_key=%s\n' "$inventory_key"

if [ -n "$summary" ]; then
  # shellcheck disable=SC2016 # Backticks delimit inline code in Markdown.
  {
    echo "### Windows Qt 6 SDK cache keys"
    echo
    echo "| Strategy | Env fingerprint (12) | Full key |"
    echo "| --- | --- | --- |"
    printf '| Active B2 (ABI boundary) | `%s` | `%s` |\n' "${active_fingerprint:0:12}" "$active_key"
    printf '| Shadow B1 (strict toolchain) | `%s` | `%s` |\n' "${shadow_b1_fp:0:12}" "$shadow_b1_key"
    printf '| Original (`pacman -Q`, %s pkgs) | `%s` | `%s` |\n' "$pacman_count" "${inventory_fp:0:12}" "$inventory_key"
  } >> "$summary" || echo "::warning::Could not write Windows Qt cache summary"
fi
