#!/usr/bin/env bash
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=macos-qt-cache-key.sh
source "$script_dir/macos-qt-cache-key.sh"

arch=""
runner=""
deployment_target=""
github_output=0
while [ "$#" -gt 0 ]; do
  case "$1" in
    --arch|--runner|--deployment-target)
      [ "$#" -ge 2 ] || { echo "Missing option value: $1" >&2; exit 2; }
      case "$1" in
        --arch) arch="$2" ;;
        --runner) runner="$2" ;;
        --deployment-target) deployment_target="$2" ;;
      esac
      shift 2 ;;
    --github-output) github_output=1; shift ;;
    *) echo "Unknown option: $1" >&2; exit 2 ;;
  esac
done
case "$arch:$runner:$deployment_target" in
  arm64:macos-15:12.0|x86_64:macos-15-intel:12.0) ;;
  *)
    echo "Controlled Qt 6 requires arm64:macos-15:12.0 or x86_64:macos-15-intel:12.0" >&2
    exit 2
    ;;
esac
recipe_hash="$(
  {
    for script in build-qt6.sh qt6-source-modules.tsv macos-qt6-cache-key.sh apply-qt6-security-patches.sh qt6-security-patches.tsv package-qt6-release-source.py; do
      printf '%s  %s\n' "$(macos_qt_sha256_file "$script_dir/$script")" "$script"
    done
    if [ "$arch" = arm64 ]; then
      input=qt6.8.5-apple-clang-qyield.patch
      printf '%s  %s\n' "$(macos_qt_sha256_file "$script_dir/../patches/qt6/$input")" "$input"
    fi
    printf 'controlled_macos=1\nrelease_security_fixes=1\n'
    xcodebuild -version
    xcrun --sdk macosx --show-sdk-version
    xcrun clang --version
  } | macos_qt_sha256_stream
)"
version=6.8.5
key="qt6-macos-$arch-$runner-$version-min$deployment_target-controlled-epoch1-$recipe_hash"
printf '%s\n' "$key"
if [ "$github_output" = 1 ]; then
  [ -n "${GITHUB_OUTPUT:-}" ] || { echo "--github-output requires GITHUB_OUTPUT" >&2; exit 2; }
  {
    printf 'key=%s\nversion=%s\nrecipe_sha256=%s\n' "$key" "$version" "$recipe_hash"
    printf 'source_manifest_sha256=%s\n' "$(macos_qt_sha256_file "$script_dir/qt6-source-modules.tsv")"
  } >> "$GITHUB_OUTPUT"
fi
