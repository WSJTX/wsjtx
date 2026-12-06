import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[3]
TEMPLATE = ROOT / "CMake/VerifyQtRuntime.cmake.in"


class VerifyQtRuntimeTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        root = pathlib.Path(self.temporary.name)
        self.selected = root / "selected sdk"
        self.prefix = root / "installed application"
        self.destination = self.prefix / "bin"
        self.selected.mkdir()
        self.destination.mkdir(parents=True)
        self.script = root / "verify.cmake"
        self.script.write_text(
            TEMPLATE.read_text(encoding="utf-8")
            .replace("@CMAKE_INSTALL_BINDIR@", "bin")
            .replace("@QtCore_location@", self.selected.as_posix()),
            encoding="utf-8",
        )

    def runtime(self, name, selected=b"selected Qt 6.8.5", installed=None):
        (self.selected / name).write_bytes(selected)
        (self.destination / name).write_bytes(selected if installed is None else installed)

    def verify(self):
        return subprocess.run(
            ["cmake", f"-DCMAKE_INSTALL_PREFIX={self.prefix}", "-P", str(self.script)],
            capture_output=True,
            text=True,
            check=False,
        )

    def test_matching_selected_runtime_passes(self):
        self.runtime("Qt6Core.dll")
        self.runtime("Qt6Gui.dll")
        result = self.verify()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_other_sdk_same_major_is_rejected(self):
        self.runtime("Qt6Core.dll", installed=b"unrelated Qt 6.12.0")
        result = self.verify()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("differs from the selected SDK: Qt6Core.dll", result.stderr)

    def test_runtime_absent_from_selected_sdk_is_rejected(self):
        self.runtime("Qt6Core.dll")
        (self.destination / "Qt6Gui.dll").write_bytes(b"unrelated Qt module")
        result = self.verify()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("absent from the selected SDK: Qt6Gui.dll", result.stderr)

    def test_missing_core_is_rejected(self):
        result = self.verify()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Qt 6 Core runtime is missing", result.stderr)

    def test_second_qt_major_is_rejected(self):
        self.runtime("Qt6Core.dll")
        (self.destination / "Qt5Core.dll").write_bytes(b"unrelated Qt 5")
        result = self.verify()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Unexpected Qt 5 runtime", result.stderr)


if __name__ == "__main__":
    unittest.main()
