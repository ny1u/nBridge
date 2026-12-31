# nBridge 1.0

Windows 10 2004+ or 11 x64 with a 64-bit VST3 host. Apple Silicon with a native host and macOS 14+. No Intel Mac build.

1. Quit your DAW. Back up projects and previous versions outside scan folders.
2. Choose one method. Run the EXE or PKG, or extract the manual ZIP and copy the whole .vst3 folder to C:\Program Files\Common Files\VST3 on Windows or ~/Library/Audio/Plug-Ins/VST3 on Mac.
3. For Logic use the AU from the PKG. Manual archives include AU where provided. Copy .component to ~/Library/Audio/Plug-Ins/Components. Restart the host and rescan.

Windows installers are unsigned. Mac plug-ins use ad hoc signing. Packages are unsigned and not notarized. Gatekeeper may block installation. Verify the SHA-256 checksum and keep system protections enabled.

Use the PKG for AU. Start with monitoring off to avoid feedback. App capture is experimental on Windows 10. On Mac grant the host screen and system audio recording permission. Link import depends on the network and site availability. Spotify links are matched using metadata. Use material you have permission to capture.
