# SPDX-License-Identifier: GPL-3.0-or-later
import os
import pathlib
import subprocess
import tempfile
import textwrap
import unittest


SCRIPTS = pathlib.Path(__file__).resolve().parents[1]


class MacOSArtifactValidationTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = pathlib.Path(temporary.name)
        self.stage = self.root / "stage"
        self.stage.mkdir()
        self.tools = self.root / "bin"
        self.tools.mkdir()
        self.env = dict(os.environ, PATH=f"{self.tools}:{os.environ['PATH']}")
        self.tool("file", '''
nul=0
while [ "$#" -gt 0 ]; do
  case "$1" in
    -00) nul=1; shift ;;
    --) shift; break ;;
    -*) shift ;;
    *) break ;;
  esac
done
for path in "$@"; do
  if [ "$nul" -eq 1 ]; then
    printf '%s\\0Mach-O 64-bit executable arm64\\0' "$path"
  else
    echo "$path: Mach-O 64-bit executable arm64"
  fi
done
''')
        self.tool("lipo", 'echo "${TEST_ARCH:-arm64}"')
        self.tool("otool", '''
case "$3" in
  -l)
    if [ "${TEST_ARCHIVE:-0}" = 1 ]; then
      echo "Archive : $4"
      echo "$4(member.o):"
    fi
    printf '      cmd LC_BUILD_VERSION\\n    minos %s\\n' "${TEST_MINOS:-11.0}"
    ;;
  -D) echo "$4:" ;;
  -L)
    echo "$4:"
    echo ' /usr/lib/libSystem.B.dylib (compatibility version 1.0.0)'
    case "$4" in
      *"${TEST_IMPORTER:-no-importer}")
        echo ' @rpath/libboost_log.dylib (compatibility version 1.85.0)' ;;
    esac
    ;;
esac
''')

    def tool(self, name, script):
        path = self.tools / name
        path.write_text("#!/bin/sh\n" + script + "\n", encoding="utf-8")
        path.chmod(0o755)

    def run_check(self, script="verify-macos-artifacts.sh", *arguments):
        return subprocess.run(
            ["bash", str(SCRIPTS / script), "--target", "11.0", "--arch", "arm64",
             *arguments, str(self.stage)],
            env=self.env, text=True, capture_output=True, check=False,
        )

    def test_static_linked_payload_passes(self):
        (self.stage / "wsjtx").write_bytes(b"executable")
        result = self.run_check()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_direct_and_transitive_boost_imports_fail(self):
        for name in ("wsjtx", "libdependency.dylib", "plugin-without-extension"):
            with self.subTest(name=name):
                (self.stage / name).write_bytes(b"image")
                self.env["TEST_IMPORTER"] = name
                result = self.run_check()
                self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                self.assertIn("Boost must be linked statically", result.stdout)

    def test_unreferenced_boost_libraries_fail(self):
        for name in ("libboost_log.dylib", "libboost_log.1.85.0.dylib", "libboost_log.a"):
            with self.subTest(name=name):
                path = self.stage / name
                path.write_bytes(b"unused library")
                result = self.run_check()
                self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                self.assertIn("Bundled Boost library is not allowed", result.stdout)
                path.unlink()

    def test_dangling_boost_symlink_fails(self):
        (self.stage / "libboost_log.dylib").symlink_to("missing.dylib")
        result = self.run_check()
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("Bundled Boost library is not allowed", result.stdout)

    def run_archive_check(self, *arguments):
        archive = self.root / "libboost_log.a"
        archive.write_bytes(b"archive")
        return subprocess.run(
            ["bash", str(SCRIPTS / "verify-macos-static-archives.sh"), "--target",
             "11.0", "--arch", "arm64", *arguments, str(archive)],
            env=self.env, text=True, capture_output=True, check=False,
        )

    def test_archive_architecture_and_target_pass(self):
        self.env["TEST_ARCHIVE"] = "1"
        result = self.run_archive_check()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_shared_image_named_as_archive_fails(self):
        result = self.run_archive_check()
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("not a readable static archive", result.stdout)

    def test_archive_inspection_failure_is_fatal_in_warn_mode(self):
        self.tool("otool", "exit 1")
        result = self.run_archive_check("--mode", "warn")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("Could not inspect static archive members", result.stdout)

    def test_archive_architecture_failure_is_fatal_in_warn_mode(self):
        self.tool("lipo", "exit 1")
        result = self.run_archive_check("--mode", "warn")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("Could not determine static archive architecture", result.stdout)

    def test_wrong_architecture_fails(self):
        self.env.update(TEST_ARCHIVE="1", TEST_ARCH="x86_64")
        result = self.run_archive_check()
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("Expected architecture arm64", result.stdout)

    def test_archive_deployment_target_is_enforced(self):
        self.env.update(TEST_ARCHIVE="1", TEST_MINOS="12.0")
        result = self.run_archive_check()
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("requires macOS 12.0", result.stdout)

    def workflow_step(self, name):
        workflow = (SCRIPTS.parent / "workflows/build-macos.yml").read_text()
        step = workflow.split("      - name: " + name + "\n", 1)[1]
        script = step.split("        run: |\n", 1)[1].split("\n      - name:", 1)[0]
        return textwrap.dedent(script)

    def test_intel_build_avoids_homebrews_llvm_dependency_chain(self):
        self.tool("brew", 'echo "$@" >> "$RUNNER_TEMP/brew.log"')
        self.tool("curl", 'exit 78')
        script = self.workflow_step("Install dependencies")
        for arch in ("x86_64", "arm64"):
            for qt in ("5", "6"):
                with self.subTest(arch=arch, qt=qt):
                    log = self.root / "brew.log"
                    log.write_text("")
                    result = subprocess.run(
                        ["bash", "-ec", script], cwd=SCRIPTS.parents[1], capture_output=True, text=True,
                        env=dict(self.env, ARCH=arch, QT_MAJOR=qt, RUNNER_TEMP=str(self.root),
                                 GITHUB_PATH=str(self.root / "path")))
                    packages = log.read_text().split()
                    self.assertIn("automake", packages)
                    self.assertEqual("ninja" in packages, qt == "6")
                    for package in ("ccache", "asciidoctor"):
                        self.assertEqual(package in packages, arch == "arm64", packages)
                    self.assertEqual(result.returncode, 78 if arch == "x86_64" else 0, result.stderr)

    def test_deployed_runtime_files_match_selected_qt(self):
        script = self.workflow_step("Deploy macOS app dependencies").split("\nAPP=", 1)[1]
        script = script.split("\n", 1)[1]
        plugins = ["PlugIns/platforms/libqcocoa.dylib", "PlugIns/multimedia/libdarwinmediaplugin.dylib",
                   "PlugIns/sqldrivers/libqsqlite.dylib", "PlugIns/tls/libqsecuretransportbackend.dylib"]
        for major, required in (("5", [plugins[0], "Resources/qt.conf"]), ("6", plugins)):
            app = self.stage / f"qt{major}.app"
            paths = [app / "Contents" / entry for entry in required]
            for path in paths:
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()
            def verify():
                return subprocess.run(["bash", "-ec", script], text=True, capture_output=True,
                                      env=dict(self.env, QT_MAJOR=major, APP=str(app)))
            self.assertEqual(verify().returncode, 0)
            for path in paths:
                with self.subTest(major=major, path=path):
                    path.unlink()
                    result = verify()
                    self.assertEqual(result.returncode, 1)
                    self.assertIn(str(path), result.stdout)
                    path.touch()

    def test_external_qt_dependency_fails(self):
        (self.stage / "wsjtx").touch()
        for framework in ["/opt/homebrew/lib/QtCore.framework/QtCore",
                          "/ci/qt-prefix/lib/QtMultimedia.framework/QtMultimedia"]:
            with self.subTest(framework=framework):
                self.tool("otool", f'''case "$3" in
  -l) printf "cmd LC_BUILD_VERSION\\nminos 11.0\\n" ;;
  -D) echo "$4:" ;;
  -L) printf "%s:\\n {framework} (compatibility version 6.0.0)\\n" "$4" ;;
esac''')
                result = self.run_check()
                self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                self.assertIn(framework, result.stdout)

    def test_selected_qt_major_controls_supported_build_tuple(self):
        cases = [
            ("5", "arm64", "macos-15", "11.0", 0),
            ("5", "x86_64", "macos-15-intel", "10.13", 0),
            ("6", "arm64", "macos-15", "14.4", 0),
            ("6", "x86_64", "macos-15-intel", "14.4", 0),
            ("6", "arm64", "macos-15", "11.0", 1),
            ("6", "x86_64", "macos-15-intel", "10.13", 1),
            ("7", "arm64", "macos-15", "14.4", 1),
        ]
        for major, arch, runner, target, expected in cases:
            with self.subTest(major=major, arch=arch, target=target):
                result = subprocess.run(
                    ["bash", "-c", self.workflow_step("Verify macOS build tuple")],
                    env=dict(self.env, QT_MAJOR=major, ARCH=arch, RUNNER=runner,
                             DEPLOYMENT_TARGET=target), capture_output=True, text=True)
                self.assertEqual(result.returncode, expected, result.stdout + result.stderr)

    def test_distribution_and_validation_signing_modes_are_accepted(self):
        for mode, expected in (("distribution", 0), ("validation", 0), ("unknown", 1)):
            with self.subTest(mode=mode):
                result = subprocess.run(
                    ["bash", "-c", self.workflow_step("Validate signing policy")],
                    env=dict(self.env, SIGNING_MODE=mode),
                    capture_output=True, text=True)
                self.assertEqual(result.returncode, expected, result.stdout + result.stderr)

    def test_missing_deployment_command_fails(self):
        (self.stage / "wsjtx").write_bytes(b"executable")
        self.tool("otool", 'echo "no load commands"')
        result = self.run_check()
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("Could not determine macOS deployment target", result.stdout)

    def test_sonoma_target_checks_nested_plugins(self):
        plugin = self.stage / "wsjtx.app/Contents/PlugIns/multimedia/backend.dylib"
        plugin.parent.mkdir(parents=True)
        plugin.write_bytes(b"plugin")
        self.env["TEST_MINOS"] = "14.4"
        result = self.run_check("verify-macos-artifacts.sh", "--target", "14.4")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.env["TEST_MINOS"] = "14.5"
        result = self.run_check("verify-macos-artifacts.sh", "--target", "14.4")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn(str(plugin), result.stdout)

    def test_batched_file_classification_skips_non_macho_and_handles_universal_binaries(self):
        (self.stage / "header.h").write_text("// text\n", encoding="utf-8")
        (self.stage / "universal-tool").write_bytes(b"fat")
        self.tool("file", '''
while [ "$#" -gt 0 ]; do
  case "$1" in
    -00|--) shift ;;
    *) break ;;
  esac
done
for path in "$@"; do
  case "$path" in
    *.h) printf '%s\\0ASCII text\\0' "$path" ;;
    *) printf '%s\\0Mach-O universal binary with 2 architectures\\n%s (for architecture arm64):\\tMach-O 64-bit executable arm64\\0' "$path" "$path" ;;
  esac
done
''')
        self.env["TEST_MINOS"] = "11.0"
        result = self.run_check()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.env["TEST_MINOS"] = "12.0"
        result = self.run_check()
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("universal-tool", result.stdout)
        self.assertNotIn("header.h", result.stdout)

    def test_failed_and_truncated_batch_classifiers_still_audit_and_fail_closed(self):
        (self.stage / "a_first").write_bytes(b"first")
        (self.stage / "b_bad").write_bytes(b"second")
        self.env["TEST_MINOS"] = "12.0"

        # Batch file -00 exits nonzero mid-batch: per-file fallback must still catch b_bad.
        self.tool("file", '''
if [ "$1" = "-00" ]; then
  printf '%s\\0ASCII text\\0' "$3"
  exit 1
fi
[ "$1" = "--" ] && shift
case "$1" in
  *a_first) exit 1 ;;
  *) echo "$1: Mach-O 64-bit executable arm64" ;;
esac
''')
        result = self.run_check()
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("Could not classify file type", result.stdout)
        self.assertIn("b_bad", result.stdout)
        self.assertIn("Requires macOS 12.0", result.stdout)

        # Batch file -00 exits 0 with fewer records than inputs: must fail closed and audit b_bad.
        self.tool("file", '''
if [ "$1" = "-00" ]; then
  printf '%s\\0ASCII text\\0' "$3"
  exit 0
fi
[ "$1" = "--" ] && shift
echo "$1: Mach-O 64-bit executable arm64"
''')
        result = self.run_check()
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("Batch file classification returned 1 records for 2 inputs", result.stdout)
        self.assertIn("b_bad", result.stdout)
        self.assertIn("Requires macOS 12.0", result.stdout)

    def test_malformed_target_version_is_rejected(self):
        (self.stage / "wsjtx").write_bytes(b"executable")
        for bad_target in ("1.b", "14.4.1.2", "sonoma"):
            with self.subTest(target=bad_target):
                result = subprocess.run(
                    ["bash", str(SCRIPTS / "verify-macos-artifacts.sh"),
                     "--target", bad_target, "--arch", "arm64", str(self.stage)],
                    env=self.env, text=True, capture_output=True, check=False,
                )
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                self.assertIn("Invalid --target version", result.stderr)

    def test_validate_build_mode_rejects_distribution_and_release_refs(self):
        cases = [
            ("false", "validation", "refs/heads/develop", 0),
            ("false", "distribution", "refs/tags/v3.3.0", 0),
            ("true", "validation", "refs/heads/develop", 0),
            ("true", "distribution", "refs/heads/develop", 1),
            ("true", "validation", "refs/tags/v3.3.0", 1),
            ("true", "validation", "refs/heads/release/3.3", 1),
            ("yes", "validation", "refs/heads/develop", 1),
        ]
        script = self.workflow_step("Validate build mode")
        for build_only, signing_mode, ref, expected in cases:
            with self.subTest(build_only=build_only, signing_mode=signing_mode, ref=ref):
                result = subprocess.run(
                    ["bash", "-c", script],
                    env=dict(self.env, BUILD_ONLY=build_only, SIGNING_MODE=signing_mode, REF=ref),
                    capture_output=True, text=True)
                self.assertEqual(result.returncode, expected, result.stdout + result.stderr)

    def test_macos_workflow_verifies_qt_prefix_once_before_cache_save_and_uses_ninja_for_qt6(self):
        workflow = (SCRIPTS.parent / "workflows/build-macos.yml").read_text(encoding="utf-8")
        verify_qt6 = workflow.index("      - name: Verify controlled Qt 6 prefix\n")
        verify_qt = workflow.index("      - name: Verify Qt prefix\n")
        save_qt = workflow.index("      - name: Save Qt cache\n")
        self.assertLess(verify_qt6, verify_qt)
        self.assertLess(verify_qt, save_qt)
        self.assertNotIn("verify-macos-artifacts.sh", workflow[verify_qt6:verify_qt])
        verify_qt_step = workflow[verify_qt:save_qt]
        self.assertEqual(verify_qt_step.count(".github/scripts/verify-macos-artifacts.sh"), 1)
        self.assertIn('"${GITHUB_WORKSPACE}/qt-prefix"', verify_qt_step)
        configure = self.workflow_step("Configure build and tests")
        self.assertIn('qt_install_args=(-G Ninja -DWSJTX_QT_RELEASE_METADATA_DIR="$RUNNER_TEMP/qt-release-metadata")', configure)

    def test_macos_build_only_gates_tests_and_packaging_while_keeping_ccache_save(self):
        workflow = (SCRIPTS.parent / "workflows/build-macos.yml").read_text(encoding="utf-8")
        declarations = workflow.split("      build_only:\n")[1:]
        self.assertEqual(len(declarations), 2)
        for decl in declarations:
            block = "\n".join(decl.splitlines()[:4])
            self.assertIn("        type: boolean", block)
            self.assertIn("        default: false", block)
            self.assertIn("        required: false", block)
        build_job = workflow.split("\n  sign_distribution:\n", 1)[0]
        step_blocks = build_job.split("\n      - ")[1:]
        by_name = {}
        for block in step_blocks:
            if block.startswith("name: "):
                name = block.splitlines()[0].removeprefix("name: ").strip()
                by_name[name] = block
        for kept in ("Build and test targets", "Save ccache", "Show ccache stats",
                     "Verify architecture", "Summarize native caches"):
            with self.subTest(kept=kept):
                self.assertNotIn("inputs.build_only", by_name[kept])
        for skipped in (
            "Run tests", "Publish test summary", "Upload test results",
            "Upload QtTest reports", "Upload WSJT-X startup diagnostics",
            "Install app bundle and collect CLI assets",
            "Verify CMake-installed app resources", "Deploy macOS app dependencies",
            "Deploy macOS CLI tool dependencies", "Verify staged Qt 6 runtime",
            "Verify bundled macOS deployment targets",
            "Ad-hoc sign binaries for build validation", "Prepare installer package",
            "Build unsigned validation package", "Verify unsigned validation package",
            "Stage distribution signing input", "Upload distribution signing input",
            "Write validation signing report", "Upload pkg", "Upload signing report",
            "Package individual binaries", "Upload individual binaries",
            "Package release tarballs", "Smoke-test release tarballs",
            "Upload release tarballs", "Smoke-launch deployed WSJT-X app",
            "Upload deployed WSJT-X startup diagnostics",
        ):
            with self.subTest(skipped=skipped):
                self.assertIn("!inputs.build_only", by_name[skipped])

    def test_controlled_arm_fortran_accepts_sonoma_without_downloading(self):
        self.tool("curl", 'echo "Fixture blocks downloads" >&2; exit 78')
        result = subprocess.run(
            ["bash", str(SCRIPTS / "install-r-macos-gfortran.sh"), "--arch", "arm64",
             "--target", "14.4", "--work-dir", str(self.root / "work"),
             "--prefix", str(self.root / "prefix")],
            env=self.env, capture_output=True, text=True)
        self.assertEqual(result.returncode, 78, result.stdout + result.stderr)
        self.assertIn("Fixture blocks downloads", result.stderr)
        self.assertNotIn("Unsupported", result.stderr)


if __name__ == "__main__":
    unittest.main()
