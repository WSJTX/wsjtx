#!/usr/bin/env bash

# Shared compiler and sanitizer tuple for Linux ThreadSanitizer builds.
# shellcheck disable=SC2034

TSAN_CACHE_EPOCH=2
TSAN_RUNTIME_BASE=ubuntu24.04
TSAN_ARCH=x86_64

TSAN_GCC_SUFFIX=13
TSAN_GCC_VERSION=13.3.0
TSAN_CC=gcc-${TSAN_GCC_SUFFIX}
TSAN_CXX=g++-${TSAN_GCC_SUFFIX}
TSAN_FC=gfortran-${TSAN_GCC_SUFFIX}
TSAN_SANITIZER_FLAGS="-fsanitize=thread -fno-omit-frame-pointer -g1 -O1"
TSAN_LINK_FLAGS="-fsanitize=thread"

tsan_sha256_files() {
  local file digest hashes=

  for file in "$@"; do
    if [ ! -f "$file" ]; then
      echo "Cannot hash missing file: $file" >&2
      return 1
    fi
    digest="$(sha256sum "$file" | awk '{print $1}')"
    hashes+="${digest}"$'\n'
  done
  printf '%s' "$hashes" | sha256sum | awk '{print $1}'
}

tsan_require_toolchain() {
  local compiler actual_version linker_path

  for compiler in "$TSAN_CC" "$TSAN_CXX" "$TSAN_FC"; do
    if ! command -v "$compiler" >/dev/null 2>&1; then
      echo "Pinned TSan compiler not found: $compiler" >&2
      return 1
    fi
    actual_version="$($compiler -dumpfullversion -dumpversion)"
    if [ "$actual_version" != "$TSAN_GCC_VERSION" ]; then
      echo "Pinned TSan compiler mismatch for $compiler: expected $TSAN_GCC_VERSION, got $actual_version" >&2
      return 1
    fi
  done

  TSAN_TARGET="$($TSAN_CC -dumpmachine)"
  TSAN_CC_PATH="$(readlink -f "$(command -v "$TSAN_CC")")"
  TSAN_CXX_PATH="$(readlink -f "$(command -v "$TSAN_CXX")")"
  TSAN_FC_PATH="$(readlink -f "$(command -v "$TSAN_FC")")"
  linker_path="$($TSAN_CC -print-prog-name=ld)"
  if [[ "$linker_path" != */* ]]; then
    linker_path="$(command -v "$linker_path")"
  fi
  TSAN_LINKER_PATH="$(readlink -f "$linker_path")"
  TSAN_LIBTSAN_PATH="$(readlink -f "$($TSAN_CC -print-file-name=libtsan.so)")"
  TSAN_LIBSTDCXX_PATH="$(readlink -f "$($TSAN_CXX -print-file-name=libstdc++.so)")"
  TSAN_LIBGCC_PATH="$(readlink -f "$($TSAN_CC -print-file-name=libgcc_s.so)")"

  for compiler in \
    "$TSAN_CC_PATH" "$TSAN_CXX_PATH" "$TSAN_FC_PATH" "$TSAN_LINKER_PATH" \
    "$TSAN_LIBTSAN_PATH" "$TSAN_LIBSTDCXX_PATH" "$TSAN_LIBGCC_PATH"; do
    if [ ! -f "$compiler" ]; then
      echo "Pinned TSan toolchain component not found: $compiler" >&2
      return 1
    fi
  done

  TSAN_GLIBC_VERSION="$(getconf GNU_LIBC_VERSION | tr ' ' '-')"
  TSAN_COMPILER_SHA256="$(tsan_sha256_files \
    "$TSAN_CC_PATH" "$TSAN_CXX_PATH" "$TSAN_FC_PATH" "$TSAN_LINKER_PATH")"
  TSAN_RUNTIME_SHA256="$({
    printf '%s\n' "$TSAN_GCC_VERSION" "$TSAN_TARGET" "$TSAN_GLIBC_VERSION"
    sha256sum "$TSAN_LIBTSAN_PATH" "$TSAN_LIBSTDCXX_PATH" "$TSAN_LIBGCC_PATH"
  } | sha256sum | awk '{print $1}')"
  TSAN_TOOLCHAIN_ID="gcc${TSAN_GCC_VERSION}-${TSAN_TARGET}-${TSAN_COMPILER_SHA256:0:12}-${TSAN_RUNTIME_SHA256:0:12}"
}
