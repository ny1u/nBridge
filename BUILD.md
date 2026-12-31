# nBridge â€” build and installer guide

## Requirements

- Windows 10/11 x64, Visual Studio 2022 with **Desktop development with C++**.
- CMake 3.22 or newer.
- JUCE 8.0.4 (pinned commit), including the Steinberg VST3 SDK, is restored
  into `third_party/JUCE` by the script below. No separate SDK, Python, Node.js
  or vcpkg installation is needed.
- Media Tools executables are restored into `Resources/bin`: FFmpeg (LGPL build
  with libmp3lame), yt-dlp (GPLv3+ executable), spotDL (MIT). Their license texts
  stay in the repository.
- Optional, only to rebuild the installer: **Inno Setup 6.7+**
  (`ISCC.exe`). The configuration uses the native dark wizard introduced in
  current Inno Setup 6 releases.

## Restore dependencies (fresh clone)

The source distribution excludes large restored binaries. Once after
cloning (and whenever a dependency is deliberately updated), run:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\Restore-Dependencies.ps1
```

This downloads the pinned JUCE commit (with the VST3 SDK) and the verified
FFmpeg/yt-dlp/spotDL Windows binaries. The December 8 daily FFmpeg archive
was retired upstream. The restore script preserves the verified original when
present. Clean checkouts use the November 30 monthly LGPL archive (N-129410-g7deb6639f9). The local candidate retains N-129650-g2b5f17425f. For the
exact December binary, extract ffmpeg.exe from this candidate's verified
VST3 archive to Resources/bin before restoration. Binary SHA-256 values are checked against
`Resources/bin` expectations; a changed upstream binary is rejected rather than
silently accepted. Existing matching files are left untouched. Network access
is needed only for this restoration step. Use `-JuceOnly` or `-MediaToolsOnly`
to restore just one group.

## Clean Release build

From the project root:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
```

Result:

```text
build/nBridge_artefacts/Release/VST3/nBridge.vst3
```

Do not change the identity in `CMakeLists.txt`: company `ny1u`, product
`nBridge`, manufacturer code `Nbrg`, plugin code `Nbr1`, bundle ID
`com.nbridge.audiobridge`, or the VST3 class CID. Existing DAW projects depend
on these values.

## Tests

```powershell
build\nBridgeTests_artefacts\Release\nBridgeTests.exe
build\nBridgeMediaTest_artefacts\Release\nBridgeMediaTest.exe
build\nBridgeProcessorTest_artefacts\Release\nBridgeProcessorTest.exe
build\nBridgeCaptureTest_artefacts\Release\nBridgeCaptureTest.exe
build\nBridgeVst3LoadTest_artefacts\Release\nBridgeVst3LoadTest.exe dist\nBridge.vst3
```

The capture test needs a real default Windows playback device and audio
playing. The processor test needs a desktop session. `nBridgeMediaTest
--online` performs real network downloads and is not part of the offline gate.

## Package the VST3

```powershell
cmake --install build --config Release --prefix dist
```

This produces `dist/nBridge.vst3` with the Release DLL, embedded resources,
FFmpeg, yt-dlp, spotDL and all required license texts. It contains no source,
Debug files or compiler intermediates and can be used without this project.

To install the bundle manually instead of using the installer (elevated):

```powershell
cmake --install build --config Release --prefix "C:\Program Files\Common Files\VST3" --component nBridge
```

## Packaging

Run scripts/Package-Windows.ps1 from PowerShell 7 with ISCC 6.7 on PATH
(or supply -Compiler with its full path). The script checks the bundle
allowlist, builds both packages in Release/Windows-x64 and compares each ZIP
entry with its input. Use a clean staging directory. Set NBRIDGE_PROFILE_SECONDS
to 45 for the optional processor benchmark instead of the integration test.
Unset it before normal tests. Media tests use local fixtures by default.
Pass --online only for network tests with sources you are allowed to use.

## macOS arm64

On a native Apple Silicon machine with current Xcode, CMake, Git, Homebrew
and Bash, run bash mac/build.sh from a fresh checkout. The build downloads
and verifies the pinned JUCE checkout and helpers, builds FFmpeg/ffprobe
against static LAME and Opus archives, then signs, packages and compares
both bundles. Deployment target 14.0. No user Python installation required.
A disposable GitHub runner also runs mac/validate.sh including auval,
pluginval and Steinberg validator. Do not run registration on a production Mac.

Signing defaults to ad-hoc bundles and an unsigned PKG. For distribution
import Developer ID Application and Developer ID Installer identities in
the build keychain. Export APP_SIGN_ID and INSTALLER_SIGN_ID with those
names and NOTARY_PROFILE with an existing notarytool keychain profile.
Never commit credentials. Validate tickets on a clean Mac before shipping.

## Private CI

Use the Build private release candidates workflow on a private remote.
Check the account's remaining compute and storage allowance before dispatch.
Select windows, macos (native Apple Silicon) or both. A push starts no jobs.
Artifacts are attached to the workflow run only. No signing credentials are
provisioned. The macOS artifact expires after one day.

If Apple Silicon hosts are unavailable, select macos-cross. The Intel runner
builds universal plug-ins, runs the core and VST3 smoke tests, then extracts
only ARM64 for packaging. X64 in the artifact label identifies the runner.
Use macos-intel-check while the universal build is cached to exercise the
Intel slice, including auval, pluginval, Steinberg validator, state recall,
leaks, capture preflight and local media conversion.

To check the shipped ARM64 archives, select macos-check and supply the numeric
run ID of a successful macos-cross build from this private repository in
source_run. Choose a standard Apple Silicon image in arm_image. The verified
run used macos-26. The job installs the PKG on a disposable hosted Mac,
compares the installed bundles with the ZIPs, checks custom paths and tests
a VST3-only install. It also runs pluginval level 10 on VST3 and AU.
Run it before the source artifact expires. It uploads no second copy.

## Private signal test on Apple Silicon

After checking the included Actions allowance, run the manual Private Apple
Silicon capture test workflow. It builds only the capture test and two
standalone fixtures. The macOS runner must already have Screen Recording
permission and an active output device. Missing access fails the test
without a prompt. No audio is saved or uploaded.

Two independent regular applications play 440 Hz and 1000 Hz through the
default output. The production capture manager reads the system mix, each
application in turn, the mix again and a final control after both apps exit.
At 48 kHz the probe discards 500 ms per capture and measures ten 100 ms
Hann-windowed blocks per channel. At least nine must pass. Expected tones
must exceed -50 dBFS, an excluded tone must be over 40 dB below the selected
tone, and both must fall below -65 dBFS after exit. Logs show median peak
amplitudes with a -120 dBFS reporting floor.


[Rebuilding media helpers](MEDIA_BUILD.md) · [Source index](docs/Source-index.csv) · [Helper SHA-256](docs/Helper-SHA256.json) · [Packaged Python metadata](docs/Python-packages.csv)
