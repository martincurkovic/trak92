#!/bin/bash
# Builds build/Miditrak.app from build/miditrak: a bundle you can double-click, with SDL inside it so it does not depend on
# Homebrew at run time. Usage: tools/make_app.sh   (or: make app)
#
# What it does: copies the binary and the SDL libraries it needs into the bundle, points the binary at them, writes Info.plist,
# makes an icon (tools/icon.png if there is one, else a temporary one drawn by tools/gen_icon.py), and signs it ad hoc, which
# is enough to run it on this Mac. Giving it to others needs a Developer ID signature and notarisation (see NOTES.md).
set -euo pipefail
cd "$(dirname "$0")/.."

BIN=build/miditrak
APP=build/Miditrak.app
VERSION=${VERSION:-0.1.0}
BUILD=$(git describe --always --dirty 2>/dev/null || echo dev)
[ -x "$BIN" ] || { echo "build $BIN first (make)" >&2; exit 1; }

# The SDL2 library the binary was linked against. Under Homebrew that is sdl2-compat, which loads SDL3 itself at run time, from
# libSDL3.dylib next to it, so both go in Frameworks.
SDL2=$(otool -L "$BIN" | awk '/libSDL2.*dylib/ {print $1; exit}')
[ -n "$SDL2" ] && [ -f "$SDL2" ] || { echo "cannot find the SDL2 library $BIN uses" >&2; exit 1; }
SDL2_NAME=$(basename "$SDL2")
SDL3=""
if strings "$SDL2" | grep -q 'libSDL3.dylib'; then
    for d in "$(brew --prefix sdl3 2>/dev/null)/lib" /opt/homebrew/lib /usr/local/lib; do
        [ -f "$d/libSDL3.0.dylib" ] && { SDL3="$d/libSDL3.0.dylib"; break; }
    done
    [ -n "$SDL3" ] || { echo "sdl2-compat needs SDL3, which was not found (brew install sdl3)" >&2; exit 1; }
fi

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Frameworks" "$APP/Contents/Resources"
cp "$BIN" "$APP/Contents/MacOS/miditrak"
cp "$SDL2" "$APP/Contents/Frameworks/$SDL2_NAME"
chmod u+w "$APP/Contents/Frameworks/$SDL2_NAME"
[ -n "$SDL3" ] && { cp "$SDL3" "$APP/Contents/Frameworks/libSDL3.dylib"; chmod u+w "$APP/Contents/Frameworks/libSDL3.dylib"; }

# Point the binary (and the libraries) at the copies inside the bundle.
install_name_tool -change "$SDL2" "@executable_path/../Frameworks/$SDL2_NAME" "$APP/Contents/MacOS/miditrak"
install_name_tool -id "@rpath/$SDL2_NAME" "$APP/Contents/Frameworks/$SDL2_NAME"
[ -n "$SDL3" ] && install_name_tool -id "@rpath/libSDL3.dylib" "$APP/Contents/Frameworks/libSDL3.dylib"

# The icon: a real one if tools/icon.png exists (1024x1024), else the temporary one.
ICONSET=build/AppIcon.iconset
rm -rf "$ICONSET"; mkdir -p "$ICONSET"
if [ -f tools/icon.png ]; then cp tools/icon.png build/icon.png; else python3 -I tools/gen_icon.py build/icon.png; fi
for s in 16 32 128 256 512; do
    sips -z $s $s build/icon.png --out "$ICONSET/icon_${s}x${s}.png" >/dev/null
    sips -z $((s * 2)) $((s * 2)) build/icon.png --out "$ICONSET/icon_${s}x${s}@2x.png" >/dev/null
done
iconutil -c icns "$ICONSET" -o "$APP/Contents/Resources/AppIcon.icns"

cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key><string>Miditrak</string>
    <key>CFBundleDisplayName</key><string>Miditrak</string>
    <key>CFBundleIdentifier</key><string>org.miditrak.Miditrak</string>
    <key>CFBundleExecutable</key><string>miditrak</string>
    <key>CFBundleIconFile</key><string>AppIcon</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleShortVersionString</key><string>$VERSION</string>
    <key>CFBundleVersion</key><string>$BUILD</string>
    <key>LSMinimumSystemVersion</key><string>11.0</string>
    <key>NSHighResolutionCapable</key><true/>
    <key>LSApplicationCategoryType</key><string>public.app-category.music</string>
    <key>CFBundleDocumentTypes</key>
    <array>
        <dict>
            <key>CFBundleTypeName</key><string>Miditrak Song</string>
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

# Ad hoc signature: libraries first, then the app. (install_name_tool broke the originals' signatures.)
for f in "$APP"/Contents/Frameworks/*.dylib; do codesign --force --sign - "$f"; done
codesign --force --sign - "$APP"
codesign --verify --deep --strict "$APP"
echo "built $APP ($VERSION, $BUILD)"
echo "  open $APP"
