# nBridge 1.0 · by ny1u

[Download 1.0](https://github.com/ny1u/nBridge/releases/tag/v1.0.0) · [nBundle](https://github.com/ny1u/nBundle) · [Русский](README.ru.md) · [Changes](CHANGELOG.md)

![nBridge interface](docs/interface.png)

Route system audio or a single application into your DAW.

Choose a device or app, start capture and set Input Gain with the meter. Route the plug-in output to a recording track to keep a take. Media Tools can import supported links and convert local video to MP3 at 128, 192, 256 or 320 kbps.

### Known issue with Spotify links

Spotify import can fail even when direct YouTube links work. nBridge uses Spotify metadata to find a matching YouTube video. If YouTube asks for sign-in or a “not a bot” check, the import stops.

nBridge is open source. If you find a fix, please [open a pull request](https://github.com/ny1u/nBridge/compare). A huge thank-you to anyone who can help get this working reliably!

### Try it

- Record a standalone synth into an arrangement.
- Capture sounds from your own game for a sampler.
- Extract rehearsal audio from your video.



## Install

Windows 10 2004+ or 11 x64 with a 64-bit VST3 host. Apple Silicon with a native host and macOS 14+. No Intel Mac build.

1. Quit your DAW. Back up projects and previous versions outside scan folders.
2. Choose one method. Run the EXE or PKG, or extract the manual ZIP and copy the whole .vst3 folder to C:\Program Files\Common Files\VST3 on Windows or ~/Library/Audio/Plug-Ins/VST3 on Mac.
3. For Logic use the AU from the PKG. Manual archives include AU where provided. Copy .component to ~/Library/Audio/Plug-Ins/Components. Restart the host and rescan.

Windows installers are unsigned. Mac plug-ins use ad hoc signing. Packages are unsigned and not notarized. Gatekeeper may block installation. Verify the SHA-256 checksum and keep system protections enabled.

## Known limits

Start with monitoring off to avoid feedback. App capture is experimental on Windows 10. On Mac grant the host screen and system audio recording permission. Link import depends on the network and site availability. Spotify links are matched using metadata. Use material you have permission to capture. Back up any 1.1.0 preview before installing this lower-numbered release. Automatic downgrade and full DAW project recall are unverified. The manual Mac download contains VST3. Use the PKG for AU.

## Build from source

Use Git, CMake 3.22+ and Visual Studio 2022 with Desktop C++ on Windows. Run scripts/Restore-Dependencies.ps1 first on Windows. The original FFmpeg version can be restored from the Windows manual archive. See [build details](BUILD.md). On an Apple Silicon Mac use bash mac/build.sh with Xcode and the tools listed in the workflow.

~~~sh
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DNBRIDGE_COPY_PLUGIN_AFTER_BUILD=OFF
cmake --build build --config Release --target nBridge_VST3 --parallel 3
~~~

Original code © ny1u · [AGPL-3.0-only](LICENSE) · [Third-party notices](THIRD_PARTY_NOTICES.md)

[Telegram](https://t.me/ny1u2007) · [GitHub](https://github.com/ny1u) · [YouTube](https://youtube.com/@ny1u) · [SoundCloud](https://soundcloud.com/ny1u)


## Credits and media support

[Original logo by ny1u](ARTWORK.md) · [Dependency notices](DEPENDENCY_NOTICES.txt). The Windows FFmpeg provider supports Windows 10 22H2 or later. Media Tools on earlier builds are unverified.


[Rebuilding media helpers](MEDIA_BUILD.md) · [Source index](docs/Source-index.csv) · [Helper SHA-256](docs/Helper-SHA256.json) · [Packaged Python metadata](docs/Python-packages.csv)
