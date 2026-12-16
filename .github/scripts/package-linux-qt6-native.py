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


# Embedded/headless-framebuffer/remote-display plugins excluded from desktop
# Linux packages. Desktop XCB, Wayland (when built), offscreen, SQLite, TLS,
# imageformats, iconengines, printing, input methods, desktop portals, and
# network information plugins are preserved.
EXCLUDED_PLUGIN_DIRS = frozenset({"egldeviceintegrations", "generic"})
EXCLUDED_PLATFORM_PLUGINS = frozenset({
    "libqeglfs.so",
    "libqlinuxfb.so",
    "libqminimal.so",
    "libqminimalegl.so",
    "libqvkkhrdisplay.so",
    "libqvnc.so",
})

# Runtime Qt translation catalog prefixes kept across all locales. Development-
# tool catalogs (assistant, designer, linguist, qt_help) and catalogs for
# unbuilt Qt modules (qtconnectivity, qtdeclarative, qtlocation, qtwebengine)
# are excluded. Every qt_<locale>.qm aggregate catalog in Qt 6.12 references
# only qtbase and qtmultimedia.
RUNTIME_TRANSLATION_PREFIXES = (
    "qt_",
    "qtbase_",
    "qtmultimedia_",
    "qtserialport_",
    "qtwebsockets_",
)
EXCLUDED_TRANSLATION_PREFIXES = ("qt_help_",)
NEEDED_RE = re.compile(r"\(NEEDED\)\s+Shared library:\s+\[([^\]]+)\]")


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


def elf_needed(path, readelf_tool):
    env = os.environ.copy()
    env["LC_ALL"] = "C"
    output = run(readelf_tool, "-dW", str(path), capture_output=True, env=env).stdout
    return NEEDED_RE.findall(output)


def copy_qt_plugins(source_plugins, dest_plugins):
    dest_plugins.mkdir(parents=True, exist_ok=True)
    for entry in sorted(source_plugins.iterdir()):
        if entry.name in EXCLUDED_PLUGIN_DIRS:
            continue
        if entry.is_dir() and not entry.is_symlink():
            ignore = (
                shutil.ignore_patterns(*EXCLUDED_PLATFORM_PLUGINS)
                if entry.name == "platforms"
                else None
            )
            shutil.copytree(entry, dest_plugins / entry.name, symlinks=True, ignore=ignore)
        else:
            shutil.copy2(entry, dest_plugins / entry.name, follow_symlinks=False)


def copy_required_qt_libraries(source_libs, dest_libs, roots, readelf_tool):
    resolved_source_libs = source_libs.resolve(strict=True)
    queue = list(roots)
    visited = set()
    copied_sonames = set()
    while queue:
        current = queue.pop()
        if current in visited:
            continue
        visited.add(current)
        for soname in elf_needed(current, readelf_tool):
            if not (soname.startswith("libQt6") and ".so.6" in soname):
                continue
            if soname in copied_sonames:
                continue
            source = source_libs / soname
            if not source.exists():
                raise RuntimeError(f"Required Qt 6 library is missing from {source_libs}: {soname}")
            copied_sonames.add(soname)
            cursor = resolved_source_libs / source.name
            seen_links = set()
            while cursor.is_symlink():
                if cursor in seen_links:
                    raise RuntimeError(f"Symlink cycle in Qt 6 library directory: {source}")
                seen_links.add(cursor)
                next_cursor = cursor.parent / os.readlink(cursor)
                if next_cursor.parent.resolve(strict=True) != resolved_source_libs:
                    raise RuntimeError(f"Qt 6 library symlink escapes {source_libs}: {source}")
                target = dest_libs / cursor.name
                if not target.exists() and not target.is_symlink():
                    target.symlink_to(next_cursor.name)
                cursor = resolved_source_libs / next_cursor.name
            real_source = cursor.resolve(strict=True)
            if real_source.parent != resolved_source_libs:
                raise RuntimeError(f"Qt 6 library resolves outside {source_libs}: {source}")
            real_dest = dest_libs / real_source.name
            if not real_dest.exists():
                shutil.copy2(real_source, real_dest, follow_symlinks=False)
            queue.append(real_source)
    if not copied_sonames:
        raise RuntimeError("No Qt 6 shared library dependencies were discovered for staging")


def copy_qt_translations(source_translations, dest_translations):
    dest_translations.mkdir(parents=True, exist_ok=True)
    copied_qtbase = 0
    for entry in sorted(source_translations.iterdir()):
        if not entry.name.endswith(".qm"):
            continue
        if not entry.name.startswith(RUNTIME_TRANSLATION_PREFIXES):
            continue
        if entry.name.startswith(EXCLUDED_TRANSLATION_PREFIXES):
            continue
        shutil.copy2(entry, dest_translations / entry.name, follow_symlinks=False)
        if entry.name.startswith("qtbase_"):
            copied_qtbase += 1
    if copied_qtbase == 0:
        raise RuntimeError(f"No qtbase_*.qm translations found in {source_translations}")


def stage_native(appdir, stage, qt_prefix, *, strip_tool="strip", readelf_tool="readelf"):
    strip_bin = resolve_tool(strip_tool, "strip")
    readelf_bin = resolve_tool(readelf_tool, "readelf")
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
    staged_programs = []
    for program in sorted(bindir.iterdir()):
        (commands / program.name).symlink_to(f"../lib/wsjtx/bin/{program.name}")
        if strip_and_set_rpath(program, strip_bin, "$ORIGIN/../qt6/lib"):
            staged_programs.append(program)

    copy_qt_plugins(qt_prefix / "plugins", runtime / "plugins")
    staged_plugins = []
    for plugin in sorted((runtime / "plugins").rglob("*.so")):
        relative = os.path.relpath(libraries, plugin.parent)
        if strip_and_set_rpath(plugin, strip_bin, f"$ORIGIN/{relative}"):
            staged_plugins.append(plugin)

    copy_required_qt_libraries(
        qt_prefix / "lib", libraries, staged_programs + staged_plugins, readelf_bin
    )
    for library in sorted(libraries.iterdir()):
        strip_and_set_rpath(library, strip_bin, "$ORIGIN")

    copy_qt_translations(qt_prefix / "translations", runtime / "translations")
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


def package(build, appdir, qt_prefix, name, *, strip_tool="strip", readelf_tool="readelf"):
    with tempfile.TemporaryDirectory(prefix="linux-qt6-native-", dir=build) as temporary:
        work = Path(temporary)
        stage = work / "debian/wsjtx"
        stage.parent.mkdir()
        libraries = stage_native(
            appdir, stage, qt_prefix, strip_tool=strip_tool, readelf_tool=readelf_tool
        )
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
            "-D", "CPACK_DEBIAN_COMPRESSION_TYPE=xz",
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
            "-D", "CPACK_RPM_COMPRESSION_TYPE=xz",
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
    parser.add_argument("--readelf", default=os.environ.get("READELF") or "readelf")
    args = parser.parse_args()
    build = args.build_dir.resolve(strict=True)
    appdir = args.appdir.resolve(strict=True)
    qt_prefix = args.qt_prefix.resolve(strict=True)
    try:
        package(
            build, appdir, qt_prefix, args.name,
            strip_tool=args.strip, readelf_tool=args.readelf,
        )
    except subprocess.CalledProcessError as error:
        if error.stderr:
            raise SystemExit(error.stderr) from error
        raise


if __name__ == "__main__":
    main()
