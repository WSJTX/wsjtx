#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify a Windows Qt 6 SDK imports only OS DLLs, its own Qt DLLs, and allowed GCC/MinGW runtimes."""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path


DEFAULT_RUNTIME_ALLOWLIST = (
    "libstdc++-6.dll",
    "libgcc_s_seh-1.dll",
    "libwinpthread-1.dll",
)
DLL_NAME_RE = re.compile(r"^\s*DLL Name:\s+(\S+)\s*$", re.IGNORECASE)


def parse_objdump_imports(output: str) -> list[str]:
    imports: list[str] = []
    seen: set[str] = set()
    for line in output.splitlines():
        match = DLL_NAME_RE.match(line)
        if not match:
            continue
        name = match.group(1)
        lower = name.lower()
        if lower not in seen:
            seen.add(lower)
            imports.append(name)
    return sorted(imports, key=str.lower)


def inspect_imports(path: Path, objdump: str = "objdump") -> list[str]:
    result = subprocess.run(
        [objdump, "-p", str(path)],
        capture_output=True,
        text=True,
        check=False,
    )
    if result.returncode != 0:
        detail = (result.stderr or result.stdout).strip()
        raise RuntimeError(f"{objdump} -p failed for {path}: {detail}")
    return parse_objdump_imports(result.stdout)


def collect_sdk_binaries(qt_prefix: Path) -> tuple[list[Path], set[str]]:
    bin_dir = qt_prefix / "bin"
    plugins_dir = qt_prefix / "plugins"
    if not bin_dir.is_dir():
        raise ValueError(f"Qt bin directory not found: {bin_dir}")
    if not plugins_dir.is_dir():
        raise ValueError(f"Qt plugins directory not found: {plugins_dir}")

    bin_files = sorted(
        p for p in bin_dir.iterdir()
        if p.is_file() and not p.is_symlink() and p.suffix.lower() in (".dll", ".exe")
    )
    plugin_files = sorted(
        p for p in plugins_dir.rglob("*")
        if p.is_file() and not p.is_symlink() and p.suffix.lower() == ".dll"
    )

    qt_dll_names = {
        p.name.lower() for p in bin_files
        if p.suffix.lower() == ".dll" and p.name.lower().startswith("qt6")
    }
    if not qt_dll_names:
        raise ValueError(f"No Qt6*.dll libraries found in {bin_dir}")
    if not plugin_files:
        raise ValueError(f"No Qt plugin DLLs found under {plugins_dir}")

    return bin_files + plugin_files, qt_dll_names


def collect_system_files(system_dir: Path) -> set[str]:
    if not system_dir.is_dir():
        raise ValueError(f"Windows system directory not found: {system_dir}")
    entries = {entry.name.lower() for entry in system_dir.iterdir()}
    if not entries:
        raise ValueError(f"Windows system directory is empty: {system_dir}")
    return entries


def is_allowed_import(
    dll_name: str,
    qt_dll_names: set[str],
    runtime_allowlist: set[str],
    system_files: set[str],
) -> bool:
    lower = dll_name.lower()
    if lower in qt_dll_names:
        return True
    if lower in runtime_allowlist:
        return True
    # Windows 10 loader resolves api-ms-win-* API sets without requiring a file
    # in System32 (matching .github/scripts/package-cli-tools.sh). ext-ms-*
    # sets can be absent from some editions and must still exist in System32.
    if lower.startswith("api-ms-win-"):
        return True
    if lower in system_files:
        return True
    return False


def audit_sdk(
    qt_prefix: Path,
    system_dir: Path,
    runtime_allowlist: set[str],
    objdump: str = "objdump",
) -> tuple[list[dict[str, object]], list[tuple[str, str]]]:
    binaries, qt_dll_names = collect_sdk_binaries(qt_prefix)
    system_files = collect_system_files(system_dir)
    records: list[dict[str, object]] = []
    violations: list[tuple[str, str]] = []

    for binary in binaries:
        rel = binary.relative_to(qt_prefix).as_posix()
        imports = inspect_imports(binary, objdump=objdump)
        unexpected = [
            dll for dll in imports
            if not is_allowed_import(dll, qt_dll_names, runtime_allowlist, system_files)
        ]
        for dll in unexpected:
            violations.append((rel, dll))
        records.append({"file": rel, "dependencies": imports})

    return records, violations


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qt-prefix", type=Path, required=True)
    parser.add_argument("--system-dir", type=Path, required=True)
    parser.add_argument(
        "--allow-runtime-dll",
        action="append",
        default=[],
        help="Additional allowed toolchain runtime DLL basename (repeatable).",
    )
    parser.add_argument("--objdump", default="objdump")
    parser.add_argument("--write-audit", type=Path, default=None)
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    allowlist = {name.lower() for name in (*DEFAULT_RUNTIME_ALLOWLIST, *args.allow_runtime_dll)}
    try:
        records, violations = audit_sdk(
            args.qt_prefix,
            args.system_dir,
            allowlist,
            objdump=args.objdump,
        )
    except (OSError, ValueError, RuntimeError) as error:
        print(f"::error::Windows Qt 6 SDK import audit failed: {error}", file=sys.stderr)
        return 1

    if violations:
        for binary, dll in violations:
            print(
                f"::error::Uncontrolled Windows Qt 6 SDK runtime dependency: {binary} imports {dll}",
                file=sys.stderr,
            )
        return 1

    if args.write_audit is not None:
        args.write_audit.parent.mkdir(parents=True, exist_ok=True)
        args.write_audit.write_text(json.dumps(records, indent=2) + "\n", encoding="utf-8")

    print(
        f"Verified hermetic Windows Qt 6 SDK imports across {len(records)} binaries "
        f"(allowed toolchain runtimes: {', '.join(sorted(allowlist))})."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
