#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Retry first-attempt develop runs blocked on the Linux image just promoted."""

import json
import os
import re
import subprocess
import time
from datetime import datetime, timedelta


WORKFLOWS = {
    "ci.yml": {"push"},
    "nightly-runtime-tests.yml": {"schedule", "workflow_dispatch"},
}
RESOLVER_STEP = "Resolve Linux CI image generation"
RESOLVER_LOG_START = " ##[group]Run .github/scripts/resolve-linux-ci-image-tag.py\n"


def api(path, *args):
    return subprocess.check_output(["gh", "api", *args, path], text=True)


def resolver_failed_for_image(log, image):
    _, _, resolver_log = log.partition(RESOLVER_LOG_START)
    resolver_log = re.split(r"^\S+ ##\[group\]", resolver_log, maxsplit=1, flags=re.MULTILINE)[0]
    error = f"RuntimeError: No promoted Linux CI image generation is available: {image} is missing."
    return any(line.partition(" ")[2].startswith(error) for line in resolver_log.splitlines())


def affected_runs(actions, start, end, image):
    # A run can already be queued when the refresh starts. The resolver step's
    # completion time, rather than the run's creation time, determines eligibility.
    since = (datetime.fromisoformat(start) - timedelta(days=1)).strftime("%Y-%m-%dT%H:%M:%SZ")
    for workflow, events in WORKFLOWS.items():
        pages = json.loads(api(
            f"{actions}/workflows/{workflow}/runs", "--method", "GET", "--paginate", "--slurp",
            "-f", "branch=develop", "-f", f"created={since}..{end}", "-f", "per_page=100",
        ))
        for page in pages:
            for run in page["workflow_runs"]:
                if (run["head_branch"] != "develop" or run["event"] not in events
                        or run["run_attempt"] != 1 or run["updated_at"] < start
                        or run["conclusion"] not in (None, "failure")):
                    continue
                path = f"{actions}/runs/{run['id']}"
                jobs = json.loads(api(f"{path}/attempts/1/jobs?per_page=100"))["jobs"]
                prepare = next((job for job in jobs if job["name"] == "prepare"), None)
                if not prepare or prepare["conclusion"] != "failure":
                    continue
                if not any(step["name"] == RESOLVER_STEP and step["conclusion"] == "failure"
                           and start <= step["completed_at"] <= end for step in prepare["steps"]):
                    continue
                log = api(f"{actions}/jobs/{prepare['id']}/logs", "--allow-escape-sequences")
                if resolver_failed_for_image(log, image):
                    yield path


def rerun(actions, promotion_run, end, image):
    start = json.loads(api(f"{actions}/runs/{promotion_run}"))["created_at"]
    pending = list(affected_runs(actions, start, end, image))
    # Nightly Tests may still be reporting its failure after prepare finishes.
    deadline = time.monotonic() + 360
    while pending:
        waiting = []
        for path in pending:
            run = json.loads(api(path))
            if run["run_attempt"] != 1:
                continue
            if run["status"] != "completed":
                waiting.append(path)
            elif run["conclusion"] == "failure":
                api(f"{path}/rerun", "--method", "POST")
                print(f"Requested a rerun of {path.rsplit('/', 1)[1]} after promotion of {image}.")
        if waiting and time.monotonic() >= deadline:
            raise RuntimeError("Workflow runs still reporting failure: " + ", ".join(waiting))
        pending = waiting
        if pending:
            time.sleep(5)


if __name__ == "__main__":
    rerun(f"repos/{os.environ['GITHUB_REPOSITORY']}/actions", os.environ["GITHUB_RUN_ID"],
          os.environ["PROMOTED_AT"], os.environ["PROMOTED_IMAGE"])
