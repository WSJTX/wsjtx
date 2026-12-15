#!/usr/bin/env bash
set -euo pipefail

# Homebrew builds both tools through Ruby, Rust and LLVM on Intel.
asciidoctor="asciidoctor-2.0.26"
asciidoctor_sha256=16e3accf1fc206bbd6335848649d7fd65f31d2daa60d85af13d47a8ee4b071c1
ccache_version=4.14.4
ccache=ccache-${ccache_version}-darwin
ccache_sha256=de1429cbcd37d761c5b01153aa99f6f7df7b9a6796d0bd6661bea72782954c72

tools="$(mktemp -d "${RUNNER_TEMP}/wsjtx-intel-tools.XXXXXX")"
cd "$tools"

curl -fsSL --retry 5 -o "$asciidoctor.gem" "https://rubygems.org/gems/$asciidoctor.gem"
printf '%s  %s\n' "$asciidoctor_sha256" "$asciidoctor.gem" | shasum -a 256 --check
gem unpack "./$asciidoctor.gem"
"$asciidoctor/bin/asciidoctor" --version

curl -fsSL --retry 5 -o "$ccache.tar.gz" \
  "https://github.com/ccache/ccache/releases/download/v$ccache_version/$ccache.tar.gz"
printf '%s  %s\n' "$ccache_sha256" "$ccache.tar.gz" | shasum -a 256 --check
tar -xzf "$ccache.tar.gz" "$ccache/ccache"
"$ccache/ccache" --version

printf '%s\n' "$tools/$asciidoctor/bin" "$tools/$ccache" >> "$GITHUB_PATH"
