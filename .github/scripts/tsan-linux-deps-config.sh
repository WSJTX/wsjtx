#!/usr/bin/env bash

# Shared, pinned build tuple for Linux ThreadSanitizer dependencies.
# shellcheck disable=SC2034

tsan_config_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" >/dev/null 2>&1 && pwd)"
# shellcheck source=.github/scripts/tsan-toolchain-config.sh
. "${tsan_config_dir}/tsan-toolchain-config.sh"
# shellcheck source=.github/scripts/qt5-source-config.sh
. "${tsan_config_dir}/qt5-source-config.sh"
TSAN_QT_VERSION=$QT5_VERSION
TSAN_QT_SOURCE_SHA256=$QT5_SOURCE_SHA256
TSAN_QT_SOURCE_URL=$QT5_SOURCE_URL

TSAN_HAMLIB_REF=4.7.2
TSAN_HAMLIB_COMMIT=40f63488fe0bd751b147f48d62fd217bf53713a0
TSAN_HAMLIB_PATCH_COMMIT=141e1b19a0e2d65571e5b0783c43ab2615c0cdf7

# shellcheck source=.github/scripts/boost-version.sh
. "${tsan_config_dir}/boost-version.sh"
TSAN_BOOST_VERSION=$BOOST_VERSION
TSAN_BOOST_SOURCE_SHA256=$BOOST_SOURCE_SHA256
TSAN_BOOST_SOURCE_URL=$BOOST_SOURCE_URL

tsan_dependency_recipe_hash() {
  local dependency=$1 build_script

  case "$dependency" in
    qt) build_script=build-qt-tsan-linux.sh ;;
    boost) build_script=build-boost-tsan-linux.sh ;;
    hamlib) build_script=build-hamlib-tsan-linux.sh ;;
    *)
      echo "Unsupported TSan dependency: $dependency" >&2
      return 2
      ;;
  esac

  local recipe_files=(
    "${tsan_config_dir}/tsan-toolchain-config.sh" \
    "${tsan_config_dir}/tsan-linux-deps-config.sh" \
    "${tsan_config_dir}/qt5-source-config.sh" \
    "${tsan_config_dir}/${build_script}" \
    "${tsan_config_dir}/verify-tsan-deps-linux.sh"
  )
  if [ "$dependency" = boost ]; then
    recipe_files+=("${tsan_config_dir}/boost-version.sh"
                   "${tsan_config_dir}/boost-log-queue.patch"
                   "${tsan_config_dir}/linux-boost-validation.sh")
  fi
  tsan_sha256_files "${recipe_files[@]}"
}

tsan_dependency_version() {
  case "$1" in
    qt) printf '%s\n' "$TSAN_QT_VERSION" ;;
    boost) printf '%s\n' "$TSAN_BOOST_VERSION" ;;
    hamlib) printf '%s\n' "$TSAN_HAMLIB_REF" ;;
    *) return 2 ;;
  esac
}

tsan_dependency_source_id() {
  case "$1" in
    qt) printf '%s\n' "$TSAN_QT_SOURCE_SHA256" ;;
    boost) printf '%s\n' "$TSAN_BOOST_SOURCE_SHA256" ;;
    hamlib) printf '%s+%s\n' "$TSAN_HAMLIB_COMMIT" "$TSAN_HAMLIB_PATCH_COMMIT" ;;
    *) return 2 ;;
  esac
}

tsan_dependency_cache_key() {
  local dependency=$1 version source_id recipe_hash

  if [ -z "${TSAN_TOOLCHAIN_ID:-}" ]; then
    tsan_require_toolchain
  fi
  version="$(tsan_dependency_version "$dependency")"
  source_id="$(tsan_dependency_source_id "$dependency")"
  recipe_hash="$(tsan_dependency_recipe_hash "$dependency")"
  printf '%s\n' "${dependency}-tsan-linux-${TSAN_ARCH}-${TSAN_RUNTIME_BASE}-${TSAN_TOOLCHAIN_ID}-${version}-${source_id}-epoch${TSAN_CACHE_EPOCH}-${recipe_hash}"
}

tsan_write_dependency_manifest() {
  local dependency=$1 prefix=$2 version source_id recipe_hash cache_key manifest

  tsan_require_toolchain
  version="$(tsan_dependency_version "$dependency")"
  source_id="$(tsan_dependency_source_id "$dependency")"
  recipe_hash="$(tsan_dependency_recipe_hash "$dependency")"
  cache_key="$(tsan_dependency_cache_key "$dependency")"
  manifest="${prefix}/.wsjtx-tsan-manifest"

  {
    printf 'schema=%s\n' "$TSAN_CACHE_EPOCH"
    printf 'dependency=%s\n' "$dependency"
    printf 'version=%s\n' "$version"
    printf 'source_id=%s\n' "$source_id"
    printf 'runtime_base=%s\n' "$TSAN_RUNTIME_BASE"
    printf 'architecture=%s\n' "$TSAN_ARCH"
    printf 'compiler=%s\n' "$TSAN_CC"
    printf 'compiler_version=%s\n' "$TSAN_GCC_VERSION"
    printf 'compiler_target=%s\n' "$TSAN_TARGET"
    printf 'compiler_sha256=%s\n' "$TSAN_COMPILER_SHA256"
    printf 'glibc_version=%s\n' "$TSAN_GLIBC_VERSION"
    printf 'runtime_sha256=%s\n' "$TSAN_RUNTIME_SHA256"
    printf 'recipe_sha256=%s\n' "$recipe_hash"
    printf 'cache_key=%s\n' "$cache_key"
    printf 'sanitizer_flags=%s\n' "$TSAN_SANITIZER_FLAGS"
    printf 'link_flags=%s\n' "$TSAN_LINK_FLAGS"
  } > "$manifest"
}

tsan_emit_github_output() {
  if [ -z "${GITHUB_OUTPUT:-}" ]; then
    echo "GITHUB_OUTPUT is required for --github-output" >&2
    return 2
  fi

  tsan_require_toolchain
  {
    printf 'cc=%s\n' "$TSAN_CC"
    printf 'cxx=%s\n' "$TSAN_CXX"
    printf 'fc=%s\n' "$TSAN_FC"
    printf 'gcc_version=%s\n' "$TSAN_GCC_VERSION"
    printf 'toolchain_id=%s\n' "$TSAN_TOOLCHAIN_ID"
    printf 'qt_key=%s\n' "$(tsan_dependency_cache_key qt)"
    printf 'boost_key=%s\n' "$(tsan_dependency_cache_key boost)"
    printf 'hamlib_key=%s\n' "$(tsan_dependency_cache_key hamlib)"
    printf 'hamlib_ref=%s\n' "$TSAN_HAMLIB_REF"
  } >> "$GITHUB_OUTPUT"
}

if [ "${BASH_SOURCE[0]}" = "$0" ]; then
  set -euo pipefail
  case "${1:-}" in
    --github-output)
      tsan_emit_github_output
      ;;
    --print)
      tsan_require_toolchain
      printf 'toolchain_id=%s\n' "$TSAN_TOOLCHAIN_ID"
      printf 'qt_key=%s\n' "$(tsan_dependency_cache_key qt)"
      printf 'boost_key=%s\n' "$(tsan_dependency_cache_key boost)"
      printf 'hamlib_key=%s\n' "$(tsan_dependency_cache_key hamlib)"
      ;;
    *)
      echo "Usage: $0 --github-output|--print" >&2
      exit 2
      ;;
  esac
fi
