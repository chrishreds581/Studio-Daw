#!/bin/bash
# Usage: make-dmg.sh "path/to/581.app" output.dmg
# Set SIGN_IDENTITY to a "Developer ID Application" certificate for distribution; otherwise the app is ad-hoc signed.
set -euo pipefail
APP="$1"
OUT="$2"
STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT

ditto "$APP" "$STAGE/$(basename "$APP")"
ln -s /Applications "$STAGE/Applications"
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
codesign --force --options runtime --entitlements "$ENTITLEMENTS" --sign "${SIGN_IDENTITY:--}" "$STAGE/$(basename "$APP")"
rm "$ENTITLEMENTS"
codesign --verify --strict "$STAGE/$(basename "$APP")"
lipo -archs "$STAGE/$(basename "$APP")/Contents/MacOS/"*

rm -f "$OUT"
for attempt in 1 2 3; do      # hdiutil occasionally reports "Resource busy" on CI machines
    hdiutil create -volname "581" -srcfolder "$STAGE" -fs HFS+ -format UDZO "$OUT" && exit 0
    sleep 5
done
exit 1
