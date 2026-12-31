# nBridge 1.0 · ny1u

Route system audio or a single application into your DAW. Choose a device or app, start capture and set Input Gain with the meter. Route the plug-in output to a recording track to keep a take. Media Tools can import supported links and convert local video to MP3 at 128, 192, 256 or 320 kbps.

Start with monitoring off to avoid feedback. App capture is experimental on Windows 10. On Mac grant the host screen and system audio recording permission. Link import depends on the network and site availability. Spotify links are matched using metadata. Use material you have permission to capture. Back up any 1.1.0 preview before installing this lower-numbered release. Automatic downgrade and full DAW project recall are unverified. The manual Mac download contains VST3. Use the PKG for AU.

Windows 10 2004+ or 11 x64 with a 64-bit VST3 host. Apple Silicon with a native host and macOS 14+. No Intel Mac build.

1. Quit your DAW. Back up projects and previous versions outside scan folders.
2. Choose one method. Run the EXE or PKG, or extract the manual ZIP and copy the whole .vst3 folder to C:\Program Files\Common Files\VST3 on Windows or ~/Library/Audio/Plug-Ins/VST3 on Mac.
3. For Logic use the AU from the PKG. Manual archives include AU where provided. Copy .component to ~/Library/Audio/Plug-Ins/Components. Restart the host and rescan.

Windows installers are unsigned. Mac plug-ins use ad hoc signing. Packages are unsigned and not notarized. Gatekeeper may block installation. Verify the SHA-256 checksum and keep system protections enabled.

Original code © ny1u · [AGPL-3.0-only](https://github.com/ny1u/nBridge/blob/v1.0.0/LICENSE) · [Third-party notices](https://github.com/ny1u/nBridge/blob/v1.0.0/THIRD_PARTY_NOTICES.md)


## Media Tools source and notices

The nBridge logo is original artwork by ny1u. For Windows Media Tools use Windows 10 22H2 or later. Keep nBundle-1.0-Notices.zip with the Mac PKG. Its updated artwork credit supersedes the older note in the signed plug-in. Companion downloads include nBundle-1.0-Media-Sources.zip, nBridge-1.0-Windows-FFmpeg-Sources.zip and nBridge-1.0-Python-Sources.zip. See the [build notes](https://github.com/ny1u/nBridge/blob/v1.0.0/MEDIA_BUILD.md) for helper versions and verification limits.
