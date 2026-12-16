#!/bin/bash
# Builds build/Trak92.app from the universal binary (build/universal/trak92, arm64 + x86_64, macOS 11 and later) and the
# official SDL2 framework (build/sdl2, from tools/fetch_sdl.sh): a bundle you can double-click, with SDL inside it so it does not
# depend on Homebrew at run time. Usage: make app   (it builds the binary and fetches SDL first; this script only assembles)
#
# What it does: copies the binary and the SDL framework into the bundle, writes Info.plist, makes an icon (tools/icon.png if there
# is one, else a temporary one drawn by tools/gen_icon.py), and signs it ad hoc, which is enough to run it on this Mac. Giving it to
# others needs a Developer ID signature and notarisation (see NOTES.md).
set -euo pipefail
cd "$(dirname "$0")/.."

BIN=build/universal/trak92
FW=build/sdl2/SDL2.framework
APP=build/Trak92.app
VERSION=${VERSION:-$(sed -n 's/^#define TRAK92_VERSION "\(.*\)".*/\1/p' src/app.h)}
BUILD=$(git describe --always --dirty 2>/dev/null || echo dev)
[ -x "$BIN" ] && [ -d "$FW" ] || { echo "run make app, which builds $BIN and fetches $FW first" >&2; exit 1; }
otool -L "$BIN" | grep -q '@rpath/SDL2.framework/Versions/A/SDL2' || { echo "$BIN was not linked against the SDL2 framework" >&2; exit 1; }

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Frameworks" "$APP/Contents/Resources"
cp "$BIN" "$APP/Contents/MacOS/trak92"
ditto "$FW" "$APP/Contents/Frameworks/SDL2.framework"     # the binary finds it through its rpath, @executable_path/../Frameworks

# The icon: a real one if tools/icon.png exists (1024x1024), else the temporary one.
ICONSET=build/AppIcon.iconset
rm -rf "$ICONSET"; mkdir -p "$ICONSET"
if [ -f tools/icon.png ]; then cp tools/icon.png build/icon.png; else python3 -I tools/gen_icon.py build/icon.png; fi
for s in 16 32 128 256 512; do
    sips -z $s $s build/icon.png --out "$ICONSET/icon_${s}x${s}.png" >/dev/null
    sips -z $((s * 2)) $((s * 2)) build/icon.png --out "$ICONSET/icon_${s}x${s}@2x.png" >/dev/null
done
iconutil -c icns "$ICONSET" -o "$APP/Contents/Resources/AppIcon.icns"

# The user manual (make manual), which Help > User Manual in the diamond menu opens; the PDF too if make manual-pdf made one.
[ -f build/Trak92-Manual.html ] || { echo "run make manual first (make app does)" >&2; exit 1; }
cp build/Trak92-Manual.html "$APP/Contents/Resources/"
[ -f build/Trak92-Manual.pdf ] && cp build/Trak92-Manual.pdf "$APP/Contents/Resources/" || true

cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key><string>Trak92</string>
    <key>CFBundleDisplayName</key><string>Trak92</string>
    <key>CFBundleIdentifier</key><string>org.trak92.Trak92</string>
    <key>NSMicrophoneUsageDescription</key><string>Trak92 listens to your audio interface so that you can hear the audio inputs through its audio tracks (and, later, record them).</string>
    <key>CFBundleExecutable</key><string>trak92</string>
    <key>CFBundleIconFile</key><string>AppIcon</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleShortVersionString</key><string>$VERSION</string>
    <key>CFBundleVersion</key><string>$BUILD</string>
    <key>LSMinimumSystemVersion</key><string>10.13</string>
    <key>NSHighResolutionCapable</key><true/>
    <key>LSApplicationCategoryType</key><string>public.app-category.music</string>
    <key>CFBundleDocumentTypes</key>
    <array>
        <dict>
            <key>CFBundleTypeName</key><string>Trak92 Song</string>
            <key>CFBundleTypeExtensions</key><array><string>mtk</string></array>
            <key>CFBundleTypeRole</key><string>Editor</string>
        </dict>
        <dict>
            <key>CFBundleTypeName</key><string>MIDI File</string>
            <key>CFBundleTypeExtensions</key><array><string>mid</string><string>midi</string></array>
            <key>CFBundleTypeRole</key><string>Editor</string>
        </dict>
    </array>
</dict>
</plist>
PLIST

# Ad hoc signature, the framework first.
codesign --force --sign - "$APP/Contents/Frameworks/SDL2.framework"
codesign --force --sign - "$APP"
codesign --verify --deep --strict "$APP"
echo "built $APP ($VERSION, $BUILD)"
echo "  archs: $(lipo -archs "$APP/Contents/MacOS/trak92")   minimum macOS: Intel $(otool -arch x86_64 -l "$APP/Contents/MacOS/trak92" | awk '/LC_VERSION_MIN_MACOSX/ {f=1} f && /version/ {print $2; exit}'), Apple Silicon $(vtool -arch arm64 -show-build "$APP/Contents/MacOS/trak92" | awk '/minos/ {print $2; exit}')"
echo "  open $APP"
