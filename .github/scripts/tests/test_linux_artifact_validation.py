import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
HELPER = REPO_ROOT / ".github/scripts/linux-artifact-validation.sh"


class LinuxArtifactValidationTests(unittest.TestCase):
    def run_helper(self, command, **environment):
        env = os.environ.copy()
        env["VALIDATION_HELPER"] = str(HELPER)
        env.update({name: str(value) for name, value in environment.items()})
        return subprocess.run(
            ["bash", "-c", f'source "$VALIDATION_HELPER"; {command}'],
            check=False,
            capture_output=True,
            env=env,
            text=True,
        )

    def make_application_tree(self, kind="appimage"):
        temporary = tempfile.TemporaryDirectory()
        root = Path(temporary.name)
        executables = ["wsjtx", "jt9", "qmap", "map65", "ft8code"]
        if kind == "appimage":
            executables.append("wsprd")
        for executable in executables:
            path = root / "usr/bin" / executable
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch(mode=0o755)
        for relative in (
            "usr/share/wsjtx/ALLCALL7.TXT",
            "usr/share/wsjtx/CALL3.TXT",
            "usr/share/wsjtx/sounds/Message.wav",
            "usr/share/wsjtx/sounds/Testing123.wav",
        ):
            path = root / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()

        if kind == "appdir":
            for relative in (
                "usr/share/applications/wsjtx.desktop",
                "usr/share/pixmaps/wsjtx_icon.png",
            ):
                path = root / relative
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()
        else:
            qt_conf = root / "usr/bin/qt.conf"
            qt_conf.write_text("[Paths]\nPlugins = plugins\n", encoding="utf-8")
            for relative in (
                "usr/plugins/platforms/libqxcb.so",
                "usr/plugins/sqldrivers/libqsqlite.so",
                "usr/plugins/audio/libqtaudio_alsa.so",
                "usr/lib/libQt5Core.so.5",
                "usr/lib/libQt5Widgets.so.5",
                "usr/lib/libQt5Multimedia.so.5",
            ):
                path = root / relative
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()
        return temporary, root

    @unittest.skipUnless(
        sys.platform.startswith("linux") and all(shutil.which(tool) for tool in ("cc", "cmake", "readelf")),
        "Native RPATH staging requires Linux compiler and CMake tools",
    )
    def test_native_package_rpath_cleanup_preserves_files_outside_staging(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            stage = root / "stage"
            (stage / "usr/bin").mkdir(parents=True)
            external = root / "external"
            external.mkdir()
            source = root / "fixture.c"
            source.write_text("int main(void) { return 0; }\n")
            executable = external / "fixture"
            subprocess.run(
                ["cc", str(source), "-Wl,-rpath,/opt/wsjtx/qt/lib", "-o", str(executable)],
                check=True, capture_output=True,
            )
            original = executable.read_bytes()
            staged = stage / "usr/bin/fixture"
            shutil.copy2(executable, staged)
            (stage / "external-directory").symlink_to(external, target_is_directory=True)
            (stage / "external-file").symlink_to(executable)
            subprocess.run(
                ["cmake", f"-DCPACK_TEMPORARY_DIRECTORY={stage}", "-P",
                 str(REPO_ROOT / "CMake/CPackRemoveNativeRpaths.cmake")],
                check=True, capture_output=True, text=True,
            )
            dynamic = subprocess.check_output(["readelf", "-dW", str(staged)], text=True)
            self.assertNotIn("(RPATH)", dynamic)
            self.assertNotIn("(RUNPATH)", dynamic)
            self.assertEqual(executable.read_bytes(), original)
            self.assertTrue((stage / "external-directory").is_symlink())
            self.assertTrue((stage / "external-file").is_symlink())

    def test_package_manifest_accepts_expected_payload(self):
        manifest = "\n".join(
            (
                "/usr/bin/wsjtx",
                "/usr/bin/jt9",
                "/usr/bin/qmap",
                "/usr/bin/map65",
                "/usr/share/wsjtx/ALLCALL7.TXT",
                "/usr/share/wsjtx/CALL3.TXT",
                "/usr/share/wsjtx/sounds/Message.wav",
                "/usr/share/wsjtx/sounds/Testing123.wav",
            )
        )
        result = self.run_helper(
            'validate_linux_package_manifest "$MANIFEST" fixture', MANIFEST=manifest
        )
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_package_manifest_rejects_missing_executable_data_or_sound(self):
        required = [
            "/usr/bin/wsjtx",
            "/usr/bin/jt9",
            "/usr/bin/qmap",
            "/usr/bin/map65",
            "/usr/share/wsjtx/ALLCALL7.TXT",
            "/usr/share/wsjtx/CALL3.TXT",
            "/usr/share/wsjtx/sounds/Message.wav",
            "/usr/share/wsjtx/sounds/Testing123.wav",
        ]
        for missing in (
            "/usr/bin/map65",
            "/usr/share/wsjtx/ALLCALL7.TXT",
            "/usr/share/wsjtx/sounds/Message.wav",
        ):
            with self.subTest(missing=missing):
                manifest = "\n".join(path for path in required if path != missing)
                result = self.run_helper(
                    'validate_linux_package_manifest "$MANIFEST" fixture',
                    MANIFEST=manifest,
                )
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(missing, result.stderr)

    def test_package_manifest_rejects_executable_adjacent_sounds(self):
        manifest = "\n".join(
            (
                "/usr/bin/wsjtx",
                "/usr/bin/jt9",
                "/usr/bin/qmap",
                "/usr/bin/map65",
                "/usr/bin/sounds/Message.wav",
                "/usr/share/wsjtx/ALLCALL7.TXT",
                "/usr/share/wsjtx/CALL3.TXT",
                "/usr/share/wsjtx/sounds/Message.wav",
                "/usr/share/wsjtx/sounds/Testing123.wav",
            )
        )
        result = self.run_helper(
            'validate_linux_package_manifest "$MANIFEST" fixture', MANIFEST=manifest
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("/usr/bin/sounds", result.stderr)

    def test_application_layout_rejects_missing_executable_data_or_sound(self):
        for relative in (
            "usr/bin/map65",
            "usr/share/wsjtx/ALLCALL7.TXT",
            "usr/share/wsjtx/sounds/Message.wav",
        ):
            with self.subTest(relative=relative):
                temporary, root = self.make_application_tree("appdir")
                self.addCleanup(temporary.cleanup)
                (root / relative).unlink()
                result = self.run_helper(
                    'validate_linux_application_layout "$TREE" appdir', TREE=root
                )
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(str(root / relative), result.stderr)

    def test_application_layout_rejects_executable_adjacent_sounds(self):
        temporary, root = self.make_application_tree("appdir")
        self.addCleanup(temporary.cleanup)
        (root / "usr/bin/sounds").mkdir()
        result = self.run_helper(
            'validate_linux_application_layout "$TREE" appdir', TREE=root
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("usr/bin/sounds", result.stderr)

    def test_appimage_layout_requires_qt_runtime_payload(self):
        for relative in (
            "usr/bin/qt.conf",
            "usr/plugins/platforms/libqxcb.so",
            "usr/plugins/sqldrivers/libqsqlite.so",
            "usr/plugins/audio/libqtaudio_alsa.so",
            "usr/lib/libQt5Core.so.5",
        ):
            with self.subTest(relative=relative):
                temporary, root = self.make_application_tree()
                self.addCleanup(temporary.cleanup)
                (root / relative).unlink()
                result = self.run_helper(
                    'validate_linux_application_layout "$TREE" appimage', TREE=root
                )
                self.assertNotEqual(result.returncode, 0)

    def test_qt6_artifact_uses_its_own_runtime(self):
        temporary, root = self.make_application_tree()
        self.addCleanup(temporary.cleanup)
        libraries = root / "usr/lib"
        for library in libraries.glob("libQt5*.so.5"):
            library.unlink()
        for module in ("Core", "DBus", "Widgets", "Multimedia"):
            (libraries / f"libQt6{module}.so.6").touch()
        (root / "usr/plugins/platforms/libqoffscreen.so").touch()
        bin_dir = root / "fixture-bin"
        bin_dir.mkdir()
        ldd = bin_dir / "ldd"
        ldd.write_text(
            '#!/bin/sh\n'
            'printf "libQt6Core.so.6 => %s (fixture)\\n" "$QT_LIBRARY"\n'
        )
        ldd.chmod(0o755)
        command = 'validate_linux_application_layout "$TREE" appimage'
        readelf = bin_dir / "readelf"
        readelf.write_text(
            '#!/bin/sh\n'
            'test "$3" -ef "$TREE/usr/lib/libQt6Multimedia.so.6" || exit 1\n'
            'printf " 0x00000001 (NEEDED) Shared library: [%s]\\n" "${NEEDED:-libpulse.so.0}"\n'
        )
        readelf.chmod(0o755)
        env = dict(TREE=root, PATH=f"{bin_dir}:{os.environ['PATH']}", WSJTX_BUILD_QT_MAJOR=6, READELF=readelf)
        bundled = libraries / "libQt6Core.so.6"
        result = self.run_helper(command, QT_LIBRARY=bundled, **env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        system = root / "external/libQt6Core.so.6"
        system.parent.mkdir()
        system.touch()
        result = self.run_helper(command, QT_LIBRARY=system, **env)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("resolves Qt outside the bundled Qt 6 runtime", result.stderr)
        result = self.run_helper(command, QT_LIBRARY=bundled, NEEDED="libpipewire-0.3.so.0", **env)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("requires PipeWire at startup", result.stderr)
        for library in (
            libraries / "libpipewire-0.3.so.0",
            libraries / "libpipewire-0.3.so.0.375.0",
            root / "usr/plugins/audio/libpipewire-0.3.so",
        ):
            with self.subTest(library=library):
                if library.suffix == ".so":
                    library.symlink_to("missing.so")
                else:
                    library.touch()
                result = self.run_helper(command, QT_LIBRARY=bundled, **env)
                library.unlink()
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("bundles the host PipeWire", result.stderr)

    def test_armhf_elf_metadata_accepts_eabi5_hard_float_loader(self):
        result = self.run_helper(
            'validate_elf_metadata armhf fixture "$FILE_OUT" "$HEADER_OUT" "$PROGRAM_OUT"',
            FILE_OUT=(
                "fixture: ELF 32-bit LSB pie executable, ARM, EABI5 version 1 "
                "(SYSV), dynamically linked"
            ),
            HEADER_OUT=(
                "Class: ELF32\nMachine: ARM\n"
                "Flags: 0x5000400, Version5 EABI, hard-float ABI"
            ),
            PROGRAM_OUT=(
                "INTERP 0x000174 [Requesting program interpreter: "
                "/lib/ld-linux-armhf.so.3]"
            ),
        )
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_appimage_bundled_gcrypt_requires_gpg_error_and_copyright(self):
        temporary, root = self.make_application_tree()
        self.addCleanup(temporary.cleanup)
        (root / "usr/lib/libgcrypt.so.20").touch()
        dependency = root / "usr/lib/libgpg-error.so.0"
        copyright_file = root / "usr/share/doc/libgpg-error0/copyright"
        command = 'validate_linux_application_layout "$TREE" appimage'

        result = self.run_helper(command, TREE=root)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(str(dependency), result.stderr)

        dependency.touch()
        result = self.run_helper(command, TREE=root)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(str(copyright_file), result.stderr)

        copyright_file.parent.mkdir(parents=True)
        copyright_file.write_text("libgpg-error copyright and license notice\n")
        result = self.run_helper(command, TREE=root)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_armhf_elf_metadata_rejects_wrong_abi_properties(self):
        good = {
            "FILE_OUT": (
                "fixture: ELF 32-bit LSB pie executable, ARM, EABI5 version 1 "
                "(SYSV), dynamically linked"
            ),
            "HEADER_OUT": (
                "Class: ELF32\nMachine: ARM\n"
                "Flags: 0x5000400, Version5 EABI, hard-float ABI"
            ),
            "PROGRAM_OUT": (
                "INTERP 0x000174 [Requesting program interpreter: "
                "/lib/ld-linux-armhf.so.3]"
            ),
        }
        mutations = {
            "class": {"HEADER_OUT": good["HEADER_OUT"].replace("ELF32", "ELF64")},
            "machine": {
                "HEADER_OUT": good["HEADER_OUT"].replace("Machine: ARM", "Machine: X86-64")
            },
            "eabi": {"HEADER_OUT": good["HEADER_OUT"].replace("Version5", "Version4")},
            "hard_float": {
                "HEADER_OUT": good["HEADER_OUT"].replace("hard-float", "soft-float")
            },
            "loader": {"PROGRAM_OUT": good["PROGRAM_OUT"].replace("armhf", "arm")},
        }
        for fault, mutation in mutations.items():
            with self.subTest(fault=fault):
                environment = good | mutation
                result = self.run_helper(
                    'validate_elf_metadata armhf fixture "$FILE_OUT" "$HEADER_OUT" "$PROGRAM_OUT"',
                    **environment,
                )
                self.assertNotEqual(result.returncode, 0)

    def test_portable_bundle_checks_required_glibc_versions_in_libraries(self):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libdependency.so.1"
            library.touch()
            command = r'''
file() { echo 'ELF 64-bit LSB shared object, x86-64'; }
readelf() { if [ "$1" = -VW ]; then printf '%s\n' "$VERSIONS"; fi; }
dpkg() { python3 -c 'import sys; sys.exit(not (tuple(map(int, sys.argv[1].split("."))) > tuple(map(int, sys.argv[2].split(".")))))' "$2" "$4"; }
validate_linux_static_boost_tree "$TREE"
'''
            for version, success in (("2.34", True), ("2.35", True),
                                     ("2.36", False), ("PRIVATE", False)):
                with self.subTest(version=version):
                    result = self.run_helper(
                        command, TREE=directory, LINUX_GLIBC_CEILING="2.35",
                        VERSIONS=(
                            "Version definition section '.gnu.version_d':\n Name: GLIBC_9.99\n"
                            "Version needs section '.gnu.version_r':\n"
                            f" Name: GLIBC_{version}\n"
                        ),
                    )
                    self.assertEqual(result.returncode == 0, success, result.stderr)
                    if not success:
                        self.assertIn(str(library), result.stderr)

    def test_glibc_validation_fails_when_dpkg_cannot_compare(self):
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, "awk").symlink_to(shutil.which("awk"))
            for setup, diagnostic in (
                ("", "without dpkg"),
                ("dpkg() { return 2; }", "dpkg exited 2"),
            ):
                with self.subTest(diagnostic=diagnostic):
                    result = self.run_helper(
                        f'{setup}\nPATH="$TOOL_PATH" validate_linux_glibc_versions fixture "$VERSIONS" 2.35',
                        TOOL_PATH=directory,
                        VERSIONS="Version needs section '.gnu.version_r':\n Name: GLIBC_2.34",
                    )
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn(diagnostic, result.stderr)

    def test_armhf_bundle_checks_library_dependencies_and_glibc_versions(self):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libdependency.so.1"
            library.touch()
            command = r'''
file() { printf '%s\n' 'ELF 32-bit LSB shared object, ARM, EABI5 version 1, dynamically linked'; }
readelf() {
  printf '%s\n' "$1" >&2
  case "$1" in
    -hW) printf '%s\n' 'Class: ELF32' 'Machine: ARM' 'Flags: Version5 EABI, hard-float ABI' ;;
    -dW) printf '%s\n' "$DYNAMIC" ;;
    -VW) printf '%s\n' "$VERSIONS" ;;
  esac
}
dpkg() { python3 -c 'import sys; sys.exit(not (tuple(map(int, sys.argv[1].split("."))) > tuple(map(int, sys.argv[2].split(".")))))' "$2" "$4"; }
validate_armhf_elf_tree "$TREE" "$DISTRO"
'''
            for dependency, diagnostic in (("libboost_log.so.1", "Boost shared library"),
                                           ("libquadmath.so.0", "libquadmath")):
                with self.subTest(dependency=dependency):
                    result = self.run_helper(command, TREE=directory, DISTRO="bookworm",
                                             DYNAMIC=f"(NEEDED) Shared library: [{dependency}]")
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn(diagnostic, result.stderr)

            for distro, version, success in (
                ("bookworm", "2.36", True),
                ("bookworm", "2.38", False),
                ("trixie", "2.38", True),
                ("trixie", "2.42", False),
                ("bookworm", "PRIVATE", False),
            ):
                with self.subTest(distro=distro, version=version):
                    result = self.run_helper(
                        command, TREE=directory, DISTRO=distro, DYNAMIC="",
                        VERSIONS=(
                            "Version symbols section '.gnu.version':\n GLIBC_9.99\n"
                            "Version needs section '.gnu.version_r':\n"
                            f" Name: GLIBC_{version}\n"
                        ),
                    )
                    self.assertEqual(result.returncode == 0, success, result.stderr)
                    if success:
                        self.assertEqual(result.stderr.splitlines().count("-dW"), 1)
                        self.assertEqual(result.stderr.splitlines().count("-VW"), 1)
                    else:
                        self.assertIn(str(library), result.stderr)

    def test_tree_checks_executables_and_transitive_libraries(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name in ("utility", "libdependency.so.1"):
                (root / name).touch()
            command = r'''
file() { echo 'ELF 64-bit LSB shared object, x86-64'; }
readelf() {
  case "$1:$3" in
    -dW:*/"$BAD_FILE") echo ' (NEEDED) Shared library: [libboost_log.so.1.83.0]' ;;
    -VW:*) echo "Version needs section '.gnu.version_r':"; echo 'Name: GLIBCXX_3.4.30'; echo 'Name: GFORTRAN_8' ;;
  esac
}
validate_linux_static_boost_tree "$TREE"
'''
            for bad_file in ("", "utility", "libdependency.so.1"):
                with self.subTest(bad_file=bad_file):
                    result = self.run_helper(command, TREE=root, BAD_FILE=bad_file)
                    self.assertEqual(result.returncode == 0, not bad_file, result.stderr)
                    if bad_file:
                        self.assertIn(f"{bad_file} imports a Boost shared library", result.stderr)
                    else:
                        self.assertIn("GLIBCXX_3.4.30", result.stdout)
                        self.assertIn("GFORTRAN_8", result.stdout)

    def test_tree_rejects_leftover_libraries_and_broken_symlinks(self):
        for name in ("libboost_log.a", "libboost_log.so.1.83.0", "libboost_log.so"):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as directory:
                path = Path(directory) / name
                if name.endswith(".so"):
                    path.symlink_to("missing-library")
                else:
                    path.touch()
                result = self.run_helper('validate_linux_static_boost_tree "$TREE"', TREE=directory)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(f"Unexpected bundled Boost library: {path}", result.stderr)

    def test_package_dependencies_reject_boost_for_deb_and_rpm(self):
        for dependencies in (
            "libc6 (>= 2.36), libboost-log1.74.0",
            "libboost_log.so.1.83.0()(64bit)\nlibc.so.6(GLIBC_2.34)(64bit)",
        ):
            result = self.run_helper(
                'validate_linux_boost_dependencies package "$DEPENDENCIES"',
                DEPENDENCIES=dependencies,
            )
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("Boost runtime dependency", result.stderr)
        result = self.run_helper(
            'validate_linux_boost_dependencies package "libc6 (>= 2.36), libqt5core5"'
        )
        self.assertEqual(result.returncode, 0, result.stderr)

    def make_boost_prefix(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        directory = Path(temporary.name)
        root = directory / "prefix"
        scripts = directory / "scripts"
        scripts.mkdir()
        for name in ("linux-boost-validation.sh", "linux-boost-config.sh", "boost-version.sh", "build-boost-linux.sh", "boost-log-queue.patch"):
            shutil.copyfile(HELPER.parent / name, scripts / name)
        (root / "include/boost").mkdir(parents=True)
        version_header = root / "include/boost/version.hpp"
        version_header.write_text("#define BOOST_VERSION 109200\n")
        (root / "lib").mkdir()
        archives = {}
        member = (b"fixture.o/".ljust(16) + b"0".ljust(12) + b"0".ljust(6) +
                  b"0".ljust(6) + b"100644".ljust(8) + b"2".ljust(10) + b"`\nx\n")
        for component in ("log_setup", "log", "filesystem", "thread", "atomic", "chrono", "container"):
            archive = root / f"lib/libboost_{component}.a"
            archive.write_bytes(b"!<arch>\n" + member)
            archives[archive.name] = hashlib.sha256(archive.read_bytes()).hexdigest()
        provenance = root / "share/wsjtx"
        provenance.mkdir(parents=True)
        recipe = "".join(hashlib.sha256((scripts / name).read_bytes()).hexdigest() + "\n"
                         for name in ("build-boost-linux.sh", "linux-boost-config.sh", "boost-version.sh", "boost-log-queue.patch"))
        manifest = {
            "version": "1.92.0",
            "source_url": "https://archives.boost.io/release/1.92.0/source/boost_1_92_0.tar.bz2",
            "source_sha256": "5c1d40cb8e19adbf740a4ec2da35b3e58f3f5804b1dce44deb53df72193cbc6c",
            "recipe_sha256": hashlib.sha256(recipe.encode()).hexdigest(),
            "link": "static", "runtime_link": "shared", "threading": "multi",
            "compiler": {"path": "/usr/bin/arm-linux-gnueabihf-g++", "version": "12.2.0", "target": "arm-linux-gnueabihf"},
            "archives": archives,
            "version_header_sha256": hashlib.sha256(version_header.read_bytes()).hexdigest(),
        }
        (provenance / "boost-build.json").write_text(json.dumps(manifest))
        return root, scripts / "linux-boost-validation.sh"

    def test_archives_require_real_archives_and_target_architecture(self):
        root, helper = self.make_boost_prefix()
        command = r'''
readelf() { printf 'Machine: %s\n' "$MACHINE"; }
validate_linux_boost_archives "$TREE" armhf 1.92.0
'''
        for machine, success in (("ARM", True), ("AArch64", False), ("", False)):
            result = self.run_helper(command, TREE=root, MACHINE=machine, VALIDATION_HELPER=helper)
            self.assertEqual(result.returncode == 0, success, result.stderr)
        (root / "lib/libboost_log.a").write_bytes(b"INPUT(libboost_log.so)")
        result = self.run_helper(command, TREE=root, MACHINE="ARM", VALIDATION_HELPER=helper)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("not a genuine static archive", result.stderr)

    def test_archives_reject_stale_or_modified_provenance(self):
        for mutation, diagnostic in (
            ("archive", "archive hash mismatch"),
            ("recipe", "recipe_sha256 mismatch"),
            ("source", "source_sha256 mismatch"),
            ("shared", "shared Boost libraries"),
            ("escape", "archive escapes Boost prefix"),
        ):
            with self.subTest(mutation=mutation):
                root, helper = self.make_boost_prefix()
                manifest_path = root / "share/wsjtx/boost-build.json"
                manifest = json.loads(manifest_path.read_text())
                if mutation == "archive":
                    (root / "lib/libboost_log.a").write_bytes(b"!<arch>\nchanged")
                elif mutation in ("recipe", "source"):
                    manifest[mutation + "_sha256"] = "0" * 64
                    manifest_path.write_text(json.dumps(manifest))
                elif mutation == "shared":
                    (root / "lib/libboost_log.so.1.92.0").touch()
                else:
                    archive = root / "lib/libboost_log.a"
                    outside = root.parent / "libboost_log.a"
                    archive.rename(outside)
                    archive.symlink_to(outside)
                result = self.run_helper(
                    'readelf() { echo "Machine: ARM"; }; validate_linux_boost_archives "$TREE" armhf 1.92.0',
                    TREE=root, VALIDATION_HELPER=helper,
                )
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(diagnostic, result.stderr)

    def test_archives_reject_empty_libraries(self):
        for component in ("system", "date_time", "log", "thread"):
            with self.subTest(component=component):
                root, helper = self.make_boost_prefix()
                archive = root / f"lib/libboost_{component}.a"
                archive.write_bytes(b"!<arch>\n")
                path = root / "share/wsjtx/boost-build.json"
                manifest = json.loads(path.read_text())
                manifest["archives"][archive.name] = hashlib.sha256(archive.read_bytes()).hexdigest()
                path.write_text(json.dumps(manifest))
                result = self.run_helper(
                    'readelf() { echo "Machine: ARM"; }; validate_linux_boost_archives "$TREE" armhf 1.92.0',
                    TREE=root, VALIDATION_HELPER=helper,
                )
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("has no object members", result.stderr)

    def test_cmake_selection_rejects_distro_or_shared_boost_fallback(self):
        root, helper = self.make_boost_prefix()
        build = root.parent / "build"
        link = build / "CMakeFiles/wsjtx.dir/link.txt"
        link.parent.mkdir(parents=True)
        flags = link.with_name("flags.make")
        cache_lines = ["Boost_USE_STATIC_LIBS:BOOL=ON", "Boost_NO_BOOST_CMAKE:BOOL=OFF"]
        for package in ("Boost", "boost_headers", "boost_log", "boost_log_setup", "boost_container"):
            config = root / f"lib/cmake/{package}-1.92.0"
            config.mkdir(parents=True)
            cache_lines.append(f"{package}_DIR:PATH={config}")
        cache = "\n".join(cache_lines)
        inputs = f"c++ main.o {root}/lib/libboost_log.a {root}/lib/libboost_log_setup.a"
        includes = f"CXX_INCLUDES = -isystem {root}/include\n"
        for mutation in (None, "shared", "distro", "link", "flag", "module", "include", "missing"):
            with self.subTest(mutation=mutation):
                changed_cache, changed_inputs, changed_includes = cache, inputs, includes
                if mutation == "shared":
                    changed_inputs = inputs.replace("libboost_log.a", "libboost_log.so")
                elif mutation == "distro":
                    changed_cache = cache.replace(f"boost_container_DIR:PATH={root}", "boost_container_DIR:PATH=/usr")
                elif mutation == "link":
                    changed_inputs += " -lboost_log"
                elif mutation == "flag":
                    changed_cache = cache.replace("Boost_USE_STATIC_LIBS:BOOL=ON", "Boost_USE_STATIC_LIBS:BOOL=OFF")
                elif mutation == "module":
                    changed_cache = cache.replace("Boost_NO_BOOST_CMAKE:BOOL=OFF", "Boost_NO_BOOST_CMAKE:BOOL=ON")
                elif mutation == "include":
                    changed_includes = includes.replace(f"{root}/include", "/usr/include")
                elif mutation == "missing":
                    changed_cache = "\n".join(line for line in cache_lines if not line.startswith("boost_log_DIR:"))
                (build / "CMakeCache.txt").write_text(changed_cache)
                link.write_text(changed_inputs)
                flags.write_text(changed_includes)
                result = self.run_helper('validate_linux_boost_selection "$BUILD" "$TREE"',
                                         BUILD=build, TREE=root, VALIDATION_HELPER=helper)
                self.assertEqual(result.returncode == 0, mutation is None, result.stderr)

    def test_package_validators_inspect_dependency_metadata(self):
        command = r'''
validate_linux_package_manifest() { :; }
dpkg-deb() {
  case "$1" in
    --fsys-tarfile) : ;;
    -f) echo 'libboost-log1.74.0' ;;
    *) exit 9 ;;
  esac
}
tar() { :; }
rpm() {
  case "$1" in
    -qpl) : ;;
    -qpR) echo 'libboost_log.so.1.83.0()(64bit)' ;;
    *) exit 9 ;;
  esac
}
"$VALIDATOR" fixture
'''
        for validator in ("validate_deb_package", "validate_rpm_package"):
            with self.subTest(validator=validator):
                result = self.run_helper(command, VALIDATOR=validator)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("Boost runtime dependency", result.stderr)

    def test_stripped_elf_validator_rejects_debug_and_symtab_sections(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "wsjtx"
            binary.touch()
            command = r'''
file() { echo 'ELF 64-bit LSB pie executable, x86-64, dynamically linked'; }
readelf() { printf '%s\n' "$SECTIONS"; }
validate_linux_stripped_elf_tree "$TREE" "$MODE"
'''
            cases = [
                ("strict", "  [12] .dynsym           DYNSYM          0 0 10\n  [13] .eh_frame         PROGBITS        0 0 10\n", True, ""),
                ("strict", "  [ 5] .symtab           SYMTAB          0 0 10\n", False, ".symtab"),
                ("strict", "  [29] .debug_info       PROGBITS        0 0 10\n", False, ".debug_info"),
                ("strict", "  [30] .zdebug_info      PROGBITS        0 0 10\n", False, ".zdebug_info"),
                ("strict", "  [31] .gdb_index        PROGBITS        0 0 10\n", False, ".gdb_index"),
                ("no-debug", "  [ 5] .symtab           SYMTAB          0 0 10\n", True, ""),
                ("no-debug", "  [29] .debug_info       PROGBITS        0 0 10\n", False, ".debug_info"),
            ]
            for mode, sections, expected_ok, expected_section in cases:
                with self.subTest(mode=mode, sections=sections.strip()):
                    result = self.run_helper(command, TREE=directory, MODE=mode, SECTIONS=sections)
                    self.assertEqual(result.returncode == 0, expected_ok, result.stderr)
                    if expected_section:
                        self.assertIn(expected_section, result.stderr)

        with tempfile.TemporaryDirectory() as empty_dir:
            empty_res = self.run_helper('validate_linux_stripped_elf_tree "$TREE" strict', TREE=empty_dir)
            self.assertNotEqual(empty_res.returncode, 0)
            self.assertIn("No ELF executables or shared libraries found", empty_res.stderr)

    @unittest.skipUnless(
        sys.platform.startswith("linux") and all(shutil.which(tool) for tool in ("cc", "strip", "readelf")),
        "Real ELF strip validation requires Linux cc, strip, and readelf",
    )
    def test_stripped_elf_validator_rejects_real_debug_binary_and_accepts_stripped(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "fixture.c"
            source.write_text("int main(void) { return 0; }\n")
            stage = root / "stage"
            stage.mkdir()
            binary = stage / "fixture"
            subprocess.run(["cc", "-g", str(source), "-o", str(binary)], check=True)
            rejected = self.run_helper('validate_linux_stripped_elf_tree "$TREE" strict', TREE=stage)
            self.assertNotEqual(rejected.returncode, 0)
            self.assertIn("retains unstripped ELF section", rejected.stderr)
            subprocess.run(["strip", "--strip-unneeded", str(binary)], check=True)
            accepted = self.run_helper('validate_linux_stripped_elf_tree "$TREE" strict', TREE=stage)
            self.assertEqual(accepted.returncode, 0, accepted.stderr)

    def test_native_qt6_package_validator_rejects_unused_qt_artifacts(self):
        mutations = (
            ("valid", None, ""),
            ("pipewire", "usr/lib/arm-linux-gnueabihf/libpipewire-0.3.so.0", "bundles the host PipeWire"),
            ("unused_lib", "usr/lib/wsjtx/qt6/lib/libQt6ShaderTools.so.6", "unused Qt 6 library"),
            ("test_lib", "usr/lib/wsjtx/qt6/lib/libQt6Test.so.6", "unused Qt 6 library"),
            ("embedded_plugin", "usr/lib/wsjtx/qt6/plugins/egldeviceintegrations/libqeglfs-kms-integration.so", "embedded Qt 6 plugin"),
            ("dev_translation", "usr/lib/wsjtx/qt6/translations/designer_de.qm", "development-tool translation"),
            ("missing_qtbase_tr", None, "missing Qt 6 qtbase translations"),
            ("missing_svg", None, "imageformats/libqsvg.so"),
        )
        for label, extra_relative, diagnostic in mutations:
            with self.subTest(label=label), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                (root / "usr/lib/wsjtx/bin").mkdir(parents=True)
                wsjtx = root / "usr/lib/wsjtx/bin/wsjtx"
                wsjtx.touch(mode=0o755)
                (root / "usr/bin").mkdir(parents=True)
                (root / "usr/bin/wsjtx").symlink_to("../lib/wsjtx/bin/wsjtx")
                (root / "usr/lib/wsjtx/bin/qt.conf").write_text("[Paths]\nPrefix = ../qt6\n")
                (root / "usr/share/doc/wsjtx/qt6").mkdir(parents=True)
                (root / "usr/share/doc/wsjtx/qt6/NOTICE.txt").write_text("notice\n")
                libs = root / "usr/lib/wsjtx/qt6/lib"
                libs.mkdir(parents=True)
                for mod in ("Core", "Widgets", "Multimedia", "DBus"):
                    (libs / f"libQt6{mod}.so.6").touch()
                plugins = root / "usr/lib/wsjtx/qt6/plugins"
                for rel in (
                    "platforms/libqxcb.so",
                    "platforms/libqoffscreen.so",
                    "sqldrivers/libqsqlite.so",
                    "imageformats/libqsvg.so",
                    "tls/libqopensslbackend.so",
                ):
                    if label == "missing_svg" and rel == "imageformats/libqsvg.so":
                        continue
                    p = plugins / rel
                    p.parent.mkdir(parents=True, exist_ok=True)
                    p.touch()
                tr = root / "usr/lib/wsjtx/qt6/translations"
                tr.mkdir(parents=True)
                if label != "missing_qtbase_tr":
                    (tr / "qtbase_de.qm").touch()
                if extra_relative:
                    extra = root / extra_relative
                    extra.parent.mkdir(parents=True, exist_ok=True)
                    extra.touch()
                bin_dir = root / "fixture-bin"
                bin_dir.mkdir()
                ldd = bin_dir / "ldd"
                ldd.write_text(
                    '#!/bin/sh\n'
                    'printf "libQt6Core.so.6 => %s (fixture)\\n" "$QT_LIBRARY"\n',
                    encoding="utf-8",
                )
                ldd.chmod(0o755)
                command = r'''
run_packaged_appimage_startup_smoke() { return 0; }
validate_native_qt6_package "$TREE" "ca-certificates, libc6 (>= 2.35)"
'''
                result = self.run_helper(
                    command,
                    TREE=root,
                    QT_LIBRARY=libs / "libQt6Core.so.6",
                    READELF="true",
                    PATH=f"{bin_dir}:{os.environ['PATH']}",
                    WSJTX_BUILD_QT_MAJOR=6,
                )
                if label == "valid":
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                else:
                    self.assertNotEqual(result.returncode, 0, result.stdout)
                    self.assertIn(diagnostic, result.stderr)


if __name__ == "__main__":
    unittest.main()
