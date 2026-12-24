#!/bin/bash
set -euo pipefail
trap 'echo "Failed in $0 at line $LINENO"' ERR
arch="${NBRIDGE_TEST_ARCH:-arm64}"
[[ $(uname -m) == "$arch" ]]
export NBRIDGE_USER_SETTINGS_FILE="$PWD/build/validation-preferences.xml"
out="$PWD/build/nBridge_artefacts/Release"
vst="$out/VST3/nBridge.vst3"
au="$out/AU/nBridge.component"
bin() { echo "$PWD/build/$1_artefacts/Release/$1"; }
group="${1:-all}"
if [[ "$group" == all || "$group" == hosts ]]; then
  "$(bin nBridgeTests)"
  "$(bin nBridgeVst3LoadTest)" "$vst" --save-state "$PWD/build/recall.bin"
  "$(bin nBridgeVst3LoadTest)" "$vst" --load-state "$PWD/build/recall.bin"
fi
if [[ "$group" == all || "$group" == leaks ]]; then
  leaks --atExit -- "$(bin nBridgeVst3LoadTest)" "$vst"
fi
if [[ "$group" == all || "$group" == media ]]; then
  "$vst"/Contents/Helpers/spotdl --version
  "$vst"/Contents/Helpers/yt-dlp --version
  "$vst"/Contents/Helpers/ffprobe -version
  media=$(bin nBridgeMediaTest)
  cp "$vst"/Contents/Helpers/* "$(dirname "$media")/"
  "$media" | tee build/media.log
  ! grep -q 'SKIP:' build/media.log || exit 1
fi
if [[ "$group" == all || "$group" == capture ]]; then
  "$(bin nBridgeMacCaptureTest)" | tee build/capture.log
  if grep -q 'SKIP:' build/capture.log; then
    echo '::warning::No recording permission. System and application capture remain unverified.'
  fi
fi
if [[ "$group" == all || "$group" == au ]]; then
  # Registration is limited to the disposable runner.
  [[ "${GITHUB_ACTIONS:-}" == true ]]
  if [[ "$arch" == x86_64 ]]; then
    # The universal build is cached before signing the release bundles.
    codesign --force --sign - "$au"
  fi
  codesign --verify --deep --strict "$au"
  dir="/Library/Audio/Plug-Ins/Components"
  sudo mkdir -p "$dir"
  if [[ ! -d "$dir/nBridge.component" ]]; then
    sudo ditto "$au" "$dir/nBridge.component"
  fi
  diff -r "$au" "$dir/nBridge.component"
  sudo touch "$dir/nBridge.component" "$dir"
  killall AudioComponentRegistrar 2>/dev/null || true
  for attempt in {1..10}; do
    sleep 2
    auval -a > build/components.txt
    if grep 'Nbr1.*Nbrg' build/components.txt; then break; fi
  done
  auval -v aufx Nbr1 Nbrg | tee build/auval.txt
  grep -q 'VALIDATION SUCCEEDED' build/auval.txt
fi
if [[ "$group" == all || "$group" == pluginval ]]; then
  curl -fLsS --retry 3 https://github.com/Tracktion/pluginval/releases/download/v1.0.4/pluginval_macOS.zip -o build/pluginval.zip
  echo "3c4c533bda0c5059eea3ddaea752d757ee2025041f0f47e6bcb0e87f6082b29f  build/pluginval.zip" | shasum -a 256 -c -
  ditto -x -k build/pluginval.zip build/pluginval
  pv=$(find build/pluginval -path '*/Contents/MacOS/pluginval' -type f | head -1)
  lipo "$pv" -verify_arch "$arch"
  if [[ "$arch" == arm64 ]]; then
    errors=0
    for format in VST3 AU; do
      target="$vst"
      if [[ "$format" == AU ]]; then target="AudioUnit:Effects/aufx,Nbr1,Nbrg"; fi
      mkdir -p "build/results/$format"
      "$pv" --strictness-level 10 --timeout-ms 90000 --output-dir "$PWD/build/results/$format" \
        --validate "$target" 2>&1 | tee "build/pluginval-$format.txt" || errors=1
      grep -q SUCCESS "build/pluginval-$format.txt" || errors=1
    done
    [[ $errors == 0 ]]
  else
    "$pv" --strictness-level 5 --validate "$vst"
  fi
fi
if [[ "$group" == all || "$group" == steinberg ]]; then
  git clone --quiet --no-checkout https://github.com/steinbergmedia/vst3sdk.git build/sdk
  git -C build/sdk checkout -q 3cdf9ca5d1f5b1b21e0a86832aa4abe55607bd96
  git -C build/sdk submodule update --init --depth 1 base cmake pluginterfaces public.sdk
  cmake -S build/sdk -B build/sdk-out -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="$arch" \
    -DSMTG_ENABLE_VSTGUI_SUPPORT=OFF -DSMTG_ENABLE_VST3_PLUGIN_EXAMPLES=OFF -DSMTG_CREATE_PLUGIN_LINK=OFF
  cmake --build build/sdk-out --target validator -j3
  "$(find build/sdk-out -type f -name validator | head -1)" "$vst"
fi
