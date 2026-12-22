#!/bin/bash
# Builds build/Trak92.app on older macOS (10.9-10.12), where the official universal
# SDL2 framework does not run and clang cannot build for arm64: the native
# build/trak92 linked against the installed SDL2 dylib (for example MacPorts') and
# that dylib copied into the bundle. Usage: make app   (it builds the program and
# manual first; this script only assembles the bundle).
set -euo pipefail
cd "$(dirname "$0")/.."

BIN=build/trak92
APP=build/Trak92.app
VERSION=${VERSION:-$(tools/version.sh)}
BUILD=$(git describe --always --dirty 2>/dev/null || echo dev)
[ -x "$BIN" ] || { echo "run make first: $BIN is not there" >&2; exit 1; }

SDL=$(otool -L "$BIN" | awk '/libSDL2.*\.dylib/ { print $1; exit }')
[ -n "$SDL" ] && [ -f "$SDL" ] || { echo "$BIN is not linked against an SDL2 dylib" >&2; exit 1; }
SDL_BASE=${SDL##*/}

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Frameworks" "$APP/Contents/Resources"
cp "$BIN" "$APP/Contents/MacOS/trak92"
cp "$SDL" "$APP/Contents/Frameworks/$SDL_BASE"
install_name_tool -change "$SDL" "@executable_path/../Frameworks/$SDL_BASE" "$APP/Contents/MacOS/trak92"
install_name_tool -id "@executable_path/../Frameworks/$SDL_BASE" "$APP/Contents/Frameworks/$SDL_BASE"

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
    <key>LSMinimumSystemVersion</key><string>10.9</string>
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

# Ad hoc signature when this system's codesign supports it (an app built locally runs without it).
if codesign --force --sign - "$APP/Contents/Frameworks/$SDL_BASE" >/dev/null 2>&1 &&
   codesign --force --sign - "$APP" >/dev/null 2>&1; then
    codesign --verify "$APP" >/dev/null 2>&1 || true
fi

echo "built $APP ($VERSION, $BUILD)"
echo "  SDL: $SDL_BASE (bundled)"
echo "  open $APP"
