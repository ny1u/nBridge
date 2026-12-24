# nBridge

[Русский](README.ru.md) · [Build](BUILD.md) · [Install](INSTALL.md)

Windows x64 VST3. Captures Windows system audio or one application
through WASAPI/process loopback and outputs the captured signal from the plugin.

![nBridge Media Tools](docs/media-tools.png)

## Get nBridge

Windows packages are local release candidates. The Apple Silicon VST3/AU
port targets macOS 14+ and passed native CI on macOS 26.7.3. DAW tests are pending. See [release status](RELEASE.md).

Windows installation options

1. **Branded Windows Installer** — download
   `nBridge-Windows-x64-Setup.exe` and run it as administrator. The directory
   page defaults to `C:\Program Files\Common Files\VST3`; **Browse** selects a
   custom VST3 folder. The installer checks write access, creates the correct
   bundle structure, upgrades in place and registers Windows Apps uninstall.
2. **Manual installation** — download `nBridge-Windows-x64-VST3.zip`,
   extract it and copy the complete `nBridge.vst3` folder to the standard VST3
   directory or to a custom folder added to your DAW's scan paths. No installer,
   Visual Studio, JUCE or CMake is needed.
3. **Build from source** — clone the repository, run
   `scripts/Restore-Dependencies.ps1`, then configure the Visual Studio 2022
   Release build as described in [BUILD.md](BUILD.md).

See [INSTALL.md](INSTALL.md) for exact paths, custom DAW scan-path setup,
upgrading and removal. A custom folder is **not** necessarily scanned by a DAW
automatically. After any install, restart/rescan the host and insert **nBridge**
by **ny1u**. Select a source on the Capture page and route the stereo output to
the track to record.

Requirements: Windows 10 2004+ or Windows 11 (x64) and a 64-bit VST3 host.
Per-app capture is experimental before build 20348. Prefer System Audio on older systems. Packages are not code-signed, so
SmartScreen may ask for confirmation.

Media Tools dependencies (**FFmpeg**, **yt-dlp**, **spotDL**) are included in
both prebuilt packages. MP4 to MP3 works locally. Link Import requires internet
access and public source content; Spotify audio itself is never downloaded or
decrypted. Preferences and media are preserved on uninstall.

Original code © 2026 ny1u, [AGPL-3.0-only](LICENSE). For dependency terms see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Build instructions are in
[BUILD.md](BUILD.md), release steps in [RELEASE.md](RELEASE.md), and changes in
[CHANGELOG.md](CHANGELOG.md).

## Requirements

- Windows 10 2004+ or Windows 11 (x64). Application loopback is documented only
  on Windows 11 / build 20348+; see limitations below.
- Visual Studio 2022 with the Desktop C++ workload (MSVC 19.4x, Windows 10/11
  SDK).
- CMake 3.22+.
- JUCE 8.0.4, restored at commit
  `51d11a2be6d5c97ccf12b4e5e827006e19f0555a`.
- No separate Steinberg VST3 SDK download is required: JUCE carries the VST3 SDK
  in `third_party/JUCE/modules/juce_audio_processors/format_types/VST3_SDK`.
  Keep it together with JUCE and do not mix SDK versions.
- No Python, Node.js or vcpkg installation is needed. A network connection is
  needed once to restore the pinned JUCE and Media Tools binaries with
  `scripts/Restore-Dependencies.ps1`.

## Dependencies and restoration

After dependency restoration, everything needed to build is inside this folder;
the build does not read anything from the current user profile except the
compiler/SDK and documented settings.

- `third_party/JUCE/` is restored as a complete JUCE 8.0.4 source tree,
  including modules, the bundled VST3 SDK and the `juceaide` helper source.
  `CMakeLists.txt` references it only relatively
  (`add_subdirectory(third_party/JUCE)`). Do not upgrade it as part of an
  unrelated change.
- `Resources/bin/` receives the external processes used by Media Tools:
  FFmpeg (LGPL, libmp3lame, see BUILD.md for the two verified build IDs),
  yt-dlp `2026.12.06` (GPLv3+ executable) and spotDL `4.6.0` (MIT). Their license
  texts are tracked in the repository, and the restore script verifies each
  binary SHA-256 before use.
- `Resources/images/logo.png` and `Resources/fonts/*.ttf` are embedded into the
  plugin with `juce_add_binary_data`; `Resources/fonts/OFL.txt` is installed as
  `OFL-GoogleSansFlex.txt`.
- `build/` and `dist/` are generated and ignored by Git. The staged bundle goes in dist/ and distributable artifacts in Release/.
- The project contains no absolute build paths, environment-variable
  requirements or machine-specific links. The only literal `C:\Program Files`
  path in the documentation is the optional system-wide install command.

## Output

The plugin has one stereo output: the captured signal. There is no separate
monitor bus and no MUTE control, so the host can route the output straight to
the recording track (for example Edison) without additional bus setup.

## Capture sources

The Capture page captures either Windows system audio or one application
through WASAPI process loopback. The source selector opens an nBridge-styled
picker with the playback devices or the applications that currently own a
Windows audio session. The list is not a fixed whitelist: it scans every active
render endpoint, merges multiple processes of the same executable (browser
renderers, for example), uses the executable's own name/icon and refreshes
automatically while the page is open. `Refresh` rescans immediately. Apps with
a session but no audio right now are shown as `Open - no active audio`, and a
saved app that has exited is shown as `Not running - capture resumes when it
starts` (the saved executable path is re-resolved when it returns). Source rows
use a subtle rounded accent hover that is distinct from the stronger selection
highlight and clears when the pointer leaves.

Hover affordances are intentionally weaker than selection: Settings rows,
sample-rate/buffer ComboBoxes, the reconnect toggle and dropdown options get a
faint accent tint; MP4 bitrate options tint on hover without changing the
selected value; and the Input Gain thumb alone fades in a soft accent halo
while the pointer is over it (dragging fades it out, and its position/value
never move). Clicking an empty area gives up focus from the Link Import URL
field, so its ring disappears while the text, selection and Save behavior stay
intact.

The VST3 advertises `Fx|Generator`: capture produces audio independently of the
host input and transport, so hosts must not suspend it as an inactive
input-driven effect during startup or silence. This also prevents a parameter
change (such as Input Gain) from being incorrectly required to wake processing.

## Persistence

Global preferences live in `%APPDATA%\nBridge\user-settings.xml`, separately
from the host project state. They include the last page, editor size, capture
source/device/application, input gain, capture sample rate, buffer size,
auto-reconnect and both Media Tools folders plus the MP3 bitrate. The last
successful output path for each Media Tools section is also remembered in this
global file. Preferences are mirrored into the project state as well, so a host
that only recalls plugin state keeps the same selection. Loading a project applies its own saved values.
Missing values are never written back as defaults on startup. If a saved Media
Tools folder was deleted or is inaccessible, the next import or conversion asks
for a new folder and leaves every other preference untouched.

## Media Tools

The editor has two pages: `Capture` and `Media Tools`. Media Tools keeps
`Link Import` and `MP4 to MP3` open at the same time. Each section has its own
folder row with `Show in folder` and `Save to: <folder>`.

- `MP4 to MP3` converts video files (MP4, M4V, MOV, MKV, WEBM, AVI) to MP3 at
  128, 192, 256 or 320 kbps. The text row of the drop zone opens a file picker,
  and files can also be dragged onto it. Conversion is processor-owned and runs
  in a hidden, below-normal-priority FFmpeg process; closing or recreating the
  editor does not cancel it. The queue can be cancelled, and individual
  queued/finished files can be removed with the cross that appears on row
  hover. The file that is actively converting cannot be removed, so an
  in-flight conversion is never corrupted.
- `Link Import` saves audio to its own folder:
  - YouTube and SoundCloud links are downloaded with the bundled `yt-dlp.exe`
    (public content only) and converted to a 192 kbps MP3 by FFmpeg.
  - Spotify track, album and playlist links read metadata from Spotify's public
    Embed endpoint; the bundled `spotdl.exe` is used only to save and tag the
    accepted audio. This avoids spotDL's redundant YouTube resolution and
    lyrics-provider requests during the metadata stage. nBridge searches public
    YouTube candidates with `yt-dlp.exe` and verifies them with normalised
    title/artist comparison (case, punctuation, small spelling differences),
    album only as a weak hint, and a small duration tolerance. Remixes, covers,
    live, sped-up, slowed, mashup, remake, type-beat and other altered versions
    are rejected unless the original metadata requests that version. A reversed
    or `official audio` query runs only if the first fast search finds no
    acceptable original. A close but uncertain single-track match shows up to
    six candidates with title, channel and duration for an explicit choice;
    uncertain album/playlist tracks are skipped and reported. If no accurate
    original is found, nothing is downloaded instead of choosing a random
    result. Accepted matches are saved by spotDL as 192 kbps MP3 files with
    metadata and cover art. Spotify audio itself is never downloaded or
    decrypted.
    Metadata, container artwork and verified YouTube matches are cached under
    `%APPDATA%\nBridge\cache\spotify`, so importing the same link again skips
    the metadata/search stages (entries expire after two weeks and are pruned
    after 30 days). The UI reports `Stage 1/3` metadata, `Stage 2/3` candidate
    verification and `Stage 3/3` download/tagging/save. Metadata/search and
    download calls have timeouts, explicit cancel stops the external process,
    and candidate searches plus multi-track downloads run in parallel.
  - Direct links to audio/video files are downloaded over HTTP(S).
  Progress, cancel, the track title, duration and the real saved path are shown
  in the section. `Show in folder` opens that section's folder. Link downloads
  belong to the audio processor, not the editor: minimizing, hiding, resizing
  or closing/recreating the plugin window does not cancel them, and a reopened
  editor restores the URL, progress and saved-path result. Jobs stop only on
  explicit cancel, a critical error, or when the host unloads the processor;
  they never run in the realtime audio callback.

Completed downloads and conversions appear in their respective file lists. The
compact row shows the file name, status and size, truncates long names, and has
subtle hover and `Dragging…` feedback. Dragging the row starts a real Windows
OLE file drag containing the existing file path, suitable for the FL Studio
Playlist; it never moves the source file or loads the audio into memory. The
last paths are restored after editor recreation, while missing files are
reported without disabling `Show in folder`. Each row also has a compact cross
and an independent `Clear` control. They forget only that section's visible
entry and persisted result path: audio files remain on disk and separate
import/conversion history and the MP4 queue are unchanged. The controls are
hidden with an empty row and cannot be used during an active external drag.
Verify external dragging in the intended DAW before release.

FFmpeg is used only as a separate executable and is never linked into the
plugin. `Resources/bin/ffmpeg.exe` is an LGPL build with `libmp3lame` (no GPL
components such as x264). `Resources/bin/yt-dlp.exe` is a GPLv3+ packaged
yt-dlp release and `Resources/bin/spotdl.exe` is the MIT-licensed spotDL 4.6.0
release; both are used as separate executables. The build copies all three,
together with `FFmpeg-LICENSE.txt` (LGPLv3), `GPLv3.txt`,
`yt-dlp-LICENSE.txt` and `spotdl-LICENSE.txt`, into
`nBridge.vst3/Contents/Resources/`. Replace them with other builds if needed,
or install FFmpeg/yt-dlp/spotDL separately and add them to `PATH`.

## Development constraints

These parts are intentional; keep them unless the task explicitly changes them:

- The realtime `processBlock` path must stay allocation-free, lock-free and
  non-blocking. Capture/FIFO/resampling code is deliberately separated from
  Media Tools and network/process work.
- Keep the plugin identity: `COMPANY_NAME "ny1u"`,
  `BUNDLE_ID "com.nbridge.audiobridge"`, manufacturer code `Nbrg`, plugin code
  `Nbr1` and product name `nBridge`. Changing them breaks host project recall.
- Keep `VST3_CATEGORIES Fx Generator`. The host must not suspend capture as an
  inactive input-driven effect during startup or silence.
- Link downloads and MP4 conversions belong to the processor-owned
  `MediaJobService`; do not move them back into `MediaToolsView` or cancel them
  when the editor closes.
- Spotify audio is never downloaded or decrypted. Only public YouTube audio is
  fetched after nBridge verifies the candidate; keep the original-version
  rejection and explicit-choice behavior.
- FFmpeg, yt-dlp and spotDL run as separate processes through
  `FfmpegProcess`/`MediaTaskGate`; do not link them into the DLL or run them on
  the audio thread.
- Preserve the test suites in `Tests/`: audio core, live capture,
  processor/editor integration and VST3 load. Hover/row pixel checks are part of
  the UI regression coverage.
- Preferences stay in `%APPDATA%\nBridge\user-settings.xml` with the documented
  project-state mirroring; missing folders must not silently reset other
  preferences.

## Project structure

- `Source/PluginProcessor.*`, `Source/PluginEditor.*` — processor, parameter
  state, capture lifecycle and editor host.
- `Source/Audio/` — WASAPI loopback, process loopback, format conversion,
  resampling and the realtime FIFO.
- `Source/Windows/` — audio device and application/session enumeration.
- `Source/UI/` — Capture page, source picker, Media Tools view, audio meter,
  theme/LookAndFeel and embedded assets.
- `Source/MediaTools/` — FFmpeg/yt-dlp/spotDL process wrapper, MP3 converter,
  link importer, Spotify matching and the processor-owned media job service.
- `Source/Utils/` — logging helpers.
- `Tests/` — `AudioCoreTests`, `CaptureIntegrationTest`, `MediaToolsTest`,
  `ProcessorIntegrationTest`, `Vst3LoadTest`.
- `Resources/` — logo, Google Sans Flex fonts with OFL license, bundled LGPL
  FFmpeg, GPLv3+ packaged yt-dlp, MIT spotDL and their license texts.
- `third_party/JUCE/` — complete JUCE 8.0.4 checkout, including the VST3 SDK.
- `CMakeLists.txt` — build, package, test targets and VST3 metadata.
- `dist/` — generated packaged VST3, Windows installer and manual-install ZIP.
- `installer/` — Inno Setup script, dark nBridge wizard artwork and end-user
  notes; `BUILD.md` explains the Release/package/installer workflow.
- `scripts/Restore-Dependencies.ps1` — pinned JUCE/VST3 SDK and Media Tools
  binary restoration with hash verification.
- `INSTALL.md`, `BUILD.md`, `RELEASE.md`, `CONTRIBUTING.md`, `CHANGELOG.md` and
  `THIRD_PARTY_NOTICES.md` — user, developer, release and licensing documents.
- Source/Mac and mac/ — native capture, process management and package scripts.

## Build requirements and commands

The archive is self-contained and off-line buildable once Visual Studio and
CMake are installed:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
```

VST3 result: `build/nBridge_artefacts/Release/VST3/nBridge.vst3`

Package it without writing to Program Files:

```powershell
cmake --install build --config Release --prefix dist
```

Install for all VST3 hosts (run elevated):

```powershell
cmake --install build --config Release --prefix "C:\Program Files\Common Files\VST3" --component nBridge
```

Build the branded installer after packaging (requires Inno Setup 6.7+):

```powershell
ISCC.exe installer\nBridge.iss
```

See `BUILD.md` for the complete clean-build, test, installer and silent
install/upgrade/uninstall verification workflow.

## Tests

```powershell
build\nBridgeTests_artefacts\Release\nBridgeTests.exe
build\nBridgeCaptureTest_artefacts\Release\nBridgeCaptureTest.exe
build\nBridgeProcessorTest_artefacts\Release\nBridgeProcessorTest.exe
build\nBridgeVst3LoadTest_artefacts\Release\nBridgeVst3LoadTest.exe dist\nBridge.vst3
build\nBridgeMediaTest_artefacts\Release\nBridgeMediaTest.exe
```

`nBridgeMediaTest.exe --online` (or `--downloads`) also performs real downloads
from YouTube, SoundCloud and Spotify (metadata from the public Spotify Embed,
audio from YouTube) into a temporary folder, so it needs a network connection.
`--spotify-metadata <url>` checks a track, album or playlist only through the
candidate-search stage and then cancels, without downloading its tracks.
`--locate <suffix>` prints the tool path found by the plugin lookup and verifies
the suffix; copy the executable into `nBridge.vst3\Contents\x86_64-win` to check
the bundled lookup.

`nBridgeCaptureTest` uses the real default Windows playback device and expects
audio to be playing; it can be skipped on a headless build machine.
`nBridgeProcessorTest` also renders UI snapshots and performs hover pixel
checks; run it on a desktop session.

## Known limitations

- Application capture through process loopback is experimental on Windows 10
  builds below 20348 (the current machine is build 19045). System-audio capture
  is the reliable path there.
- External file dragging from both Media Tools sections into the FL Studio
  Playlist was manually verified by the user. Other live host checks (meters,
  Edison routing, resize and the `Fx|Generator` wake behavior) still need a
  manual DAW session.
- Spotify imports depend on a public, region-available YouTube original. A
  region-blocked or removed official upload is reported honestly; nBridge does
  not substitute a remix/live/remake. Example: `2hollis - Warhorse` is blocked
  by UMG in this region.
- Uncertain album/playlist tracks are skipped by design rather than downloaded
  randomly; a single uncertain track opens a candidate-choice dialog.
- `dist/` intentionally contains the ~200 MB bundled tools; the source
  `Resources/bin/` copy is separate and both are needed for packaging.

