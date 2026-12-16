#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Report native Linux build checkpoints, including partial runs."""

import os
import subprocess
import sys
import time


JOB_MINUTES = 180
PHASES = {"compile": "Compilation", "test": "CTest",
          "package": "Packaging, validation and uploads", "job": "Total since first step"}


def duration(seconds):
    minutes, seconds = divmod(seconds, 60)
    return f"{minutes}m {seconds:02d}s"


def cache_rate():
    if os.environ.get("CCACHE_RECACHE") == "1":
        return "forced recompilation"
    try:
        output = subprocess.check_output(["ccache", "--print-stats"], text=True, timeout=10)
        stats = dict(line.split() for line in output.splitlines())
        hits = int(stats["direct_cache_hit"]) + int(stats["preprocessed_cache_hit"])
        calls = hits + int(stats["cache_miss"])
    except (OSError, subprocess.SubprocessError, KeyError, ValueError):
        return "unavailable"
    return f"{hits}/{calls} ({hits / calls:.1%})" if calls else "no cacheable calls"


def report(phase, now):
    start = os.environ.get(f"LINUX_{phase.upper()}_START")
    if not start:
        return
    elapsed = now - int(os.environ["LINUX_JOB_START"])
    used = elapsed / (JOB_MINUTES * 60)
    budget = f"{duration(elapsed)} of {JOB_MINUTES} min ({used:.1%})"
    line = f"**{PHASES[phase]}** "
    if phase == "job":
        line += budget
    else:
        line += duration(now - int(start))
        if phase == "compile":
            line += f" · **ccache hits** {cache_rate()}"
        line += f" · Elapsed {budget}"

    print(line)
    with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as summary:
        print(line + "\n", file=summary)
    if used > 0.85 and not os.environ.get("LINUX_BUDGET_WARNED"):
        print(f"::warning::Native Linux build has used over 85% of its time budget ({budget})")
        with open(os.environ["GITHUB_ENV"], "a", encoding="utf-8") as env:
            print("LINUX_BUDGET_WARNED=1", file=env)


if __name__ == "__main__":
    report(sys.argv[1], int(time.time()))
