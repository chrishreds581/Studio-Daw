#!/bin/bash
# Usage: make-dmg.sh "path/to/581.app" output.dmg ["path/to/581 Amps artefacts folder"]
# With the third argument, 581 Amps goes in too: the app, the VST3 and the Audio Unit.
# Set SIGN_IDENTITY to a "Developer ID Application" certificate for distribution; otherwise the app is ad-hoc signed.
set -euo pipefail
APP="$1"
OUT="$2"
AMPS="${3:-}"
STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT

ditto "$APP" "$STAGE/$(basename "$APP")"
ln -s /Applications "$STAGE/Applications"
if [ -n "$AMPS" ]; then
    ditto "$AMPS/Standalone/581 Amps.app" "$STAGE/581 Amps.app"
    mkdir "$STAGE/Plugins for other DAWs"
    ditto "$AMPS/VST3/581 Amps.vst3" "$STAGE/Plugins for other DAWs/581 Amps.vst3"
    ditto "$AMPS/AU/581 Amps.component" "$STAGE/Plugins for other DAWs/581 Amps.component"
    ln -s /Library/Audio/Plug-Ins/VST3 "$STAGE/Plugins for other DAWs/VST3 folder"
    ln -s /Library/Audio/Plug-Ins/Components "$STAGE/Plugins for other DAWs/Audio Units folder"
fi
cp "$(dirname "$0")/Read me first.txt" "$STAGE/"

ENTITLEMENTS="$STAGE/.entitlements.plist"
cat > "$ENTITLEMENTS" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>com.apple.security.device.audio-input</key><true/>
<key>com.apple.security.cs.disable-library-validation</key><true/>
<key>com.apple.security.cs.allow-jit</key><true/>
<key>com.apple.security.cs.allow-unsigned-executable-memory</key><true/>
</dict></plist>
PLIST
for bundle in "$STAGE/"*.app "$STAGE/Plugins for other DAWs/581 Amps."*; do
    [ -e "$bundle" ] || continue
    codesign --force --options runtime --entitlements "$ENTITLEMENTS" --sign "${SIGN_IDENTITY:--}" "$bundle"
    codesign --verify --strict "$bundle"
done
rm "$ENTITLEMENTS"
lipo -archs "$STAGE/$(basename "$APP")/Contents/MacOS/"*

rm -f "$OUT"
for attempt in 1 2 3; do      # hdiutil occasionally reports "Resource busy" on CI machines
    hdiutil create -volname "581" -srcfolder "$STAGE" -fs HFS+ -format UDZO "$OUT" && exit 0
    sleep 5
done
exit 1
