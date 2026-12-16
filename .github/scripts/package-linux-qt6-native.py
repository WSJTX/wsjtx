#!/usr/bin/env python3
"""Produce release DEB and RPM packages with an application-private Qt 6 runtime."""

import argparse
from contextlib import contextmanager
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


def run(*args, **kwargs):
    return subprocess.run(args, check=True, text=True, **kwargs)


def is_elf(path):
    if not path.is_file() or path.is_symlink():
        return False
    with path.open("rb") as stream:
        return stream.read(4) == b"\x7fELF"


def resolve_tool(command, label):
    resolved = shutil.which(command)
    if not resolved:
        raise RuntimeError(f"Required {label} tool is not available: {command}")
    return resolved


@contextmanager
def writable_file(path):
    mode = path.stat().st_mode
    restore_mode = (mode & 0o200) == 0
    if restore_mode:
        path.chmod(mode | 0o200)
    try:
        yield
    finally:
        if restore_mode:
            path.chmod(mode)


def strip_and_set_rpath(path, strip_tool, rpath):
    if not is_elf(path):
        return False
    with writable_file(path):
        run(strip_tool, "--strip-unneeded", str(path))
        run("patchelf", "--set-rpath", rpath, str(path))
    return True


def stage_native(appdir, stage, qt_prefix, *, strip_tool="strip"):
    strip_bin = resolve_tool(strip_tool, "strip")
    shutil.copytree(appdir, stage, symlinks=True)
    commands = stage / "usr/bin"
    private = stage / "usr/lib/wsjtx"
    bindir = private / "bin"
    runtime = private / "qt6"
    libraries = runtime / "lib"
    libraries.mkdir(parents=True)
    commands.rename(bindir)
    commands.mkdir()
    (private / "share").symlink_to("../../share")
    for program in sorted(bindir.iterdir()):
        (commands / program.name).symlink_to(f"../lib/wsjtx/bin/{program.name}")
        strip_and_set_rpath(program, strip_bin, "$ORIGIN/../qt6/lib")

    for source in (qt_prefix / "lib").glob("libQt6*.so.6*"):
        shutil.copy2(source, libraries / source.name, follow_symlinks=False)
    for library in sorted(libraries.iterdir()):
        strip_and_set_rpath(library, strip_bin, "$ORIGIN")
    for directory in ("plugins", "translations"):
        shutil.copytree(qt_prefix / directory, runtime / directory, symlinks=True)
    for plugin in sorted((runtime / "plugins").rglob("*.so")):
        relative = os.path.relpath(libraries, plugin.parent)
        strip_and_set_rpath(plugin, strip_bin, f"$ORIGIN/{relative}")
    (bindir / "qt.conf").write_text(
        "[Paths]\nPrefix = ../qt6\nPlugins = plugins\nTranslations = translations\n"
    )
    return libraries


def deb_dependencies(stage, libraries, work):
    debian = work / "debian"
    debian.mkdir(exist_ok=True)
    arch = run("dpkg", "--print-architecture", capture_output=True).stdout.strip()
    (debian / "control").write_text(
        f"Source: wsjtx\nSection: hamradio\nPriority: optional\n"
        f"Maintainer: WSJT-X Developers <jtaylor@princeton.edu>\n\n"
        f"Package: wsjtx\nArchitecture: {arch}\nDescription: WSJT-X\n"
    )
    elf_paths = [path for path in sorted(stage.rglob("*")) if is_elf(path)]
    shlibs = []
    for library in sorted(libraries.glob("*.so.6")):
        shlibs.append(f"{library.name.removesuffix('.so.6')} 6 wsjtx\n")
    if not shlibs:
        raise RuntimeError("Qt 6 shared libraries are missing from the native package")
    (debian / "shlibs.local").write_text("".join(shlibs))
    env = {key: value for key, value in os.environ.items() if key != "LD_LIBRARY_PATH"}
    result = run(
        "dpkg-shlibdeps", "-O", "-S" + str(stage), "-l" + str(libraries), "-xwsjtx",
        *("-e" + str(path) for path in elf_paths), cwd=work, env=env, capture_output=True,
    )
    dependencies = result.stdout.strip().removeprefix("shlibs:Depends=")
    if not dependencies or re.search(r"(?:^|,\s*)(?:lib)?qt[56]", dependencies, re.I):
        raise RuntimeError(f"Unexpected dependencies for bundled Qt 6: {dependencies}")
    return "ca-certificates, " + dependencies


def openssl_dependencies(qt_prefix):
    if not (qt_prefix / "plugins/tls/libqopensslbackend.so").is_file():
        return "", ""
    # The Qt TLS plugin can load OpenSSL with dlopen, which package dependency
    # generators cannot detect. Debian Trixie renamed the library package.
    installed = run(
        "dpkg-query", "-W", "-f=${Package} ${db:Status-Status}\n", "libssl3*",
        capture_output=True,
    ).stdout.splitlines()
    deb = next((name for name in ("libssl3t64", "libssl3")
                if f"{name} installed" in installed), "")
    if not deb:
        raise RuntimeError("The Qt 6 OpenSSL plugin requires an installed libssl3 runtime")
    arch = run("dpkg", "--print-architecture", capture_output=True).stdout.strip()
    suffix = "()(64bit)" if arch in ("amd64", "arm64") else ""
    return f", {deb}", f", libcrypto.so.3{suffix}, libssl.so.3{suffix}"


def package(build, appdir, qt_prefix, name, *, strip_tool="strip"):
    with tempfile.TemporaryDirectory(prefix="linux-qt6-native-", dir=build) as temporary:
        work = Path(temporary)
        stage = work / "debian/wsjtx"
        stage.parent.mkdir()
        libraries = stage_native(appdir, stage, qt_prefix, strip_tool=strip_tool)
        deb_openssl, rpm_openssl = openssl_dependencies(qt_prefix)
        depend = deb_dependencies(stage, libraries, work) + deb_openssl
        common = (
            "cpack", "--config", str(build / "CPackConfig.cmake"),
            "-B", str(build), "-D", "CPACK_INSTALL_CMAKE_PROJECTS=",
            "-D", f"CPACK_INSTALLED_DIRECTORIES={stage};/",
            "-D", "CPACK_WSJT_PRIVATE_QT6=ON",
        )
        run(
            *common, "-G", "DEB", "-D", f"CPACK_DEBIAN_FILE_NAME={name}.deb",
            "-D", "CPACK_DEBIAN_PACKAGE_SHLIBDEPS=OFF",
            "-D", f"CPACK_DEBIAN_PACKAGE_DEPENDS={depend}",
            "-D", "CPACK_DEBIAN_PACKAGE_RECOMMENDS=at-spi2-core, dbus-user-session",
        )
        # RPM's ELF generator collects requirements only from executable files.
        for library in libraries.parent.rglob("*.so*"):
            if is_elf(library):
                library.chmod(0o755)
        run(
            *common, "-G", "RPM", "-D", f"CPACK_RPM_FILE_NAME={name}.rpm",
            "-D", f"CPACK_RPM_PACKAGE_REQUIRES=ca-certificates{rpm_openssl}",
            "-D", "CPACK_RPM_SPEC_MORE_DEFINE=%global __requires_exclude ^libQt6.*\n"
                  "%global __provides_exclude ^libQt6.*",
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", required=True, type=Path)
    parser.add_argument("--appdir", required=True, type=Path)
    parser.add_argument("--qt-prefix", required=True, type=Path)
    parser.add_argument("--name", required=True)
    parser.add_argument("--strip", default=os.environ.get("STRIP") or "strip")
    args = parser.parse_args()
    build = args.build_dir.resolve(strict=True)
    appdir = args.appdir.resolve(strict=True)
    qt_prefix = args.qt_prefix.resolve(strict=True)
    try:
        package(build, appdir, qt_prefix, args.name, strip_tool=args.strip)
    except subprocess.CalledProcessError as error:
        if error.stderr:
            raise SystemExit(error.stderr) from error
        raise


if __name__ == "__main__":
    main()
