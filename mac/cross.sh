#!/bin/bash
set -euo pipefail
trap 'echo "Failed in $0 at line $LINENO"' ERR
[[ $(uname -m) == x86_64 && "$CROSS_ARM64" == 1 ]]
if [[ "$1" == build ]]; then
  git clone -q --depth 1 --branch 8.0.4 https://github.com/juce-framework/JUCE.git third_party/JUCE
  [[ $(git -C third_party/JUCE rev-parse HEAD) == 51d11a2be6d5c97ccf12b4e5e827006e19f0555a ]]
  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release '-DCMAKE_OSX_ARCHITECTURES=x86_64;arm64' -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0
  cmake --build build --parallel 3 --target nBridge_VST3 nBridge_AU nBridgeTests nBridgeVst3LoadTest
  exit 0
fi
[[ "$1" == test ]]
out="$PWD/build/nBridge_artefacts/Release"
build/nBridgeTests_artefacts/Release/nBridgeTests
testhost=build/nBridgeVst3LoadTest_artefacts/Release/nBridgeVst3LoadTest
vst="$out/VST3/nBridge.vst3"
if ! "$testhost" "$vst"; then
  xcrun lldb --batch -o run -k bt -- "$testhost" "$vst" || true
  exit 1
fi
for bundle in "$out/VST3/nBridge.vst3" "$out/AU/nBridge.component"; do
  f="$bundle/Contents/MacOS/nBridge"
  lipo "$f" -thin arm64 -output "$f.arm64"
  mv "$f.arm64" "$f"
  chmod +x "$f"
done
