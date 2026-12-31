#!/bin/bash
set -euo pipefail
trap 'echo "Failed in $0 at line $LINENO"' ERR
out="$PWD/build/nBridge_artefacts/Release"
dest="$PWD/Release/macOS-arm64"
stage=$(mktemp -d)
mkdir -p "$dest" "$stage/pkg" "$stage/locales/"{ru,en}.lproj
prefix="$dest/nBridge-macOS-arm64"
sign() {
  if [[ -n "${APP_SIGN_ID:-}" ]]; then
    codesign --force --options runtime --timestamp --sign "$APP_SIGN_ID" "$1"
  else
    codesign --force --sign - "$1"
  fi
}
for spec in VST3:vst3:VST3 AU:component:Components; do
  IFS=: read -r format extension dir <<< "$spec"
  name="nBridge.$extension"
  bundle="$out/$format/$name"
  helpers="$bundle/Contents/Helpers"
  resources="$bundle/Contents/Resources"
  mkdir -p "$helpers" "$resources" "$stage/$dir"
  cp LICENSE COPYING.txt DEPENDENCY_NOTICES.txt JUCE-LICENSE.txt VST3-SDK-LICENSE.txt Resources/fonts/OFL.txt Resources/bin/{yt-dlp-LICENSE,spotdl-LICENSE,GPLv3}.txt THIRD_PARTY_NOTICES.md build/tools/{COPYING.LGPLv2.1,codec-versions.txt} "$resources/"
  cp build/tools/{ffmpeg,ffprobe,spotdl,yt-dlp} "$helpers/"
  for f in "$helpers"/* "$bundle/Contents/MacOS/nBridge"; do
    lipo "$f" -verify_arch arm64
    otool -arch arm64 -L "$f"
    if otool -arch arm64 -L "$f" | tail -n +2 | grep -Ev '^[[:space:]]+(/System/Library/|/usr/lib/)'; then
      echo "Unexpected dependency $f"; exit 1
    fi
    if [[ "$f" == "$helpers/"* ]]; then sign "$f"; fi
  done
  [[ $(lipo -archs "$bundle/Contents/MacOS/nBridge") == arm64 ]]
  plutil -lint "$bundle/Contents/Info.plist"
  sign "$bundle"
  codesign --verify --deep --strict "$bundle"
  if [[ $(uname -m) == arm64 ]]; then
  for f in ffmpeg ffprobe; do "$helpers/$f" -version >/dev/null; done
  for f in spotdl yt-dlp; do "$helpers/$f" --version; done
  fi
  ditto "$bundle" "$stage/$dir/$name"
  # Auto-detection can return an empty array for third-party bundle extensions.
  cat > "$stage/$dir.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><array><dict>
  <key>RootRelativeBundlePath</key><string>$name</string>
  <key>BundleIsRelocatable</key><false/>
  <key>BundleIsVersionChecked</key><false/>
  <key>BundleHasStrictIdentifier</key><true/>
  <key>BundleOverwriteAction</key><string>upgrade</string>
</dict></array></plist>
PLIST
  plutil -lint "$stage/$dir.plist"
  pkgbuild --root "$stage/$dir" --component-plist "$stage/$dir.plist" \
    --install-location "/Library/Audio/Plug-Ins/$dir" --identifier "audio.ny1u.nbridge.pkg.$dir" \
    --version 1.0.0 "$stage/pkg/$dir.pkg"
  ditto -c -k --keepParent "$bundle" "$prefix-$format.zip"
  ditto -x -k "$prefix-$format.zip" "$stage/check"
  diff -r "$bundle" "$stage/check/$name"
  codesign --verify --deep --strict "$stage/check/$name"
done
cp mac/en.html "$stage/locales/en.lproj/welcome.html"
cp mac/ru.html "$stage/locales/ru.lproj/welcome.html"
args=()
if [[ -n "${INSTALLER_SIGN_ID:-}" ]]; then args=(--sign "$INSTALLER_SIGN_ID" --timestamp); fi
productbuild --distribution mac/distribution.xml --resources "$stage/locales" --package-path "$stage/pkg" \
  ${args[@]+"${args[@]}"} "$prefix.pkg"
if [[ -n "${NOTARY_PROFILE:-}" ]]; then
  : "${APP_SIGN_ID:?}" "${INSTALLER_SIGN_ID:?}"
  for f in "$prefix".pkg "$prefix"-{VST3,AU}.zip; do
    xcrun notarytool submit "$f" --keychain-profile "$NOTARY_PROFILE" --wait
  done
  xcrun stapler staple "$prefix.pkg"
  xcrun stapler validate "$prefix.pkg"
fi
pkgutil --expand-full "$prefix.pkg" "$stage/expanded"
for dir in Components VST3; do
  diff -r "$stage/$dir" "$stage/expanded/$dir.pkg/Payload"
done
dist="$stage/expanded/Distribution"
[[ $(xmllint --xpath 'string(/installer-gui-script/options/@hostArchitectures)' "$dist") == arm64 ]]
for choice in vst3 au; do
  [[ $(xmllint --xpath "count(//choices-outline/line[@choice='$choice'])" "$dist") == 1 ]]
  [[ $(xmllint --xpath "count(//choice[@id='$choice']/pkg-ref)" "$dist") == 1 ]]
done
if [[ $(uname -m) == arm64 ]]; then
  installer -showChoicesXML -pkg "$prefix.pkg" -target / > "$stage/choices.xml"
fi
du -k "$dest"/*
(cd "$dest" && shasum -a 256 *.zip *.pkg > SHA256SUMS.txt)
