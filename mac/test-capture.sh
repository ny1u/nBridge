#!/bin/bash
set -euo pipefail
[[ $(uname -m) == arm64 && "${GITHUB_ACTIONS:-}" == true ]]
host="$PWD/build/nBridgeMacCaptureTest_artefacts/Release/nBridgeMacCaptureTest"
root=$(mktemp -d "$RUNNER_TEMP/nbridge-signal.XXXXXX")
stop_sources() {
  touch "$root/440.stop" "$root/1000.stop"
}
trap stop_sources EXIT
for hz in 440 1000; do
  name="NBridgeProbe$hz"
  bundle="$root/$name.app"
  mkdir -p "$bundle/Contents/MacOS"
  cp build/SignalSource "$bundle/Contents/MacOS/$name"
  cat > "$bundle/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
  <key>CFBundleExecutable</key><string>$name</string>
  <key>CFBundleName</key><string>$name</string>
  <key>CFBundleIdentifier</key><string>audio.ny1u.nbridge.test.tone$hz</string>
  <key>CFBundleVersion</key><string>1</string>
  <key>CFBundlePackageType</key><string>APPL</string>
</dict></plist>
PLIST
  codesign --force --sign - "$bundle"
  open -n -g "$bundle" --stderr "$root/$hz.err" --args "$hz" "$root/$hz"
done
for hz in 440 1000; do
  for attempt in {1..100}; do
    if [[ -s "$root/$hz" ]]; then break; fi
    sleep 0.1
  done
  if [[ ! -s "$root/$hz" ]]; then
    echo "No active playback for $hz Hz"
    tail -n 8 "$root/$hz.err" || true
    exit 1
  fi
done
a=$(cat "$root/440")
b=$(cat "$root/1000")
[[ "$a" != "$b" ]]
echo "Rendering fixtures: 440 Hz pid $a, 1000 Hz pid $b"
result=0
"$host" --signals "$a" "$b" || result=$?
kill -0 "$a" && kill -0 "$b" || result=10
stop_sources
for attempt in {1..50}; do
  if ! kill -0 "$a" 2>/dev/null && ! kill -0 "$b" 2>/dev/null; then break; fi
  sleep 0.1
done
if kill -0 "$a" 2>/dev/null || kill -0 "$b" 2>/dev/null; then exit 11; fi
"$host" --quiet
exit "$result"
