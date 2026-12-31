# Qt 6.12 SDK and Packaging Recipes

## Release defaults

The candidate and public release workflows select Qt 6.12.1 on macOS
(Apple Silicon and Intel, targeting macOS 14.4), Windows x64 (UCRT64 with
Schannel TLS and Windows 10 API floor `0x0A00`), Linux x86-64 (Jammy),
Linux ARM64 (Bookworm), and Linux ARMHF (Bookworm and Trixie). Linux jobs
require a prepared image generation containing the matching Qt 6 SDK and
runtime.

Release SDKs apply the SHA-256-pinned security backports in
`.github/scripts/qt6-security-patches.tsv`. The 6.12.1 release manifest contains no additional security patches.
Linux release builds apply the PulseAudio device and sound-effect patches
and the native PipeWire opt-in patch. The native and ARMHF SDK builders
verify that PulseAudio, PipeWire and the PipeWire runtime loader are enabled
in the installed Qt Multimedia headers and check the PipeWire patch receipt.
Windows release builds apply the shared sound-effect completion code and its
WASAPI backend patch.
Packaged notices record the exact inputs used, and public release assembly
publishes the matching `wsjtx-<version>-qt6-src.tar` companion archive
alongside the WSJT-X source and binaries.

## Pinned public Qt source

`.github/scripts/build-qt6.sh` builds the required modules from public
Qt 6.12.1 source archives. `.github/scripts/qt6-source-modules.tsv` records
SHA-256 values obtained from each archive's `.sha256` endpoint under
<https://download.qt.io/official_releases/qt/6.12/6.12.1/submodules/>. Every downloaded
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

The portable Jammy x86-64 and Bookworm ARM64 SDKs select `--bundled-jpeg`.
This keeps the JPEG plugin usable on Fedora and Ubuntu across differences
in JPEG library ABIs and package names. The controlled macOS SDK also
uses Qt's bundled JPEG library.

## SDK patches and targets

- **All platforms** apply `qt6.12.1-capture-duration.patch` to Qt Multimedia.
  It keeps the cumulative input frame count at 64 bits when calculating
  `QAudioSource::processedUSecs()`. At 48 kHz the original signed 32-bit
  conversion returns zero after 12 hours and 26 minutes of capture.
- **Linux audio (`--pulse-device-fixes`)**:
  `.github/patches/qt6/qt6.12.1-pulse-device-fixes.patch` restores PulseAudio
  monitor input enumeration, emits input/output removal signals after releasing
  device-map locks, and sets `PA_STREAM_DONT_MOVE` on capture and playback
  streams so disconnecting a radio soundcard does not silently reroute audio.
  This also blocks manual moves of active streams through `pavucontrol`,
  even when the device was the default. Select the device in Settings | Audio.
  The sound-effect patch keeps the final voice active while PulseAudio reports
  unplayed sample frames, so suspending the sink at natural completion preserves
  the end of a WAV alert.
  Linux GUI builds use the XCB backend on X11 or XWayland.
  `qt6.12.1-pipewire-opt-in.patch` keeps PulseAudio as the default, including
  on desktops running `pipewire-pulse`. The SDK loads the host PipeWire library
  at runtime. To test native audio with separate settings, launch
  `QT_AUDIO_BACKEND=pipewire wsjtx --rig-name PipeWireTest` and select the
  devices in Settings | Audio. Qt chooses one backend per process and falls
  back to PulseAudio if native PipeWire is unavailable. The host client
  library must provide `pw_check_library_version`, introduced in PipeWire
  0.3.75. Stock Debian Bookworm (0.3.65) therefore uses PulseAudio even
  when native PipeWire is requested.
  With Monitor active, use `wpctl status` to locate the stream, then
  `wpctl inspect` on its node and the corresponding `client.id`.
  A client with `client.api = "pipewire-pulse"` uses the compatibility server.
  Native Qt lists source nodes as inputs and does not create
  PulseAudio-style monitor inputs for sinks. Omit `QT_AUDIO_BACKEND` to
  return to the default on the next launch.

  Use virtual devices when testing external routing. With PipeWire 1.4.2
  and WirePlumber 0.5.8, changing an active Qt stream's `target.object`
  metadata added a second route while the original route remained active.
  Playback reached both outputs. Check the links with `pw-link -l` before
  using a radio. Changing the desktop default alone kept the selected route.
- **macOS (`--controlled-macos --deployment-target 14.4`)**:
  Both Apple Silicon (`arm64`) and Intel (`x86_64`) target macOS 14.4 using
  SecureTransport for TLS and Qt's bundled third-party codecs/fonts without
  `/opt/homebrew` or `/usr/local` runtime linkage.
- **Windows (MSYS2 UCRT64)**:
  The WASAPI patch uses the negotiated audio buffer and stream latency to
  delay natural completion while the final samples are queued. Each alert
  owner keeps its most recently completed sound effect so destroying the
  last render client cannot discard the end of the sound.
  Qt 6 requires a Windows 10 API floor (`0x0A00`). Build static Boost with
  `build-boost-windows.sh 0x0A00` into a dedicated prefix and validate staged
  payloads with `audit-staged-dll-imports-windows.sh --windows-api-floor 0x0A00`.

Both Qt versions require CMake 3.25 or newer. Standalone builds default to Qt 6.12 or newer.
To build against Qt 5.15, configure a separate build directory with
`-DWSJTX_QT_MAJOR=5`. Each release job uses its selected Qt 6.12.1 SDK.
The separate Noble ASan/UBSan and TSan jobs still select Qt 5. The TSan
image supplies an instrumented Qt build. Normal Linux CI and the nightly
runtime tests use the release Qt major.
