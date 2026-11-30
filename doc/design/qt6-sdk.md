# Qt 6.8 SDK and Packaging Recipes

## Release defaults

The candidate and public release workflows select Qt 6.8.5 on macOS
(Apple Silicon and Intel, targeting macOS 12.0), Windows x64 (UCRT64 with
Schannel TLS and Windows 10 API floor `0x0A00`), Linux x86-64 (Jammy),
Linux ARM64 (Bookworm), and Linux ARMHF (Bookworm and Trixie). Linux jobs
require a prepared image generation containing the matching Qt 6 SDK and
runtime.

Release SDKs apply the SHA-256-pinned security backports in
`.github/scripts/qt6-security-patches.tsv` and the Linux PulseAudio patch.
Packaged notices record the exact inputs used, and public release assembly
publishes the matching `wsjtx-<version>-qt6-src.tar` companion archive
alongside the WSJT-X source and binaries.

## Pinned public Qt source

`.github/scripts/build-qt6.sh` builds the required modules from public
Qt 6.8.5 source archives. `.github/scripts/qt6-source-modules.tsv` records
SHA-256 values obtained from each archive's `.sha256` endpoint under
<https://download.qt.io/archive/qt/6.8/6.8.5/submodules/>. Every downloaded
archive is verified before extraction. Sources and Ninja build trees are
retained in `--work-root` for resumable local builds unless `--clean-build-dirs`
is passed to remove each module's archive and Ninja build directory after
installation (used in container image builds to limit peak disk usage).

Changed recipe or toolchain inputs require a new prefix and work root; an
unrelated nonempty install prefix is rejected. For an audited additive
dependency or configuration repair, `--resume-recipe-update REASON` preserves
the previous and updated fingerprints under `recipe-updates` and permits
incremental reconfiguration while still rejecting platform, compiler, version,
prefix, or flag changes.

The recipe builds Core, Gui, Widgets, Network, Sql/SQLite, Concurrent,
PrintSupport, Test, Svg, SerialPort, WebSockets, Multimedia, Linguist tools,
and translations. Native Windows builds additionally include ActiveQt.
ShaderTools is built before Multimedia because Qt Multimedia compiles shader
resources even when WSJT-X only uses PCM audio. FFmpeg and GStreamer media
backends are disabled, and Qt's bundled `md4c` keeps Markdown dialect flags
consistent across platforms.

## Platform-specific patches and targets

- **Linux PulseAudio (`--pulse-device-fixes`)**:
  `.github/patches/qt6/qt6.8.5-pulse-device-fixes.patch` restores PulseAudio
  monitor input enumeration, emits input/output removal signals after releasing
  device-map locks, and sets `PA_STREAM_DONT_MOVE` on capture and playback
  streams so disconnecting a radio soundcard does not silently reroute audio.
  Linux GUI builds use the XCB backend on X11 or XWayland.
- **macOS (`--controlled-macos --deployment-target 12.0`)**:
  Both Apple Silicon (`arm64`) and Intel (`x86_64`) target macOS 12.0 using
  SecureTransport for TLS and Qt's bundled third-party codecs/fonts without
  `/opt/homebrew` or `/usr/local` runtime linkage. Apple Silicon applies
  `.github/patches/qt6/qt6.8.5-apple-clang-qyield.patch` (backport of
  QTBUG-145239).
- **Windows (MSYS2 UCRT64)**:
  Qt 6 requires a Windows 10 API floor (`0x0A00`). Build static Boost with
  `build-boost-windows.sh 0x0A00` into a dedicated prefix and validate staged
  payloads with `audit-staged-dll-imports-windows.sh --windows-api-floor 0x0A00`.
  Standalone CMake builds select Qt 6 with `-DWSJTX_QT_MAJOR=6`.
