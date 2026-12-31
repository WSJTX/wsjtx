#!/usr/bin/env bash
# Run the apply-routing unit against the production Fortran modules.
# Usage: test/run-apply-routing-unit.sh <build dir>

set -euo pipefail

BUILD_DIR="${1:?usage: $0 <build dir>}"
cmake --build "$BUILD_DIR" --target test_streaming_apply
ctest --test-dir "$BUILD_DIR" -R '^test_streaming_apply$' --output-on-failure
