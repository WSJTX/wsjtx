#!/usr/bin/env bash
set -euo pipefail

if [ "$#" != 3 ] || [ ! -d "$2" ] || [[ "$3" != /* ]]; then
  echo "Usage: apply-qt6-security-patches.sh MODULE SOURCE_DIR ABSOLUTE_WORK_ROOT" >&2
  exit 2
fi

module=$1
source_dir=$2
work_root=$3
github_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
while IFS=$'\t' read -r patch_module checksum patch_path; do
  [ "$patch_module" = "$module" ] || continue
  if [[ "${patch_path%/*}" != .github/patches/qt6/security ||
        "${patch_path##*/}" != CVE-*.patch ||
        ! "$checksum" =~ ^[a-f0-9]{64}$ ]]; then
    echo "Invalid Qt security patch manifest row: $patch_path" >&2
    exit 1
  fi

  patch_file="$github_dir/../$patch_path"
  hash_line="$(cmake -E sha256sum "$patch_file")"
  if [ "${hash_line%% *}" != "$checksum" ]; then
    echo "Qt security patch SHA-256 mismatch: $patch_path" >&2
    exit 1
  fi

  patch_name="${patch_file##*/}"
  stamp="$source_dir/.wsjtx-$patch_name.sha256"
  if [ -f "$stamp" ]; then
    if [ "$(cat "$stamp")" != "$checksum" ]; then
      echo "Qt security patch changed after extraction: $patch_path" >&2
      exit 1
    fi
  else
    patch --directory "$source_dir" --batch --forward --fuzz=0 -p1 --dry-run --input "$patch_file" >&2
    patch --directory "$source_dir" --batch --forward --fuzz=0 -p1 --input "$patch_file" >&2
    printf '%s\n' "$checksum" > "$stamp"
  fi
  mkdir -p "$work_root/qt6-applied-patches"
  cp "$patch_file" "$work_root/qt6-applied-patches/$patch_name"
  printf '%s\t%s\t%s\n' "$patch_module" "$checksum" "$patch_path"
done < "$github_dir/scripts/qt6-security-patches.tsv"
