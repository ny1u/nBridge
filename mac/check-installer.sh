#!/bin/bash
set -euo pipefail
# Installation is restricted to the disposable GitHub runner.
[[ "${GITHUB_ACTIONS:-}" == true && "${NBRIDGE_RUNNER:-}" == github-hosted ]]
[[ $(uname -m) == arm64 ]]
pkg="$PWD/Release/macOS-arm64/nBridge-macOS-arm64.pkg"
out="$PWD/build/nBridge_artefacts/Release"
check_bundle() {
  codesign --verify --deep --strict "$2"
  diff -r "$out/$1/${2##*/}" "$2"
}
if [[ "$1" == standard ]]; then
  /usr/sbin/installer -pkg "$pkg" -target / -showChoicesXML > build/choices.xml
  sudo /usr/sbin/installer -pkg "$pkg" -target /
  for dest in VST3 Components; do
    pkgutil --pkg-info "audio.ny1u.nbridge.pkg.$dest"
  done
  check_bundle VST3 /Library/Audio/Plug-Ins/VST3/nBridge.vst3
  check_bundle AU /Library/Audio/Plug-Ins/Components/nBridge.component
  exit 0
fi
[[ "$1" == custom ]]
for mode in both single; do
  dest=$(mktemp -d "$RUNNER_TEMP/nbridge.XXXXXX")
  mkdir -p "$dest/Custom VST3" "$dest/Custom AU"
  python3 - "$dest" "$mode" <<'PY'
import pathlib, plistlib, sys
root = pathlib.Path(sys.argv[1])
changes = [dict(choiceIdentifier=key, choiceAttribute="customLocation",
                attributeSetting=str(root / ("Custom " + key.upper()))) for key in ("vst3", "au")]
if sys.argv[2] == "single":
    changes.append(dict(choiceIdentifier="au", choiceAttribute="selected", attributeSetting=0))
(root / "paths.plist").write_bytes(plistlib.dumps(changes))
PY
  sudo /usr/sbin/installer -pkg "$pkg" -target / -applyChoiceChangesXML "$dest/paths.plist"
  check_bundle VST3 "$dest/Custom VST3/nBridge.vst3"
  if [[ "$mode" == both ]]; then
    check_bundle AU "$dest/Custom AU/nBridge.component"
  else
    [[ ! -e "$dest/Custom AU/nBridge.component" ]]
  fi
done
