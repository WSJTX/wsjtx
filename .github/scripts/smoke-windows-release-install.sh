#!/usr/bin/env bash
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
installed="$(cygpath "${1:?usage: smoke-windows-release-install.sh <install-directory>}")"
test -s "$installed/bin/Qt6Core.dll"
test -s "$installed/share/doc/wsjtx/qt6/NOTICE.txt"

unset QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH QML_IMPORT_PATH QML2_IMPORT_PATH
export PATH="/usr/bin:$(cygpath -Su):$(cygpath -Wu)" QT_QPA_PLATFORM=windows
bash "$script_dir/smoke-launch-windows.sh" "$installed/bin/jt9.exe" --help
bash "$script_dir/smoke-launch-windows.sh" "$installed/bin/wsjtx.exe" \
  --startup-smoke-test --rig-name CI-NSIS-STARTUP
