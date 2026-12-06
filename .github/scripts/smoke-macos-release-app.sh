#!/usr/bin/env bash
set -euo pipefail

APP=${1:?usage: smoke-macos-release-app.sh <app-bundle> <diagnostics-dir>}
DIAGNOSTICS=${2:?missing diagnostics directory}
startup_runner="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/test/run-wsjtx-startup-macos.sh"

unset DYLD_LIBRARY_PATH
unset DYLD_FRAMEWORK_PATH
unset DYLD_INSERT_LIBRARIES
unset DYLD_ROOT_PATH
unset DYLD_IMAGE_SUFFIX
unset QT_PLUGIN_PATH
unset QT_QPA_PLATFORM_PLUGIN_PATH
unset QML_IMPORT_PATH
unset QML2_IMPORT_PATH

export DYLD_FALLBACK_LIBRARY_PATH="/usr/lib"
export DYLD_FALLBACK_FRAMEWORK_PATH="/System/Library/Frameworks"
export QT_QPA_PLATFORM="cocoa"
export PATH="/usr/bin:/bin:/usr/sbin:/sbin"

cd "$RUNNER_TEMP"
exec /bin/bash "$startup_runner" \
  "$DIAGNOSTICS" \
  "${APP}/Contents/MacOS/wsjtx" \
  --startup-smoke-test \
  --rig-name CI-DEPLOYED-STARTUP
