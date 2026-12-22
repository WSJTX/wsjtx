#!/bin/bash
# Shared acceptance checks for Linux build products.

linux_validation_error() {
  echo "::error::$*" >&2
  return 1
}

validate_linux_boost_dynamic() {
  local label="$1" dynamic="$2"
  if printf '%s\n' "$dynamic" | awk '/\(NEEDED\)/ && /\[libboost_/ { found=1 } END { exit !found }'; then
    linux_validation_error "$label imports a Boost shared library"
    return 1
  fi
}

validate_linux_boost_dependencies() {
  local label="$1" dependencies="$2"
  if [[ "$(printf '%s' "$dependencies" | tr '[:upper:]' '[:lower:]')" == *boost* ]]; then
    linux_validation_error "$label declares a Boost runtime dependency: $dependencies"
    return 1
  fi
}

validate_linux_glibc_versions() {
  local label=$1 versions=$2 ceiling=$3 version comparison
  command -v dpkg >/dev/null || {
    linux_validation_error "$label cannot verify glibc requirements without dpkg"
    return 1
  }
  versions=$(printf '%s\n' "$versions" | awk '
    /^Version needs section/ { needs = 1; next }
    /^Version (definition|symbols) section/ { needs = 0 }
    needs { print }
  ') || return
  if [[ "$versions" == *GLIBC_PRIVATE* ]]; then
    linux_validation_error "$label requires a private glibc symbol"
    return 1
  fi
  while [[ "$versions" =~ GLIBC_([0-9]+\.[0-9]+(\.[0-9]+)?) ]]; do
    version=${BASH_REMATCH[1]}
    versions=${versions#*"${BASH_REMATCH[0]}"}
    if dpkg --compare-versions "$version" gt "$ceiling"; then
      linux_validation_error "$label requires GLIBC_$version, above ceiling $ceiling"
      return 1
    else
      comparison=$?
      if [ "$comparison" -ne 1 ]; then
        linux_validation_error "$label cannot compare GLIBC_$version with ceiling $ceiling (dpkg exited $comparison)"
        return 1
      fi
    fi
  done
}

validate_linux_static_boost_tree() {
  local root="$1" path metadata dynamic versions
  local readelf_command="${READELF:-readelf}"
  while IFS= read -r -d '' path; do
    case "${path##*/}" in
      libboost_*) linux_validation_error "Unexpected bundled Boost library: $path"; return 1 ;;
    esac
    [ -f "$path" ] || continue
    metadata=$(file -- "$path") || return
    [[ "$metadata" == *ELF* && "$metadata" != *relocatable* ]] || continue
    dynamic=$("$readelf_command" -dW -- "$path") || return
    validate_linux_boost_dynamic "$path" "$dynamic" || return
    versions=$("$readelf_command" -VW -- "$path") || return
    if [ -n "${LINUX_GLIBC_CEILING:-}" ]; then
      validate_linux_glibc_versions "$path" "$versions" "$LINUX_GLIBC_CEILING" || return
    fi
    printf 'Runtime symbol requirements: %s\n' "$path"
    printf '%s\n' "$versions" | awk '
      /^Version needs section/ { needs = 1; next }
      /^Version (definition|symbols) section/ { needs = 0 }
      needs && /Name: (GLIBC|GLIBCXX|CXXABI|GFORTRAN|GOMP)_/ { print }
    '
  done < <(find "$root" \( -type f -o -type l \) -print0)
}

validate_elf_metadata() {
  local arch="$1"
  local path="$2"
  local file_output="$3"
  local header_output="$4"
  local program_output="$5"

  case "$arch" in
    armhf)
      [[ "$file_output" == *"ELF 32-bit"* ]] || {
        linux_validation_error "$path is not ELF32"
        return 1
      }
      [[ "$file_output" == *"ARM, EABI5"* ]] || {
        linux_validation_error "$path is not ARM EABI5"
        return 1
      }
      [[ "$header_output" == *"Class:"*"ELF32"* ]] || {
        linux_validation_error "$path has the wrong ELF class for armhf"
        return 1
      }
      [[ "$header_output" == *"Machine:"*"ARM"* ]] || {
        linux_validation_error "$path has the wrong ELF machine for armhf"
        return 1
      }
      [[ "$header_output" == *"Version5 EABI"* ]] || {
        linux_validation_error "$path does not use EABI5"
        return 1
      }
      [[ "$header_output" == *"hard-float ABI"* ]] || {
        linux_validation_error "$path does not use the ARM hard-float ABI"
        return 1
      }
      if [[ "$file_output" == *"executable"*"dynamically linked"* ]] &&
        [[ "$program_output" != *"/lib/ld-linux-armhf.so.3"* ]]; then
        linux_validation_error "$path does not request /lib/ld-linux-armhf.so.3"
        return 1
      fi
      ;;
    x86_64)
      [[ "$file_output" == *"ELF 64-bit"* && "$file_output" == *"x86-64"* ]] || {
        linux_validation_error "$path is not a 64-bit x86-64 ELF"
        return 1
      }
      ;;
    aarch64)
      [[ "$file_output" == *"ELF 64-bit"* && "$file_output" == *"ARM aarch64"* ]] || {
        linux_validation_error "$path is not a 64-bit AArch64 ELF"
        return 1
      }
      ;;
    *)
      linux_validation_error "Unsupported Linux architecture: $arch"
      return 2
      ;;
  esac
}

validate_elf_executable() {
  local arch="$1"
  local path="$2"
  local file_output
  local header_output
  local program_output
  local dynamic_output

  if [ ! -x "$path" ]; then
    linux_validation_error "Required executable is missing: $path"
    return 1
  fi

  file_output=$(file -- "$path") || return
  header_output=$(readelf -hW -- "$path") || return
  program_output=$(readelf -lW -- "$path") || return
  echo "$file_output"
  validate_elf_metadata "$arch" "$path" "$file_output" "$header_output" "$program_output" || return
  dynamic_output=$(readelf -dW -- "$path") || return
  validate_linux_boost_dynamic "$path" "$dynamic_output" || return
  if [ "${path##*/}" = jt9 ]; then
    if printf '%s\n' "$dynamic_output" | awk '/\(NEEDED\)/ && /\[libQt/ { found=1 } END { exit found ? 0 : 1 }'; then
      linux_validation_error "$path must not depend on Qt"
      return 1
    fi
  fi
}

validate_armhf_elf_tree() {
  local root="$1" distro="$2" ceiling path metadata header program dynamic versions version
  local readelf_command="${READELF:-readelf}" elf_count=0
  case "$distro" in
    bookworm) ceiling=2.36 ;;
    trixie) ceiling=2.41 ;;
    *) linux_validation_error "Unknown ARMHF distro: $distro"; return 2 ;;
  esac
  validate_linux_static_boost_tree "$root" || return
  while IFS= read -r -d '' path; do
    metadata=$(file -- "$path") || return
    [[ "$metadata" == *ELF* ]] || continue
    [[ "$metadata" != *relocatable* ]] || continue
    header=$("$readelf_command" -hW -- "$path") || return
    program=$("$readelf_command" -lW -- "$path") || return
    validate_elf_metadata armhf "$path" "$metadata" "$header" "$program" || return
    dynamic=$("$readelf_command" -dW -- "$path") || return
    if [[ "$dynamic" == *"Shared library: [libquadmath.so"* ]]; then
      linux_validation_error "$path unexpectedly depends on libquadmath"
      return 1
    fi
    versions=$("$readelf_command" -VW -- "$path" | awk '
      /^Version needs section/ { needs = 1; next }
      /^Version (definition|symbols) section/ { needs = 0 }
      needs { print }
    ') || return
    if [[ "$versions" == *GLIBC_PRIVATE* ]]; then
      linux_validation_error "$path requires a private glibc symbol"
      return 1
    fi
    while [[ "$versions" =~ GLIBC_([0-9]+\.[0-9]+(\.[0-9]+)?) ]]; do
      version=${BASH_REMATCH[1]}
      versions=${versions#*"${BASH_REMATCH[0]}"}
      if dpkg --compare-versions "$version" gt "$ceiling"; then
        linux_validation_error "$path requires GLIBC_$version, above $distro ceiling $ceiling"
        return 1
      fi
    done
    elf_count=$((elf_count + 1))
  done < <(find "$root" -type f -print0)
  if [ "$elf_count" -eq 0 ]; then
    linux_validation_error "No ELF executables or shared libraries found below $root"
    return 1
  fi
}

validate_linux_build_executables() {
  local build_dir="$1"
  local arch="$2"
  local executable

  for executable in wsjtx jt9 qmap/qmap map65/map65 ft8code wsprd; do
    validate_elf_executable "$arch" "$build_dir/$executable" || return
  done
}

linux_manifest_has_path() {
  local manifest="$1"
  local path="$2"
  case $'\n'"$manifest"$'\n' in
    *"$path"$'\n'*) return 0 ;;
    *) return 1 ;;
  esac
}

validate_linux_package_manifest() {
  local manifest="$1"
  local label="$2"
  local path

  for path in \
    /usr/bin/wsjtx \
    /usr/bin/jt9 \
    /usr/bin/qmap \
    /usr/bin/map65 \
    /usr/share/wsjtx/ALLCALL7.TXT \
    /usr/share/wsjtx/CALL3.TXT \
    /usr/share/wsjtx/sounds/Message.wav \
    /usr/share/wsjtx/sounds/Testing123.wav; do
    if ! linux_manifest_has_path "$manifest" "$path"; then
      linux_validation_error "$label is missing expected package path: $path"
      return 1
    fi
  done

  case $'\n'"$manifest"$'\n' in
    *"/usr/bin/sounds"$'\n'* | *"/usr/bin/sounds/"*)
      linux_validation_error "$label contains unexpected package path: /usr/bin/sounds"
      return 1
      ;;
  esac
}

validate_linux_stripped_elf_tree() {
  local root="$1" mode="${2:-strict}" path metadata sections bad_section
  local readelf_command="${READELF:-readelf}" elf_count=0
  case "$mode" in
    strict|no-debug) ;;
    *)
      linux_validation_error "Unsupported strip validation mode: $mode"
      return 2
      ;;
  esac
  if [ ! -d "$root" ]; then
    linux_validation_error "Expected directory for ELF strip validation: $root"
    return 1
  fi
  while IFS= read -r -d '' path; do
    [ -f "$path" ] && [ ! -L "$path" ] || continue
    metadata=$(LC_ALL=C file -b -- "$path") || return
    [[ "$metadata" == *ELF* && "$metadata" != *relocatable* ]] || continue
    sections=$(LC_ALL=C "$readelf_command" -SW -- "$path") || return
    bad_section=$(awk -v mode="$mode" '
      /^[[:space:]]*\[[[:space:]]*[0-9]+\]/ {
        sub(/^[[:space:]]*\[[[:space:]]*[0-9]+\][[:space:]]*/, "")
        name = $1
        if (name ~ /^\.(debug|zdebug)/ || name == ".gdb_index") {
          print name
          exit
        }
        if (mode == "strict" && name == ".symtab") {
          print name
          exit
        }
      }
    ' <<< "$sections") || return
    if [ -n "$bad_section" ]; then
      linux_validation_error "$path retains unstripped ELF section: $bad_section"
      return 1
    fi
    elf_count=$((elf_count + 1))
  done < <(find "$root" -type f -print0)
  if [ "$elf_count" -eq 0 ]; then
    linux_validation_error "No ELF executables or shared libraries found below $root"
    return 1
  fi
}

validate_deb_package() {
  local package="$1"
  local manifest dependencies

  manifest=$(dpkg-deb --fsys-tarfile "$package" | tar -tf -) || return
  validate_linux_package_manifest "$manifest" "DEB $package" || return
  dependencies=$(dpkg-deb -f "$package" Depends Pre-Depends Recommends) || return
  validate_linux_boost_dependencies "DEB $package" "$dependencies" || return
  (
    local payload
    payload=$(mktemp -d) || exit
    trap 'rm -rf "$payload"' EXIT
    dpkg-deb -x "$package" "$payload" || exit
    validate_linux_static_boost_tree "$payload" || exit
    validate_linux_stripped_elf_tree "$payload" strict || exit
    validate_native_qt6_package "$payload" "$dependencies"
  )
}

validate_rpm_package() {
  local package="$1"
  local manifest dependencies

  manifest=$(rpm -qpl "$package") || return
  printf '%s\n' "$manifest" | sed -n '1,40p'
  validate_linux_package_manifest "$manifest" "RPM $package" || return
  dependencies=$(rpm -qpR "$package") || return
  validate_linux_boost_dependencies "RPM $package" "$dependencies" || return
  (
    local payload archive
    payload=$(mktemp -d) || exit
    trap 'rm -rf "$payload"' EXIT
    archive="$payload/payload.cpio"
    rpm2cpio "$package" > "$archive" || exit
    mkdir "$payload/root" || exit
    (cd "$payload/root" && cpio -idm --quiet < "$archive") || exit
    validate_linux_static_boost_tree "$payload/root" || exit
    validate_linux_stripped_elf_tree "$payload/root" strict || exit
    validate_native_qt6_package "$payload/root" "$dependencies"
  )
}

linux_require_executable() {
  local path="$1"
  if [ ! -x "$path" ]; then
    linux_validation_error "Required executable is missing: $path"
    return 1
  fi
}

linux_require_file() {
  local path="$1"
  if [ ! -f "$path" ]; then
    linux_validation_error "Required file is missing: $path"
    return 1
  fi
}

validate_linux_application_layout() {
  local root="$1"
  local kind="$2"
  local path

  for path in wsjtx jt9 qmap map65 ft8code; do
    linux_require_executable "$root/usr/bin/$path" || return
  done
  if [ "$kind" = appimage ]; then
    linux_require_executable "$root/usr/bin/wsprd" || return
  elif [ "$kind" != appdir ]; then
    linux_validation_error "Unknown application tree kind: $kind"
    return 2
  fi

  for path in \
    usr/share/wsjtx/ALLCALL7.TXT \
    usr/share/wsjtx/CALL3.TXT \
    usr/share/wsjtx/sounds/Message.wav \
    usr/share/wsjtx/sounds/Testing123.wav; do
    linux_require_file "$root/$path" || return
  done
  if [ -e "$root/usr/bin/sounds" ] || [ -L "$root/usr/bin/sounds" ]; then
    linux_validation_error "Unexpected executable-adjacent sounds path is present: $root/usr/bin/sounds"
    return 1
  fi

  if [ "$kind" = appdir ]; then
    linux_require_file "$root/usr/share/applications/wsjtx.desktop" || return
    linux_require_file "$root/usr/share/pixmaps/wsjtx_icon.png" || return
    return 0
  fi

  for path in \
    usr/bin/qt.conf \
    usr/plugins/platforms/libqxcb.so \
    usr/plugins/sqldrivers/libqsqlite.so; do
    linux_require_file "$root/$path" || return
  done
  if ! grep -Eq '^[[:space:]]*Plugins[[:space:]]*=[[:space:]]*plugins[[:space:]]*$' \
    "$root/usr/bin/qt.conf"; then
    linux_validation_error "AppImage qt.conf must set Plugins = plugins"
    echo "AppImage qt.conf contents:"
    cat "$root/usr/bin/qt.conf"
    return 1
  fi

  local qt_major="${WSJTX_BUILD_QT_MAJOR:-5}"
  for path in "libQt${qt_major}Core.so" "libQt${qt_major}Widgets.so" "libQt${qt_major}Multimedia.so"; do
    if [ -z "$(find "$root/usr/lib" -maxdepth 1 -name "$path*" -print -quit 2>/dev/null)" ]; then
      linux_validation_error "Required AppImage Qt library is missing: $path"
      return 1
    fi
  done

  if [ -f "$root/usr/lib/libgcrypt.so.20" ]; then
    linux_require_file "$root/usr/lib/libgpg-error.so.0" || return
    linux_require_file "$root/usr/share/doc/libgpg-error0/copyright" || return
  fi

  if [ "$qt_major" = 6 ]; then
    validate_bundled_qt6_tree "$root" "$root/usr/lib" "$root/usr/plugins" || return
  elif [ -z "$(find "$root" -path '*/plugins/audio/*.so' -print -quit 2>/dev/null)" ]; then
    linux_validation_error "No Qt audio backend plugin is bundled in the AppImage"
    echo "AppImage plugin tree:"
    find "$root" -path '*/plugins/*' -name '*.so' -print 2>/dev/null | sed -n '1,20p'
    return 1
  fi
}

validate_linux_application_tree() {
  local root="$1"
  local kind="$2"
  local arch="$3"
  local executable

  validate_linux_application_layout "$root" "$kind" || return
  validate_linux_static_boost_tree "$root" || return
  if [ "$kind" = appdir ]; then
    validate_linux_stripped_elf_tree "$root" strict || return
  else
    validate_linux_stripped_elf_tree "$root/usr/bin" strict || return
    validate_linux_stripped_elf_tree "$root" no-debug || return
  fi
  for executable in wsjtx jt9 qmap map65 ft8code; do
    validate_elf_executable "$arch" "$root/usr/bin/$executable" || return
  done
  if [ "$kind" = appimage ]; then
    validate_elf_executable "$arch" "$root/usr/bin/wsprd" || return
    if [ "${WSJTX_BUILD_QT_MAJOR:-5}" = 5 ]; then
      echo "Qt audio plugins bundled:"
      find "$root" -path '*/plugins/audio/*.so' -print 2>/dev/null
    fi
  fi
}

validate_bundled_qt6_tree() {
  local root libraries plugins binary path resolved qt_libraries qt_path dynamic
  root=$(cd "$1" && pwd -P) || return
  libraries=$(cd "$2" && pwd -P) || return
  plugins=$(cd "$3" && pwd -P) || return
  for path in Core Widgets Multimedia DBus; do
    linux_require_file "$libraries/libQt6$path.so.6" || return
  done
  dynamic=$(LC_ALL=C "${READELF:-readelf}" -dW -- "$libraries/libQt6Multimedia.so.6") || return
  if [[ "$dynamic" == *"Shared library: [libpipewire-"* ]]; then
    linux_validation_error "Qt Multimedia requires PipeWire at startup instead of loading it on demand"
    return 1
  fi
  path=$(find "$root" -name 'libpipewire*.so*' \( -type f -o -type l \) -print -quit) || return
  if [ -n "$path" ]; then
    linux_validation_error "The Qt 6 payload bundles the host PipeWire client library: $path"
    return 1
  fi
  for path in platforms/libqxcb.so platforms/libqoffscreen.so sqldrivers/libqsqlite.so; do
    linux_require_file "$plugins/$path" || return
  done
  if [ -n "$(find "$root" -name 'libQt5*.so*' -print -quit)" ]; then
    linux_validation_error "Qt 5 was bundled in the Qt 6 payload"
    return 1
  fi
  binary=$(readlink -f "$root/usr/bin/wsjtx") || return
  for path in "$binary" "$plugins/platforms/libqxcb.so" "$plugins/sqldrivers/libqsqlite.so"; do
    # AppImage AppRun supplies its library search path; native packages use the
    # executable/plugin RUNPATH embedded in the validated package.
    if [ "$libraries" = "$root/usr/lib" ]; then
      resolved=$(env -u LD_PRELOAD -u LD_AUDIT LD_LIBRARY_PATH="$libraries" ldd "$path") || return
    else
      resolved=$(env -u LD_LIBRARY_PATH -u LD_PRELOAD -u LD_AUDIT ldd "$path") || return
    fi
    if ! qt_libraries=$(awk '
      /=> not found/ { bad = 1 }
      $1 ~ /^libQt5/ { bad = 1 }
      $1 ~ /^libQt6/ && $2 == "=>" { qt = 1; print $3 }
      END { exit bad || !qt }
    ' <<< "$resolved"); then
      echo "$resolved"
      linux_validation_error "$path cannot resolve dependencies against its bundled Qt 6"
      return 1
    fi
    while IFS= read -r qt_path; do
      qt_path=$(readlink -f "$qt_path") || return
      if [[ "$qt_path" != "$libraries/"* ]]; then
        linux_validation_error "$path resolves Qt outside the bundled Qt 6 runtime: $qt_path"
        return 1
      fi
    done <<< "$qt_libraries"
  done
}

validate_native_qt6_package() {
  local root=$1 dependencies=$2
  if [ "${WSJTX_BUILD_QT_MAJOR:-5}" != 6 ]; then
    return
  fi
  if grep -Eiq 'libqt[56]|qt[56]-|libqt[56]core' <<< "$dependencies"; then
    linux_validation_error "Native package declares an external Qt dependency: $dependencies"
    return 1
  fi
  local runtime="$root/usr/lib/wsjtx/qt6"
  local unexpected
  validate_bundled_qt6_tree "$root" "$runtime/lib" "$runtime/plugins" || return
  linux_require_file "$runtime/plugins/imageformats/libqsvg.so" || return
  linux_require_file "$runtime/plugins/tls/libqopensslbackend.so" || return
  for unexpected in \
    libQt6Test.so libQt6ShaderTools.so libQt6SpatialAudio.so \
    libQt6UiTools.so libQt6Xml.so libQt6MultimediaWidgets.so \
    libQt6SvgWidgets.so; do
    if [ -n "$(find "$runtime/lib" -maxdepth 1 -name "${unexpected}*" -print -quit 2>/dev/null)" ]; then
      linux_validation_error "Native package unexpectedly bundles unused Qt 6 library: $unexpected"
      return 1
    fi
  done
  for unexpected in egldeviceintegrations generic; do
    if [ -e "$runtime/plugins/$unexpected" ]; then
      linux_validation_error "Native package unexpectedly bundles embedded Qt 6 plugin directory: $unexpected"
      return 1
    fi
  done
  if [ -z "$(find "$runtime/translations" -maxdepth 1 -name 'qtbase_*.qm' -print -quit 2>/dev/null)" ]; then
    linux_validation_error "Native package is missing Qt 6 qtbase translations under $runtime/translations"
    return 1
  fi
  for unexpected in 'designer_*.qm' 'linguist_*.qm' 'assistant_*.qm' 'qt_help_*.qm'; do
    if [ -n "$(find "$runtime/translations" -maxdepth 1 -name "$unexpected" -print -quit 2>/dev/null)" ]; then
      linux_validation_error "Native package unexpectedly bundles Qt 6 development-tool translation: $unexpected"
      return 1
    fi
  done
  linux_require_file "$root/usr/lib/wsjtx/bin/qt.conf" || return
  linux_require_file "$root/usr/share/doc/wsjtx/qt6/NOTICE.txt" || return
  run_packaged_appimage_startup_smoke "$root/usr/bin/wsjtx" "$root/startup-smoke.log"
}

linux_qt6_appimage_tls_libraries() {
  local -n options=$1
  local prefix=$2 library resolved
  if [ ! -f "$prefix/plugins/tls/libqopensslbackend.so" ]; then
    return
  fi
  # Qt resolves OpenSSL dynamically when the backend uses runtime loading.
  for library in libssl.so.3 libcrypto.so.3; do
    resolved=$(ldconfig -p | awk -v name="$library" '$1 == name && !found { print $NF; found = 1 }')
    linux_require_file "$resolved" || return
    options+=(--library "$resolved")
  done
}

run_packaged_appimage_startup_smoke() {
  local appimage="$1"
  local log="$2"
  local status
  local runner=()
  if [ -n "${LINUX_APPIMAGE_RUNNER:-}" ]; then
    runner=("$LINUX_APPIMAGE_RUNNER")
  fi

  mkdir -p "$(dirname "$log")"
  if env \
    -u LD_LIBRARY_PATH \
    -u LD_PRELOAD \
    -u LD_AUDIT \
    -u QT_PLUGIN_PATH \
    -u QT_QPA_PLATFORM_PLUGIN_PATH \
    -u QML_IMPORT_PATH \
    -u QML2_IMPORT_PATH \
    APPIMAGE_EXTRACT_AND_RUN=1 \
    QT_QPA_PLATFORM=xcb \
    timeout --kill-after=5s 45s \
      xvfb-run -a -s "-screen 0 1280x1024x24" \
      "${runner[@]}" \
      "$appimage" \
      --startup-smoke-test \
      --rig-name CI-APPIMAGE-STARTUP \
      >"$log" 2>&1; then
    status=0
  else
    status=$?
  fi

  cat "$log"
  if [ "$status" -eq 124 ]; then
    linux_validation_error "AppImage startup smoke test timed out after 45 seconds"
    return 1
  fi
  if [ "$status" -ne 0 ]; then
    linux_validation_error "AppImage startup smoke test exited with status $status"
    return 1
  fi
  if ! grep -Fq "WSJT-X startup smoke test passed" "$log"; then
    linux_validation_error "AppImage exited successfully without the startup-smoke success marker"
    return 1
  fi
}
