# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the Linux build reports with runner files and CTest JUnit data."""

import contextlib
import io
import os
from pathlib import Path
import re
import runpy
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch


SCRIPTS = Path(__file__).resolve().parents[1]
TIMING = runpy.run_path(str(SCRIPTS / "report-linux-build.py"))


class LinuxBuildSummaryTests(unittest.TestCase):
    def test_budget_matches_both_native_jobs(self):
        workflow = (SCRIPTS.parent / "workflows/build-linux.yml").read_text()
        for arch in ("x86_64", "aarch64"):
            job = workflow.split(f"\n  build-{arch}:\n")[1].split("\n  build-", 1)[0]
            minutes = re.search(r"^    timeout-minutes: (\d+)$", job, re.M)
            self.assertEqual(int(minutes[1]), TIMING["JOB_MINUTES"])
            self.assertIn("LINUX_JOB_START=", job)

    def test_checkpoints_report_cacheable_calls_and_warn_once_above_threshold(self):
        stats = ("direct_cache_hit\t5\npreprocessed_cache_hit\t2\ncache_miss\t3\n"
                 "direct_cache_miss\t5\nlocal_storage_hit\t9\n")
        with tempfile.TemporaryDirectory() as directory:
            summary = Path(directory) / "summary"
            env = Path(directory) / "env"
            variables = dict(GITHUB_STEP_SUMMARY=str(summary), GITHUB_ENV=str(env),
                             LINUX_JOB_START="100", LINUX_COMPILE_START="160",
                             LINUX_TEST_START="280")
            log = io.StringIO()
            with patch.dict(os.environ, variables, clear=True), contextlib.redirect_stdout(log):
                with patch("subprocess.check_output", return_value=stats):
                    TIMING["report"]("compile", 280)
                self.assertIn("2m 00s", summary.read_text())
                self.assertIn("7/10 (70.0%)", summary.read_text())
                threshold = 100 + 153 * 60
                TIMING["report"]("test", threshold)
                self.assertNotIn("::warning::", log.getvalue())
                TIMING["report"]("package", threshold + 1)
                self.assertNotIn("Packaging", summary.read_text())
                os.environ["LINUX_PACKAGE_START"] = str(threshold)
                TIMING["report"]("package", threshold + 65)
                self.assertIn("1m 05s", summary.read_text())
                os.environ.update(line.split("=", 1) for line in env.read_text().splitlines())
                TIMING["report"]("job", threshold + 70)
                self.assertEqual(log.getvalue().count("::warning::"), 1)
                self.assertIn("154m 10s of 180 min", summary.read_text())

    def test_slowest_ten_preserve_the_complete_report_and_skip_unmeasured_cases(self):
        with tempfile.TemporaryDirectory() as directory:
            xml = Path(directory) / "ctest-results.xml"
            xml.write_text('<testsuite tests="14" skipped="1">\n' +
                           "".join(f'<testcase name="case{i}" time="{i}"/>\n' for i in range(12)) +
                           '<testcase name="ignored" time="99"><skipped/></testcase>\n'
                           '<testcase name="invalid" time="inf"/></testsuite>')
            command = [sys.executable, str(SCRIPTS / "publish-ctest-summary.py"), "Linux"]
            normal = subprocess.check_output(command + [str(xml)], text=True)
            ranked = subprocess.check_output(command + ["--slowest"], cwd=directory, text=True)
            before, after = ranked.split("### All tests\n\n")
            self.assertEqual(re.findall(r"\| `(.*?)` \|", before),
                             [f"case{i}" for i in range(11, 1, -1)])
            self.assertEqual(normal, before.split("### Slowest tests")[0] + after)
