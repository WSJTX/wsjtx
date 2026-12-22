import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT_PATH = REPO_ROOT / ".github/scripts/package-linux-qt6-native.py"


def load_module():
    spec = importlib.util.spec_from_file_location("package_linux_qt6_native", SCRIPT_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


PACKAGE_NATIVE = load_module()


def make_fake_tool(directory, name, body):
    tool = directory / name
    tool.write_text("#!/bin/sh\n" + body, encoding="utf-8")
    tool.chmod(0o755)
    return tool


def write_fake_elf(path, payload=b"", mode=0o755):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"\x7fELF" + payload)
    path.chmod(mode)


class PackageLinuxQt6NativeTests(unittest.TestCase):
    def build_mock_qt_prefix(self, root):
        qt_prefix = root / "qt6"
        lib_dir = qt_prefix / "lib"
        lib_dir.mkdir(parents=True)
        qt_libs = [
            "Core",
            "Gui",
            "Widgets",
            "DBus",
            "Multimedia",
            "Network",
            "Sql",
            "Svg",
            "XcbQpa",
            "WaylandClient",
            "OpenGL",
            "ShaderTools",
            "SpatialAudio",
            "Test",
            "UiTools",
            "Xml",
            "MultimediaWidgets",
            "SvgWidgets",
            "EglFSDeviceIntegration",
        ]
        for module in qt_libs:
            real_lib = lib_dir / f"libQt6{module}.so.6.12.1"
            write_fake_elf(real_lib, f"qt-{module}".encode(), mode=0o644)
            target = str(real_lib.resolve()) if module == "Gui" else real_lib.name
            (lib_dir / f"libQt6{module}.so.6").symlink_to(target)

        plugins = [
            "platforms/libqxcb.so",
            "platforms/libqoffscreen.so",
            "platforms/libqwayland.so",
            "platforms/libqeglfs.so",
            "platforms/libqlinuxfb.so",
            "platforms/libqminimal.so",
            "platforms/libqminimalegl.so",
            "platforms/libqvkkhrdisplay.so",
            "platforms/libqvnc.so",
            "egldeviceintegrations/libqeglfs-kms-integration.so",
            "generic/libqevdevkeyboardplugin.so",
            "sqldrivers/libqsqlite.so",
            "tls/libqopensslbackend.so",
            "tls/libqcertonlybackend.so",
            "imageformats/libqsvg.so",
            "imageformats/libqjpeg.so",
            "iconengines/libqsvgicon.so",
            "printsupport/libcupsprintersupport.so",
            "platformthemes/libqxdgdesktopportal.so",
            "platforminputcontexts/libibusplatforminputcontextplugin.so",
            "networkinformation/libqnetworkmanager.so",
            "wayland-shell-integration/libxdg-shell.so",
            "xcbglintegrations/libqxcb-glx-integration.so",
        ]
        for relative in plugins:
            write_fake_elf(qt_prefix / "plugins" / relative, relative.encode(), mode=0o644)

        translations = [
            "qt_de.qm",
            "qt_ja.qm",
            "qt_help_de.qm",
            "qtbase_de.qm",
            "qtbase_ja.qm",
            "qtmultimedia_de.qm",
            "qtserialport_de.qm",
            "qtwebsockets_de.qm",
            "assistant_de.qm",
            "designer_de.qm",
            "linguist_de.qm",
            "qtconnectivity_de.qm",
            "qtdeclarative_de.qm",
            "qtlocation_de.qm",
            "qtwebengine_de.qm",
        ]
        tr_dir = qt_prefix / "translations"
        tr_dir.mkdir(parents=True)
        for name in translations:
            (tr_dir / name).write_bytes(name.encode())

        return qt_prefix

    def test_stage_native_prunes_and_strips_without_touching_sources(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            appdir = root / "AppDir"
            write_fake_elf(appdir / "usr/bin/wsjtx", b"app-wsjtx", mode=0o555)
            write_fake_elf(appdir / "usr/bin/rigctl-wsjtx", b"hamlib-rigctl", mode=0o755)
            (appdir / "usr/share/wsjtx").mkdir(parents=True)
            (appdir / "usr/share/wsjtx/ALLCALL7.TXT").write_text("data\n")
            qt_prefix = self.build_mock_qt_prefix(root)

            # Record original bytes of source files to prove staging never edits inputs.
            orig_wsjtx = (appdir / "usr/bin/wsjtx").read_bytes()
            orig_core = (qt_prefix / "lib/libQt6Core.so.6.12.1").read_bytes()
            orig_xcb = (qt_prefix / "plugins/platforms/libqxcb.so").read_bytes()

            tools = root / "tools"
            tools.mkdir()
            strip_log = root / "strip.log"
            rpath_log = root / "patchelf.log"

            strip_tool = make_fake_tool(
                tools,
                "fake-strip",
                f'echo "$@" >> "{strip_log}"\n'
                'test "$1" = "--strip-unneeded" || exit 2\n'
                'test -w "$2" || exit 3\n',
            )
            make_fake_tool(
                tools,
                "patchelf",
                f'echo "$@" >> "{rpath_log}"\n'
                'test "$1" = "--set-rpath" || exit 2\n'
                'test -w "$3" || exit 3\n',
            )
            readelf_tool = make_fake_tool(
                tools,
                "fake-readelf",
                r'''
target="$2"
base="${target##*/}"
case "$base" in
  wsjtx)
    echo ' 0x0000000000000001 (NEEDED) Shared library: [libQt6Widgets.so.6]'
    echo ' 0x0000000000000001 (NEEDED) Shared library: [libQt6Multimedia.so.6]'
    echo ' 0x0000000000000001 (NEEDED) Shared library: [libQt6DBus.so.6]'
    echo ' 0x0000000000000001 (NEEDED) Shared library: [libQt6Sql.so.6]'
    ;;
  libqxcb.so|libqxcb-glx-integration.so)
    echo ' 0x0000000000000001 (NEEDED) Shared library: [libQt6XcbQpa.so.6]'
    ;;
  libqwayland.so|libxdg-shell.so)
    echo ' 0x0000000000000001 (NEEDED) Shared library: [libQt6WaylandClient.so.6]'
    ;;
  libqsvg.so|libqsvgicon.so)
    echo ' 0x0000000000000001 (NEEDED) Shared library: [libQt6Svg.so.6]'
    ;;
  libqopensslbackend.so)
    echo ' 0x0000000000000001 (NEEDED) Shared library: [libQt6Network.so.6]'
    ;;
  libQt6Widgets.so.6.12.1|libQt6Multimedia.so.6.12.1|libQt6XcbQpa.so.6.12.1|libQt6Svg.so.6.12.1|libQt6WaylandClient.so.6.12.1)
    echo ' 0x0000000000000001 (NEEDED) Shared library: [libQt6Gui.so.6]'
    echo ' 0x0000000000000001 (NEEDED) Shared library: [libQt6Core.so.6]'
    ;;
  libQt6Gui.so.6.12.1|libQt6DBus.so.6.12.1|libQt6Sql.so.6.12.1|libQt6Network.so.6.12.1)
    echo ' 0x0000000000000001 (NEEDED) Shared library: [libQt6Core.so.6]'
    ;;
esac
''',
            )

            stage = root / "stage"
            old_path = os.environ["PATH"]
            try:
                os.environ["PATH"] = f"{tools}:{old_path}"
                libraries = PACKAGE_NATIVE.stage_native(
                    appdir,
                    stage,
                    qt_prefix,
                    strip_tool=str(strip_tool),
                    readelf_tool=str(readelf_tool),
                )
            finally:
                os.environ["PATH"] = old_path

            # Source trees remain untouched.
            self.assertEqual((appdir / "usr/bin/wsjtx").read_bytes(), orig_wsjtx)
            self.assertEqual((qt_prefix / "lib/libQt6Core.so.6.12.1").read_bytes(), orig_core)
            self.assertEqual((qt_prefix / "plugins/platforms/libqxcb.so").read_bytes(), orig_xcb)

            # Read-only executable mode was temporarily made writable for strip+patchelf and restored.
            self.assertEqual((stage / "usr/lib/wsjtx/bin/wsjtx").stat().st_mode & 0o777, 0o555)
            self.assertTrue((stage / "usr/bin/wsjtx").is_symlink())
            self.assertEqual(os.readlink(stage / "usr/bin/wsjtx"), "../lib/wsjtx/bin/wsjtx")
            # Absolute same-directory Qt library symlinks are normalized to relative basenames.
            self.assertEqual(os.readlink(libraries / "libQt6Gui.so.6"), "libQt6Gui.so.6.12.1")

            # Required Qt libraries (including transitive & plugin-only) kept; unused excluded.
            staged_libs = {p.name for p in libraries.iterdir()}
            for kept in (
                "libQt6Core.so.6",
                "libQt6Core.so.6.12.1",
                "libQt6Gui.so.6",
                "libQt6Widgets.so.6",
                "libQt6Multimedia.so.6",
                "libQt6DBus.so.6",
                "libQt6Sql.so.6",
                "libQt6Network.so.6",
                "libQt6XcbQpa.so.6",
                "libQt6Svg.so.6",
                "libQt6WaylandClient.so.6",
            ):
                self.assertIn(kept, staged_libs)
            for dropped in (
                "libQt6ShaderTools.so.6",
                "libQt6SpatialAudio.so.6",
                "libQt6Test.so.6",
                "libQt6UiTools.so.6",
                "libQt6Xml.so.6",
                "libQt6MultimediaWidgets.so.6",
                "libQt6SvgWidgets.so.6",
                "libQt6EglFSDeviceIntegration.so.6",
                "libQt6OpenGL.so.6",
            ):
                self.assertNotIn(dropped, staged_libs)

            # Embedded-only plugins excluded; desktop/offscreen/TLS/SQLite/SVG/Wayland kept.
            staged_plugins = stage / "usr/lib/wsjtx/qt6/plugins"
            self.assertFalse((staged_plugins / "egldeviceintegrations").exists())
            self.assertFalse((staged_plugins / "generic").exists())
            for excluded_platform in PACKAGE_NATIVE.EXCLUDED_PLATFORM_PLUGINS:
                self.assertFalse((staged_plugins / "platforms" / excluded_platform).exists())
            for kept_plugin in (
                "platforms/libqxcb.so",
                "platforms/libqoffscreen.so",
                "platforms/libqwayland.so",
                "sqldrivers/libqsqlite.so",
                "tls/libqopensslbackend.so",
                "imageformats/libqsvg.so",
                "iconengines/libqsvgicon.so",
                "printsupport/libcupsprintersupport.so",
                "platformthemes/libqxdgdesktopportal.so",
                "platforminputcontexts/libibusplatforminputcontextplugin.so",
                "networkinformation/libqnetworkmanager.so",
                "wayland-shell-integration/libxdg-shell.so",
                "xcbglintegrations/libqxcb-glx-integration.so",
            ):
                self.assertTrue((staged_plugins / kept_plugin).is_file(), kept_plugin)

            # Translations keep runtime catalogs across all locales; dev/unbuilt dropped.
            staged_tr = {p.name for p in (stage / "usr/lib/wsjtx/qt6/translations").iterdir()}
            self.assertEqual(
                staged_tr,
                {
                    "qt_de.qm",
                    "qt_ja.qm",
                    "qtbase_de.qm",
                    "qtbase_ja.qm",
                    "qtmultimedia_de.qm",
                    "qtserialport_de.qm",
                    "qtwebsockets_de.qm",
                },
            )

            # Strip ran on staged executables, kept Qt libs, and kept plugins (never symlinks).
            stripped_paths = [line.split()[-1] for line in strip_log.read_text().splitlines()]
            self.assertIn(str(stage / "usr/lib/wsjtx/bin/wsjtx"), stripped_paths)
            self.assertIn(str(stage / "usr/lib/wsjtx/bin/rigctl-wsjtx"), stripped_paths)
            self.assertIn(str(libraries / "libQt6Core.so.6.12.1"), stripped_paths)
            self.assertIn(str(staged_plugins / "platforms/libqxcb.so"), stripped_paths)
            self.assertNotIn(str(libraries / "libQt6Core.so.6"), stripped_paths)

    def test_stage_native_fails_when_strip_tool_missing(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            appdir = root / "AppDir"
            (appdir / "usr/bin").mkdir(parents=True)
            qt_prefix = root / "qt6"
            qt_prefix.mkdir()
            with self.assertRaisesRegex(RuntimeError, "Required strip tool is not available"):
                PACKAGE_NATIVE.stage_native(
                    appdir,
                    root / "stage",
                    qt_prefix,
                    strip_tool="nonexistent-strip-tool-for-test",
                )

    @unittest.skipUnless(
        sys.platform.startswith("linux")
        and all(shutil.which(tool) for tool in ("cc", "strip", "readelf", "patchelf")),
        "Real ELF strip integration test requires Linux cc, strip, readelf, and patchelf",
    )
    def test_stage_native_strips_real_debug_elfs_and_preserves_dynamic_sections(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            src_c = root / "libqt.c"
            src_c.write_text("int qt6_dummy_symbol(void) { return 42; }\n")
            app_c = root / "app.c"
            app_c.write_text(
                "extern int qt6_dummy_symbol(void);\n"
                "int main(void) { return qt6_dummy_symbol() == 42 ? 0 : 1; }\n"
            )
            qt_prefix = root / "qt6"
            (qt_prefix / "lib").mkdir(parents=True)
            (qt_prefix / "plugins/platforms").mkdir(parents=True)
            (qt_prefix / "translations").mkdir(parents=True)
            (qt_prefix / "translations/qtbase_de.qm").write_bytes(b"qm")
            (qt_prefix / "translations/designer_de.qm").write_bytes(b"qm")

            real_qt_lib = qt_prefix / "lib/libQt6Core.so.6.12.1"
            subprocess.run(
                [
                    "cc", "-g", "-shared", "-fPIC",
                    "-Wl,-soname,libQt6Core.so.6",
                    str(src_c), "-o", str(real_qt_lib),
                ],
                check=True,
            )
            (qt_prefix / "lib/libQt6Core.so.6").symlink_to(real_qt_lib.name)

            unused_lib = qt_prefix / "lib/libQt6Test.so.6.12.1"
            shutil.copy2(real_qt_lib, unused_lib)
            (qt_prefix / "lib/libQt6Test.so.6").symlink_to(unused_lib.name)

            appdir = root / "AppDir"
            (appdir / "usr/bin").mkdir(parents=True)
            app_bin = appdir / "usr/bin/wsjtx"
            subprocess.run(
                [
                    "cc", "-g", str(app_c),
                    f"-L{qt_prefix / 'lib'}", "-l:libQt6Core.so.6",
                    "-o", str(app_bin),
                ],
                check=True,
            )
            app_bin.chmod(0o555)
            orig_app_bytes = app_bin.read_bytes()
            orig_lib_bytes = real_qt_lib.read_bytes()

            # Confirm fixtures genuinely contain DWARF debug info before staging.
            before_sections = subprocess.check_output(["readelf", "-SW", str(app_bin)], text=True)
            self.assertIn(".debug_info", before_sections)

            stage = root / "stage"
            libraries = PACKAGE_NATIVE.stage_native(appdir, stage, qt_prefix)

            # Original files untouched.
            self.assertEqual(app_bin.read_bytes(), orig_app_bytes)
            self.assertEqual(real_qt_lib.read_bytes(), orig_lib_bytes)

            staged_app = stage / "usr/lib/wsjtx/bin/wsjtx"
            staged_lib = libraries / "libQt6Core.so.6.12.1"
            for elf in (staged_app, staged_lib):
                sections = subprocess.check_output(["readelf", "-SW", str(elf)], text=True)
                self.assertNotIn(".debug_info", sections)
                self.assertNotIn(".symtab", sections)
                self.assertIn(".dynsym", sections)
                self.assertIn(".dynamic", sections)
            self.assertFalse((libraries / "libQt6Test.so.6").exists())

            # Staged binary runs via its private $ORIGIN RUNPATH without LD_LIBRARY_PATH.
            env = {k: v for k, v in os.environ.items() if k != "LD_LIBRARY_PATH"}
            result = subprocess.run([str(stage / "usr/bin/wsjtx")], env=env, check=False)
            self.assertEqual(result.returncode, 0)


if __name__ == "__main__":
    unittest.main()
