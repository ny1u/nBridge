# Third-party notices

nBridge uses the following third-party software and assets. Each dependency
keeps its own license; inclusion here does not relicense it.

**The license for nBridge's own source code has not yet been selected by the
author. No `LICENSE` file is intentionally included yet. Do not describe the
project as fully open source until that choice is made.** See the licensing
decision required below.

## JUCE 8.0.4

- Project: https://github.com/juce-framework/JUCE
- Pinned commit: `51d11a2be6d5c97ccf12b4e5e827006e19f0555a`
- Used by the plug-in as linked framework modules and restored by
  `scripts/Restore-Dependencies.ps1`.
- JUCE 8 modules are dual-licensed under **AGPLv3** or the **commercial JUCE 8
  licence**. See `third_party/JUCE/LICENSE.md` after dependency restoration and
  https://juce.com/legal/juce-8-licence/.
- JUCE carries additional third-party modules with their own notices; its
  `LICENSE.md` lists them. Only the modules enabled by `CMakeLists.txt` are
  linked into nBridge.

## Steinberg VST3 SDK

- Supplied inside JUCE at
  `modules/juce_audio_processors/format_types/VST3_SDK`; no separate SDK copy
  is required by this project.
- The SDK is offered under the **proprietary Steinberg VST3 License** or,
  alternatively, **GPLv3**. Read `VST3_SDK/LICENSE.txt` and Steinberg's usage
  guidelines before choosing a distribution route.
- VST is a trademark of Steinberg Media Technologies GmbH. The nBridge name and
  plug-in identity do not imply Steinberg endorsement.

## FFmpeg

- Pinned binary: `N-129650-g2b5f17425f-20261208`, Windows x64 static **LGPL**
  package from FFmpeg-Builds:
  https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases/tag/autobuild-2026-12-08-12-40
- Upstream source/project: https://ffmpeg.org/ and
  https://github.com/FFmpeg/FFmpeg (commit `2b5f17425f` identifies this build).
- FFmpeg runs as a **separate executable**; nBridge does not link FFmpeg
  libraries. The bundled build contains libmp3lame and excludes x264/x265.
- `Resources/bin/FFmpeg-LICENSE.txt` contains LGPLv3 and `GPLv3.txt` contains
  the incorporated GPLv3 terms. Both are shipped beside the executable.
- Binary SHA-256 is pinned in `scripts/Restore-Dependencies.ps1`.

## yt-dlp

- Version `2026.12.06`: https://github.com/yt-dlp/yt-dlp/releases/tag/2026.12.06
- The Unlicense covers upstream source. The bundled PyInstaller executables
  include GPLv3+ components. Treat these distributions as GPLv3+ and
  provide corresponding source and dependency notices before redistribution.
  See https://github.com/yt-dlp/yt-dlp#licensing and the included GPLv3 text.
- Runs as a separate executable. Its own third-party dependencies and the terms
  of accessed websites remain separate considerations.

## spotDL

- Version `4.6.0`: https://github.com/spotDL/spotify-downloader/releases/tag/v4.6.0
- **MIT License**, copyright spotDL Developers; see
  `Resources/bin/spotdl-LICENSE.txt`.
- Runs as a separate executable. nBridge uses it only to save/tag accepted
  audio, never to download or decrypt Spotify audio.

## Google Sans Flex fonts

- Google Sans Flex Project Authors:
  https://github.com/googlefonts/googlesans-flex
- **SIL Open Font License 1.1**. The full notice is `Resources/fonts/OFL.txt`
  and is installed as `Contents/Resources/OFL-GoogleSansFlex.txt`.

## Inno Setup

- Installer build tool: https://jrsoftware.org/isinfo.php (Inno Setup 6.7+).
- Inno Setup is free for commercial and non-commercial use under its own
  license; see the `license.txt` supplied with Inno Setup. It is not linked into
  the nBridge VST3 plug-in.

## nBridge logo

The dog logo in `Resources/images/logo.png` is the artwork supplied with the
nBridge project. No separate third-party license or provenance document was
found in this tree. **The author should confirm ownership/permission before the
public repository and branded installer are published.**

## macOS helpers

The macOS build uses FFmpeg 9.1 with static LAME and Opus, yt-dlp_macos
2026.12.12 and spotDL 4.6.0 for Darwin. FFmpeg and LAME use the LGPL,
Opus uses a BSD-style license with additional patent grants. See
https://opus-codec.org/license/ and https://lame.sourceforge.io/.
Keep all helper build recipes, matching source archives, relinkable materials
where required, and notices for bundled Python runtimes and dependencies.
This is a distribution checklist, not evidence that these obligations are met.

## Licensing decision required before publication

JUCE and the VST3 SDK impose different obligations from FFmpeg/yt-dlp/spotDL.
The author must choose a compatible route; this document does not choose one:

1. **Open-source AGPL route:** license the corresponding nBridge source under
   terms compatible with JUCE's AGPLv3 option and use the VST3 SDK's GPLv3
   alternative after checking the combined-work terms. Publish the complete
   corresponding source and build instructions.
2. **Commercial/proprietary route:** use an appropriate commercial JUCE licence
   and obtain/review Steinberg's proprietary VST3 licence before publishing the
   binary. A permissive licence for nBridge's own code alone does not remove
   these third-party obligations.

FFmpeg being an external process does not remove its LGPL notice/source
obligations. Keep all bundled license texts with every binary release.
