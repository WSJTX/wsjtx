# SPDX-License-Identifier: GPL-3.0-or-later
import os
import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[3]
SCRIPT = ROOT / ".github/scripts/audit-staged-dll-imports-windows.sh"

# Images import staged Qt5Core.dll unless a sidecar supplies their import table.
OBJDUMP_STUB = """#!/bin/sh
if [ -f "$2.imports" ]; then
    cat "$2.imports"
    exit 0
fi
echo "$2:     file format pei-x86-64"
printf '\\tDLL Name: KERNEL32.dll\\n'
printf '\\tDLL Name: Qt5Core.dll\\n'
"""


class StagedImportAuditTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        root = pathlib.Path(temporary.name)
        self.stage = root / "stage"
        self.stage.mkdir()
        (self.stage / "Qt5Core.dll").write_bytes(b"")
        tools = root / "bin"
        tools.mkdir()
        (tools / "objdump").write_text(OBJDUMP_STUB, encoding="utf-8")
        (tools / "objdump").chmod(0o755)
        self.env = dict(os.environ, PATH=f"{tools}:{os.environ['PATH']}")

    def audit(self, name, *options):
        executable = self.stage / name
        executable.write_bytes(b"MZ")
        result = subprocess.run(
            ["bash", str(SCRIPT), *options, str(self.stage), str(executable)],
            env=self.env, text=True, capture_output=True, check=False,
        )
        executable.unlink()
        return result

    def set_imports(self, name, metadata):
        image = self.stage / name
        image.parent.mkdir(parents=True, exist_ok=True)
        image.write_bytes(b"MZ")
        image.with_name(image.name + ".imports").write_text(metadata, encoding="utf-8")

    def test_decoders_must_not_import_qt(self):
        for name in ("jt9.exe", "wsjt-codec.exe", "WSJT-CODEC.EXE"):
            with self.subTest(name=name):
                result = self.audit(name)
                self.assertEqual(result.returncode, 1, result.stdout)
                self.assertIn(f"{name} must not depend on Qt: Qt5Core.dll", result.stdout)

    def test_other_programs_may_import_qt(self):
        result = self.audit("jt9code.exe")
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertNotIn("must not depend on Qt", result.stdout)

    def test_runtime_dll_in_unsearched_subdirectory_is_rejected(self):
        (self.stage / "Qt5Core.dll").unlink()
        self.set_imports("unsearched/Qt5Core.dll", "DLL Name: KERNEL32.dll\n")
        result = self.audit("wsjtx.exe")
        self.assertEqual(result.returncode, 1, result.stdout)
        self.assertIn("wsjtx.exe imports qt5core.dll, but qt5core.dll is missing", result.stdout)

    def test_nested_plugin_resolves_root_runtime_dll(self):
        self.set_imports("plugins/platforms/qwindows.dll", "DLL Name: QT5CORE.DLL\n")
        result = self.audit("wsjtx.exe")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("DLL imports for " + str(self.stage / "plugins/platforms/qwindows.dll"), result.stdout)

    def test_direct_boost_import_is_rejected(self):
        self.set_imports("wsjtx.exe", "DLL Name: libboost_log-mt-x64-1_91.dll\n")
        result = self.audit("wsjtx.exe")
        self.assertEqual(result.returncode, 1, result.stdout)
        self.assertIn("wsjtx.exe imports shared Boost", result.stdout)

    def test_transitive_boost_import_in_nested_dll_is_rejected(self):
        self.set_imports("plugins/helper.DLL", "DLL Name: BOOST_THREAD.DLL\n")
        result = self.audit("wsjtx.exe")
        self.assertEqual(result.returncode, 1, result.stdout)
        self.assertIn("helper.DLL imports shared Boost", result.stdout)

    def test_unrequested_utility_is_audited(self):
        self.set_imports("tools/utility.EXE", "DLL Name: libboost_log.dll\n")
        result = self.audit("wsjtx.exe")
        self.assertEqual(result.returncode, 1, result.stdout)
        self.assertIn("utility.EXE imports shared Boost", result.stdout)

    def test_unreferenced_boost_libraries_are_rejected(self):
        for name in ("libboost_log.dll", "BOOST_THREAD.DLL", "libboost_log.dll.a", "libboost_log.a", "boost_log.lib"):
            with self.subTest(name=name):
                library = self.stage / name
                library.write_bytes(b"")
                result = self.audit("wsjtx.exe")
                self.assertEqual(result.returncode, 1, result.stdout)
                self.assertIn(f"Boost library must not be bundled in static release: {library}", result.stdout)
                library.unlink()

    def test_windows_10_floor_admits_the_wait_on_address_family(self):
        # These exist from Windows 8 and the toolchain's own libwinpthread uses
        # them. The floor is Windows 10, so they are no longer a reason to fail.
        for api in ("WaitOnAddress", "WakeByAddressSingle", "WakeByAddressAll", "api-ms-win-core-synch-l1-2-0.dll"):
            with self.subTest(api=api):
                self.set_imports("plugins/helper.dll", f"DLL Name: KERNEL32.dll\n  1234 {api}\n")
                result = self.audit("wsjtx.exe")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_static_boost_image_with_no_shared_imports_passes(self):
        self.set_imports("wsjtx.exe", "DLL Name: KERNEL32.dll\n")
        (self.stage / "Qt5Core.dll").unlink()
        result = self.audit("wsjtx.exe")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_windows_10_floor_allows_synchronization_imports(self):
        for api in ("WaitOnAddress", "WakeByAddressSingle", "WakeByAddressAll", "api-ms-win-core-synch-l1-2-0.dll"):
            with self.subTest(api=api):
                self.set_imports("plugins/helper.dll", f"DLL Name: KERNEL32.dll\n  1234 {api}\n")
                result = self.audit("wsjtx.exe", "--windows-api-floor", "0x0A00")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_windows_10_floor_still_rejects_missing_qt6_runtime(self):
        self.set_imports("wsjtx.exe", "DLL Name: Qt6Core.dll\n")
        self.set_imports("unsearched/Qt6Core.dll", "DLL Name: KERNEL32.dll\n")
        result = self.audit("wsjtx.exe", "--windows-api-floor", "0x0A00")
        self.assertEqual(result.returncode, 1, result.stdout)
        self.assertIn("wsjtx.exe imports qt6core.dll, but qt6core.dll is missing", result.stdout)

    def test_qt6_plugin_resolves_root_runtime(self):
        self.set_imports("Qt6Core.dll", "DLL Name: KERNEL32.dll\n")
        self.set_imports("plugins/platforms/qwindows.dll", "DLL Name: QT6CORE.DLL\n")
        result = self.audit("wsjtx.exe", "--windows-api-floor", "0x0A00")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_unsupported_api_floor_is_rejected(self):
        result = self.audit("wsjtx.exe", "--windows-api-floor", "0x0602")
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
        self.assertIn("Unsupported Windows API floor", result.stderr)


if __name__ == "__main__":
    unittest.main()
