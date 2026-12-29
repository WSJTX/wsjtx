#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Select direct Hamlib streaming coverage for the main CI workflow."""

from __future__ import annotations

import fnmatch
import os
from pathlib import Path
import re
import subprocess
import sys


STREAMING_PATHS = (
    "Audio/**",
    "Transceiver/**",
    "Configuration.cpp",
    "Configuration.hpp",
    "Configuration.ui",
    "widgets/mainwindow.cpp",
    "CMakeLists.txt",
    "CMake/Dependencies.cmake",
    "CMake/Sources.cmake",
    "wsjtx_config.h.in",
    "tests/unit/audio/**",
    "tests/unit/common/test_configuration_radio.cpp",
    "tests/unit/common/test_hamlib_transceiver.cpp",
    ".github/workflows/ci.yml",
    ".github/workflows/build-hamlib-streaming.yml",
    ".github/workflows/nightly-hamlib-streaming.yml",
    ".github/scripts/select-hamlib-streaming-ci.py",
    ".github/scripts/hamlib-streaming-config.sh",
    ".github/scripts/build-hamlib-streaming-linux.sh",
    ".github/scripts/verify-hamlib-streaming.py",
    ".github/scripts/tests/test_hamlib_streaming_ci.py",
    ".github/scripts/tests/test_hamlib_streaming_scope.py",
)


def affected_path(path: str) -> bool:
    return any(fnmatch.fnmatchcase(path, pattern) for pattern in STREAMING_PATHS)


def decide(event_name: str, event_action: str, event_label: str,
           full_ci: bool, changed_files: list[str] | None) -> tuple[bool, str]:
    if event_name == "workflow_dispatch":
        return True, "manual CI runs include Hamlib streaming"
    if full_ci:
        return True, "full CI includes Hamlib streaming"
    if event_name == "pull_request" and event_action == "labeled" \
            and event_label.lower() == "hamlib-streaming":
        return True, "the hamlib-streaming label requested coverage"
    if changed_files is None:
        return True, "the changed paths could not be determined safely"
    matches = sorted(path for path in changed_files if affected_path(path))
    if matches:
        return True, f"streaming-owned paths changed: {', '.join(matches)}"
    return False, "no streaming-owned paths changed"


def valid_sha(value: str) -> bool:
    return bool(re.fullmatch(r"[0-9a-fA-F]{40}", value)) and set(value) != {"0"}


def ensure_commit(workspace: Path, sha: str) -> bool:
    exists = subprocess.run(
        ["git", "cat-file", "-e", f"{sha}^{{commit}}"], cwd=workspace,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)
    if exists.returncode == 0:
        return True
    fetched = subprocess.run(
        ["git", "fetch", "--no-tags", "--depth=1", "origin", sha], cwd=workspace,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)
    if fetched.returncode != 0:
        return False
    return subprocess.run(
        ["git", "cat-file", "-e", f"{sha}^{{commit}}"], cwd=workspace,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False).returncode == 0


def changed_files(workspace: Path, base_sha: str, head_sha: str) -> list[str] | None:
    if not valid_sha(base_sha) or not valid_sha(head_sha):
        return None
    if not ensure_commit(workspace, base_sha) or not ensure_commit(workspace, head_sha):
        return None
    result = subprocess.run(
        ["git", "diff", "--name-only", base_sha, head_sha], cwd=workspace,
        capture_output=True, text=True, check=False)
    if result.returncode != 0:
        return None
    return [line for line in result.stdout.splitlines() if line]


def write_output(run: bool, reason: str) -> None:
    output = os.environ.get("GITHUB_OUTPUT")
    if output:
        with open(output, "a", encoding="utf-8") as stream:
            stream.write(f"run={'true' if run else 'false'}\n")
            stream.write(f"reason={reason}\n")
    print(f"{'Running' if run else 'Skipping'} Hamlib streaming: {reason}")


def main() -> int:
    event_name = os.environ.get("EVENT_NAME", "")
    event_action = os.environ.get("EVENT_ACTION", "")
    event_label = os.environ.get("EVENT_LABEL", "")
    full_ci = os.environ.get("FULL_CI", "false").lower() == "true"

    requested, reason = decide(event_name, event_action, event_label, full_ci, [])
    if requested:
        write_output(requested, reason)
        return 0

    workspace = Path(os.environ.get("GITHUB_WORKSPACE", ".")).resolve()
    paths = changed_files(workspace, os.environ.get("BASE_SHA", ""),
                          os.environ.get("HEAD_SHA", ""))
    requested, reason = decide(event_name, event_action, event_label, full_ci, paths)
    write_output(requested, reason)
    return 0


if __name__ == "__main__":
    sys.exit(main())
