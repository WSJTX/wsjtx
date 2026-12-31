#!/usr/bin/env python3
"""Stage Qt SDK notices and assemble the matching Qt source release asset."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile


ROOT = Path(__file__).resolve().parents[2]
QT_VERSION = "6.12.1"
MODULES_FILE = Path(".github/scripts/qt6-source-modules.tsv")
SECURITY_PATCHES_FILE = Path(".github/scripts/qt6-security-patches.tsv")
PATCH_DIR = Path(".github/patches/qt6")
CAPTURE_DURATION = (PATCH_DIR / "qt6.12.1-capture-duration.patch").as_posix()
PIPEWIRE_OPT_IN = PATCH_DIR / "qt6.12.1-pipewire-opt-in.patch"
SOUNDEFFECT_DRAIN = (PATCH_DIR / "qt6.12.1-pulse-soundeffect-drain.patch").as_posix()
PULSE_PATCHES = {
    (PATCH_DIR / "qt6.12.1-pulse-device-fixes.patch").as_posix(),
    SOUNDEFFECT_DRAIN,
}
WASAPI_PATCHES = {
    SOUNDEFFECT_DRAIN,
    (PATCH_DIR / "qt6.12.1-wasapi-soundeffect-drain.patch").as_posix(),
}
SOURCE_URL = f"https://download.qt.io/official_releases/qt/6.12/{QT_VERSION}/submodules"
RECIPES = (
    ".github/scripts/apply-qt6-security-patches.sh",
    ".github/scripts/build-qt6.sh",
    ".github/scripts/package-qt6-release-source.py",
    ".github/actions/build-windows-deps/qt6-toolchain.cmake",
    ".github/scripts/run-apt-get.sh",
    ".github/scripts/build-qt6-linux-armhf.sh",
    ".github/scripts/armhf-ci-image-config.sh",
    ".github/scripts/armhf-toolchain-config.sh",
    ".github/cmake/armhf-toolchain.cmake",
    ".github/images/linux-ci/Dockerfile.armhf-cross",
    ".github/images/linux-ci/Dockerfile.armhf-cross-trixie",
    ".github/images/linux-ci/Dockerfile.armhf-runtime",
    ".github/images/linux-ci/install-armhf-runtime-packages.sh",
    ".github/images/linux-ci/install-armhf-base-sysroot.sh",
    ".github/images/linux-ci/install-armhf-sysroot.sh",
    ".github/images/linux-ci/Dockerfile.bookworm",
    ".github/images/linux-ci/Dockerfile.jammy",
    ".github/scripts/jammy-cmake-config.sh",
    ".github/images/linux-ci/install-packages.sh",
    ".github/images/linux-ci/qt6-sdk-packages.sh",
)
RECEIPTS = ("qt6-source-modules.tsv", "qt6-built-modules.tsv", "qt6-applied-patches.tsv")
RECIPE_KEYS = {
    "version", "platform", "architecture", "deployment_target", "distro", "time_bits",
    "recipe_sha256", "modules_sha256", "controlled_macos", "qtbase_libjpeg",
    "wsjtx_pulse_device_fixes", "release_security_fixes", "security_patches_sha256",
}


def digest(path):
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(chunk)
    return value.hexdigest()


def check_digest(path, expected):
    if digest(path) != expected:
        raise ValueError(f"SHA-256 mismatch: {path}")


def rows(path, fields):
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#"):
            continue
        row = line.split("\t")
        if (len(row) != fields or not re.fullmatch(r"qt[a-z0-9]+", row[0])
                or not re.fullmatch(r"[0-9a-f]{64}", row[1])):
            raise ValueError(f"Invalid Qt manifest row in {path}: {line}")
        yield row


def modules(path):
    result = {}
    for module, checksum in rows(path, 2):
        if module in result:
            raise ValueError(f"Duplicate Qt module in {path}: {module}")
        result[module] = checksum
    if "qtbase" not in result:
        raise ValueError(f"Missing qtbase in {path}")
    return result


def built_modules(prefix):
    expected = modules(ROOT / MODULES_FILE)
    pinned = modules(prefix / RECEIPTS[0])
    built = modules(prefix / RECEIPTS[1])
    if pinned != expected or any(expected.get(module) != sha for module, sha in built.items()):
        raise ValueError("Qt SDK module hashes differ from the release source manifest")
    return built


def verify_linux_audio(prefix):
    header = prefix / "include/QtMultimedia" / QT_VERSION / "QtMultimedia/private/qtmultimedia-config_p.h"
    definitions = header.read_text(encoding="utf-8").splitlines()
    for feature in ("pulseaudio", "pipewire", "pipewire_symbolloader"):
        if f"#define QT_FEATURE_{feature} 1" not in definitions:
            raise ValueError(f"Qt SDK requires QT_FEATURE_{feature} enabled in {header}")

    checksum = digest(ROOT / PIPEWIRE_OPT_IN)
    receipt = ["qtmultimedia", checksum, PIPEWIRE_OPT_IN.as_posix()]
    if receipt not in rows(prefix / RECEIPTS[2], 3):
        raise ValueError(f"Qt SDK is missing the matching PipeWire patch receipt: {PIPEWIRE_OPT_IN}")
    check_digest(prefix / "qt6-applied-patches" / PIPEWIRE_OPT_IN.name, checksum)


def copy_inside(path, source, destination):
    if not path.resolve().is_relative_to(source.resolve()) or not path.is_file():
        raise ValueError(f"Invalid Qt license or copyright file: {path}")
    target = destination / path.resolve().relative_to(source.resolve())
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(path, target)


def stage_licenses(prefix, sources):
    with tempfile.TemporaryDirectory(dir=prefix) as tmp:
        stage = Path(tmp) / "qt6-license-files"
        for module in built_modules(prefix):
            root = sources / f"{module}-everywhere-src-{QT_VERSION}"
            if not root.is_dir():
                root = sources / f"{module}-everywhere-opensource-src-{QT_VERSION}"
            destination = stage / module
            license_files = sorted((root / "LICENSES").glob("*.txt"))
            if not license_files:
                raise ValueError(f"Missing Qt license texts: {root / 'LICENSES'}")
            for path in license_files:
                copy_inside(path, root, destination)
            for entry in sorted(root.rglob("qt_attribution.json")):
                copy_inside(entry, root, destination)
                # Some upstream attribution files include literal newlines in text.
                attributions = json.loads(entry.read_text(encoding="utf-8"), strict=False)
                for attribution in attributions if isinstance(attributions, list) else (attributions,):
                    for key in ("LicenseFile", "LicenseFiles", "CopyrightFile"):
                        values = attribution.get(key, [])
                        for value in [values] if isinstance(values, str) else values:
                            copy_inside(entry.parent / value, root, destination)
        publish_directory(stage, prefix / stage.name)


def publish_directory(stage, output):
    if output.exists():
        expected = {file.relative_to(stage): digest(file) for file in stage.rglob("*") if file.is_file()}
        actual = {file.relative_to(output): digest(file) for file in output.rglob("*") if file.is_file()}
        if actual != expected:
            raise ValueError(f"Directory already contains different files: {output}")
    else:
        stage.rename(output)


def source_name(version):
    return f"wsjtx-{version}-qt6-src.tar"


def security_patches():
    return list(rows(ROOT / SECURITY_PATCHES_FILE, 3))


def release_patches():
    checked = {}
    for _, checksum, location in security_patches():
        path = ROOT / location
        if not path.resolve().is_relative_to((ROOT / PATCH_DIR).resolve()):
            raise ValueError(f"Security patch must reside in {PATCH_DIR}: {location}")
        check_digest(path, checksum)
        checked[location] = checksum
    for path in sorted((ROOT / PATCH_DIR).glob("*.patch")):
        checked[path.relative_to(ROOT).as_posix()] = digest(path)
    return checked


def write_notices(prefix, version, output):
    built = built_modules(prefix)
    recipe_inputs = {}
    for line in (prefix / "qt6-recipe-inputs.txt").read_text(encoding="utf-8").splitlines():
        key, _, value = line.partition("=")
        if key in RECIPE_KEYS:
            recipe_inputs[key] = value
    if recipe_inputs.get("version") != QT_VERSION:
        raise ValueError(f"Qt SDK must use release source version {QT_VERSION}")
    patches = list(rows(prefix / RECEIPTS[2], 3))
    expected = [row for row in security_patches() if row[0] in built]
    security_paths = {row[2] for row in expected}
    if [row for row in patches if row[2] in security_paths] != expected:
        raise ValueError("Qt SDK security patches differ from the release patch manifest")
    if "qtmultimedia" in built:
        platform = recipe_inputs.get("platform", "")
        applied = {location for module, _, location in patches if module == "qtmultimedia"}
        if CAPTURE_DURATION not in applied:
            raise ValueError(f"Qt SDK is missing capture duration patch receipt: {CAPTURE_DURATION}")
        if platform == "Linux" and (missing := PULSE_PATCHES - applied):
            raise ValueError(f"Linux release SDK is missing PulseAudio patch receipts: {sorted(missing)}")
        if platform == "Windows" or platform.startswith(("MINGW32_NT-", "MINGW64_NT-")):
            if missing := WASAPI_PATCHES - applied:
                raise ValueError(f"Windows release SDK is missing WASAPI patch receipts: {sorted(missing)}")
    available_patches = release_patches()
    for module, checksum, location in patches:
        if module not in built:
            raise ValueError(f"Applied patch names a module absent from the Qt SDK: {module}")
        if available_patches.get(location) != checksum:
            raise ValueError(f"Applied patch does not match the release source archive: {location}")
        check_digest(prefix / "qt6-applied-patches" / Path(location).name, checksum)
    licenses = prefix / "qt6-license-files"
    if any(not (licenses / module / "LICENSES").is_dir() for module in built):
        raise ValueError("Qt SDK license files are missing")
    for name in ("GPL-3.0-only.txt", "LGPL-3.0-only.txt"):
        if not (licenses / "qtbase/LICENSES" / name).is_file():
            raise ValueError(f"Qt SDK license file is missing: {name}")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        stage = Path(tmp) / output.name
        shutil.copytree(licenses, stage / "licenses")
        for name in RECEIPTS:
            shutil.copyfile(prefix / name, stage / name)
        for _, _, location in patches:
            patch = prefix / "qt6-applied-patches" / Path(location).name
            (stage / "patches").mkdir(exist_ok=True)
            shutil.copyfile(patch, stage / "patches" / patch.name)
        for module in built:
            spdx = prefix / "sbom" / f"{module}-{QT_VERSION}.spdx"
            if spdx.is_file():
                (stage / "sbom").mkdir(exist_ok=True)
                shutil.copyfile(spdx, stage / "sbom" / spdx.name)
        (stage / "qt6-build-inputs.json").write_text(
            json.dumps(recipe_inputs, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        (stage / "NOTICE.txt").write_text(
            f"This WSJT-X package uses Qt {QT_VERSION} from The Qt Company and contributors.\n"
            "Qt license texts and third-party attributions are in licenses/.\n"
            "The module and patch receipts identify the sources of this build's Qt SDK.\n"
            f"Download {source_name(version)} alongside this package on the WSJT-X release page.\n"
            f"https://github.com/WSJTX/wsjtx/releases/tag/v{version}\n"
            "That archive contains the Qt sources, patches, and build recipes.\n"
            "See its README.txt for instructions for building Qt and WSJT-X from source.\n",
            encoding="utf-8",
        )
        publish_directory(stage, output)


def resolve_archive(archives, module, expected, download):
    name = f"{module}-everywhere-src-{QT_VERSION}.tar.xz"
    archive = archives / name
    if download and not archive.exists():
        archives.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=archives) as tmp:
            partial = Path(tmp) / name
            subprocess.run(["curl", "--fail", "--location", "--retry", "3",
                            "--output", str(partial), f"{SOURCE_URL}/{name}"], check=True)
            check_digest(partial, expected)
            partial.rename(archive)
    check_digest(archive, expected)
    return archive


def write_source(version, output, archives, download):
    if output.name != source_name(version):
        raise ValueError(f"Qt source asset must be named {source_name(version)}")
    files = {}
    for module, checksum in modules(ROOT / MODULES_FILE).items():
        path = resolve_archive(archives, module, checksum, download)
        files[f"archives/{path.name}"] = path
    recipe_paths = (MODULES_FILE.as_posix(), SECURITY_PATCHES_FILE.as_posix(), *RECIPES)
    files.update({name: ROOT / name for name in (*recipe_paths, *release_patches())})
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        scratch = Path(tmp)
        sums = scratch / "SHA256SUMS"
        sums.write_text("".join(f"{digest(path)}  {name}\n" for name, path in sorted(files.items())),
                        encoding="utf-8")
        readme = scratch / "README.txt"
        readme.write_text(
            f"Qt {QT_VERSION} sources for WSJT-X {version}\n\n"
            "This companion archive contains the original, checked Qt module source archives\n"
            "and the patches and scripts used to build the Qt SDK. The Qt module archives\n"
            "include their own license texts and third-party attributions.\n\n"
            "Verify the inputs with SHA256SUMS. For a native Qt build, use the unpacked\n"
            "directory as --work-root so the build script reads the enclosed archives/.\n"
            "Run bash .github/scripts/build-qt6.sh --help for build options.\n"
            "Use --release-security-fixes and the platform options listed in your\n"
            "package's qt6-build-inputs.json. Controlled macOS builds use\n"
            "--controlled-macos --deployment-target 14.4. Linux desktop builds use\n"
            "--pulse-device-fixes. The portable Jammy x86-64 and Bookworm ARM64 SDKs\n"
            "also use --bundled-jpeg. The Jammy build uses CMake 3.25.3.\n"
            "For Windows, open an MSYS2 UCRT64 shell in the unpacked archive root\n"
            "and export the absolute toolchain file path before configuring Qt:\n"
            'export CMAKE_TOOLCHAIN_FILE="$(cygpath -am .github/actions/build-windows-deps/qt6-toolchain.cmake)"\n'
            "The Linux ARMHF cross-build uses build-qt6-linux-armhf.sh and the matching\n"
            "Dockerfile.armhf-cross recipe. For a complete Docker build context, run\n"
            "the matching image recipe from the root of the same-release WSJT-X source tree.\n"
            "Match your package's qt6-build-inputs.json and qt6-applied-patches.tsv.\n"
            "To build WSJT-X against your Qt build, unpack the separate WSJT-X source\n"
            "archive from the same release. Configure CMake with -DWSJTX_QT_MAJOR=6 and\n"
            "add your Qt install prefix to CMAKE_PREFIX_PATH. Run the executable from\n"
            "that build with the rebuilt Qt libraries or package it with the deployment\n"
            "scripts included in the WSJT-X source archive.\n",
            encoding="utf-8",
        )
        files.update({"README.txt": readme, "SHA256SUMS": sums})
        packed = scratch / output.name
        with tarfile.open(packed, "w", dereference=True) as tar:
            for name, path in sorted(files.items()):
                info = tar.gettarinfo(str(path), arcname=name)
                info.uid = info.gid = info.mtime = 0
                info.uname = info.gname = ""
                with path.open("rb") as data:
                    tar.addfile(info, data)
        packed.replace(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)
    sdk = subparsers.add_parser("sdk-licenses")
    sdk.add_argument("--qt-prefix", type=Path, required=True)
    sdk.add_argument("--sources", type=Path, required=True)
    audio = subparsers.add_parser("verify-linux-audio")
    audio.add_argument("--qt-prefix", type=Path, required=True)
    notices = subparsers.add_parser("notices")
    notices.add_argument("--qt-prefix", type=Path, required=True)
    source = subparsers.add_parser("source")
    source.add_argument("--archives", type=Path, required=True)
    source.add_argument("--download-missing", action="store_true")
    for command in (notices, source):
        command.add_argument("--version", required=True)
        command.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        if args.command == "verify-linux-audio":
            verify_linux_audio(args.qt_prefix)
            return
        if args.command == "sdk-licenses":
            stage_licenses(args.qt_prefix, args.sources)
            return
        if not re.fullmatch(r"[A-Za-z0-9._+-]+", args.version):
            raise ValueError(f"Invalid WSJT-X release version: {args.version}")
        if args.command == "notices":
            write_notices(args.qt_prefix, args.version, args.output)
        else:
            write_source(args.version, args.output, args.archives, args.download_missing)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))


if __name__ == "__main__":
    main()
