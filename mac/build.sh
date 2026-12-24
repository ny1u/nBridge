#!/bin/bash
set -euo pipefail
trap 'echo "Failed in $0 at line $LINENO"' ERR
arch=arm64
if [[ "${1:-}" == intel-tests ]]; then arch=x86_64; fi
[[ $(uname -m) == "$arch" ]]
export MACOSX_DEPLOYMENT_TARGET=14.0
if [[ ! -e third_party/JUCE ]]; then
  git clone -q --depth 1 --branch 8.0.4 https://github.com/juce-framework/JUCE.git third_party/JUCE
fi
[[ $(git -C third_party/JUCE rev-parse HEAD) == 51d11a2be6d5c97ccf12b4e5e827006e19f0555a ]]
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="$arch" -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0
if [[ "${1:-}" == capture-test ]]; then
  cmake --build build --parallel 3 --target nBridgeMacCaptureTest
  exit 0
fi
if [[ "$arch" == x86_64 ]]; then
  cmake --build build --parallel 3 --target nBridgeMediaTest nBridgeMacCaptureTest
  exit 0
fi
tests=(nBridgeTests nBridgeMediaTest nBridgeVst3LoadTest nBridgeMacCaptureTest)
if [[ "${1:-}" == tests ]]; then
  cmake --build build --parallel 3 --target "${tests[@]}"
  exit 0
fi
if [[ ! -x build/tools/ffprobe ]]; then bash mac/dependencies.sh; fi
cmake --build build --parallel 3 --target nBridge_VST3 nBridge_AU "${tests[@]}"
bash mac/package.sh
if [[ "${GITHUB_ACTIONS:-}" == true ]]; then bash mac/validate.sh; fi
