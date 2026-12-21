import hashlib
import io
import os
import pathlib
import shutil
import subprocess
import tarfile
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[3]


class QtAdsDependencyTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = pathlib.Path(self.temp.name)
        self.bin = self.root / "bin"
        self.bin.mkdir()
        self.prefix = self.root / "prefix"
        self.script = self.root / "build-qt-ads.sh"
        shutil.copyfile(ROOT / ".github/scripts/build-qt-ads.sh", self.script)
        self.script.chmod(0o755)
        self.archive = self.root / "qt-ads.tar.gz"
        with tarfile.open(self.archive, "w:gz") as tar:
            info = tarfile.TarInfo("Qt-Advanced-Docking-System-5.1.1/CMakeLists.txt")
            data = b"project(QtADS VERSION 5.1.1 LANGUAGES CXX)\n"
            info.size = len(data)
            tar.addfile(info, io.BytesIO(data))
        self.digest = hashlib.sha256(self.archive.read_bytes()).hexdigest()
        self.cmake_log = self.root / "cmake.log"
        self.command(
            "cmake",
            f"""#!/bin/bash
printf '%s\\n' "$*" >> {str(self.cmake_log)!r}
if [ "$1" = "--install" ]; then
  mkdir -p "$TEST_QT_ADS_INSTALL_ROOT/lib/cmake/qtadvanceddocking-qt$TEST_QT_ADS_QT_MAJOR"
  printf '!<arch>\\n' > "$TEST_QT_ADS_INSTALL_ROOT/lib/libqtadvanceddocking-qt${{TEST_QT_ADS_QT_MAJOR}}_static.a"
  touch "$TEST_QT_ADS_INSTALL_ROOT/lib/cmake/qtadvanceddocking-qt$TEST_QT_ADS_QT_MAJOR/qtadvanceddocking-qt${{TEST_QT_ADS_QT_MAJOR}}Config.cmake"
fi
""",
        )

    def command(self, name, contents):
        path = self.bin / name
        path.write_text(contents)
        path.chmod(0o755)

    def run_build(self, digest, extra_args=(), qt_major="6", install_root=None):
        (self.root / "qt-ads-version.sh").write_text(
            f"QT_ADS_VERSION=5.1.1\n"
            f"QT_ADS_TAG=v5.1.1\n"
            f"QT_ADS_SOURCE_URL=https://example.invalid/v5.1.1.tar.gz\n"
            f"QT_ADS_SOURCE_SHA256={digest}\n"
        )
        return subprocess.run(
            [
                "bash",
                str(self.script),
                "--qt-major",
                qt_major,
                "--prefix",
                str(self.prefix),
                "--archive",
                str(self.archive),
                *extra_args,
            ],
            env={
                **os.environ,
                "PATH": f"{self.bin}:{os.environ['PATH']}",
                "TEST_QT_ADS_INSTALL_ROOT": str(install_root or self.prefix),
                "TEST_QT_ADS_QT_MAJOR": qt_major,
            },
            capture_output=True,
            text=True,
        )

    def test_verified_archive_configures_static_qt_ads(self):
        result = self.run_build(
            self.digest,
            extra_args=("--qt-prefix", str(self.root / "qt6"), "--windows-api-floor", "0x0A00"),
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        log = self.cmake_log.read_text()
        self.assertIn("-DBUILD_STATIC=ON", log)
        self.assertIn("-DBUILD_EXAMPLES=OFF", log)
        self.assertIn("-DQT_VERSION_MAJOR=6", log)
        self.assertIn("-D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00", log)
        self.assertTrue((self.prefix / "lib/libqtadvanceddocking-qt6_static.a").is_file())

    def test_changed_archive_is_rejected_before_extraction(self):
        result = self.run_build("0" * 64)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("SHA-256 mismatch", result.stderr)
        self.assertFalse(self.cmake_log.exists())
        self.assertFalse(self.prefix.exists())

    def test_staging_prefix_is_checked_for_cross_builds(self):
        staged = self.root / "sysroot" / "opt" / "wsjtx" / "qt-ads"
        result = self.run_build(
            self.digest,
            extra_args=("--staging-prefix", str(staged), "--qt-host-path", "/opt/wsjtx/qt6-host"),
            install_root=staged,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        log = self.cmake_log.read_text()
        self.assertIn(f"-DCMAKE_STAGING_PREFIX={staged}", log)
        self.assertIn("-DQT_HOST_PATH=/opt/wsjtx/qt6-host", log)
        self.assertTrue((staged / "lib/libqtadvanceddocking-qt6_static.a").is_file())


if __name__ == "__main__":
    unittest.main()
