# Changelog

## 1.0.0 — 2026-12-14

### Spotify import update

- Spotify matches now use the same bundled yt-dlp as YouTube links on Windows and macOS. FFmpeg adds tags and available artwork without re-encoding the MP3.
- Click the red import message to copy the error details.

### Release preparation

- Unified nBridge typography, controls and responsive layout with nCorpus
  and nErosion. Kept both Media Tools hints at minimum width.
- Added English and Russian installer resources, package checks and CI.
- Added an experimental Apple Silicon capture backend and AU/VST3 targets.
  Native verification is outstanding.

### Capture and audio

- Windows system-audio and per-application capture through WASAPI/process
  loopback, with device/application picker, reconnect behavior and source
  restoration.
- Single stereo plug-in output, capture sample-rate/buffer settings, input gain
  and level metering.
- Preallocated lock-free realtime FIFO, format conversion and resampling.

### Media Tools

- Persistent Link Import and MP4 to MP3 lists with independent Clear controls,
  per-row removal, conversion progress/status and real external file dragging.
- YouTube, SoundCloud, Spotify and direct HTTP(S) import workflows, including
  Spotify metadata matching and explicit candidate confirmation.
- Local MP4/M4V/MOV/MKV/WEBM/AVI to MP3 conversion at 128/192/256/320 kbps.
- Processor-owned jobs continue when the editor is closed or recreated.
- Compact editor layouts, fitted long paths/names, status-aware row hover and
  consistent DAW Playlist drag hints.

### Distribution

- Added a branded dark Inno Setup installer with standard/custom VST3 folder
  selection, write checks, in-place upgrades and Windows Apps uninstall.
- Added a manual-install ZIP containing the complete VST3 bundle and setup
  instructions.
- Added dependency restoration, user/developer documentation and GitHub
  repository hygiene files.

### Verification

- Release build and the audio core, Media Tools, processor/editor, live capture
  and VST3 load tests passed on the development Windows machine.
- Isolated install, in-place upgrade, uninstall and standard-folder VST3
  discovery were verified. Live FL Studio validation after installation remains
  a manual host check.
