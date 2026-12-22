import hashlib
import importlib.util
from pathlib import Path
import tarfile
import tempfile
import unittest
from unittest.mock import patch


SCRIPT = Path(__file__).resolve().parents[1] / "package-qt6-release-source.py"
SPEC = importlib.util.spec_from_file_location("qt_release_source", SCRIPT)
SOURCE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(SOURCE)


class QtReleaseSourceTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.prefix = self.root / "qt-prefix"
        self.sources = self.root / "qt-sources"
        self.archives = self.root / "qt-archives"
        self.version = "3.3.0-beta1"
        self.notice = self.root / "qt6"
        self.source_asset = self.root / f"wsjtx-{self.version}-qt6-src.tar"
        fake_repo = patch.object(SOURCE, "ROOT", self.root)
        fake_repo.start()
        self.addCleanup(fake_repo.stop)

        self.archive_name = f"qtbase-everywhere-src-{SOURCE.QT_VERSION}.tar.xz"
        archive = self.write(self.archives / self.archive_name, "pinned module archive\n")
        module_receipt = f"qtbase\t{SOURCE.digest(archive)}\n"
        self.write(self.root / SOURCE.MODULES_FILE, module_receipt)
        for name in SOURCE.RECEIPTS[:2]:
            self.write(self.prefix / name, module_receipt)

        self.patch_path = SOURCE.PATCH_DIR / "security" / "qtbase-fix.patch"
        patch_bytes = "the exact patch applied in the Qt build\n"
        patch_file = self.write(self.root / self.patch_path, patch_bytes)
        self.patch_receipt = f"qtbase\t{SOURCE.digest(patch_file)}\t{self.patch_path.as_posix()}\n"
        self.write(self.root / SOURCE.SECURITY_PATCHES_FILE, self.patch_receipt)
        self.write(self.prefix / SOURCE.RECEIPTS[2], self.patch_receipt)
        self.installed_patch = self.write(self.prefix / "qt6-applied-patches" / patch_file.name, patch_bytes)
        self.write(self.prefix / "qt6-recipe-inputs.txt", f"version={SOURCE.QT_VERSION}\nprefix=private/local/first\n")
        self.write(self.prefix / "sbom" / f"qtbase-{SOURCE.QT_VERSION}.spdx", "Qt SDK SPDX\n")
        for path in SOURCE.RECIPES:
            self.write(self.root / path, "source build recipe\n")

        module_root = self.sources / f"qtbase-everywhere-src-{SOURCE.QT_VERSION}"
        for name in ("GPL-3.0-only.txt", "LGPL-3.0-only.txt"):
            self.write(module_root / "LICENSES" / name, f"License {name}\n")
        self.license_path = "qtbase/src/3rdparty/dep/COPYING"
        self.write(module_root / "src/3rdparty/dep/qt_attribution.json", '{"LicenseFile": "COPYING"}')
        self.write(module_root / "src/3rdparty/dep/COPYING", "exact third-party license text\n")
        SOURCE.stage_licenses(self.prefix, self.sources)

    def write(self, path, contents):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(contents, encoding="utf-8")
        return path

    def test_notice_names_matching_source_and_preserves_sdk_notices(self):
        SOURCE.write_notices(self.prefix, self.version, self.notice)
        SOURCE.write_source(self.version, self.source_asset, self.archives, False)
        self.assertIn(f"{self.source_asset.name} alongside", (self.notice / "NOTICE.txt").read_text())
        self.assertEqual(
            (self.notice / "licenses" / self.license_path).read_text(), "exact third-party license text\n",
        )
        self.assertNotIn("prefix", (self.notice / "qt6-build-inputs.json").read_text())
        self.assertEqual((self.notice / "patches" / self.installed_patch.name).read_bytes(),
                         self.installed_patch.read_bytes())
        self.assertTrue((self.notice / "sbom" / f"qtbase-{SOURCE.QT_VERSION}.spdx").is_file())
        with tarfile.open(self.source_asset) as archive:
            member = archive.extractfile(f"archives/{self.archive_name}").read()
            self.assertEqual(member, (self.archives / self.archive_name).read_bytes())
            self.assertEqual(archive.extractfile(self.patch_path.as_posix()).read(),
                             self.installed_patch.read_bytes())
            self.assertIn(f"{hashlib.sha256(member).hexdigest()}  archives/{self.archive_name}",
                          archive.extractfile("SHA256SUMS").read().decode())

    def test_notice_rejects_missing_security_patch_receipt(self):
        self.write(self.prefix / SOURCE.RECEIPTS[2], "")
        with self.assertRaisesRegex(ValueError, "security patches differ"):
            SOURCE.write_notices(self.prefix, self.version, self.notice)
        self.assertFalse(self.notice.exists())

    def test_multimedia_patch_receipt_is_platform_specific(self):
        archive = self.write(self.archives / f"qtmultimedia-everywhere-src-{SOURCE.QT_VERSION}.tar.xz",
                             "multimedia source archive\n")
        for path in (self.root / SOURCE.MODULES_FILE, *(self.prefix / name for name in SOURCE.RECEIPTS[:2])):
            with path.open("a") as stream:
                stream.write(f"qtmultimedia\t{SOURCE.digest(archive)}\n")
        (self.prefix / "qt6-license-files/qtmultimedia/LICENSES").mkdir(parents=True)
        for platform, backend, names in (
                ("Darwin", "CoreAudio", ()),
                ("Linux", "PulseAudio", ("pulse-device-fixes", "pulse-soundeffect-drain")),
                ("MINGW64_NT-10.0", "WASAPI", ("pulse-soundeffect-drain", "wasapi-soundeffect-drain"))):
            self.write(self.prefix / "qt6-recipe-inputs.txt", f"version={SOURCE.QT_VERSION}\nplatform={platform}\n")
            receipts = {}
            for name in ("capture-duration", *names):
                path = SOURCE.PATCH_DIR / f"qt{SOURCE.QT_VERSION}-{name}.patch"
                source = self.write(self.root / path, f"{name} patch contents\n")
                self.write(self.prefix / "qt6-applied-patches" / path.name, source.read_text())
                receipts[path.name] = f"qtmultimedia\t{SOURCE.digest(source)}\t{path.as_posix()}\n"

            notice = self.root / platform
            for omitted in receipts:
                with self.subTest(platform=platform, omitted=omitted):
                    partial = "".join(receipt for name, receipt in receipts.items() if name != omitted)
                    self.write(self.prefix / SOURCE.RECEIPTS[2], self.patch_receipt + partial)
                    required = "capture duration" if omitted.endswith("-capture-duration.patch") else backend
                    with self.assertRaisesRegex(ValueError, f"missing {required} patch receipt") as error:
                        SOURCE.write_notices(self.prefix, self.version, notice)
                    self.assertIn(omitted, str(error.exception))
                    self.assertFalse(notice.exists())

            self.write(self.prefix / SOURCE.RECEIPTS[2], self.patch_receipt + "".join(receipts.values()))
            SOURCE.write_notices(self.prefix, self.version, notice)
            for name in receipts:
                self.assertEqual((notice / "patches" / name).read_bytes(),
                                 (self.root / SOURCE.PATCH_DIR / name).read_bytes())

    def test_linux_audio_sdk_requires_enabled_backends_loader_and_matching_patch(self):
        header = (self.prefix / "include/QtMultimedia" / SOURCE.QT_VERSION
                  / "QtMultimedia/private/qtmultimedia-config_p.h")
        features = ("pulseaudio", "pipewire", "pipewire_symbolloader")
        enabled = "".join(f"#define QT_FEATURE_{feature} 1\n" for feature in features)
        patch = self.write(self.root / SOURCE.PIPEWIRE_OPT_IN, "opt-in patch\n")
        installed = self.write(self.prefix / "qt6-applied-patches" / patch.name, patch.read_text())
        manifest = self.prefix / SOURCE.RECEIPTS[2]
        receipt = f"qtmultimedia\t{SOURCE.digest(patch)}\t{SOURCE.PIPEWIRE_OPT_IN.as_posix()}\n"
        self.write(manifest, self.patch_receipt + receipt)
        self.write(header, enabled)
        SOURCE.verify_linux_audio(self.prefix)

        for feature in features:
            with self.subTest(feature=feature):
                self.write(header, enabled.replace(f"{feature} 1", f"{feature} -1"))
                with self.assertRaisesRegex(ValueError, f"QT_FEATURE_{feature} "):
                    SOURCE.verify_linux_audio(self.prefix)

        self.write(header, enabled)
        for row in ("", receipt.replace(SOURCE.digest(patch), "0" * 64)):
            with self.subTest(receipt=row):
                self.write(manifest, self.patch_receipt + row)
                with self.assertRaisesRegex(ValueError, "PipeWire patch receipt"):
                    SOURCE.verify_linux_audio(self.prefix)

        self.write(manifest, self.patch_receipt + receipt)
        self.write(installed, "different patch\n")
        with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
            SOURCE.verify_linux_audio(self.prefix)

    def test_notice_rejects_unrecorded_patch_bytes(self):
        self.write(self.installed_patch, "different patch bytes\n")
        with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
            SOURCE.write_notices(self.prefix, self.version, self.notice)
        self.assertFalse(self.notice.exists())

    def test_source_rejects_changed_module_archive(self):
        self.write(self.archives / self.archive_name, "wrong module archive\n")
        with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
            SOURCE.write_source(self.version, self.source_asset, self.archives, False)
        self.assertFalse(self.source_asset.exists())

    def test_declared_recipe_paths_exist_in_repository(self):
        repo_root = Path(__file__).resolve().parents[3]
        for relative in SOURCE.RECIPES:
            with self.subTest(recipe=relative):
                self.assertTrue((repo_root / relative).is_file(), f"Missing recipe: {relative}")


if __name__ == "__main__":
    unittest.main()
