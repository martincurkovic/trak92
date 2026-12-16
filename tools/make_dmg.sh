#!/bin/bash
# Builds build/Trak92-<version>.dmg from build/Trak92.app (make app first): a compressed disk image holding the app and a link to /Applications, to drag it
# onto. It is not signed or notarised: giving it to others needs a Developer ID signature on the app first (see NOTES.md). Usage: make dmg
set -euo pipefail
cd "$(dirname "$0")/.."

APP=build/Trak92.app
VERSION=${VERSION:-$(sed -n 's/^#define TRAK92_VERSION "\(.*\)".*/\1/p' src/app.h)}
[ -d "$APP" ] || { echo "run make app first: $APP is not there" >&2; exit 1; }
STAGE=build/dmg-stage
OUT="build/Trak92-$VERSION.dmg"
rm -rf "$STAGE" "$OUT"
mkdir -p "$STAGE"
ditto "$APP" "$STAGE/Trak92.app"
ln -s /Applications "$STAGE/Applications"
hdiutil create -quiet -volname "Trak92 $VERSION" -srcfolder "$STAGE" -fs HFS+ -format UDZO -ov "$OUT"
rm -rf "$STAGE"
hdiutil verify -quiet "$OUT"
echo "built $OUT ($(du -h "$OUT" | cut -f1))"
