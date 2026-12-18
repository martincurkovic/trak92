#!/bin/bash
# Builds build/Trak92-<version>.dmg from build/Trak92.app (make app first): a compressed disk image with the app, a link to /Applications to drag it onto, and a background with
# an arrow from one to the other (drawn by the program itself: `trak92 --shot ... dmgbg`, in its own type). The window layout is written by dmgbuild (pure Python,
# no Finder needed; tools/dmg_settings.py), installed on first use into build/dmgenv, which needs the network that once. It is not signed or notarised: giving it to
# others needs a Developer ID signature on the app first (see NOTES.md). Usage: make dmg
set -euo pipefail
cd "$(dirname "$0")/.."

APP=build/Trak92.app
VERSION=${VERSION:-$(tools/version.sh)}
[ -d "$APP" ] || { echo "run make app first: $APP is not there" >&2; exit 1; }
OUT="build/Trak92-$VERSION.dmg"

VENV=build/dmgenv
if [ ! -x "$VENV/bin/dmgbuild" ]; then
    echo "installing dmgbuild into $VENV (once)..."
    python3 -m venv "$VENV"
    "$VENV/bin/pip" install -q dmgbuild
fi

# the background, at 1x and 2x, as one hi-DPI TIFF (Finder takes the half that suits the screen), drawn by the binary from
# inside the app: it finds SDL2.framework through the bundle's rpath, which the loose build/universal/trak92 cannot
BIN="$APP/Contents/MacOS/trak92"
[ -x "$BIN" ] || { echo "no program to draw the background with: run make app first" >&2; exit 1; }
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
"$BIN" --shot "$TMP/bg1.bmp" 660x400 dmgbg >/dev/null 2>&1
"$BIN" --shot "$TMP/bg2.bmp" 1320x800 dmgbg >/dev/null 2>&1
for s in 1 2; do
    python3 -I tools/bmp2png.py "$TMP/bg$s.bmp" "$TMP/bg$s.png" 1
    sips -s format tiff -s dpiWidth $((72 * s)) -s dpiHeight $((72 * s)) "$TMP/bg$s.png" --out "$TMP/bg$s.tiff" >/dev/null
done
tiffutil -cathidpicheck "$TMP/bg1.tiff" "$TMP/bg2.tiff" -out build/dmg-background.tiff

rm -f "$OUT"
"$VENV/bin/dmgbuild" -s tools/dmg_settings.py -D app="$APP" -D background=build/dmg-background.tiff -D icon="$APP/Contents/Resources/AppIcon.icns" "Trak92 $VERSION" "$OUT" >/dev/null
hdiutil verify -quiet "$OUT"
echo "built $OUT ($(du -h "$OUT" | cut -f1))"
