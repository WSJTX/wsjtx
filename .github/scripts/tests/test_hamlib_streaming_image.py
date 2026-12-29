#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepared Hamlib streaming dependency image contract."""

from pathlib import Path
import re
import subprocess
import unittest


ROOT = Path(__file__).resolve().parents[3]
SCRIPTS = ROOT / ".github/scripts"
DOCKERFILE = (ROOT / ".github/images/linux-ci/Dockerfile.jammy").read_text()
WORKFLOW = (ROOT / ".github/workflows/build-hamlib-streaming.yml").read_text()
VERIFIER = (SCRIPTS / "verify-linux-ci-image.sh").read_text()
MANIFEST = (ROOT / ".github/images/linux-ci/write-manifest.sh").read_text()


class StreamingImageTests(unittest.TestCase):
    def image_inputs(self, profile):
        result = subprocess.run(
            ["bash", "-c", 'source "$1"; linux_ci_image_inputs "$2"', "bash",
             str(SCRIPTS / "linux-ci-image-inputs.sh"), profile],
            cwd=ROOT, capture_output=True, text=True, check=True)
        return set(result.stdout.splitlines())

    def test_pin_is_a_fixed_fork_commit_and_prefix(self):
        config = (SCRIPTS / "hamlib-streaming-config.sh").read_text()
        self.assertIn("HAMLIB_STREAM_REPOSITORY=https://github.com/dchristle/Hamlib.git", config)
        commit = re.search(r"^HAMLIB_STREAM_COMMIT=([0-9a-f]+)$", config, re.MULTILINE)
        self.assertIsNotNone(commit)
        self.assertEqual(len(commit.group(1)), 40)
        self.assertIn("HAMLIB_STREAM_PREFIX=/opt/wsjtx/hamlib-stream", config)

    def test_only_the_jammy_recipe_tracks_the_prepared_dependency(self):
        required = {
            ".github/scripts/build-hamlib-streaming-linux.sh",
            ".github/scripts/hamlib-streaming-config.sh",
            ".github/scripts/verify-hamlib-streaming.py",
        }
        self.assertTrue(required <= self.image_inputs("normal-jammy"))
        for profile in ("normal-noble", "normal-bookworm", "tsan-noble"):
            with self.subTest(profile=profile):
                self.assertTrue(required.isdisjoint(self.image_inputs(profile)))

    def test_image_installs_resampling_and_builds_before_writing_its_manifest(self):
        for package in ("libsamplerate0-dev", "libopus-dev"):
            self.assertIn(package, DOCKERFILE)
            self.assertIn(package, WORKFLOW)
        build = "/usr/local/share/wsjtx-ci/build-hamlib-streaming-linux.sh"
        manifest = "/usr/local/bin/write-wsjtx-ci-manifest"
        self.assertIn(build, DOCKERFILE)
        self.assertLess(DOCKERFILE.index(build), DOCKERFILE.rindex(manifest))

    def test_manifest_and_verifier_bind_the_image_to_the_streaming_commit(self):
        self.assertIn("printf 'hamlib_stream_commit=%s", MANIFEST)
        self.assertIn('"$HAMLIB_STREAM_COMMIT"', MANIFEST)
        self.assertIn('require_equal hamlib_stream_commit "$HAMLIB_STREAM_COMMIT"', VERIFIER)
        self.assertIn("verify-hamlib-streaming.py\" installed-dependency", VERIFIER)
        self.assertIn('"$HAMLIB_STREAM_PREFIX" "$HAMLIB_STREAM_COMMIT"', VERIFIER)
        self.assertIn("hamlib_stream_prefix=%s", VERIFIER)

    def test_consumer_prefers_the_image_and_keeps_a_rollout_fallback(self):
        self.assertIn("steps.image.outputs.hamlib_stream_prefix", WORKFLOW)
        self.assertIn("steps.image.outputs.hamlib_stream_commit", WORKFLOW)
        self.assertIn("prepared GHCR image", WORKFLOW)
        self.assertIn("temporary source-build fallback", WORKFLOW)
        self.assertNotIn("remote add origin https://github.com/dchristle/Hamlib.git", WORKFLOW)


if __name__ == "__main__":
    unittest.main()
