#!/usr/bin/env bash
set -euo pipefail

usage() {
  cat <<'USAGE'
Usage: verify-macos-artifacts.sh --target VERSION --arch ARCH [--allow-prefix PATH ...] PATH...

Verifies Mach-O files under PATH for:
  * expected architecture
  * deployment target not newer than --target
  * no package-manager runtime library references
  * no Qt load dependencies in jt9
  * no Boost runtime dependencies or bundled Boost library files

Package-manager paths are always rejected:
  /opt/homebrew, /usr/local/Cellar, /usr/local/opt, /opt/local
USAGE
}

target=""
arch=""
allow_prefixes=()
paths=()

while [ "$#" -gt 0 ]; do
  case "$1" in
    --target)
      target="$2"
      shift 2
      ;;
    --arch)
      arch="$2"
      shift 2
      ;;
    --allow-prefix)
      allow_prefixes+=("$2")
      shift 2
      ;;
    --help|-h)
      usage
      exit 0
      ;;
    --)
      shift
      while [ "$#" -gt 0 ]; do
        paths+=("$1")
        shift
      done
      ;;
    -*)
      echo "Unknown option: $1" >&2
      usage >&2
      exit 2
      ;;
    *)
      paths+=("$1")
      shift
      ;;
  esac
done

if [ -z "$target" ] || [ -z "$arch" ] || [ "${#paths[@]}" -eq 0 ]; then
  usage >&2
  exit 2
fi

if ! [[ "$target" =~ ^[0-9]+([.][0-9]+){0,2}$ ]]; then
  echo "::error::Invalid --target version: ${target}" >&2
  exit 2
fi

# Validate that all target paths exist before checking
for path in "${paths[@]}"; do
  if [ ! -e "$path" ]; then
    echo "::error::Path does not exist: $path" >&2
    exit 2
  fi
done


version_gt() {
  local a1 a2 a3 b1 b2 b3
  IFS='.' read -r a1 a2 a3 _ <<< "$1"
  IFS='.' read -r b1 b2 b3 _ <<< "$2"
  a1=$((10#${a1:-0})); a2=$((10#${a2:-0})); a3=$((10#${a3:-0}))
  b1=$((10#${b1:-0})); b2=$((10#${b2:-0})); b3=$((10#${b3:-0}))
  if [ "$a1" -ne "$b1" ]; then [ "$a1" -gt "$b1" ]; return; fi
  if [ "$a2" -ne "$b2" ]; then [ "$a2" -gt "$b2" ]; return; fi
  [ "$a3" -gt "$b3" ]
}

check_batch() {
  [ "$#" -gt 0 ] || return 0
  local tmp_out candidate file_type seen=0
  local macho_files=()
  tmp_out=$(mktemp "${TMPDIR:-/tmp}/verify-macos-file.XXXXXX")
  if file -00 -- "$@" >"$tmp_out" 2>/dev/null; then
    while IFS= read -r -d '' candidate && IFS= read -r -d '' file_type; do
      seen=$((seen + 1))
      if [[ "$file_type" == *"Mach-O"* || "$file_type" == *"universal binary"* ]]; then
        macho_files+=("$candidate")
      fi
    done < "$tmp_out"
    rm -f "$tmp_out"
    if [ "$seen" -eq "$#" ]; then
      if [ "${#macho_files[@]}" -gt 0 ]; then
        for candidate in "${macho_files[@]}"; do
          check_file "$candidate" || overall=1
        done
      fi
      return 0
    fi
    echo "::error::Batch file classification returned ${seen} records for $# inputs"
    overall=1
  else
    rm -f "$tmp_out"
  fi

  local item
  for item in "$@"; do
    if ! file_type=$(file -- "$item" 2>/dev/null); then
      echo "::error file=${item}::Could not classify file type"
      overall=1
      continue
    fi
    if [[ "$file_type" == *"Mach-O"* || "$file_type" == *"universal binary"* ]]; then
      check_file "$item" || overall=1
    fi
  done
}

is_allowed_reference() {
  local ref="$1"
  case "$ref" in
    @rpath/*|@loader_path/*|@executable_path/*|/usr/lib/*|/System/Library/*)
      return 0
      ;;
  esac

  local prefix
  if [ "${#allow_prefixes[@]}" -gt 0 ]; then
    for prefix in "${allow_prefixes[@]}"; do
      case "$ref" in
        "$prefix"/*) return 0 ;;
      esac
    done
  fi

  return 1
}

check_file() {
  local file="$1"
  local fail=0
  local archs
  local minos
  local refs
  local install_name

  archs=$(lipo -archs "$file" 2>/dev/null || true)
  if [ -z "$archs" ]; then
    echo "::error file=${file}::Could not determine Mach-O architecture"
    return 1
  fi
  case " ${archs} " in
    *" ${arch} "*) ;;
    *)
    echo "::error file=${file}::Expected architecture ${arch}, found: ${archs}"
    return 1
      ;;
  esac

  if ! minos=$(otool -arch "$arch" -l "$file" | awk '
    $1 == "cmd" { command = $2 }
    command == "LC_BUILD_VERSION" && $1 == "minos" { minimum = $2 }
    command == "LC_VERSION_MIN_MACOSX" && $1 == "version" { minimum = $2 }
    END { print minimum }
  ') || ! [[ "$minos" =~ ^[0-9]+([.][0-9]+){0,2}$ ]]; then
    echo "::error file=${file}::Could not determine macOS deployment target"
    return 1
  fi
  if version_gt "$minos" "$target"; then
    echo "::error file=${file}::Requires macOS ${minos}, newer than artifact target ${target}"
    fail=1
  fi

  install_name=$(otool -arch "$arch" -D "$file" 2>/dev/null | awk 'NR == 2 { print $1 }' || true)
  if ! refs=$(otool -arch "$arch" -L "$file" 2>/dev/null | awk 'NR > 1 { print $1 }'); then
    echo "::error file=${file}::Could not inspect Mach-O load dependencies"
    return 1
  fi
  while IFS= read -r ref; do
    [ -n "$ref" ] || continue
    case "${ref##*/}" in
      libboost*.dylib|libboost*.so*)
        echo "::error file=${file}::Boost must be linked statically: ${ref}"
        fail=1
        ;;
    esac
    if [ "${file##*/}" = jt9 ]; then
      case "${ref##*/}" in
        Qt*|libQt*)
          echo "::error file=${file}::jt9 must not depend on Qt: ${ref}"
          fail=1
          ;;
      esac
    fi
    if [ "$ref" = "$install_name" ]; then
      case "$ref" in
        */*) ;;
        *) continue ;;
      esac
    fi
    case "$ref" in
      /opt/homebrew/*|/usr/local/Cellar/*|/usr/local/opt/*|/opt/local/*)
        echo "::error file=${file}::Package-manager runtime reference is not allowed: ${ref}"
        fail=1
        continue
        ;;
    esac
    if ! is_allowed_reference "$ref"; then
      echo "::error file=${file}::Unexpected runtime reference: ${ref}"
      fail=1
    fi
  done <<< "$refs"

  return "$fail"
}

overall=0
batch=()
while IFS= read -r -d '' file; do
  case "${file##*/}" in
    libboost*.dylib|libboost*.so*|libboost*.a)
      echo "::error file=${file}::Bundled Boost library is not allowed"
      overall=1
      ;;
  esac
  batch+=("$file")
  if [ "${#batch[@]}" -ge 256 ]; then
    check_batch "${batch[@]}"
    batch=()
  fi
done < <(
  for path in "${paths[@]}"; do
    if [ -d "$path" ]; then
      find "$path" \( -type f -o -type l \) -print0
    elif [ -f "$path" ]; then
      printf '%s\0' "$path"
    fi
  done
)
if [ "${#batch[@]}" -gt 0 ]; then
  check_batch "${batch[@]}"
fi

if [ "$overall" -ne 0 ]; then
  exit "$overall"
fi

echo "All checked Mach-O files match arch ${arch}, target macOS ${target}, and approved runtime paths."
