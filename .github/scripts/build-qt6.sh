#!/usr/bin/env bash
set -euo pipefail

usage() {
  cat <<'USAGE'
Usage: build-qt6.sh --prefix PATH --work-root PATH [--jobs N] [--deployment-target 14.4]
                    [--bundled-jpeg] [--controlled-macos] [--pulse-device-fixes] [--release-security-fixes]
                    [--clean-build-dirs] [--resume-recipe-update REASON]

Builds public Qt 6.12.1 for native Linux, macOS, or MSYS2 UCRT64.
Sources, configure/build logs and resumable Ninja trees remain in --work-root unless
--clean-build-dirs removes each module's archive and Ninja build directory after install.
--bundled-jpeg uses the bundled JPEG library in Qt's image format plugin.
--release-security-fixes applies the pinned public security backports and stages license files.
--pulse-device-fixes builds Linux audio with patched PulseAudio and opt-in native PipeWire.
All SDKs preserve capture duration beyond 2^31 frames.
Windows SDKs apply the WASAPI sound-effect completion patch.
USAGE
}

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
version=6.12.1
prefix=""
work_root=""
jobs="${CMAKE_BUILD_PARALLEL_LEVEL:-2}"
deployment_target=""
windows=0
resume_reason=""
controlled_macos=0
bundled_jpeg=0
pulse_device_fixes=0
clean_build_dirs=0
release_security_fixes=0
capture_patch_sha256=0676e9404eaad1aa4d6f5cf9172f0e40027908fafd6c3dc79aedf785a9c04494
capture_patch="$script_dir/../patches/qt6/qt6.12.1-capture-duration.patch"
pulse_patch_sha256=34057e431d4bce191c1d4f9decac9ff737034a2473baa9411a08f5b4ed9d3773
pulse_patch="$script_dir/../patches/qt6/qt6.12.1-pulse-device-fixes.patch"
pipewire_patch_sha256=fb58aa20e524a0406d7bd51162e50763250abdca628cb8f22ff3039e3ec2abfb
pipewire_patch="$script_dir/../patches/qt6/qt6.12.1-pipewire-opt-in.patch"
pulse_drain_patch_sha256=762040a42dbc880b04f277caf5a59b3ad53433501c7e61b8e6534f3938f38af6
pulse_drain_patch="$script_dir/../patches/qt6/qt6.12.1-pulse-soundeffect-drain.patch"
wasapi_drain_patch_sha256=d642ac3a6d63cc217f81e5ba614d3f182fce55f7fac1b2998a14fdb44489adca
wasapi_drain_patch="$script_dir/../patches/qt6/qt6.12.1-wasapi-soundeffect-drain.patch"
while [ "$#" -gt 0 ]; do
  case "$1" in
    --prefix|--work-root|--jobs|--deployment-target|--resume-recipe-update)
      if [ "$#" -lt 2 ]; then usage >&2; exit 2; fi
      case "$1" in
        --prefix) prefix="$2" ;;
        --work-root) work_root="$2" ;;
        --jobs) jobs="$2" ;;
        --deployment-target) deployment_target="$2" ;;
        --resume-recipe-update) resume_reason="$2" ;;
      esac
      shift 2 ;;
    --help|-h) usage; exit 0 ;;
    --bundled-jpeg) bundled_jpeg=1; shift ;;
    --controlled-macos) controlled_macos=1; shift ;;
    --pulse-device-fixes) pulse_device_fixes=1; shift ;;
    --clean-build-dirs) clean_build_dirs=1; shift ;;
    --release-security-fixes) release_security_fixes=1; shift ;;
    *) echo "Unknown argument: $1" >&2; usage >&2; exit 2 ;;
  esac
done
if [[ "$prefix" != /* || "$work_root" != /* || ! "$jobs" =~ ^[1-9][0-9]*$ ]]; then
  usage >&2
  exit 2
fi
platform="$(uname -s)"
architecture="$(uname -m)"
case "$platform:$architecture" in
  Darwin:arm64|Darwin:x86_64)
    if [ "$deployment_target" != 14.4 ]; then
      echo "macOS Qt 6.12 builds require --deployment-target 14.4" >&2
      exit 2
    fi
    export MACOSX_DEPLOYMENT_TARGET="$deployment_target"
    ;;
  Linux:x86_64|Linux:aarch64|Linux:armv7l)
    if [ -n "$deployment_target" ]; then
      echo "--deployment-target is only valid on macOS" >&2
      exit 2
    fi
    ;;
  MINGW64_NT-*:x86_64|MINGW32_NT-*:x86_64)
    if [ "${MSYSTEM:-}" != UCRT64 ] || [ "${MINGW_PREFIX:-}" != /ucrt64 ]; then
      echo "Native Windows builds require an initialized MSYS2 UCRT64 shell" >&2
      exit 2
    fi
    if [ -n "$deployment_target" ]; then
      echo "--deployment-target is only valid on macOS" >&2
      exit 2
    fi
    test "$(gcc -dumpmachine)" = x86_64-w64-mingw32
    for tool in gcc g++ cmake ninja python3; do
      case "$(command -v "$tool")" in
        /ucrt64/bin/*) ;;
        *) echo "Expected $tool from the selected UCRT64 root" >&2; exit 1 ;;
      esac
    done
    windows=1
    ;;
  *) echo "Unsupported native Qt 6 build platform" >&2; exit 2 ;;
esac
if [ "$controlled_macos" = 1 ] && [ "$platform" != Darwin ]; then
  echo "--controlled-macos requires a macOS build host" >&2
  exit 2
fi
if [ "$pulse_device_fixes" = 1 ] && [ "$platform" != Linux ]; then
  echo "--pulse-device-fixes requires native Linux and the pinned Qt 6.12.1 source" >&2
  exit 2
fi
for command in cmake ninja python3 curl tar patch; do
  command -v "$command" >/dev/null
done

mkdir -p "$work_root" "$prefix"
work_root="$(cd "$work_root" && pwd)"
prefix="$(cd "$prefix" && pwd)"
if [[ "$prefix" == "$work_root" || "$prefix" == "$work_root"/* ]]; then
  echo "Install prefix must be separate from the source/build work root" >&2
  exit 2
fi
controlled_args=()
if [ "$controlled_macos" = 1 ]; then
  bundled_jpeg=1
  for variable in CFLAGS CXXFLAGS LDFLAGS; do
    if [ -n "${!variable:-}" ]; then
      echo "Controlled macOS builds require an unset $variable" >&2
      exit 2
    fi
  done
  CC="$(xcrun --find clang)"
  CXX="$(xcrun --find clang++)"
  export CC CXX
  sdk_path="$(xcrun --show-sdk-path)"
  mkdir -p "$work_root/empty-pkgconfig"
  export PKG_CONFIG_LIBDIR="$work_root/empty-pkgconfig"
  unset CMAKE_PREFIX_PATH CMAKE_FRAMEWORK_PATH CMAKE_LIBRARY_PATH CMAKE_INCLUDE_PATH
  unset CMAKE_TOOLCHAIN_FILE QT_ADDITIONAL_PACKAGES_PREFIX_PATH QT_ADDITIONAL_HOST_PACKAGES_PREFIX_PATH
  unset PKG_CONFIG_PATH CPATH C_INCLUDE_PATH CPLUS_INCLUDE_PATH OBJC_INCLUDE_PATH LIBRARY_PATH
  unset PKG_CONFIG_SYSROOT_DIR
  unset DYLD_LIBRARY_PATH DYLD_FRAMEWORK_PATH
  controlled_args+=(
    -DCMAKE_C_COMPILER="$CC" -DCMAKE_CXX_COMPILER="$CXX" -DCMAKE_OSX_SYSROOT="$sdk_path"
    -DCMAKE_IGNORE_PREFIX_PATH='/opt/homebrew;/usr/local'
    -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF
    -DCMAKE_MAKE_PROGRAM="$(command -v ninja)" -DPython3_EXECUTABLE="$(command -v python3)"
  )
fi

hash_file() {
  python3 - "$1" <<'PY'
import hashlib
import sys
with open(sys.argv[1], "rb") as stream:
    digest = hashlib.file_digest(stream, "sha256") if hasattr(hashlib, "file_digest") else None
    if digest is None:
        digest = hashlib.sha256()
        for chunk in iter(lambda: stream.read(1048576), b""):
            digest.update(chunk)
print(digest.hexdigest())
PY
}

input_file="$work_root/recipe-inputs.new"
{
  printf 'version=%s\nprefix=%s\nplatform=%s\narchitecture=%s\ndeployment_target=%s\n' \
    "$version" "$prefix" "$platform" "$architecture" "$deployment_target"
  printf 'recipe_sha256=%s\nmodules_sha256=%s\n' \
    "$(hash_file "${BASH_SOURCE[0]}")" "$(hash_file "$script_dir/qt6-source-modules.tsv")"
  printf 'wsjtx_capture_duration_sha256=%s\n' "$capture_patch_sha256"
  printf 'CC=%s\nCXX=%s\nCFLAGS=%s\nCXXFLAGS=%s\nLDFLAGS=%s\n' \
    "${CC:-}" "${CXX:-}" "${CFLAGS:-}" "${CXXFLAGS:-}" "${LDFLAGS:-}"
  "${CC:-cc}" --version
  "${CXX:-c++}" --version
  cmake --version
  if [ -f /etc/os-release ]; then cat /etc/os-release; fi
  if [ "$windows" = 1 ]; then
    printf 'MSYS2_ROOT=%s\n' "$(cygpath -am /)"
    printf 'wsjtx_soundeffect_drain_sha256=%s\nwsjtx_wasapi_drain_sha256=%s\n' \
      "$pulse_drain_patch_sha256" "$wasapi_drain_patch_sha256"
    pacman -Q
  fi
  if [ "$controlled_macos" = 1 ]; then
    printf 'controlled_macos=1\nignored_runtime_prefixes=/opt/homebrew;/usr/local\nSDK=%s\n' "$sdk_path"
    xcodebuild -version
  fi
  if [ "$bundled_jpeg" = 1 ]; then
    printf 'qtbase_libjpeg=qt\n'
  fi
  if [ "$pulse_device_fixes" = 1 ]; then
    printf 'wsjtx_pulse_device_fixes=1\nwsjtx_audio_patch_sha256=%s\nwsjtx_pulse_drain_sha256=%s\n' \
      "$pulse_patch_sha256" "$pulse_drain_patch_sha256"
    printf 'wsjtx_pipewire_opt_in_sha256=%s\n' "$pipewire_patch_sha256"
  fi
  if [ "$release_security_fixes" = 1 ]; then
    printf 'security_manifest_sha256=%s\nsecurity_applier_sha256=%s\n' \
      "$(hash_file "$script_dir/qt6-security-patches.tsv")" \
      "$(hash_file "$script_dir/apply-qt6-security-patches.sh")"
    printf 'license_packager_sha256=%s\n' "$(hash_file "$script_dir/package-qt6-release-source.py")"
  fi
} > "$input_file"
if [ -f "$work_root/recipe-inputs.txt" ]; then
  if ! cmp -s "$input_file" "$work_root/recipe-inputs.txt"; then
    if [ -z "$resume_reason" ]; then
      echo "Build inputs changed; use a new work root/prefix or explicitly audit a recipe repair" >&2
      exit 1
    fi
    python3 - "$work_root" "$resume_reason" <<'PY'
from pathlib import Path
import datetime
import os
import sys

root = Path(sys.argv[1])
old = (root / "recipe-inputs.txt").read_bytes()
new = (root / "recipe-inputs.new").read_bytes()
def stable_lines(data):
    return [line for line in data.splitlines()
            if not line.startswith((b"recipe_sha256=", b"modules_sha256="))]
if stable_lines(old) != stable_lines(new):
    raise SystemExit("Recipe repair cannot change compiler, platform, version, prefix or flags")
stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
receipt = root / "recipe-updates" / f"{stamp}-{os.getpid()}"
receipt.mkdir(parents=True)
(receipt / "previous-inputs.txt").write_bytes(old)
(receipt / "updated-inputs.txt").write_bytes(new)
(receipt / "reason.txt").write_text(sys.argv[2] + "\n", encoding="utf-8")
(root / "recipe-inputs.new").replace(root / "recipe-inputs.txt")
print(f"Recorded explicit recipe repair: {receipt}")
PY
    input_file=""
  fi
  if [ -n "$input_file" ]; then rm "$input_file"; fi
else
  if [ -n "$(ls -A "$prefix")" ]; then
    echo "Refusing to install into an unrelated nonempty prefix: $prefix" >&2
    exit 1
  fi
  mv "$input_file" "$work_root/recipe-inputs.txt"
fi

exec > >(tee -a "$work_root/build.log") 2>&1
mkdir -p "$work_root/archives" "$work_root/sources" "$work_root/build"
: > "$work_root/built-modules.tsv"
: > "$work_root/qt6-applied-patches.tsv"
apply_module_patch() {
  local module="$1" source_dir="$2" module_patch="$3" module_patch_sha256="$4"
  local patch_stamp="$source_dir/.wsjtx-${module_patch##*/}.sha256"
  if [ "$(hash_file "$module_patch")" != "$module_patch_sha256" ]; then
    echo "Qt SDK patch SHA-256 mismatch: ${module_patch##*/}" >&2
    exit 1
  fi
  if [ -f "$patch_stamp" ]; then
    test "$(cat "$patch_stamp")" = "$module_patch_sha256"
  else
    patch --directory "$source_dir" --batch --forward --fuzz=0 -p1 --dry-run --input "$module_patch"
    patch --directory "$source_dir" --batch --forward --fuzz=0 -p1 --input "$module_patch"
    printf '%s\n' "$module_patch_sha256" > "$patch_stamp"
  fi
  mkdir -p "$work_root/qt6-applied-patches"
  cp "$module_patch" "$work_root/qt6-applied-patches/${module_patch##*/}"
  printf '%s\t%s\t.github/patches/qt6/%s\n' \
    "$module" "$module_patch_sha256" "${module_patch##*/}" >> "$work_root/qt6-applied-patches.tsv"
}

base_url="https://download.qt.io/archive/qt/${version%.*}/$version/submodules"
while IFS=$'\t' read -r module checksum; do
  [[ -z "$module" || "$module" == \#* ]] && continue
  if [ "$module" = qtactiveqt ] && [ "$windows" != 1 ]; then
    continue
  fi
  archive_name="$module-everywhere-src-$version.tar.xz"
  archive="$work_root/archives/$archive_name"
  if [ ! -f "$archive" ]; then
    curl -L --fail --retry 3 --output "$archive.part" "$base_url/$archive_name"
    mv "$archive.part" "$archive"
  fi
  if [ "$(hash_file "$archive")" != "$checksum" ]; then
    echo "Source SHA-256 mismatch: $archive" >&2
    exit 1
  fi
  source_dir="$work_root/sources/$module-everywhere-src-$version"
  if [ ! -d "$source_dir" ]; then
    tar -xf "$archive" -C "$work_root/sources"
  fi
  if [ "$clean_build_dirs" = 1 ]; then
    rm -f "$archive"
  fi
  if [ ! -d "$source_dir" ]; then
    echo "Missing extracted source directory for $module" >&2
    exit 1
  fi
  if [ "$module" = qtmultimedia ]; then
    apply_module_patch "$module" "$source_dir" "$capture_patch" "$capture_patch_sha256"
    if [ "$pulse_device_fixes" = 1 ]; then
      apply_module_patch "$module" "$source_dir" "$pulse_patch" "$pulse_patch_sha256"
      apply_module_patch "$module" "$source_dir" "$pipewire_patch" "$pipewire_patch_sha256"
    fi
    if [ "$pulse_device_fixes" = 1 ] || [ "$windows" = 1 ]; then
      apply_module_patch "$module" "$source_dir" "$pulse_drain_patch" "$pulse_drain_patch_sha256"
    fi
    if [ "$windows" = 1 ]; then
      apply_module_patch "$module" "$source_dir" "$wasapi_drain_patch" "$wasapi_drain_patch_sha256"
    fi
  fi
  if [ "$release_security_fixes" = 1 ]; then
    bash "$script_dir/apply-qt6-security-patches.sh" "$module" "$source_dir" "$work_root" \
      >> "$work_root/qt6-applied-patches.tsv"
  fi
  build_dir="$work_root/build/$module"
  module_args=()
  case "$module" in
    qtbase)
      module_args+=(
        -DBUILD_SHARED_LIBS=ON -DFEATURE_sql_sqlite=ON -DFEATURE_system_sqlite=OFF
        -DFEATURE_sql_mysql=OFF -DFEATURE_sql_psql=OFF
        -DINPUT_libmd4c=qt -DFEATURE_system_textmarkdownreader=OFF
      )
      if [ "$bundled_jpeg" = 1 ]; then
        module_args+=(-DINPUT_libjpeg=qt -DFEATURE_system_jpeg=OFF)
      fi
      if [ "$controlled_macos" = 1 ]; then
        module_args+=(
          -DFEATURE_system_zlib=OFF -DINPUT_libpng=qt
          -DINPUT_freetype=qt -DINPUT_harfbuzz=qt -DINPUT_pcre=qt
          -DINPUT_doubleconversion=qt -DINPUT_libb2=qt
          -DFEATURE_icu=OFF -DFEATURE_zstd=OFF -DFEATURE_glib=OFF -DFEATURE_libproxy=OFF
          -DFEATURE_openssl=OFF -DFEATURE_openssl_linked=OFF -DFEATURE_openssl_hash=OFF
          -DFEATURE_securetransport=ON -DFEATURE_ssl=ON -DFEATURE_brotli=OFF
          -DFEATURE_sql_odbc=OFF
        )
      fi
      ;;
    qtmultimedia)
      module_args+=(-DFEATURE_ffmpeg=OFF -DFEATURE_gstreamer=OFF)
      if [ "$pulse_device_fixes" = 1 ]; then
        module_args+=(-DFEATURE_pulseaudio=ON -DFEATURE_pipewire=ON -DFEATURE_pipewire_symbolloader=ON)
      fi
      ;;
    qttools)
      module_args+=(
        -DFEATURE_assistant=OFF -DFEATURE_designer=OFF -DFEATURE_clang=OFF
        -DFEATURE_distancefieldgenerator=OFF -DFEATURE_linguist=ON
      ) ;;
  esac
  if [ -n "$deployment_target" ]; then
    module_args+=(-DCMAKE_OSX_DEPLOYMENT_TARGET="$deployment_target" -DCMAKE_OSX_ARCHITECTURES="$architecture")
  fi
  printf '\nConfiguring %s %s\n' "$module" "$version"
  cmake -S "$source_dir" -B "$build_dir" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" \
    -DCMAKE_PREFIX_PATH="$prefix" -DQT_BUILD_TESTS=OFF -DQT_BUILD_EXAMPLES=OFF \
    -DCMAKE_DISABLE_FIND_PACKAGE_Qt6Qml=ON -DCMAKE_DISABLE_FIND_PACKAGE_Qt6Quick=ON \
    -DCMAKE_DISABLE_FIND_PACKAGE_Qt6QuickControls2=ON -DCMAKE_DISABLE_FIND_PACKAGE_Qt6ShaderTools=OFF \
    "${controlled_args[@]}" "${module_args[@]}"
  cmake --build "$build_dir" --parallel "$jobs"
  cmake --install "$build_dir"
  if [ "$clean_build_dirs" = 1 ]; then
    rm -rf "$build_dir"
  fi
  printf '%s\t%s\n' "$module" "$checksum" >> "$work_root/built-modules.tsv"
done < "$script_dir/qt6-source-modules.tsv"

actual_version="$("$prefix/bin/qtpaths" --qt-version)"
if [ "$actual_version" != "$version" ]; then
  echo "Qt version mismatch: expected $version, got $actual_version" >&2
  exit 1
fi
cp "$script_dir/qt6-source-modules.tsv" "$prefix/qt6-source-modules.tsv"
cp "$work_root/built-modules.tsv" "$prefix/qt6-built-modules.tsv"
cp "$work_root/recipe-inputs.txt" "$prefix/qt6-recipe-inputs.txt"
if [ "$controlled_macos" = 1 ]; then
  python3 - "$prefix" <<'PY'
from pathlib import Path
import json
import subprocess
import sys

root = Path(sys.argv[1])
magic = {b"\xcf\xfa\xed\xfe", b"\xce\xfa\xed\xfe", b"\xfe\xed\xfa\xcf", b"\xfe\xed\xfa\xce",
         b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca", b"\xca\xfe\xba\xbf", b"\xbf\xba\xfe\xca"}
files = []
for path in sorted(root.rglob("*")):
    if not path.is_file() or path.is_symlink():
        continue
    with path.open("rb") as stream:
        if stream.read(4) not in magic:
            continue
    dependencies = subprocess.check_output(["otool", "-L", str(path)], text=True)
    if any(prefix in dependencies for prefix in ("/opt/homebrew/", "/usr/local/")):
        raise SystemExit("Uncontrolled macOS runtime dependency: " + str(path) + "\n" + dependencies)
    files.append({"file": str(path.relative_to(root)), "dependencies": dependencies.splitlines()[1:]})
if not files:
    raise SystemExit("Controlled Qt prefix contains no Mach-O files")
(root / "qt6-controlled-runtime-audit.json").write_text(json.dumps(files, indent=2) + "\n")
PY
fi
{
  if [ "$release_security_fixes" = 1 ]; then
    printf 'security_manifest_sha256=%s\n' "$(hash_file "$script_dir/qt6-security-patches.tsv")"
  else
    printf 'No additional security patches applied.\n'
  fi
  printf 'wsjtx_capture_duration_patch=%s\nwsjtx_capture_duration_sha256=%s\n' \
    "${capture_patch##*/}" "$capture_patch_sha256"
  if [ "$pulse_device_fixes" = 1 ]; then
    printf 'wsjtx_audio_patch=qt6.12.1-pulse-device-fixes.patch\nwsjtx_audio_patch_sha256=%s\n' "$pulse_patch_sha256"
    printf 'wsjtx_pipewire_opt_in_patch=%s\nwsjtx_pipewire_opt_in_sha256=%s\n' \
      "${pipewire_patch##*/}" "$pipewire_patch_sha256"
    printf 'wsjtx_pulse_drain_patch=%s\nwsjtx_pulse_drain_sha256=%s\n' \
      "${pulse_drain_patch##*/}" "$pulse_drain_patch_sha256"
    cp "$pulse_patch" "$prefix/qt6.12.1-pulse-device-fixes.patch"
  elif [ "$windows" = 1 ]; then
    printf 'wsjtx_soundeffect_drain_patch=%s\nwsjtx_soundeffect_drain_sha256=%s\n' \
      "${pulse_drain_patch##*/}" "$pulse_drain_patch_sha256"
    printf 'wsjtx_wasapi_drain_patch=%s\nwsjtx_wasapi_drain_sha256=%s\n' \
      "${wasapi_drain_patch##*/}" "$wasapi_drain_patch_sha256"
  else
    printf 'wsjtx_audio_patch_sha256=none\n'
  fi
} > "$prefix/qt6-patches.txt"
cp "$work_root/qt6-applied-patches.tsv" "$prefix/qt6-applied-patches.tsv"
if [ -d "$work_root/qt6-applied-patches" ]; then
  mkdir -p "$prefix/qt6-applied-patches"
  cp "$work_root"/qt6-applied-patches/*.patch "$prefix/qt6-applied-patches/"
fi
if [ "$pulse_device_fixes" = 1 ]; then
  python3 "$script_dir/package-qt6-release-source.py" verify-linux-audio --qt-prefix "$prefix"
fi
if [ "$release_security_fixes" = 1 ]; then
  cp "$script_dir/qt6-security-patches.tsv" "$prefix/qt6-security-patches.tsv"
  python3 "$script_dir/package-qt6-release-source.py" sdk-licenses --qt-prefix "$prefix" --sources "$work_root/sources"
fi
printf '%s\n' "$actual_version" > "$work_root/complete"
echo "Installed Qt $version at $prefix"
