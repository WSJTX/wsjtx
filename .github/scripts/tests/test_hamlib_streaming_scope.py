#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Hamlib streaming CI path and opt-in policy."""

import importlib.util
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
from unittest import mock


ROOT = Path(__file__).resolve().parents[3]
SCRIPT = ROOT / ".github/scripts/select-hamlib-streaming-ci.py"
SPEC = importlib.util.spec_from_file_location("select_hamlib_streaming_ci", SCRIPT)
MODULE = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = MODULE
SPEC.loader.exec_module(MODULE)


class PolicyTests(unittest.TestCase):
    def test_manual_full_ci_and_dedicated_label_run_streaming(self):
        cases = (
            ("workflow_dispatch", "", "", False),
            ("pull_request", "labeled", "full-ci", True),
            ("pull_request", "labeled", "hamlib-streaming", False),
            ("pull_request", "labeled", "HAMLIB-STREAMING", False),
        )
        for event, action, label, full_ci in cases:
            with self.subTest(event=event, label=label):
                run, _ = MODULE.decide(event, action, label, full_ci, [])
                self.assertTrue(run)

    def test_streaming_owned_paths_run_automatically(self):
        paths = (
            "Audio/HamlibAudioInput.cpp",
            "Transceiver/HamlibTransceiver.cpp",
            "Configuration.ui",
            "CMake/Dependencies.cmake",
            "tests/unit/audio/test_hamlib_audio_input.cpp",
            "tests/unit/common/test_hamlib_transceiver.cpp",
            ".github/scripts/hamlib-streaming-config.sh",
            ".github/scripts/build-hamlib-streaming-linux.sh",
            ".github/workflows/build-hamlib-streaming.yml",
        )
        for path in paths:
            with self.subTest(path=path):
                run, reason = MODULE.decide("pull_request", "synchronize", "", False, [path])
                self.assertTrue(run)
                self.assertIn(path, reason)

    def test_unrelated_code_and_documentation_skip_streaming(self):
        for path in ("doc/user_guide/en/system-requirements.adoc", "lib/ft8/ft8b.f90",
                     "Network/MessageClient.cpp", "tests/unit/decoded/test_decoded_message.cpp"):
            with self.subTest(path=path):
                run, _ = MODULE.decide("pull_request", "synchronize", "", False, [path])
                self.assertFalse(run)

    def test_unknown_changes_run_conservatively(self):
        run, reason = MODULE.decide("push", "", "", False, None)
        self.assertTrue(run)
        self.assertIn("could not be determined", reason)


class GitTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        subprocess.run(["git", "init", "-q", str(self.root)], check=True)
        subprocess.run(["git", "-C", str(self.root), "config", "user.name", "CI Test"], check=True)
        subprocess.run(["git", "-C", str(self.root), "config", "user.email", "ci@example.invalid"], check=True)
        (self.root / "doc.txt").write_text("before\n")
        subprocess.run(["git", "-C", str(self.root), "add", "doc.txt"], check=True)
        subprocess.run(["git", "-C", str(self.root), "commit", "-qm", "base"], check=True)
        self.base = subprocess.check_output(
            ["git", "-C", str(self.root), "rev-parse", "HEAD"], text=True).strip()
        (self.root / "Audio").mkdir()
        (self.root / "Audio/HamlibAudioInput.cpp").write_text("changed\n")
        subprocess.run(["git", "-C", str(self.root), "add", "Audio/HamlibAudioInput.cpp"], check=True)
        subprocess.run(["git", "-C", str(self.root), "commit", "-qm", "change"], check=True)
        self.head = subprocess.check_output(
            ["git", "-C", str(self.root), "rev-parse", "HEAD"], text=True).strip()

    def test_reads_changed_paths_from_the_requested_commits(self):
        self.assertEqual(MODULE.changed_files(self.root, self.base, self.head),
                         ["Audio/HamlibAudioInput.cpp"])

    def test_invalid_or_missing_commits_fail_open(self):
        self.assertIsNone(MODULE.changed_files(self.root, "0" * 40, self.head))
        missing = "f" * 40
        with mock.patch.object(MODULE, "ensure_commit", return_value=False):
            self.assertIsNone(MODULE.changed_files(self.root, missing, self.head))


class MainTests(unittest.TestCase):
    def test_writes_the_decision_to_github_output(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "output"
            environment = {
                "EVENT_NAME": "pull_request",
                "EVENT_ACTION": "labeled",
                "EVENT_LABEL": "hamlib-streaming",
                "FULL_CI": "false",
                "GITHUB_OUTPUT": str(output),
            }
            with mock.patch.dict(os.environ, environment, clear=True):
                self.assertEqual(MODULE.main(), 0)
            values = dict(line.split("=", 1) for line in output.read_text().splitlines())
            self.assertEqual(values["run"], "true")
            self.assertIn("label", values["reason"])


class ScheduledWorkflowTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.workflow = (ROOT / ".github/workflows/nightly-hamlib-streaming.yml").read_text()

    def job(self, name):
        start = self.workflow.index(f"\n  {name}:\n") + 1
        following = re.search(r"\n  [A-Za-z0-9_-]+:\n", self.workflow[start:])
        return self.workflow[start:start + following.start() + 1] if following else self.workflow[start:]

    def test_schedule_is_separate_from_the_beta_gating_nightly(self):
        self.assertIn('    - cron: "23 8 * * *"\n', self.workflow)
        self.assertIn("  workflow_dispatch:\n", self.workflow)
        self.assertIn("SCHEDULED_WORKFLOW: nightly-hamlib-streaming.yml", self.job("prepare"))
        runtime = (ROOT / ".github/workflows/nightly-runtime-tests.yml").read_text()
        self.assertNotIn("build-hamlib-streaming.yml", runtime)

    def test_schedule_runs_only_the_linux_streaming_workflow(self):
        streaming = self.job("streaming")
        self.assertIn("if: needs.prepare.outputs.run_tests == 'true'", streaming)
        self.assertIn("uses: ./.github/workflows/build-hamlib-streaming.yml", streaming)
        self.assertNotIn("build-windows.yml", self.workflow)
        self.assertNotIn("build-macos.yml", self.workflow)

    def test_scheduled_failures_are_reported_without_gating_betas(self):
        report = self.job("report-failure")
        self.assertIn("if: failure() && github.event_name == 'schedule'", report)
        self.assertIn('title="Scheduled Hamlib streaming tests failed on develop"', report)


if __name__ == "__main__":
    unittest.main()
