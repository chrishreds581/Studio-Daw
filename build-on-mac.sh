#!/bin/bash
# Builds 581 and 581 Amps on a Mac.
#
#   bash build-on-mac.sh          builds and tests both apps, then makes 581.dmg
#   bash build-on-mac.sh xcode    creates the Xcode project and opens it
#
# Needs Apple's free Command Line Tools, or full Xcode for the second form. Everything it downloads or
# creates stays in the build-mac folder next to this script, so deleting that folder undoes it.
set -euo pipefail
cd "$(dirname "$0")"

MODE="${1:-app}"
WORK="$PWD/build-mac"
LOG="$WORK/log.txt"
CMAKE_VERSION=4.5.2
CMAKE_NAME="cmake-$CMAKE_VERSION-macos10.10-universal"
CMAKE_SHA=76ab4021162ded9a4eb87d6141230b294a6d3fdee536adc0498904a82344bc80

say()  { printf '\n==> %s\n' "$*"; }
stop() { printf '\n%s\n' "$*" >&2; exit 1; }

[ "$(uname -s)" = Darwin ] || stop "This script only works on a Mac."
case "$MODE" in app|xcode) ;; *) stop "Use: bash build-on-mac.sh   or   bash build-on-mac.sh xcode" ;; esac

# --- Apple's tools ------------------------------------------------------------
if ! xcode-select -p >/dev/null 2>&1; then
    xcode-select --install >/dev/null 2>&1 || true
    stop "Your Mac needs Apple's free developer tools. Click Install in the window that opened,
wait for it to finish, then run this again."
fi

if [ "$MODE" = xcode ] && ! xcodebuild -version >/dev/null 2>&1; then
    stop "Xcode isn't ready. Install it from the App Store, open it once, then run:
    sudo xcode-select -s /Applications/Xcode.app
and run this again. To build without Xcode, use: bash build-on-mac.sh"
fi

mkdir -p "$WORK"

# --- CMake --------------------------------------------------------------------
CMAKE="$WORK/$CMAKE_NAME/CMake.app/Contents/bin/cmake"
if [ ! -x "$CMAKE" ]; then
    say "Downloading CMake (90 MB)"
    curl -fL --progress-bar -o "$WORK/cmake.tgz" \
        "https://github.com/Kitware/CMake/releases/download/v$CMAKE_VERSION/$CMAKE_NAME.tar.gz" \
        || stop "The download failed. Check your internet connection and run this again."
    [ "$(shasum -a 256 "$WORK/cmake.tgz" | cut -d' ' -f1)" = "$CMAKE_SHA" ] \
        || stop "The CMake download is damaged. Run this again."
    tar -xzf "$WORK/cmake.tgz" -C "$WORK"
    rm "$WORK/cmake.tgz"
fi

# Aim for macOS 10.15, or the oldest version this Mac's SDK still supports if that is newer.
TARGET=10.15
SDK_INFO="$(xcrun --sdk macosx --show-sdk-path 2>/dev/null)/SDKSettings.json"
OLDEST="$(plutil -extract SupportedTargets.macosx.MinimumDeploymentTarget raw -o - "$SDK_INFO" 2>/dev/null || true)"
case "$OLDEST" in
    10.*|'') ;;
    [1-9]*) TARGET="$OLDEST" ;;
esac
SETTINGS="-DCMAKE_OSX_ARCHITECTURES=$(uname -m) -DCMAKE_OSX_DEPLOYMENT_TARGET=$TARGET"
# Intel Macs from 2013 on can run captured amps about twice as fast.
if [ "$(uname -m)" = x86_64 ] && [ "$(sysctl -n hw.optional.avx2_0 2>/dev/null)" = 1 ]; then
    SETTINGS="$SETTINGS -DSF_AVX2=ON"
fi

# --- Xcode project ------------------------------------------------------------
if [ "$MODE" = xcode ]; then
    say "Creating the Xcode project (downloads JUCE the first time)"
    # shellcheck disable=SC2086
    "$CMAKE" -S . -B "$WORK/xcode" -G Xcode $SETTINGS
    open "$WORK/xcode/StudioForgePro.xcodeproj"
    say "Opened in Xcode. At the top of the window, choose StudioForgePro for 581, or
    StudioForgeAmps_Standalone for 581 Amps. Then press the Run button."
    exit 0
fi

# --- App and DMG --------------------------------------------------------------
failed() {
    printf '\n--- The end of the log ---\n' >&2
    tail -n 40 "$LOG" >&2
    stop "$1 The full log is at: $LOG"
}

say "Preparing (downloads JUCE the first time)"
# shellcheck disable=SC2086
"$CMAKE" -S . -B "$WORK/app" -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release $SETTINGS >"$LOG" 2>&1 \
    || failed "Preparing the build failed."

say "Building 581 and 581 Amps. This can take 10 to 40 minutes, and the Mac will be busy."
"$CMAKE" --build "$WORK/app" --parallel "$(sysctl -n hw.ncpu)" >>"$LOG" 2>&1 \
    || failed "The build failed."

say "Testing"
if "$(dirname "$CMAKE")/ctest" --test-dir "$WORK/app" --output-on-failure --timeout 3000 >>"$LOG" 2>&1; then
    echo "All tests passed."
else
    echo "WARNING: some tests failed. The app is still being packaged. Please report the log: $LOG"
fi

say "Making the DMG"
Installers/macOS/make-dmg.sh "$WORK/app/StudioForgePro_artefacts/Release/581.app" "$PWD/581.dmg" \
    "$WORK/app/StudioForgeAmps_artefacts/Release" >>"$LOG" 2>&1 \
    || failed "Making the DMG failed."

say "Done: $PWD/581.dmg"
open "$PWD/581.dmg"
