#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later

import os
import pathlib
import re
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[3]
SCRIPT = ROOT / ".github/scripts/windows-qt6-cache-shadow.sh"
ACTION = ROOT / ".github/actions/build-windows-deps/action.yml"

BASELINE_PACKAGES = {
    "mingw-w64-ucrt-x86_64-binutils": "2.47-5",
    "mingw-w64-ucrt-x86_64-brotli": "1.2.1-1",
    "mingw-w64-ucrt-x86_64-cc-libs": "16.2.0-7",
    "mingw-w64-ucrt-x86_64-ccache": "4.14.3-2",
    "mingw-w64-ucrt-x86_64-cmake": "4.5.1-1",
    "mingw-w64-ucrt-x86_64-crt": "14.0.0.r777.g38da246f8-1",
    "mingw-w64-ucrt-x86_64-gcc": "16.2.0-7",
    "mingw-w64-ucrt-x86_64-headers": "14.0.0.r777.g38da246f8-1",
    "mingw-w64-ucrt-x86_64-libb2": "0.98.1-3",
    "mingw-w64-ucrt-x86_64-libgcc": "16.2.0-7",
    "mingw-w64-ucrt-x86_64-libpsl": "0.21.5-3",
    "mingw-w64-ucrt-x86_64-libstdc++": "16.2.0-7",
    "mingw-w64-ucrt-x86_64-libwinpthread": "14.0.0.r777.g38da246f8-1",
    "mingw-w64-ucrt-x86_64-pcre2": "10.49-1",
    "mingw-w64-ucrt-x86_64-python": "3.14.10-4",
    "mingw-w64-ucrt-x86_64-winpthreads": "14.0.0.r777.g38da246f8-1",
    "mingw-w64-ucrt-x86_64-zlib": "1.4-2",
    "mingw-w64-ucrt-x86_64-zstd": "1.6.0-1",
    "pacman-mirrors": "20261201-1",
    "perl-timedate": "2.35-2",
}


def run_shadow(
    packages,
    *,
    gcc_version="gcc.exe (Rev7, Built by MSYS2 project) 16.2.0",
    gxx_version="g++.exe (Rev7, Built by MSYS2 project) 16.2.0",
    target="x86_64-w64-mingw32",
    dumpspecs="*cpp:\n-D__MSYS2__\n",
    api_floor="0x0A00",
    recipe_hash="deadbeef",
    active_key=None,
    write_summary=False,
):
    with tempfile.TemporaryDirectory() as directory:
        root = pathlib.Path(directory)
        tools = root / "tools"
        tools.mkdir()
        pkg_db = root / "packages.txt"
        pkg_db.write_text(
            "".join(f"{name} {version}\n" for name, version in sorted(packages.items())),
            encoding="utf-8",
        )
        specs_file = root / "specs.txt"
        specs_file.write_text(dumpspecs, encoding="utf-8")

        (tools / "gcc").write_text(
            "#!/bin/sh\n"
            'case "$1" in\n'
            f'  --version) printf "%s\\n" "{gcc_version}" ;;\n'
            f'  -dumpmachine) printf "%s\\n" "{target}" ;;\n'
            "  *) exit 2 ;;\n"
            "esac\n",
            encoding="utf-8",
        )
        (tools / "g++").write_text(
            "#!/bin/sh\n"
            'case "$1" in\n'
            f'  --version) printf "%s\\n" "{gxx_version}" ;;\n'
            f'  -dumpspecs) cat "{specs_file}" ;;\n'
            "  *) exit 2 ;;\n"
            "esac\n",
            encoding="utf-8",
        )
        (tools / "pacman").write_text(
            "#!/bin/sh\n"
            'if [ "$1" != "-Q" ]; then exit 2; fi\n'
            'if [ "$#" -eq 1 ]; then\n'
            f'  cat "{pkg_db}"\n'
            "  exit 0\n"
            "fi\n"
            f'awk -v pkg="$2" \'$1 == pkg {{ print $0; found = 1 }} END {{ exit found ? 0 : 1 }}\' "{pkg_db}"\n',
            encoding="utf-8",
        )
        for tool in tools.iterdir():
            tool.chmod(0o755)

        summary_file = root / "summary.md"
        args = [
            "bash",
            str(SCRIPT),
            "--windows-api-floor",
            api_floor,
            "--recipe-hash",
            recipe_hash,
        ]
        if active_key is not None:
            args.extend(["--active-key", active_key])
        if write_summary:
            args.extend(["--write-summary", "--summary", str(summary_file)])

        env = dict(os.environ, PATH=f"{tools}:{os.environ['PATH']}")
        result = subprocess.run(args, env=env, capture_output=True, text=True, check=True)
        parsed = {}
        for line in result.stdout.splitlines():
            for key in (
                "active_fingerprint",
                "shadow_b1_fingerprint",
                "shadow_b2_fingerprint",
                "active_key",
                "shadow_b1_key",
                "shadow_b2_key",
            ):
                if line.startswith(f"{key}="):
                    parsed[key] = line.split("=", 1)[1]
        summary_text = summary_file.read_text(encoding="utf-8") if summary_file.exists() else ""
        return parsed, result.stdout, summary_text


class WindowsQt6CacheShadowTests(unittest.TestCase):
    def test_unrelated_msys2_churn_changes_active_but_not_b1_or_b2(self):
        base, stdout, summary = run_shadow(BASELINE_PACKAGES, write_summary=True)
        self.assertIn("::group::Windows Qt 6 environment fingerprint inputs", stdout)
        self.assertIn("### Windows Qt 6 shadow cache keys (observability only)", summary)
        self.assertIn("Active cache lookup behavior is unchanged.", summary)

        churned = dict(BASELINE_PACKAGES)
        churned["mingw-w64-ucrt-x86_64-ccache"] = "4.14.4-1"
        churned["mingw-w64-ucrt-x86_64-libpsl"] = "0.23.3-1"
        churned["mingw-w64-ucrt-x86_64-python"] = "3.14.11-1"
        churned["mingw-w64-ucrt-x86_64-cmake"] = "4.5.1-2"
        churned["pacman-mirrors"] = "20261213-1"
        churned["perl-timedate"] = "2.37-1"
        after, _, _ = run_shadow(churned)

        self.assertNotEqual(base["active_fingerprint"], after["active_fingerprint"])
        self.assertEqual(base["shadow_b1_fingerprint"], after["shadow_b1_fingerprint"])
        self.assertEqual(base["shadow_b2_fingerprint"], after["shadow_b2_fingerprint"])

    def test_mingw_snapshot_and_pkgrel_bump_changes_b1_but_not_b2(self):
        base, _, _ = run_shadow(BASELINE_PACKAGES)
        bumped = dict(BASELINE_PACKAGES)
        for pkg in (
            "mingw-w64-ucrt-x86_64-crt",
            "mingw-w64-ucrt-x86_64-headers",
            "mingw-w64-ucrt-x86_64-winpthreads",
            "mingw-w64-ucrt-x86_64-libwinpthread",
        ):
            bumped[pkg] = "14.0.0.r777.g38da246f8-2"
        bumped["mingw-w64-ucrt-x86_64-binutils"] = "2.47-6"
        after, _, _ = run_shadow(bumped)

        self.assertNotEqual(base["shadow_b1_fingerprint"], after["shadow_b1_fingerprint"])
        self.assertEqual(base["shadow_b2_fingerprint"], after["shadow_b2_fingerprint"])

    def test_abi_relevant_changes_invalidate_both_b1_and_b2(self):
        base, _, _ = run_shadow(BASELINE_PACKAGES)

        cases = [
            ("gcc pkgrel", {**BASELINE_PACKAGES, "mingw-w64-ucrt-x86_64-gcc": "16.2.0-8"}, {}),
            ("libstdc++ pkgrel", {**BASELINE_PACKAGES, "mingw-w64-ucrt-x86_64-libstdc++": "16.2.0-8"}, {}),
            ("mingw major", {**BASELINE_PACKAGES, "mingw-w64-ucrt-x86_64-crt": "15.0.0.r1.g0000000-1"}, {}),
            ("binutils upstream", {**BASELINE_PACKAGES, "mingw-w64-ucrt-x86_64-binutils": "2.48-1"}, {}),
            ("dumpspecs", BASELINE_PACKAGES, {"dumpspecs": "*cpp:\n-D__MSYS2_TLS__\n"}),
            ("windows api floor", BASELINE_PACKAGES, {"api_floor": "0x0A01"}),
        ]
        for label, pkgs, kwargs in cases:
            with self.subTest(case=label):
                after, _, _ = run_shadow(pkgs, **kwargs)
                self.assertNotEqual(base["shadow_b1_fingerprint"], after["shadow_b1_fingerprint"])
                self.assertNotEqual(base["shadow_b2_fingerprint"], after["shadow_b2_fingerprint"])

    def test_bundled_or_disabled_msys2_libs_do_not_invalidate_shadows(self):
        base, _, _ = run_shadow(BASELINE_PACKAGES)
        for name in ("brotli", "libb2", "pcre2", "zlib", "zstd"):
            with self.subTest(package=name):
                package = f"mingw-w64-ucrt-x86_64-{name}"
                version = BASELINE_PACKAGES[package].rsplit("-", 1)[0]
                changed = {**BASELINE_PACKAGES, package: f"{version}-99"}
                after, _, _ = run_shadow(changed)
                self.assertNotEqual(base["active_fingerprint"], after["active_fingerprint"])
                self.assertEqual(base["shadow_b1_key"], after["shadow_b1_key"])
                self.assertEqual(base["shadow_b2_key"], after["shadow_b2_key"])

    def test_december_2026_msys2_sequence_replay(self):
        # Historical MSYS2 transitions observed on develop from Dec 5 to Dec 15, 2026.
        states = [dict(BASELINE_PACKAGES)]

        s_dec07 = dict(states[-1])
        s_dec07["mingw-w64-ucrt-x86_64-ccache"] = "4.14.4-1"
        s_dec07["mingw-w64-ucrt-x86_64-libpsl"] = "0.23.3-1"
        states.append(s_dec07)

        s_dec08 = dict(states[-1])
        s_dec08["mingw-w64-ucrt-x86_64-cmake"] = "4.5.1-2"
        for pkg in (
            "mingw-w64-ucrt-x86_64-crt",
            "mingw-w64-ucrt-x86_64-headers",
            "mingw-w64-ucrt-x86_64-winpthreads",
            "mingw-w64-ucrt-x86_64-libwinpthread",
        ):
            s_dec08[pkg] = "14.0.0.r777.g38da246f8-2"
        states.append(s_dec08)

        s_dec11 = dict(states[-1])
        s_dec11["mingw-w64-ucrt-x86_64-zlib"] = "1.4-3"
        s_dec11["perl-timedate"] = "2.36-1"
        states.append(s_dec11)

        s_dec13 = dict(states[-1])
        s_dec13["mingw-w64-ucrt-x86_64-python"] = "3.14.11-1"
        states.append(s_dec13)

        s_dec15 = dict(states[-1])
        s_dec15["mingw-w64-ucrt-x86_64-brotli"] = "1.2.1-2"
        s_dec15["pacman-mirrors"] = "20261213-1"
        s_dec15["perl-timedate"] = "2.37-1"
        states.append(s_dec15)

        results = [run_shadow(state)[0] for state in states]
        self.assertEqual(len({r["active_fingerprint"] for r in results}), 6)
        self.assertEqual(len({r["shadow_b1_fingerprint"] for r in results}), 2)
        self.assertEqual(len({r["shadow_b2_fingerprint"] for r in results}), 1)

    def test_missing_package_does_not_abort_instrumentation(self):
        sparse = {k: v for k, v in BASELINE_PACKAGES.items() if k != "mingw-w64-ucrt-x86_64-cc-libs"}
        parsed, stdout, _ = run_shadow(sparse)
        self.assertIn("mingw-w64-ucrt-x86_64-cc-libs <missing>", stdout)
        self.assertEqual(len(parsed["shadow_b2_fingerprint"]), 64)

    def test_summary_reports_the_supplied_active_cache_key(self):
        active_key = "qt6-windows-ucrt64-x86_64-active-fingerprint-recipe-hash"
        parsed, _, summary = run_shadow(BASELINE_PACKAGES, active_key=active_key, write_summary=True)
        self.assertEqual(parsed["active_key"], active_key)
        self.assertIn(f"`{active_key}`", summary)

    def test_build_windows_deps_runs_shadow_logger_with_the_restore_key(self):
        text = ACTION.read_text(encoding="utf-8")
        steps = re.split(r"^\s+- name: ", text, flags=re.MULTILINE)
        shadow = next(step for step in steps if step.startswith("Log Windows Qt fingerprint inputs and shadow keys\n"))
        self.assertIn("continue-on-error: true", shadow)
        self.assertIn("bash .github/scripts/windows-qt6-cache-shadow.sh", shadow)
        self.assertIn("ACTIVE_KEY: ${{ steps.qt-cache-key.outputs.active_key }}", shadow)
        self.assertIn("RECIPE_HASH: ${{ steps.qt-cache-key.outputs.recipe_hash }}", shadow)
        self.assertIn('--active-key "$ACTIVE_KEY"', shadow)

        restore = next(step for step in steps if step.startswith("Restore pinned Qt SDK\n"))
        self.assertIn("key: ${{ steps.qt-cache-key.outputs.active_key }}", restore)
        resolve = next(step for step in steps if step.startswith("Resolve the Windows Qt SDK cache key\n"))
        self.assertIn("active_key=qt6-windows-ucrt64-x86_64-%s-%s", resolve)
        self.assertIn("RECIPE_HASH: ${{ hashFiles('.github/scripts/build-qt6.sh'", resolve)


if __name__ == "__main__":
    unittest.main()
