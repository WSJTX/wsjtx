#!/usr/bin/env python3
"""Render ctest-results.xml (JUnit) as a GitHub Actions step summary.

Usage: publish-ctest-summary.py <label> [path-to-xml] [--slowest]

Output goes to stdout; callers redirect into $GITHUB_STEP_SUMMARY.
Missing or malformed XML produces a legible notice rather than a hard fail
so the summary step stays non-blocking (the ctest step is the fail gate).
"""
import argparse
import math
import sys
import xml.etree.ElementTree as ET
from pathlib import Path


def slowest_tests(suite):
    measured = []
    for case in suite.findall("testcase"):
        if case.find("skipped") is not None:
            continue
        try:
            seconds = float(case.get("time", ""))
        except ValueError:
            continue
        if math.isfinite(seconds) and seconds >= 0:
            measured.append((seconds, case.get("name", "?")))
    if measured:
        print("### Slowest tests\n")
        print("| Test | Time (s) |")
        print("|------|----------|")
        for seconds, name in sorted(measured, reverse=True)[:10]:
            print(f"| `{name}` | {seconds:.2f} |")
        print("\n### All tests\n")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("label", nargs="?", default="")
    parser.add_argument("xml_path", nargs="?", type=Path, default=Path("ctest-results.xml"))
    parser.add_argument("--slowest", action="store_true")
    args = parser.parse_args()
    label, xml_path = args.label, args.xml_path

    if not xml_path.exists():
        print(f"## Test Results — {label}")
        print()
        print(f"No `{xml_path.name}` produced (ctest step did not run or was skipped).")
        return 0

    try:
        root = ET.parse(xml_path).getroot()
    except ET.ParseError as exc:
        print(f"## Test Results — {label}")
        print()
        print(f"Malformed `{xml_path.name}`: {exc}")
        return 0

    suite = root if root.tag == "testsuite" else root.find("testsuite")
    if suite is None:
        print(f"## Test Results — {label}")
        print()
        print("Malformed ctest-results.xml (no `testsuite` element).")
        return 0

    total = int(suite.get("tests", "0"))
    failures = int(suite.get("failures", "0"))
    errors = int(suite.get("errors", "0"))
    skipped = int(suite.get("skipped", "0"))
    passed = max(0, total - failures - errors - skipped)
    verdict = "PASS" if failures == 0 and errors == 0 else "FAIL"

    print(f"## Test Results — {label} — {verdict}")
    print()
    print(f"**{passed}/{total} passed** ({failures} failed, {errors} errors, {skipped} skipped)")
    print()
    if args.slowest:
        slowest_tests(suite)
    print("| Result | Test | Time (s) |")
    print("|--------|------|----------|")
    for case in suite.findall("testcase"):
        name = case.get("name", "?")
        raw_time = case.get("time", "")
        try:
            display_time = f"{float(raw_time):.2f}"
        except ValueError:
            display_time = raw_time
        if case.find("failure") is not None:
            result = "FAIL"
        elif case.find("error") is not None:
            result = "ERROR"
        elif case.find("skipped") is not None:
            result = "SKIP"
        else:
            result = "PASS"
        print(f"| {result} | `{name}` | {display_time} |")

    return 0


if __name__ == "__main__":
    sys.exit(main())
