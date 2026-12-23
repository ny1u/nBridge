# Installing nBridge on Windows

nBridge is a 64-bit Windows VST3 plug-in by **ny1u**. It requires Windows 10
2004+ or Windows 11 and a 64-bit VST3 host. Application-specific capture is
supported on Windows 11 / build 20348+; use **System Audio** capture on older
Windows 10 builds.

Choose **one** installation method. You do not need Visual Studio, JUCE, CMake,
Python or the source repository for either prebuilt option.

## Option 1 — nBridge Windows Installer

Download `nBridge-Windows-x64-Setup.exe` from the release assets.

1. Close your DAW and run the installer as administrator.
2. On **Select Destination Location**, the default VST3 parent folder is:
   `C:\Program Files\Common Files\VST3`
   The current destination is shown in the text field. Use **Browse...** to
   choose another parent folder. An explicitly selected `nBridge.vst3` folder
   is also accepted; the installer will not append a second copy of that name.
3. Continue through **Ready to Install**. The bundle is created as:
   `<selected VST3 folder>\nBridge.vst3`.
   Missing directories are created, and the installer checks write access.
4. For a nonstandard folder, the installer warns that your DAW may not scan it
   automatically. Add the **parent VST3 folder** to the DAW's plug-in scan paths
   and rescan after installation.
5. Restart the DAW, rescan VST3 plug-ins, and insert **nBridge** by **ny1u**.

To upgrade, run the newer installer. It replaces the same bundle rather than
creating a parallel installation. The previous destination is reused when it
is available. Close the DAW first so the old DLL is not loaded.

To uninstall, use **Windows Settings > Apps > Installed apps > nBridge >
Uninstall**. This removes only the installed nBridge files and uninstall
records. Your media, DAW projects, other plug-ins and `%APPDATA%\nBridge`
preferences/cache are preserved.

## Option 2 — Manual VST3 installation

Download `nBridge-Windows-x64-VST3.zip` and extract it. The archive contains
`nBridge.vst3`, this installation information and third-party notices. No
installer `.exe` needs to be run.

### Standard system VST3 folder

1. Close your DAW.
2. Copy the whole extracted **`nBridge.vst3` folder** to:
   `C:\Program Files\Common Files\VST3\`
   Administrator rights are normally required.
3. The final DLL path must be exactly:
   `C:\Program Files\Common Files\VST3\nBridge.vst3\Contents\x86_64-win\nBridge.vst3`
4. Check that these support files also exist under
   `nBridge.vst3\Contents\Resources\`:
   `ffmpeg.exe`, `yt-dlp.exe`, `spotdl.exe` and their license texts.
5. Start the DAW, rescan VST3 plug-ins, and insert **nBridge** by **ny1u**.

To upgrade manually, close the DAW and replace the old `nBridge.vst3` folder
with the complete folder from the new archive. Do not rename the bundle or move
its `Contents` directory elsewhere. Your settings are stored separately and are
not overwritten.

### Custom VST3 folder

1. Copy `nBridge.vst3` to a folder such as `D:\Audio\VST3\nBridge.vst3`.
2. In your DAW, add the **parent** folder (`D:\Audio\VST3` in this example) to
   its VST3 plug-in search/scan paths. Do not assume a DAW scans custom paths
   automatically.
3. Run the DAW's plug-in rescan. For example, in FL Studio open **Options >
   Manage plugins**, add the search path if necessary, then run **Find plugins**
   / plugin verification according to your FL Studio version.
4. Insert **nBridge** by **ny1u** and restart the DAW if it still uses an older
   loaded copy.

To remove a manual installation, close the DAW and delete only the copied
`nBridge.vst3` folder. Delete `%APPDATA%\nBridge` manually only if you also want
to erase preferences and the metadata cache; it is not required for removal.

## Media Tools dependencies

FFmpeg, yt-dlp and spotDL are already included in both prebuilt packages. No
separate installation is required. MP4 to MP3 conversion works locally. Link
Import requires internet access and publicly available source content. Spotify
audio itself is never downloaded or decrypted.

## Finding nBridge in the DAW

Rescan VST3 plug-ins and insert nBridge as a generator/effect according to the
host's plug-in menu. On the **Capture** page select System Audio or an
application, press **Start Capture**, and route the stereo output to the track
you want to record. nBridge has no standalone application or Start Menu
shortcut.

The installer is not code-signed, so Windows SmartScreen may ask for
confirmation. For source builds, see [BUILD.md](BUILD.md).

## Apple Silicon test builds (macOS 14 or newer)

Only use a verified build. Quit the host. Choose VST3 and/or AU in the PKG,
or copy the intact nBridge.vst3 to /Library/Audio/Plug-Ins/VST3 and
nBridge.component to /Library/Audio/Plug-Ins/Components. Restart and rescan.
Enable Screen & System Audio Recording for the host if prompted and restart
it after changing permissions. A sandboxed or out-of-process AU host may
need different permissions. Start with monitoring muted. Never feed an
external host's output back into the captured mix.

Ad-hoc builds are for testing. If Gatekeeper blocks a trusted build, review
Privacy & Security and Apple's Open Anyway option if offered. Do not disable
Gatekeeper. If you cannot verify the origin, wait for a notarized build.
Remove the two bundles to uninstall. Settings and saved media remain separate.
