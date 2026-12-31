# Third-party notices

nBridge uses the following third-party software and assets. Each dependency
keeps its own license; inclusion here does not relicense it.

The original code is AGPL-3.0-only. See LICENSE and COPYING.txt. This build uses the AGPLv3 option for JUCE and GPLv3 for the bundled VST3 SDK. Each retains its own terms.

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

The dog logo in Resources/images/logo.png was created by ny1u for nBridge.
Authorship confirmed by ny1u on 31 December 2026. The code license remains
unchanged. This statement does not introduce a separate artwork license.

## macOS helpers

Apple Silicon builds include FFmpeg and ffprobe from FFmpeg n9.1
(74e4393595cf2b5857f0da925c4e0dd74ea306e5), LAME 3.100 and Opus 1.5.2.
See mac/dependencies.sh for the static build and link commands. The system
provides zlib. FFmpeg and LAME use the LGPL. Opus carries a BSD-style
license and additional patent grants. See https://opus-codec.org/license/.
The other helpers are yt-dlp_macos 2026.12.12 and spotDL 4.6.0 for Darwin.

## Corresponding source and notices

The separate media processes retain their own licenses. The Python bundles
include components under additional terms including GPL. See
DEPENDENCY_NOTICES.txt for upstream texts, credits and build dependencies.
PyInstaller's exception applies to its bootloader as described in its COPYING
file. It does not replace the licenses of packaged libraries.

Source and build materials are distributed alongside the plug-in under
nBundle-1.0-Media-Sources.zip, nBridge-1.0-Windows-FFmpeg-Sources.zip
and nBridge-1.0-Python-Sources.zip. Read Evidence/REBUILD.md and
Evidence/Source-index.csv in the Media archive for revision provenance,
relinking instructions and remaining verification limits. For the preserved
Mac build the accompanying notices supersede the earlier logo verification
request inside the signed bundle. Keep the notices archive with the PKG.

FFmpeg is a separate LGPL program. Its source, patches and build recipes
are supplied for modification and rebuilding. No additional restriction
on debugging modifications or replacing these helpers is imposed by ny1u.
Reference terms: https://ffmpeg.org/legal.html and
https://www.gnu.org/licenses/lgpl-3.0.html.
