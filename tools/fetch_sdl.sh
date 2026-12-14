#!/bin/bash
# Fetches the official universal SDL2 framework (arm64 + x86_64, macOS 11 and later) into build/sdl2/SDL2.framework, for the
# app bundle. The download is checked against a pinned SHA-256 first. Not needed for the everyday `make`, which uses Homebrew's SDL.
set -euo pipefail
cd "$(dirname "$0")/.."

VERSION=2.32.10
SHA256=4a7ac31640d70214e848f994be8a12849c0f97918a7e6c2e27a40036166d1a7f
URL="https://github.com/libsdl-org/SDL/releases/download/release-$VERSION/SDL2-$VERSION.dmg"
DIR=build/sdl2

[ -d "$DIR/SDL2.framework" ] && [ -f "$DIR/version" ] && [ "$(cat "$DIR/version")" = "$VERSION" ] && exit 0
rm -rf "$DIR"; mkdir -p "$DIR"
echo "fetching SDL2 $VERSION"
curl -fsSL -o "$DIR/SDL2.dmg" "$URL"
GOT=$(shasum -a 256 "$DIR/SDL2.dmg" | awk '{print $1}')
[ "$GOT" = "$SHA256" ] || { echo "SDL2.dmg has the wrong checksum ($GOT)" >&2; rm -f "$DIR/SDL2.dmg"; exit 1; }
MOUNT=$(mktemp -d)
hdiutil attach "$DIR/SDL2.dmg" -nobrowse -readonly -mountpoint "$MOUNT" >/dev/null
ditto "$MOUNT/SDL2.framework" "$DIR/SDL2.framework"
hdiutil detach "$MOUNT" >/dev/null
rmdir "$MOUNT" 2>/dev/null || true
rm -f "$DIR/SDL2.dmg"
echo "$VERSION" > "$DIR/version"
