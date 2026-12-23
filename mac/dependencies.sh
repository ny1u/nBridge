#!/bin/bash
set -euo pipefail
trap 'echo "Failed in $0 at line $LINENO"' ERR
[[ $(uname -m) == arm64 || "${CROSS_ARM64:-0}" == 1 ]]
mkdir -p build/tools build/src
tools="$PWD/build/tools"
fetch() {
  curl --fail --location --retry 3 "$1" -o "$tools/$2"
  echo "$3  $tools/$2" | shasum -a 256 -c -
  chmod +x "$tools/$2"
  lipo "$tools/$2" -verify_arch arm64
}
fetch https://github.com/spotDL/spotify-downloader/releases/download/v4.6.0/spotdl-4.6.0-darwin spotdl 957bb335e773ab67fc7a65574b0465ad828849944025a84cdfc9466a4336e3bb
fetch https://github.com/yt-dlp/yt-dlp/releases/download/2026.12.12/yt-dlp_macos yt-dlp 1f5896e8d8f6a29c97ce1b9831923284cbe852d086a52b9d7286065e5bbed619
# Keep PyInstaller executables intact (a universal executable contains an arm64 slice).
prefix="$PWD/build/src/codecs"
mkdir -p "$prefix/lib/pkgconfig" "$prefix/include"
brew list --versions pkgconf >/dev/null || brew install pkgconf
flags=()
if [[ "${CROSS_ARM64:-0}" == 1 ]]; then
  flags=(--enable-cross-compile --arch=arm64 --target-os=darwin --cc="clang -arch arm64" --cxx="clang++ -arch arm64" --extra-ldflags="-arch arm64")
  for dep in lame opus; do
    brew fetch --bottle-tag=arm64_sequoia "$dep"
    archive=$(brew --cache --bottle-tag=arm64_sequoia "$dep")
    tar -xf "$archive" -C "$prefix" --strip-components=2
    basename "$archive" >> "$tools/codec-versions.txt"
  done
  sed -i '' "s|^prefix=.*|prefix=$prefix|" "$prefix/lib/pkgconfig/opus.pc"
  find "$prefix/lib" -name '*.dylib' -exec mv {} "$PWD/build/src/" \;
else
  for dep in lame opus; do
    brew list --versions "$dep" >/dev/null || brew install "$dep"
  done
  cp "$(brew --prefix lame)/lib/libmp3lame.a" "$(brew --prefix opus)/lib/libopus.a" "$prefix/lib/"
  cp -R "$(brew --prefix lame)/include/lame" "$(brew --prefix opus)/include/opus" "$prefix/include/"
  sed "s|^prefix=.*|prefix=$prefix|" "$(brew --prefix opus)/lib/pkgconfig/opus.pc" > "$prefix/lib/pkgconfig/opus.pc"
  brew list --versions lame opus > "$tools/codec-versions.txt"
fi
export PKG_CONFIG_LIBDIR="$prefix/lib/pkgconfig"
unset PKG_CONFIG_PATH
cd build/src
if [[ ! -d ffmpeg ]]; then
  git clone --quiet --depth 1 --branch n9.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg
fi
cd ffmpeg
[[ $(git rev-parse HEAD) == 74e4393595cf2b5857f0da925c4e0dd74ea306e5 ]]
./configure ${flags[@]+"${flags[@]}"} --disable-autodetect --disable-shared --enable-static --disable-doc --disable-debug \
  --disable-ffplay --enable-libmp3lame --enable-libopus --enable-zlib \
  --extra-cflags="-I$prefix/include" --extra-ldflags="-L$prefix/lib" > configure-output.log
make -j3 ffmpeg ffprobe > compile.log
cp ffmpeg ffprobe COPYING.LGPLv2.1 "$tools/"
for name in ffmpeg ffprobe yt-dlp spotdl; do
  lipo "$tools/$name" -verify_arch arm64
  [[ $(uname -m) == arm64 ]] || continue
  case "$name" in
    ff*) "$tools/$name" -version >/dev/null ;;
    *) "$tools/$name" --version >/dev/null ;;
  esac
done
