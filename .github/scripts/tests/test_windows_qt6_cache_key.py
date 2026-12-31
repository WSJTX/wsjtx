#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later

import os
import pathlib
import re
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[3]
SCRIPT = ROOT / ".github/scripts/windows-qt6-cache-key.sh"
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


def run_key(
    packages,
    *,
    gcc_version="gcc.exe (Rev7, Built by MSYS2 project) 16.2.0",
    gxx_version="g++.exe (Rev7, Built by MSYS2 project) 16.2.0",
    target="x86_64-w64-mingw32",
    dumpspecs="*cpp:\n-D__MSYS2__\n",
    api_floor="0x0A00",
    recipe_hash="a" * 64,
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
            f'cat "{pkg_db}"\n',
            encoding="utf-8",
        )
        for tool in tools.iterdir():
            tool.chmod(0o755)

        output_file = root / "output"
        summary_file = root / "summary.md"
        args = [
            "bash",
            str(SCRIPT),
            "--windows-api-floor",
            api_floor,
            "--recipe-hash",
            recipe_hash,
            "--output",
            str(output_file),
        ]
        if write_summary:
            args.extend(["--summary", str(summary_file)])

        env = dict(os.environ, PATH=f"{tools}:{os.environ['PATH']}")
        result = subprocess.run(args, env=env, capture_output=True, text=True, check=True)
        parsed = dict(line.split("=", 1) for line in result.stdout.splitlines()
                      if re.match(r"^(active|inventory|shadow_b1)_(fingerprint|key)=", line))
        output = output_file.read_text(encoding="utf-8")
        if output != f"active_key={parsed['active_key']}\n":
            raise AssertionError(f"Unexpected Actions output: {output!r}")
        summary_text = summary_file.read_text(encoding="utf-8") if summary_file.exists() else ""
        return parsed, result.stdout, summary_text


class WindowsQt6CacheKeyTests(unittest.TestCase):
    def test_unrelated_msys2_churn_changes_only_the_inventory_key(self):
        base, stdout, summary = run_key(BASELINE_PACKAGES, write_summary=True)
        self.assertIn("::group::Windows Qt 6 environment fingerprint inputs", stdout)
        self.assertIn("Active B2 (ABI boundary)", summary)
        self.assertIn("Shadow B1 (strict toolchain)", summary)
        self.assertEqual(base["active_key"],
                         f"qt6-windows-ucrt64-x86_64-winapi0x0A00-b2-{base['active_fingerprint']}-{'a' * 64}")
        self.assertEqual(base["shadow_b1_key"],
                         f"qt6-windows-ucrt64-x86_64-winapi0x0A00-b1-{base['shadow_b1_fingerprint']}-{'a' * 64}")
        for key in ("active_key", "shadow_b1_key", "inventory_key"):
            self.assertIn(f"`{base[key]}`", summary)

        churned = dict(BASELINE_PACKAGES)
        churned["mingw-w64-ucrt-x86_64-ccache"] = "4.14.4-1"
        churned["mingw-w64-ucrt-x86_64-libpsl"] = "0.23.3-1"
        churned["mingw-w64-ucrt-x86_64-python"] = "3.14.11-1"
        churned["mingw-w64-ucrt-x86_64-cmake"] = "4.5.1-2"
        churned["pacman-mirrors"] = "20261213-1"
        churned["perl-timedate"] = "2.37-1"
        after, _, _ = run_key(churned)

        self.assertNotEqual(base["inventory_key"], after["inventory_key"])
        self.assertEqual(base["active_key"], after["active_key"])
        self.assertEqual(base["shadow_b1_key"], after["shadow_b1_key"])

    def test_compiler_banner_line_endings_do_not_change_b2_or_b1(self):
        def keys(newline):
            return run_key(
                BASELINE_PACKAGES,
                gcc_version=f"gcc.exe (Rev7, Built by MSYS2 project) 16.2.0{newline}Copyright",
                gxx_version=f"g++.exe (Rev7, Built by MSYS2 project) 16.2.0{newline}Copyright",
            )[0]

        lf = keys("\n")
        crlf = keys("\r\n")
        self.assertEqual(lf["active_key"], crlf["active_key"])
        self.assertEqual(lf["shadow_b1_key"], crlf["shadow_b1_key"])

    def test_toolchain_pkgrel_and_mingw_snapshot_bumps_change_b1_but_not_b2(self):
        base, _, _ = run_key(BASELINE_PACKAGES)

        mingw_bumped = dict(BASELINE_PACKAGES)
        for pkg in (
            "mingw-w64-ucrt-x86_64-crt",
            "mingw-w64-ucrt-x86_64-headers",
            "mingw-w64-ucrt-x86_64-winpthreads",
            "mingw-w64-ucrt-x86_64-libwinpthread",
        ):
            mingw_bumped[pkg] = "14.0.0.r861.g1ab7bf398-1"
        mingw_bumped["mingw-w64-ucrt-x86_64-binutils"] = "2.47-6"
        after_mingw, _, _ = run_key(mingw_bumped)

        self.assertEqual(base["active_key"], after_mingw["active_key"])
        self.assertNotEqual(base["shadow_b1_key"], after_mingw["shadow_b1_key"])

        gcc_bumped = dict(BASELINE_PACKAGES)
        for pkg in (
            "mingw-w64-ucrt-x86_64-gcc",
            "mingw-w64-ucrt-x86_64-libstdc++",
            "mingw-w64-ucrt-x86_64-libgcc",
            "mingw-w64-ucrt-x86_64-cc-libs",
        ):
            gcc_bumped[pkg] = "16.2.0-9"
        after_gcc, _, _ = run_key(
            gcc_bumped,
            gcc_version="gcc.exe (Rev9, Built by MSYS2 project) 16.2.0",
            gxx_version="g++.exe (Rev9, Built by MSYS2 project) 16.2.0",
        )

        self.assertEqual(base["active_key"], after_gcc["active_key"])
        self.assertNotEqual(base["shadow_b1_key"], after_gcc["shadow_b1_key"])

    def test_abi_relevant_changes_invalidate_both_b2_and_b1(self):
        base, _, _ = run_key(BASELINE_PACKAGES)

        cases = [
            ("gcc upstream", {**BASELINE_PACKAGES, "mingw-w64-ucrt-x86_64-gcc": "16.2.1-1"}, {}),
            ("libstdc++ upstream", {**BASELINE_PACKAGES, "mingw-w64-ucrt-x86_64-libstdc++": "16.2.1-1"}, {}),
            ("libgcc upstream", {**BASELINE_PACKAGES, "mingw-w64-ucrt-x86_64-libgcc": "16.2.1-1"}, {}),
            ("cc-libs upstream", {**BASELINE_PACKAGES, "mingw-w64-ucrt-x86_64-cc-libs": "16.2.1-1"}, {}),
            ("mingw major", {**BASELINE_PACKAGES, "mingw-w64-ucrt-x86_64-crt": "15.0.0.r1.g0000000-1"}, {}),
            ("binutils upstream", {**BASELINE_PACKAGES, "mingw-w64-ucrt-x86_64-binutils": "2.48-1"}, {}),
            ("dumpspecs", BASELINE_PACKAGES, {"dumpspecs": "*cpp:\n-D__MSYS2_TLS__\n"}),
            ("gcc version", BASELINE_PACKAGES, {"gcc_version": "gcc.exe (Rev1, Built by MSYS2 project) 17.0.0"}),
            ("g++ version", BASELINE_PACKAGES, {"gxx_version": "g++.exe (Rev1, Built by MSYS2 project) 17.0.0"}),
            ("target", BASELINE_PACKAGES, {"target": "i686-w64-mingw32"}),
            ("recipe", BASELINE_PACKAGES, {"recipe_hash": "b" * 64}),
            ("windows api floor", BASELINE_PACKAGES, {"api_floor": "0x0A01"}),
        ]
        for label, pkgs, kwargs in cases:
            with self.subTest(case=label):
                after, _, _ = run_key(pkgs, **kwargs)
                self.assertNotEqual(base["active_key"], after["active_key"])
                self.assertNotEqual(base["shadow_b1_key"], after["shadow_b1_key"])

    def test_bundled_or_disabled_msys2_libs_do_not_invalidate_b2_or_b1(self):
        base, _, _ = run_key(BASELINE_PACKAGES)
        for name in ("brotli", "libb2", "pcre2", "zlib", "zstd"):
            with self.subTest(package=name):
                package = f"mingw-w64-ucrt-x86_64-{name}"
                version = BASELINE_PACKAGES[package].rsplit("-", 1)[0]
                changed = {**BASELINE_PACKAGES, package: f"{version}-99"}
                after, _, _ = run_key(changed)
                self.assertNotEqual(base["inventory_key"], after["inventory_key"])
                self.assertEqual(base["active_key"], after["active_key"])
                self.assertEqual(base["shadow_b1_key"], after["shadow_b1_key"])

    def test_december_2026_msys2_sequence_replay(self):
        # Historical MSYS2 transitions observed on develop from Dec 5 to Dec 29, 2026.
        states = [(dict(BASELINE_PACKAGES), {})]

        s_dec07 = dict(states[-1][0])
        s_dec07["mingw-w64-ucrt-x86_64-ccache"] = "4.14.4-1"
        s_dec07["mingw-w64-ucrt-x86_64-libpsl"] = "0.23.3-1"
        states.append((s_dec07, {}))

        s_dec08 = dict(states[-1][0])
        s_dec08["mingw-w64-ucrt-x86_64-cmake"] = "4.5.1-2"
        for pkg in (
            "mingw-w64-ucrt-x86_64-crt",
            "mingw-w64-ucrt-x86_64-headers",
            "mingw-w64-ucrt-x86_64-winpthreads",
            "mingw-w64-ucrt-x86_64-libwinpthread",
        ):
            s_dec08[pkg] = "14.0.0.r777.g38da246f8-2"
        states.append((s_dec08, {}))

        s_dec11 = dict(states[-1][0])
        s_dec11["mingw-w64-ucrt-x86_64-zlib"] = "1.4-3"
        s_dec11["perl-timedate"] = "2.36-1"
        states.append((s_dec11, {}))

        s_dec13 = dict(states[-1][0])
        s_dec13["mingw-w64-ucrt-x86_64-python"] = "3.14.11-1"
        states.append((s_dec13, {}))

        s_dec15 = dict(states[-1][0])
        s_dec15["mingw-w64-ucrt-x86_64-brotli"] = "1.2.1-2"
        s_dec15["pacman-mirrors"] = "20261213-1"
        s_dec15["perl-timedate"] = "2.37-1"
        states.append((s_dec15, {}))

        s_dec24 = dict(states[-1][0])
        for pkg in (
            "mingw-w64-ucrt-x86_64-gcc",
            "mingw-w64-ucrt-x86_64-libstdc++",
            "mingw-w64-ucrt-x86_64-libgcc",
            "mingw-w64-ucrt-x86_64-cc-libs",
        ):
            s_dec24[pkg] = "16.2.0-8"
        states.append((
            s_dec24,
            {
                "gcc_version": "gcc.exe (Rev8, Built by MSYS2 project) 16.2.0",
                "gxx_version": "g++.exe (Rev8, Built by MSYS2 project) 16.2.0",
            },
        ))

        s_dec26 = dict(states[-1][0])
        for pkg in (
            "mingw-w64-ucrt-x86_64-gcc",
            "mingw-w64-ucrt-x86_64-libstdc++",
            "mingw-w64-ucrt-x86_64-libgcc",
            "mingw-w64-ucrt-x86_64-cc-libs",
        ):
            s_dec26[pkg] = "16.2.0-9"
        states.append((
            s_dec26,
            {
                "gcc_version": "gcc.exe (Rev9, Built by MSYS2 project) 16.2.0",
                "gxx_version": "g++.exe (Rev9, Built by MSYS2 project) 16.2.0",
            },
        ))

        s_dec29 = dict(states[-1][0])
        s_dec29["mingw-w64-ucrt-x86_64-binutils"] = "2.47-6"
        for pkg in (
            "mingw-w64-ucrt-x86_64-crt",
            "mingw-w64-ucrt-x86_64-headers",
            "mingw-w64-ucrt-x86_64-winpthreads",
            "mingw-w64-ucrt-x86_64-libwinpthread",
        ):
            s_dec29[pkg] = "14.0.0.r861.g1ab7bf398-1"
        states.append((s_dec29, states[-1][1]))

        results = [run_key(state, **kwargs)[0] for state, kwargs in states]
        self.assertEqual(len({r["inventory_key"] for r in results}), 9)
        self.assertEqual(len({r["shadow_b1_key"] for r in results}), 5)
        self.assertEqual(len({r["active_key"] for r in results}), 1)

    def test_incomplete_toolchain_or_empty_recipe_cannot_select_a_cache(self):
        sparse = {k: v for k, v in BASELINE_PACKAGES.items() if k != "mingw-w64-ucrt-x86_64-cc-libs"}
        with self.assertRaises(subprocess.CalledProcessError) as failure:
            run_key(sparse)
        self.assertIn("mingw-w64-ucrt-x86_64-cc-libs", failure.exception.stderr)
        with self.assertRaises(subprocess.CalledProcessError):
            run_key(BASELINE_PACKAGES, recipe_hash="")

    def test_windows_deps_restores_only_active_key_and_saves_the_same_key_after_audit(self):
        text = ACTION.read_text(encoding="utf-8")
        steps = re.split(r"^\s+- name: ", text, flags=re.MULTILINE)
        resolve = next(step for step in steps if step.startswith("Resolve the Windows Qt SDK cache key\n"))
        self.assertIn("bash .github/scripts/windows-qt6-cache-key.sh", resolve)
        self.assertIn('--output "$GITHUB_OUTPUT"', resolve)
        self.assertIn("RECIPE_HASH: ${{ hashFiles('.github/scripts/build-qt6.sh'", resolve)
        restore = next(step for step in steps if step.startswith("Restore pinned Qt SDK\n"))
        self.assertIn("key: ${{ steps.qt-cache-key.outputs.active_key }}", restore)
        self.assertNotIn("restore-keys:", restore)
        save = next(step for step in steps if step.startswith("Save Qt SDK cache\n"))
        self.assertIn("key: ${{ steps.qt-cache.outputs.cache-primary-key }}", save)
        self.assertIn("inputs.save_caches == 'true'", save)
        for step in (restore, save):
            self.assertIn("inputs.cold_build != 'true'", step)
        self.assertLess(text.index("audit-windows-qt6-sdk-imports.py"), text.index("Save Qt SDK cache"))


if __name__ == "__main__":
    unittest.main()
