nBridge 1.1.0
VST3 audio bridge by ny1u
=========================

nBridge captures Windows system audio or one application's audio through
WASAPI/process loopback and sends it to the plug-in's stereo output.

Requirements
------------
- Windows 10 version 2004 or later, or Windows 11, 64-bit.
- A VST3-compatible 64-bit DAW.
- Application-specific capture is supported by Windows on Windows 11 /
  build 20348 or later. On older Windows 10 builds, use System Audio capture.

Installation
------------
The installer places nBridge.vst3 in the standard system VST3 folder:
  C:\Program Files\Common Files\VST3\nBridge.vst3
The directory page shows the destination and includes Browse. Select a VST3
parent folder or an explicit nBridge.vst3 folder; Setup creates exactly one
bundle directory and checks write access. For a custom parent folder, add that
parent to your DAW's VST3 scan paths and rescan; custom folders are not
necessarily discovered automatically. Administrator rights are required for
the standard location. Close your DAW before installing or updating so it
rescans the plug-in on the next start.

A separate nBridge-1.1.0-Windows-Manual.zip is available for installation
without running an installer. It contains the same bundle and manual setup
instructions.

Finding nBridge in your DAW
---------------------------
Rescan VST3 plug-ins, then insert "nBridge" by "ny1u" on an audio/instrument
track as a generator/effect, according to the DAW's plug-in menu. Open the
plug-in window, select System Audio or an application on the Capture page,
and press Start Capture. Route the plug-in's stereo output to the track you
want to record. nBridge has no separate installer shortcut; it runs in a DAW.

Media Tools
-----------
The Media Tools page includes Link Import and MP4 to MP3. The required
FFmpeg, yt-dlp and spotDL executables are already included inside the VST3
bundle; no separate installation of those tools is required. Link Import
needs an internet connection and publicly available source content. MP4 to
MP3 conversion works locally. Spotify audio itself is never downloaded or
decrypted; accepted matches use publicly available YouTube audio.

Uninstall
---------
Use Windows Settings > Apps > Installed apps > nBridge > Uninstall, or run
the registered nBridge uninstaller. Only the installed nBridge bundle and
its uninstall records are removed. Your downloads, converted files, DAW
projects, other plug-ins, and %APPDATA%\nBridge settings/cache are kept.
Remove %APPDATA%\nBridge manually only if you also want to erase preferences
and the metadata cache.

Notes
-----
This package is not code-signed; Windows SmartScreen may ask for confirmation.
The VST3 identity (ny1u / nBridge) is unchanged for existing DAW projects.
