# Contributing to nBridge

Thank you for helping improve nBridge. Keep changes focused and preserve the
existing plug-in identity, realtime audio behavior and user settings.

## Set up a development build

1. Read `BUILD.md` and `THIRD_PARTY_NOTICES.md`.
2. Install Visual Studio 2022 with the Desktop C++ workload and CMake 3.22+.
3. Run `scripts/Restore-Dependencies.ps1` to fetch the pinned JUCE and Media
   Tools binaries. This requires network access only for the initial restore.
4. Configure and build Release with the commands in `BUILD.md`.

Do not upgrade JUCE, the VST3 SDK, FFmpeg, yt-dlp or spotDL as part of an
unrelated change. Their versions and binary hashes are pinned for reproducible
restoration.

## Before submitting a change

- Keep the realtime `processBlock` path allocation-free, lock-free and
  non-blocking. Network and external-process work belongs in MediaJobService /
  worker threads, never on the audio thread.
- Do not change the VST3 class CID, manufacturer/plugin codes, bundle ID,
  company `ny1u`, product `nBridge`, or `Fx Generator` categories.
- Do not cancel processor-owned downloads/conversions when an editor closes.
- Preserve `%APPDATA%\nBridge\user-settings.xml` compatibility and project-state
  mirroring.
- Keep UI changes consistent with the existing dark nBridge theme and test the
  resizable editor at 300x520 and 360x640 where applicable.
- Build Release and run the offline tests listed in `BUILD.md`. Explain any test
  that cannot be run instead of claiming it passed.

Suggested checks for Media Tools changes: local conversion, cancel/remove,
queue persistence, long names, every row status and the minimum editor size.
Real network downloads and live DAW behavior should be identified separately
from offline automated coverage.

## Repository hygiene

Do not commit `build/`, `dist/`, IDE state, logs, crash dumps, local settings,
credentials, restored `third_party/JUCE`, or `Resources/bin/*.exe`. The restore
script recreates those large dependencies. Do not commit secrets or personal
paths.

## Licensing status

The nBridge project's own source license has not yet been selected. Until the
author adds a top-level `LICENSE`, submitting a change does not grant rights
beyond those the author explicitly provides. Confirm the licensing decision and
third-party obligations in `THIRD_PARTY_NOTICES.md` before public distribution.
