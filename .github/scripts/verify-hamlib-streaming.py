#!/usr/bin/env python3
"""Verify that CI builds and exercises the real Hamlib streaming implementation."""

import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
import xml.etree.ElementTree as ET


def require(condition, message):
    if not condition:
        raise ValueError(message)


def dependency(build):
    header = (build / "include/hamlib/config.h").read_text()
    require(re.search(r"^\s*#define\s+HAVE_SAMPLERATE\s+1\s*$", header, re.M),
            "The streaming Hamlib build requires libsamplerate support")
    for feature in ("HAVE_K4_OPENSSL", "HAVE_K4_OPUS"):
        require(re.search(rf"^\s*#define\s+{feature}\s+1\s*$", header, re.M),
                f"The K4 network streaming build requires {feature}")
    require_samplerate_metadata(build / "hamlib.pc")


def require_samplerate_metadata(metadata):
    contents = metadata.read_text()
    require(re.search(r"^Requires\.private:[^\n]*\bsamplerate\b", contents, re.M),
            "Hamlib pkg-config metadata is missing its private samplerate dependency")


def installed_dependency(prefix, expected_commit):
    marker = prefix / "share/wsjtx-ci/hamlib-streaming-commit"
    commit = marker.read_text().strip()
    require(commit == expected_commit,
            f"Hamlib streaming commit mismatch: expected {expected_commit}, got {commit}")
    archive = prefix / "lib/libhamlib.a"
    require(archive.is_file() and archive.stat().st_size > 0,
            f"Hamlib static library is missing or empty: {archive}")
    require_samplerate_metadata(prefix / "lib/pkgconfig/hamlib.pc")
    help_text = subprocess.check_output([str(prefix / "bin/rigctld"), "--help"],
                                        stderr=subprocess.STDOUT, text=True)
    require("stream-metadata-interval" in help_text,
            "The installed rigctld does not provide streaming support")


def configuration(build):
    header = (build / "wsjtx_config.h").read_text()
    require(re.search(r"^\s*#define\s+HAVE_HAMLIB_STREAM_API\s+1\s*$", header, re.M),
            "The build does not enable the Hamlib stream API")
    commands = json.loads((build / "compile_commands.json").read_text())
    require(not any(Path(entry["file"]).name == "HamlibStreamSessionStub.cpp"
                    for entry in commands), "The streaming build compiles the session stub")
    require(any(Path(entry["file"]).name == "HamlibStreamSession.cpp"
                and "CMakeFiles/wsjt_qt.dir/" in
                (entry.get("command", "") + " " + entry.get("output", "")
                 + " " + " ".join(entry.get("arguments", [])))
                for entry in commands), "wsjt_qt does not compile the real Hamlib session")


def executable(binary):
    symbols = subprocess.check_output(["nm", "--defined-only", str(binary)], text=True)
    for operation in ("open", "read", "write", "drain", "close"):
        symbol = "rig_stream_" + operation
        require(re.search(r"^\S+\s+[Tt]\s+" + symbol + r"$", symbols, re.M),
                "The application does not define " + symbol)


def results(report, expected):
    cases = list(ET.parse(report).getroot().iter("testcase"))
    names = [case.get("name") for case in cases]
    require(len(names) == len(expected) and set(names) == set(expected),
            f"Expected tests {sorted(expected)}, got {names}")
    for case in cases:
        name = case.get("name")
        require(case.get("status") == "run"
                and all(case.find(tag) is None for tag in ("failure", "error", "skipped")),
                f"{name} failed or did not run")
        output = case.findtext("system-out", "")
        skips = re.findall(r"^SKIP\s*:\s*(.*)$", output, re.M)
        expected_skips = []
        if name == "test_configuration_radio":
            expected_skips.append("TestConfigurationRadio::unavailableHamlibAudioFallsBackToLocalDevices() "
                                  "The selected Hamlib provides streaming")
            optional_skips = (
                "TestConfigurationRadio::folderHistoryReportsUnreadableDirectories() "
                "This account can still read directories without read permission.",
                "TestConfigurationRadio::pulseAudioNamesRoundTripThroughConfiguration() "
                "Requires a PulseAudio device with distinct native ID and description.",
            )
            expected_skips.extend(skip for skip in optional_skips if skip in skips)
        require(sorted(skips) == sorted(expected_skips), f"{name}: unexpected Qt skips: {skips}")
        totals = re.findall(r"^Totals:\s+(\d+) passed, (\d+) failed, (\d+) skipped, (\d+) blacklisted", output, re.M)
        require(len(totals) == 1, f"{name}: missing or ambiguous Qt test totals")
        passed, failed, skipped, blacklisted = map(int, totals[0])
        require(passed > 0 and failed == 0 and blacklisted == 0 and skipped == len(skips),
                f"{name}: unexpected Qt test totals: {totals[0]}")
        print(f"{name}: {passed} passed, {skipped} expected skips")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="check", required=True)
    subparsers.add_parser("dependency").add_argument("build", type=Path)
    install_parser = subparsers.add_parser("installed-dependency")
    install_parser.add_argument("prefix", type=Path)
    install_parser.add_argument("expected_commit")
    subparsers.add_parser("configuration").add_argument("build", type=Path)
    subparsers.add_parser("executable").add_argument("binary", type=Path)
    result_parser = subparsers.add_parser("results")
    result_parser.add_argument("report", type=Path)
    result_parser.add_argument("expected", nargs="+")
    args = parser.parse_args()
    try:
        if args.check == "dependency":
            dependency(args.build)
        elif args.check == "installed-dependency":
            installed_dependency(args.prefix, args.expected_commit)
        elif args.check == "configuration":
            configuration(args.build)
        elif args.check == "executable":
            executable(args.binary)
        else:
            results(args.report, args.expected)
    except (ValueError, OSError, ET.ParseError, subprocess.CalledProcessError) as error:
        print(f"Hamlib streaming verification failed: {error}", file=sys.stderr)
        return 1
    print(f"Hamlib streaming {args.check} verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
