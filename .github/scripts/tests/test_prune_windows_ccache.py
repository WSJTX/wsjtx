#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later

import contextlib
import importlib.util
import io
import json
import re
import subprocess
import sys
import tempfile
import textwrap
import unittest
import urllib.error
import urllib.parse
from datetime import datetime, timedelta, timezone
from pathlib import Path
from unittest import mock


SCRIPT = Path(__file__).parents[1] / "prune_windows_ccache.py"
SPEC = importlib.util.spec_from_file_location("prune_windows_ccache", SCRIPT)
MODULE = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = MODULE
SPEC.loader.exec_module(MODULE)

REPOSITORY_ROOT = Path(__file__).resolve().parents[3]
DEVELOP = "refs/heads/develop"
NOW = datetime(2026, 12, 30, 20, 0, tzinfo=timezone.utc)


def sha(number):
    return f"{number:040x}"


def key(configuration, number, refresh=""):
    return f"ccache-windows-{configuration}-{sha(number)}{refresh}"


def cache(cache_id, cache_key, age_hours, size=350_000_000, ref=DEVELOP, version="0" * 64):
    return MODULE.Cache(
        id=cache_id,
        key=cache_key,
        version=version,
        ref=ref,
        size_in_bytes=size,
        created_at=NOW - timedelta(hours=age_hours),
    )


def raw(entry):
    return {
        "id": entry.id,
        "ref": entry.ref,
        "key": entry.key,
        "version": entry.version,
        "last_accessed_at": entry.created_at.isoformat().replace("+00:00", "Z"),
        "created_at": entry.created_at.isoformat().replace("+00:00", "Z"),
        "size_in_bytes": entry.size_in_bytes,
    }


def plan(caches, ref=DEVELOP):
    return {item.cache.id: item for item in MODULE.plan_prune(caches, ref)}


class GroupingTests(unittest.TestCase):
    def test_configurations_stay_distinct_and_match_build_windows_key(self):
        workflow = (REPOSITORY_ROOT / ".github/workflows/build-windows.yml").read_text(encoding="utf-8")
        match = re.search(
            r"^\s+key: (ccache-windows-[^\n]+)\$\{\{ github\.sha \}\}\$\{\{ steps\.ccache-key\.outputs\.suffix \}\}$",
            workflow,
            re.MULTILINE,
        )
        self.assertIsNotNone(match, "build-windows.yml must declare a SHA-keyed ccache-windows-* cache")
        prefix = match.group(1).removesuffix("-")
        live_key = f"{prefix}-{sha(1)}"
        self.assertEqual(MODULE.cache_group(live_key), prefix)

        keys = (
            key("ucrt64-x86_64-gcc-qt6", 1),
            key("ucrt64-x86_64-gcc-qt5", 1),
            key("ucrt64-arm64-gcc-qt6", 1),
        )
        groups = [MODULE.cache_group(item) for item in keys]
        self.assertNotIn(None, groups)
        self.assertEqual(len(set(groups)), len(keys))

    def test_refresh_keys_join_the_configuration_they_refresh(self):
        base = MODULE.cache_group(key("ucrt64-x86_64-gcc-qt6", 1))
        refreshed = MODULE.cache_group(
            key("ucrt64-x86_64-gcc-qt6", 1, refresh="-refresh-19876543210-2")
        )
        self.assertEqual(base, refreshed)
        decisions = plan([
            cache(1, key("ucrt64-x86_64-gcc-qt6", 1), 5),
            cache(2, key("ucrt64-x86_64-gcc-qt6", 1, refresh="-refresh-19876543210-2"), 1),
        ])
        self.assertTrue(decisions[1].delete)
        self.assertFalse(decisions[2].delete)

    def test_unparseable_keys_are_kept(self):
        oddities = [
            "ccache-windows-ucrt64-x86_64-gcc-qt6-notasha",
            f"ccache-windows-ucrt64-x86_64-gcc-qt6-{sha(1)[:39]}",
            f"ccache-windows-ucrt64-x86_64-gcc-qt6-{sha(1).upper()}A",
            f"ccache-windows-{sha(1)}",
            f"ccache-linux-x86_64-gcc13-v2-build-1-1-{sha(1)}",
            f"ccache-windows-ucrt64-x86_64-gcc-qt6-{sha(1)}-refresh-1",
        ]
        caches = [cache(index + 1, item, 100 + index) for index, item in enumerate(oddities)]
        caches.append(cache(99, key("ucrt64-x86_64-gcc-qt6", 2), 1))
        decisions = plan(caches)
        for index, item in enumerate(oddities):
            with self.subTest(key=item):
                self.assertIsNone(MODULE.cache_group(item))
                self.assertFalse(decisions[index + 1].delete)
                self.assertEqual(decisions[index + 1].reason, "unparseable-key")

    def test_other_refs_are_never_deleted(self):
        decisions = plan([
            cache(1, key("ucrt64-x86_64-gcc-qt6", 1), 10, ref="refs/heads/release/3.3"),
            cache(2, key("ucrt64-x86_64-gcc-qt6", 2), 9, ref="refs/heads/release/3.3"),
            cache(3, key("ucrt64-x86_64-gcc-qt6", 3), 1),
        ])
        self.assertEqual(decisions[1].reason, "other-ref")
        self.assertEqual(decisions[2].reason, "other-ref")
        self.assertFalse(decisions[1].delete or decisions[2].delete or decisions[3].delete)


class KeepNewestTests(unittest.TestCase):
    def test_newest_created_entry_of_each_group_is_kept_and_older_ones_deleted(self):
        caches = [
            cache(11, key("ucrt64-x86_64-gcc-qt6", 2), 20),
            cache(12, key("ucrt64-x86_64-gcc-qt6", 3), 1),
            cache(13, key("ucrt64-x86_64-gcc-qt6", 1), 40),
            cache(21, key("ucrt64-x86_64-gcc-qt5", 1), 60),
            cache(22, key("ucrt64-x86_64-gcc-qt5", 2), 30),
        ]
        decisions = plan(caches)
        self.assertEqual(
            {cache_id for cache_id, item in decisions.items() if not item.delete},
            {12, 22},
        )
        self.assertEqual(
            {cache_id for cache_id, item in decisions.items() if item.delete},
            {11, 13, 21},
        )
        self.assertEqual(decisions[12].reason, "newest-in-group")
        self.assertEqual(decisions[13].reason, "superseded")

    def test_equal_timestamps_use_id_as_tiebreaker(self):
        decisions = plan([
            cache(1, key("ucrt64-x86_64-gcc-qt6", 1), 5),
            cache(2, key("ucrt64-x86_64-gcc-qt6", 2), 5),
        ])
        self.assertTrue(decisions[1].delete)
        self.assertFalse(decisions[2].delete)

    def test_malformed_cache_entry_fails_closed(self):
        valid = raw(cache(1, key("ucrt64-x86_64-gcc-qt6", 1), 1))
        for field, value in (
            ("id", "1"),
            ("ref", None),
            ("version", None),
            ("version", ""),
            ("size_in_bytes", -1),
            ("created_at", "2026-12-30T00:00:00"),
        ):
            with self.subTest(field=field, value=value), self.assertRaises(ValueError):
                MODULE.parse_cache({**valid, field: value})


class Response(io.BytesIO):
    def __init__(self, status, body=b""):
        super().__init__(body)
        self.status = status


class FakeApi:
    def __init__(self, caches, page_size=100, delete_status=None, list_status=None):
        self.caches = list(caches)
        self.page_size = page_size
        self.delete_status = delete_status or {}
        self.list_status = list_status
        self.requests = []
        self.deleted = []

    def __call__(self, request, timeout):
        url = urllib.parse.urlsplit(request.full_url)
        method = request.get_method()
        self.requests.append((method, url.path, urllib.parse.parse_qs(url.query)))
        if method == "GET":
            if self.list_status:
                raise urllib.error.HTTPError(request.full_url, self.list_status, "error", {}, None)
            page = int(urllib.parse.parse_qs(url.query)["page"][0])
            chunk = self.caches[(page - 1) * self.page_size:page * self.page_size]
            body = {"total_count": len(self.caches), "actions_caches": [raw(item) for item in chunk]}
            return Response(200, json.dumps(body).encode())
        cache_id = int(url.path.rsplit("/", 1)[1])
        status = self.delete_status.get(cache_id, 204)
        if status >= 400:
            raise urllib.error.HTTPError(request.full_url, status, "error", {}, None)
        self.deleted.append(cache_id)
        return Response(status)


def client(api):
    return MODULE.GitHubCachesClient("token", opener=api)


def run_prune(api, apply=False, max_deletions=20, summary=None):
    output = io.StringIO()
    with contextlib.redirect_stdout(output):
        status = MODULE.prune(
            client(api), "WSJTX/wsjtx-internal", DEVELOP, apply, max_deletions, summary
        )
    return status, output.getvalue()


def three_superseded():
    return [
        cache(1, key("ucrt64-x86_64-gcc-qt6", 4), 1),
        cache(2, key("ucrt64-x86_64-gcc-qt6", 3), 2),
        cache(3, key("ucrt64-x86_64-gcc-qt6", 2), 3),
        cache(4, key("ucrt64-x86_64-gcc-qt6", 1), 4),
    ]


class ClientAndPruneTests(unittest.TestCase):
    def test_listing_is_paginated_and_filtered_to_windows_ccache_on_the_ref(self):
        caches = [cache(index, key("ucrt64-x86_64-gcc-qt6", index), index) for index in range(1, 121)]
        api = FakeApi(caches)
        listed = client(api).list_caches("WSJTX/wsjtx-internal", DEVELOP)
        self.assertEqual([item.id for item in listed], list(range(1, 121)))
        self.assertEqual(len(api.requests), 2)
        for page, (method, path, query) in enumerate(api.requests, start=1):
            self.assertEqual(method, "GET")
            self.assertEqual(path, "/repos/WSJTX/wsjtx-internal/actions/caches")
            self.assertEqual(query["ref"], [DEVELOP])
            self.assertEqual(query["key"], ["ccache-windows-"])
            self.assertEqual(query["page"], [str(page)])

    def test_apply_keeps_newest_cache_in_each_archive_version(self):
        api = FakeApi([
            cache(1, key("ucrt64-x86_64-gcc-qt6", 1), 1, version="a" * 64),
            cache(2, key("ucrt64-x86_64-gcc-qt6", 2), 2, version="b" * 64),
            cache(3, key("ucrt64-x86_64-gcc-qt6", 3), 3, version="b" * 64),
        ])
        status, _ = run_prune(api, apply=True)
        self.assertEqual(status, 0)
        self.assertEqual(api.deleted, [3])

    def test_apply_keeps_cache_repeated_across_pages(self):
        newest = cache(1, key("ucrt64-x86_64-gcc-qt6", 1), 1)
        only = cache(2, key("ucrt64-x86_64-gcc-qt5", 1), 2)
        older = cache(3, key("ucrt64-x86_64-gcc-qt6", 2), 3)
        api = FakeApi([newest, only, only, older], page_size=2)
        with mock.patch.object(MODULE, "PER_PAGE", 2):
            status, _ = run_prune(api, apply=True)
        self.assertEqual(status, 0)
        self.assertEqual(api.deleted, [3])

    def test_dry_run_never_deletes(self):
        api = FakeApi(three_superseded())
        status, output = run_prune(api)
        self.assertEqual(status, 0)
        self.assertEqual(api.deleted, [])
        self.assertIn("planned=3 ", output)
        self.assertIn("apply=false", output)

    def test_apply_deletes_superseded_and_tolerates_404(self):
        api = FakeApi(three_superseded(), delete_status={3: 404})
        with tempfile.TemporaryDirectory() as directory:
            summary = Path(directory) / "summary.md"
            status, output = run_prune(api, apply=True, summary=str(summary))
            text = summary.read_text()
        self.assertEqual(status, 0)
        self.assertEqual(sorted(api.deleted), [2, 4])
        self.assertIn("deleted=2 already_gone=1", output)
        self.assertIn("### Windows ccache pruning", text)
        self.assertIn("| already gone | superseded |", text)

    def test_summary_is_written_when_a_delete_fails(self):
        api = FakeApi(three_superseded(), delete_status={3: 500})
        with tempfile.TemporaryDirectory() as directory:
            summary = Path(directory) / "summary.md"
            with self.assertRaises(RuntimeError):
                run_prune(api, apply=True, summary=str(summary))
            text = summary.read_text()
        self.assertEqual(api.deleted, [2])
        self.assertIn("| deleted | superseded |", text)
        self.assertIn("| failed | superseded |", text)
        self.assertIn("| not attempted | superseded |", text)

    def test_max_deletions_guard_refuses_all(self):
        api = FakeApi(three_superseded())
        status, output = run_prune(api, apply=True, max_deletions=2)
        self.assertEqual(status, 1)
        self.assertEqual(api.deleted, [])
        self.assertIn("::error::planned 3 deletions exceeds --max-deletions 2", output)

    def test_main_rejects_bad_arguments(self):
        for argv in (
            ["--repository", "WSJTX/wsjtx-internal/x", "--ref", DEVELOP],
            ["--repository", "WSJTX/wsjtx-internal", "--ref", "develop"],
            ["--repository", "WSJTX/wsjtx-internal", "--ref", DEVELOP, "--max-deletions", "-1"],
        ):
            with self.subTest(argv=argv), contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(MODULE.main(argv), 2)

    def test_warmer_prunes_develop_windows_ccache_after_windows_warmer(self):
        warm = (REPOSITORY_ROOT / ".github/workflows/warm-dependency-caches.yml").read_text()
        parts = re.split(r"^  ([a-z][a-z0-9_-]*):\n", warm.split("\njobs:\n", 1)[1], flags=re.MULTILINE)
        jobs = dict(zip(parts[1::2], parts[2::2]))
        detect = jobs["detect"]
        self.assertIn("is_develop: ${{ steps.detect.outputs.is_develop }}", detect)
        self.assertIn('if [ "${GITHUB_REF:-}" = "refs/heads/develop" ]; then', detect)
        prune = jobs["prune-windows-ccache"]
        needs = set(re.findall(r"^      - ([a-z0-9_-]+)$", prune.split("    if:", 1)[0], re.MULTILINE))
        self.assertEqual(needs, {"detect", "warm-windows-ccache"})
        self.assertIn("always() && !cancelled() &&", prune)
        self.assertIn("needs.detect.outputs.is_develop == 'true' &&", prune)
        self.assertIn("needs.detect.outputs.windows == 'true'", prune)
        self.assertIn("    timeout-minutes: 5\n", prune)
        self.assertIn("    continue-on-error: true\n", prune)
        self.assertIn("    permissions:\n      actions: write\n      contents: read\n", prune)
        self.assertIn("      - id: checkout\n        uses: actions/checkout@v7\n", prune)
        self.assertIn("        timeout-minutes: 2\n", prune)
        self.assertRegex(
            prune,
            r"python3 \.github/scripts/prune_windows_ccache\.py\s+"
            r"--repository \$\{\{ github\.repository \}\}\s+"
            r"--ref refs/heads/develop\s+"
            r"--apply\b",
        )
        self.assertIn(
            "prune_outcome: ${{ steps.checkout.outcome == 'failure' && 'failure' || steps.prune.outcome }}",
            prune,
        )
        self.assertIn("      - id: prune\n        name: Prune superseded Windows ccache entries", prune)
        self.assertIn("      - prune-windows-ccache\n", jobs["summary"])

        summary_script = textwrap.dedent(jobs["summary"].split("<<'PY' >> \"$GITHUB_STEP_SUMMARY\"\n", 1)[1])
        summary_script = summary_script.rsplit("\nPY", 1)[0]
        for job, expected in (
            ({"result": "success", "outputs": {"prune_outcome": "failure"}}, "failure"),
            ({"result": "skipped", "outputs": {}}, "skipped"),
        ):
            with self.subTest(job=job):
                summary = subprocess.run(
                    [sys.executable, "-c", summary_script],
                    env={"JOBS": json.dumps({"prune-windows-ccache": job})},
                    capture_output=True,
                    text=True,
                    check=True,
                )
                self.assertIn(f"| prune-windows-ccache | {expected} |", summary.stdout)


if __name__ == "__main__":
    unittest.main()
