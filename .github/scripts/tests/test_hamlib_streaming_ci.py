#!/usr/bin/env python3
"""Exercise the streaming CI guards against missing coverage and hidden skips."""

import importlib.util
import json
import re
import shlex
from pathlib import Path
import tempfile
import unittest
import xml.etree.ElementTree as ET
from unittest.mock import patch

spec = importlib.util.spec_from_file_location(
    "streaming_ci", Path(__file__).resolve().parents[1] / "verify-hamlib-streaming.py")
ci = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ci)


class StreamingChecks(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)

    def write_configuration(self, enabled=1, source="HamlibStreamSession.cpp", target="wsjt_qt"):
        (self.root / "wsjtx_config.h").write_text(f"#define HAVE_HAMLIB_STREAM_API {enabled}\n")
        (self.root / "compile_commands.json").write_text(json.dumps([
            {"file": "/source/Transceiver/" + source,
             "command": f"c++ -o CMakeFiles/{target}.dir/Transceiver/{source}.o -c {source}"}]))

    def test_requires_resampler_and_static_dependency_metadata(self):
        header = self.root / "include/hamlib/config.h"
        header.parent.mkdir(parents=True)
        metadata = self.root / "hamlib.pc"
        original = "Name: Hamlib\nRequires.private: libusb-1.0\nLibs: -lhamlib\n"
        metadata.write_text(original)
        header.write_text("/* #undef HAVE_SAMPLERATE */\n")
        with self.assertRaisesRegex(ValueError, "requires libsamplerate"):
            ci.dependency(self.root)
        self.assertEqual(metadata.read_text(), original)
        features = "#define HAVE_SAMPLERATE 1\n#define HAVE_K4_OPENSSL 1\n#define HAVE_K4_OPUS 1\n"
        header.write_text(features)
        with self.assertRaisesRegex(ValueError, "private samplerate dependency"):
            ci.dependency(self.root)
        expected = original.replace("libusb-1.0", "libusb-1.0 samplerate >= 0.1.9")
        metadata.write_text(expected)
        ci.dependency(self.root)
        self.assertEqual(metadata.read_text(), expected)
        for feature in ("HAVE_K4_OPENSSL", "HAVE_K4_OPUS"):
            with self.subTest(feature=feature):
                header.write_text(features.replace(f"{feature} 1", f"{feature} 0"))
                with self.assertRaisesRegex(ValueError, feature):
                    ci.dependency(self.root)
        header.write_text(features)
        metadata.write_text("Name: Hamlib\nLibs: -lhamlib\n")
        with self.assertRaisesRegex(ValueError, "private samplerate dependency"):
            ci.dependency(self.root)

    def test_installed_dependency_uses_only_installed_files(self):
        commit = "a" * 40
        marker = self.root / "share/wsjtx-ci/hamlib-streaming-commit"
        archive = self.root / "lib/libhamlib.a"
        metadata = self.root / "lib/pkgconfig/hamlib.pc"
        rigctld = self.root / "bin/rigctld"
        for path, contents in (
            (marker, commit + "\n"),
            (archive, "!<arch>\n"),
            (metadata, "Name: Hamlib\nRequires.private: samplerate >= 0.1.9\nLibs: -lhamlib\n"),
            (rigctld, '#!/bin/sh\ntest "$1" = --help || exit 1\necho --stream-metadata-interval\n'),
        ):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(contents)
        rigctld.chmod(0o755)
        ci.installed_dependency(self.root, commit)

        for path, invalid, message in (
            (marker, "b" * 40 + "\n", "commit mismatch"),
            (archive, "", "static library is missing or empty"),
            (metadata, "Name: Hamlib\nLibs: -lhamlib\n", "private samplerate dependency"),
            (rigctld, "#!/bin/sh\necho --help\n", "does not provide streaming support"),
        ):
            with self.subTest(path=path.relative_to(self.root)):
                original = path.read_text()
                path.write_text(invalid)
                with self.assertRaisesRegex(ValueError, message):
                    ci.installed_dependency(self.root, commit)
                path.write_text(original)

    def test_requires_real_session_in_application_library(self):
        self.write_configuration()
        ci.configuration(self.root)
        for kwargs in ({"enabled": 0}, {"source": "HamlibStreamSessionStub.cpp"},
                       {"target": "test_hamlib_stream_session"}):
            with self.subTest(kwargs=kwargs):
                self.write_configuration(**kwargs)
                with self.assertRaises(ValueError):
                    ci.configuration(self.root)
        self.write_configuration()
        commands = json.loads((self.root / "compile_commands.json").read_text())
        commands.append({"file": "/source/HamlibStreamSessionStub.cpp", "command": "c++"})
        (self.root / "compile_commands.json").write_text(json.dumps(commands))
        with self.assertRaises(ValueError):
            ci.configuration(self.root)

    def report(self, name="test_hamlib_audio_input", output=None, status="run", failure=False):
        root = ET.Element("testsuite")
        case = ET.SubElement(root, "testcase", name=name, status=status)
        ET.SubElement(case, "system-out").text = output or "Totals: 4 passed, 0 failed, 0 skipped, 0 blacklisted\n"
        if failure:
            ET.SubElement(case, "failure")
        path = self.root / "results.xml"
        ET.ElementTree(root).write(path)
        return path

    def test_rejects_missing_failed_and_skipped_tests(self):
        ci.results(self.report(), ["test_hamlib_audio_input"])
        for kwargs in ({"name": "unexpected_test"}, {"status": "notrun"}, {"failure": True}):
            with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                ci.results(self.report(**kwargs), ["test_hamlib_audio_input"])
        with self.assertRaises(ValueError):
            ci.results(self.report(), ["test_hamlib_audio_input", "test_hamlib_audio_decode"])

    def test_rejects_internal_skips_and_incomplete_output(self):
        outputs = [
            "SKIP   : TestHamlibInput::loopback() Missing rigctld\nTotals: 4 passed, 0 failed, 1 skipped, 0 blacklisted\n",
            "Totals: 4 passed, 0 failed, 1 skipped, 0 blacklisted\n",
            "Totals: 0 passed, 0 failed, 0 skipped, 0 blacklisted\n",
            "Totals: 4 passed, 1 failed, 0 skipped, 0 blacklisted\n",
            "Totals: 4 passed, 0 failed, 0 skipped, 1 blacklisted\n",
            "Truncated output\n",
        ]
        for output in outputs:
            with self.subTest(output=output), self.assertRaises(ValueError):
                ci.results(self.report(output=output), ["test_hamlib_audio_input"])

    def test_requires_exact_configuration_stub_skip_in_its_own_suite(self):
        output = ("SKIP   : TestConfigurationRadio::unavailableHamlibAudioFallsBackToLocalDevices() "
                  "The selected Hamlib provides streaming\n"
                  "Totals: 10 passed, 0 failed, 1 skipped, 0 blacklisted\n")
        ci.results(self.report(name="test_configuration_radio", output=output), ["test_configuration_radio"])
        with self.assertRaises(ValueError):
            ci.results(self.report(output=output), ["test_hamlib_audio_input"])
        with self.assertRaises(ValueError):
            ci.results(self.report(name="test_configuration_radio", output=output.replace(
                "unavailableHamlibAudioFallsBackToLocalDevices", "someOtherCase")), ["test_configuration_radio"])

    def test_configuration_permission_skip_is_optional_and_specific(self):
        name = "test_configuration_radio"
        stub = ("SKIP   : TestConfigurationRadio::unavailableHamlibAudioFallsBackToLocalDevices() "
                "The selected Hamlib provides streaming\n")
        permission = ("SKIP   : TestConfigurationRadio::folderHistoryReportsUnreadableDirectories() "
                      "This account can still read directories without read permission.\n")
        totals = "Totals: 10 passed, 0 failed, 2 skipped, 0 blacklisted\n"
        ci.results(self.report(name=name, output=permission + stub + totals), [name])
        for invalid in (permission + totals.replace("2 skipped", "1 skipped"),
                        stub + permission.replace("This account", "Another account") + totals,
                        stub + permission * 2 + totals.replace("2 skipped", "3 skipped"),
                        stub + permission + totals.replace("2 skipped", "1 skipped")):
            with self.subTest(output=invalid), self.assertRaises(ValueError):
                ci.results(self.report(name=name, output=invalid), [name])

    def test_configuration_pulseaudio_device_skip_is_optional_and_specific(self):
        name = "test_configuration_radio"
        stub = ("SKIP   : TestConfigurationRadio::unavailableHamlibAudioFallsBackToLocalDevices() "
                "The selected Hamlib provides streaming\n")
        device = ("SKIP   : TestConfigurationRadio::pulseAudioNamesRoundTripThroughConfiguration() "
                  "Requires a PulseAudio device with distinct native ID and description.\n")
        totals = "Totals: 10 passed, 0 failed, 2 skipped, 0 blacklisted\n"
        ci.results(self.report(name=name, output=stub + device + totals), [name])
        for invalid, skip_count in (
            (device.replace("native ID", "ID"), 2),
            (device.replace("pulseAudioNamesRoundTripThroughConfiguration", "someOtherCase"), 2),
            (device * 2, 3),
        ):
            output = stub + invalid + totals.replace("2 skipped", f"{skip_count} skipped")
            with self.subTest(output=output), self.assertRaisesRegex(ValueError, "unexpected Qt skips"):
                ci.results(self.report(name=name, output=output), [name])
        with self.assertRaisesRegex(ValueError, "unexpected Qt skips"):
            ci.results(self.report(output=device + totals.replace("2 skipped", "1 skipped")),
                       ["test_hamlib_audio_input"])

    def test_rejects_router_hardware_skips(self):
        name = "test_audio_source_router"
        ci.results(self.report(name=name), [name])
        output = ("SKIP   : TestAudioSourceRouter::switching_back_restarts_the_sound_card() "
                  "no default input device on this host\n"
                  "Totals: 10 passed, 0 failed, 1 skipped, 0 blacklisted\n")
        with self.assertRaises(ValueError):
            ci.results(self.report(name=name, output=output), [name])

    def test_requires_defined_application_stream_symbols(self):
        symbols = "\n".join("0000000000000001 T rig_stream_" + operation
                            for operation in ("open", "read", "write", "drain", "close"))
        with patch.object(ci.subprocess, "check_output", return_value=symbols):
            ci.executable(Path("wsjtx"))
        for broken in (symbols.replace("T rig_stream_write", "U rig_stream_write"),
                       symbols.replace("rig_stream_close", "other_symbol")):
            with patch.object(ci.subprocess, "check_output", return_value=broken), self.assertRaises(ValueError):
                ci.executable(Path("wsjtx"))


class StreamingWorkflowCoverage(unittest.TestCase):
    expected = {
        "test_hamlib_stream_session", "test_hamlib_audio_input",
        "test_hamlib_audio_output", "test_hamlib_audio_decode",
        "test_configuration_radio", "test_audio_source_router",
        "test_sound_output_router", "test_hamlib_transceiver",
    }

    @classmethod
    def setUpClass(cls):
        cls.workflows = Path(__file__).resolve().parents[2] / "workflows"
        cls.workflow = (cls.workflows / "build-hamlib-streaming.yml").read_text()

    def step(self, name):
        match = re.search(r"^      - name: " + re.escape(name)
                          + r"\n(.*?)(?=^      - name: |\Z)",
                          self.workflow, re.M | re.S)
        self.assertIsNotNone(match, name)
        return match.group(1).replace("\\\n", " ")

    def test_build_run_and_result_guard_cover_exactly_the_required_suites(self):
        build = self.step("Build the application and Hamlib tests")
        targets = re.search(r"--target (.*?) -j", build, re.S)
        self.assertIsNotNone(targets)
        self.assertEqual(set(shlex.split(targets.group(1))), self.expected | {"wsjtx"})
        run = self.step("Run Hamlib and routing tests")
        self.assertIn('WSJTX_TEST_HAMLIB_INTEGRATION: "1"', run)
        selection = re.search(r"-R '\^\(([^']+)\)\$'", run)
        self.assertIsNotNone(selection)
        self.assertEqual(set(selection.group(1).split("|")), self.expected)
        guarded = re.search(r"verify-hamlib-streaming\.py results\s+\S+\s+(.*)", run, re.S)
        self.assertIsNotNone(guarded)
        self.assertEqual(set(shlex.split(guarded.group(1))), self.expected)
        for required in ("--no-tests=error", "--verbose", "--output-junit", "set -euo pipefail"):
            self.assertIn(required, run)

    def test_main_ci_calls_streaming_after_linux_when_selected(self):
        caller = (self.workflows / "ci.yml").read_text()
        job = re.search(r"^  hamlib-streaming:\n(.*?)(?=^  \S|\Z)", caller, re.M | re.S)
        self.assertIsNotNone(job)
        self.assertIn("needs: [prepare, linux]", job.group(1))
        self.assertIn("uses: ./.github/workflows/build-hamlib-streaming.yml", job.group(1))
        self.assertIn("if: needs.prepare.outputs.hamlib_streaming == 'true'", job.group(1))
        prepare = re.search(r"^  prepare:\n(.*?)(?=^  \S|\Z)", caller, re.M | re.S)
        self.assertIsNotNone(prepare)
        self.assertIn("hamlib_streaming: ${{ steps.streaming-scope.outputs.run }}", prepare.group(1))
        self.assertIn("run: .github/scripts/select-hamlib-streaming-ci.py", prepare.group(1))

    def test_image_verification_precedes_prepared_dependency_selection(self):
        self.assertLess(self.workflow.index("- name: Validate workflow inputs"),
                        self.workflow.index("- name: Verify Linux CI image"))
        self.assertLess(self.workflow.index("- name: Verify Linux CI image"),
                        self.workflow.index("- name: Prepare pinned streaming Hamlib"))
        prepare = self.step("Prepare pinned streaming Hamlib")
        self.assertIn("steps.image.outputs.hamlib_stream_prefix", prepare)
        self.assertIn("steps.image.outputs.hamlib_stream_commit", prepare)
        self.assertIn("build-hamlib-streaming-linux.sh", prepare)
        self.assertIn("temporary source-build fallback", prepare)
        self.assertIn('pkg-config --atleast-version=0.1.9 samplerate', prepare)
        self.assertNotIn("git -C", prepare)

    def test_streaming_configures_with_the_verified_qt6_toolchain(self):
        self.assertIn('WSJTX_BUILD_QT_MAJOR: "6"', self.workflow)
        cmake_path = self.step("Select the verified CMake for Qt 6")
        self.assertIn('steps.image.outputs.qt6_cmake_bin', cmake_path)
        self.assertIn('echo "$QT6_CMAKE_BIN" >> "$GITHUB_PATH"', cmake_path)
        configure = self.step("Configure direct Hamlib streaming")
        self.assertIn('-DWSJTX_QT_MAJOR="$WSJTX_BUILD_QT_MAJOR"', configure)
        self.assertIn('steps.image.outputs.qt_prefix', configure)


if __name__ == "__main__":
    unittest.main()
