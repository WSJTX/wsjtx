#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later

import json
import os
import pathlib
import subprocess
import sys
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[3]
SCRIPT = ROOT / ".github/scripts/audit-windows-qt6-sdk-imports.py"
TOOLCHAIN = ROOT / ".github/actions/build-windows-deps/qt6-toolchain.cmake"
PACKAGER = ROOT / ".github/scripts/package-qt6-release-source.py"
ACTION = ROOT / ".github/actions/build-windows-deps/action.yml"

OBJDUMP_STUB = """#!/bin/sh
if [ "$1" != "-p" ]; then
    echo "unexpected option: $1" >&2
    exit 2
fi
if [ -f "$2.fail" ]; then
    echo "objdump failed" >&2
    exit 1
fi
if [ -f "$2.imports" ]; then
    cat "$2.imports"
    exit 0
fi
printf '\\tDLL Name: KERNEL32.dll\\n'
"""


class WindowsQt6SdkImportAuditTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = pathlib.Path(temporary.name)
        self.qt_prefix = self.root / "qt-prefix"
        self.system_dir = self.root / "System32"
        self.tools_dir = self.root / "tools"
        (self.qt_prefix / "bin").mkdir(parents=True)
        (self.qt_prefix / "plugins" / "platforms").mkdir(parents=True)
        (self.qt_prefix / "plugins" / "tls").mkdir(parents=True)
        self.system_dir.mkdir()
        self.tools_dir.mkdir()

        for sys_file in (
            "KERNEL32.dll",
            "USER32.dll",
            "GDI32.dll",
            "WINSPOOL.DRV",
            "mscms.dll",
            "dxva2.dll",
            "secur32.dll",
        ):
            (self.system_dir / sys_file).write_bytes(b"")

        objdump = self.tools_dir / "objdump"
        objdump.write_text(OBJDUMP_STUB, encoding="utf-8")
        objdump.chmod(0o755)
        self.env = dict(os.environ, PATH=f"{self.tools_dir}:{os.environ['PATH']}")

        self.add_binary(
            "bin/Qt6Core.dll",
            [
                "KERNEL32.dll",
                "api-ms-win-crt-runtime-l1-1-0.dll",
                "api-ms-win-core-synch-l1-2-0.dll",
                "libgcc_s_seh-1.dll",
                "libstdc++-6.dll",
                "libwinpthread-1.dll",
            ],
        )
        self.add_binary(
            "bin/Qt6Network.dll",
            ["KERNEL32.dll", "Qt6Core.dll", "secur32.dll", "libstdc++-6.dll"],
        )
        self.add_binary(
            "bin/moc.exe",
            ["KERNEL32.dll", "Qt6Core.dll", "libstdc++-6.dll"],
        )
        self.add_binary(
            "plugins/platforms/qwindows.dll",
            ["KERNEL32.dll", "USER32.dll", "WINSPOOL.DRV", "mscms.dll", "Qt6Core.dll", "libstdc++-6.dll"],
        )
        self.add_binary(
            "plugins/tls/qschannelbackend.dll",
            ["KERNEL32.dll", "Qt6Core.dll", "Qt6Network.dll", "secur32.dll", "libstdc++-6.dll"],
        )

    def add_binary(self, relative, imports):
        path = self.qt_prefix / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"MZ")
        path.with_name(path.name + ".imports").write_text(
            "".join(f"\tDLL Name: {name}\n" for name in imports),
            encoding="utf-8",
        )
        return path

    def run_audit(self, *extra_args):
        return subprocess.run(
            [
                sys.executable,
                str(SCRIPT),
                "--qt-prefix",
                str(self.qt_prefix),
                "--system-dir",
                str(self.system_dir),
                *extra_args,
            ],
            env=self.env,
            capture_output=True,
            text=True,
            check=False,
        )

    def test_hermetic_sdk_passes_and_writes_audit_json(self):
        audit_path = self.qt_prefix / "qt6-controlled-runtime-audit.json"
        result = self.run_audit("--write-audit", str(audit_path))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("Verified hermetic Windows Qt 6 SDK imports across 5 binaries", result.stdout)
        records = json.loads(audit_path.read_text(encoding="utf-8"))
        files = {entry["file"]: entry["dependencies"] for entry in records}
        self.assertIn("bin/Qt6Core.dll", files)
        self.assertIn("bin/moc.exe", files)
        self.assertIn("plugins/platforms/qwindows.dll", files)

    def test_rejects_leaked_msys2_third_party_dlls(self):
        for leaked in (
            "libb2-1.dll",
            "libbrotlidec.dll",
            "libpcre2-16-0.dll",
            "libz-1.dll",
            "libzstd.dll",
            "libcrypto-4-x64.dll",
            "libssl-4-x64.dll",
            "libicuuc79.dll",
            "libpng16-16.dll",
        ):
            with self.subTest(leaked=leaked):
                self.add_binary("bin/Qt6Core.dll", ["KERNEL32.dll", "libstdc++-6.dll", leaked])
                result = self.run_audit()
                self.assertEqual(result.returncode, 1)
                self.assertIn(f"bin/Qt6Core.dll imports {leaked}", result.stderr)

    def test_rejects_leaked_msys2_dll_in_plugin_and_tool_exe(self):
        self.add_binary("bin/moc.exe", ["KERNEL32.dll", "Qt6Core.dll", "libpcre2-16-0.dll"])
        self.add_binary("plugins/platforms/qwindows.dll", ["KERNEL32.dll", "Qt6Core.dll", "libfreetype-6.dll"])
        result = self.run_audit()
        self.assertEqual(result.returncode, 1)
        self.assertIn("bin/moc.exe imports libpcre2-16-0.dll", result.stderr)
        self.assertIn("plugins/platforms/qwindows.dll imports libfreetype-6.dll", result.stderr)

    def test_rejects_ext_ms_api_set_absent_from_system_dir(self):
        self.add_binary("bin/Qt6Core.dll", ["KERNEL32.dll", "ext-ms-win-ntuser-window-l1-1-0.dll"])
        result = self.run_audit()
        self.assertEqual(result.returncode, 1)
        self.assertIn("ext-ms-win-ntuser-window-l1-1-0.dll", result.stderr)

    def test_fails_closed_when_objdump_fails(self):
        binary = self.qt_prefix / "bin/Qt6Core.dll"
        binary.with_name(binary.name + ".fail").write_text("", encoding="utf-8")
        result = self.run_audit()
        self.assertEqual(result.returncode, 1)
        self.assertIn("objdump -p failed", result.stderr)

    def test_fails_closed_when_no_qt6_dlls_present(self):
        for dll in (self.qt_prefix / "bin").glob("Qt6*.dll"):
            dll.unlink()
        result = self.run_audit()
        self.assertEqual(result.returncode, 1)
        self.assertIn("No Qt6*.dll libraries found", result.stderr)

    def test_hermetic_windows_flags_and_audit_are_wired(self):
        toolchain = TOOLCHAIN.read_text(encoding="utf-8")
        for setting in (
            "set (FEATURE_pkg_config OFF CACHE BOOL",
            "set (FEATURE_system_zlib OFF CACHE BOOL",
            "set (INPUT_libpng qt CACHE STRING",
            "set (INPUT_libjpeg qt CACHE STRING",
            "set (FEATURE_system_jpeg OFF CACHE BOOL",
            "set (INPUT_freetype qt CACHE STRING",
            "set (INPUT_harfbuzz qt CACHE STRING",
            "set (INPUT_pcre qt CACHE STRING",
            "set (INPUT_doubleconversion qt CACHE STRING",
            "set (INPUT_libb2 qt CACHE STRING",
            "set (FEATURE_icu OFF CACHE BOOL",
            "set (FEATURE_zstd OFF CACHE BOOL",
            "set (FEATURE_brotli OFF CACHE BOOL",
            "set (FEATURE_glib OFF CACHE BOOL",
            "set (FEATURE_libproxy OFF CACHE BOOL",
            "set (FEATURE_sql_odbc OFF CACHE BOOL",
            "set (INPUT_openssl no CACHE STRING",
            "set (FEATURE_schannel ON CACHE BOOL",
            "set (FEATURE_ssl ON CACHE BOOL",
        ):
            with self.subTest(setting=setting):
                self.assertIn(setting, toolchain)

        packager = PACKAGER.read_text(encoding="utf-8")
        self.assertIn('".github/actions/build-windows-deps/qt6-toolchain.cmake"', packager)

        action = ACTION.read_text(encoding="utf-8")
        self.assertIn('PKG_CONFIG_LIBDIR="$WORKSPACE/qt-work/empty-pkgconfig"', action)
        self.assertIn("python3 .github/scripts/audit-windows-qt6-sdk-imports.py", action)


if __name__ == "__main__":
    unittest.main()
