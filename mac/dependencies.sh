#!/bin/bash
set -euo pipefail
trap 'echo "Failed in $0 at line $LINENO"' ERR
arch=arm64
if [[ "${1:-}" == intel-tests ]]; then arch=x86_64; fi
[[ $(uname -m) == "$arch" || "${CROSS_ARM64:-0}" == 1 ]]
mkdir -p build/tools build/src
tools="$PWD/build/tools"
fetch() {
  curl --fail --location --retry 3 "$1" -o "$tools/$2"
  echo "$3  $tools/$2" | shasum -a 256 -c -
  chmod +x "$tools/$2"
  lipo "$tools/$2" -verify_arch arm64
}
if [[ "$arch" == arm64 ]]; then
  fetch https://github.com/spotDL/spotify-downloader/releases/download/v4.6.0/spotdl-4.6.0-darwin spotdl 957bb335e773ab67fc7a65574b0465ad828849944025a84cdfc9466a4336e3bb
  fetch https://github.com/yt-dlp/yt-dlp/releases/download/2026.12.12/yt-dlp_macos yt-dlp 1f5896e8d8f6a29c97ce1b9831923284cbe852d086a52b9d7286065e5bbed619
fi
# Keep PyInstaller executables intact (a universal executable contains an arm64 slice).
prefix="$PWD/build/src/codecs"
mkdir -p "$prefix/lib/pkgconfig" "$prefix/include"
brew list --versions pkgconf >/dev/null || brew install pkgconf
flags=()
if [[ "$arch" == x86_64 ]]; then flags=(--disable-x86asm); fi
if [[ "${CROSS_ARM64:-0}" == 1 ]]; then
  flags=(--enable-cross-compile --arch=aarch64 --target-os=darwin --cc="clang -arch arm64" --cxx="clang++ -arch arm64" --extra-ldflags="-arch arm64")
fi
build_codec() (
  name=$1
  mkdir -p "build/src/$name"
  cd "build/src/$name"
  curl -fsSL --retry 3 "$2" -o source.tar.gz
  echo "$3  source.tar.gz" | shasum -a 256 -c -
  tar -xzf source.tar.gz --strip-components=1
  shift 3
  CC="clang -arch $arch" CXX="clang++ -arch $arch" ./configure --prefix="$prefix" \
    --build="$(uname -m | sed 's/arm64/aarch64/')-apple-darwin" --host="$(echo "$arch" | sed 's/arm64/aarch64/')-apple-darwin" \
    --disable-shared --enable-static "$@" > configure.log || { tail -30 config.log; exit 1; }
  make -j3 > compile.log
  make install > install.log
  echo "$name" >> "$tools/codec-versions.txt"
)
: > "$tools/codec-versions.txt"
build_codec lame-3.100 https://deb.debian.org/debian/pool/main/l/lame/lame_3.100.orig.tar.gz \
  ddfe36cab873794038ae2c1210557ad34857a4b6bdc515785d1da9e175b1da1e --disable-frontend --disable-decoder
build_codec opus-1.5.2 https://downloads.xiph.org/releases/opus/opus-1.5.2.tar.gz \
  65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1 --disable-extra-programs --disable-doc
for lib in "$prefix"/lib/*.a; do lipo "$lib" -verify_arch "$arch"; done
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
  --extra-cflags="-I$prefix/include" --extra-ldflags="-L$prefix/lib" > configure-output.log || { tail -20 configure-output.log; tail -30 ffbuild/config.log; exit 1; }
make -j3 ffmpeg ffprobe > compile.log
cp ffmpeg ffprobe COPYING.LGPLv2.1 "$tools/"
if [[ "$arch" == x86_64 ]]; then
  for name in ffmpeg ffprobe; do "$tools/$name" -version; done
  exit 0
fi
for name in ffmpeg ffprobe yt-dlp spotdl; do
  lipo "$tools/$name" -verify_arch arm64
  [[ $(uname -m) == arm64 ]] || continue
  case "$name" in
    ff*) "$tools/$name" -version >/dev/null ;;
    *) "$tools/$name" --version >/dev/null ;;
  esac
done
