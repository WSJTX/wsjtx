import os
import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[3]
SCRIPT = ROOT / ".github/scripts/smoke-launch-windows.sh"


class WindowsSmokeLaunchTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.directory = pathlib.Path(self.temporary.name)
        self.bin = self.directory / "bin"
        self.bin.mkdir()
        timeout = self.bin / "timeout"
        timeout.write_text('#!/bin/sh\nshift\nexec "$@"\n', encoding="utf-8")
        timeout.chmod(0o755)
        self.executable = self.directory / "wsjtx.exe"

    def launch(self, output, *arguments, status=0):
        self.executable.write_text(
            f"#!/bin/sh\nprintf '%s\\n' '{output}'\nexit {status}\n", encoding="utf-8"
        )
        self.executable.chmod(0o755)
        environment = dict(os.environ, PATH=f"{self.bin}:{os.environ.get('PATH', '')}")
        return subprocess.run(
            ["bash", str(SCRIPT), str(self.executable), *arguments],
            cwd=self.directory,
            env=environment,
            capture_output=True,
            text=True,
            check=False,
        )

    def test_successful_startup_requires_readiness_marker(self):
        result = self.launch("WSJT-X startup smoke test passed", "--startup-smoke-test")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_unrelated_main_returning_success_is_rejected(self):
        result = self.launch("Usage: cablog", "--startup-smoke-test")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("did not report startup readiness", result.stdout)

    def test_ordinary_cli_help_keeps_exit_status_contract(self):
        result = self.launch("Usage: decoder --help", "--help")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_readiness_marker_does_not_hide_failure(self):
        result = self.launch("WSJT-X startup smoke test passed", "--startup-smoke-test", status=1)
        self.assertNotEqual(result.returncode, 0)


if __name__ == "__main__":
    unittest.main()
