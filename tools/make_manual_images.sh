#!/bin/bash
# Makes the pictures in docs/images for the manual: it runs the program in --shot mode (no window), and tools/bmp2png.py turns each into a PNG at twice the size (whole
# pixels: the type is a bitmap) and crops it where a picture is of one part of the window. Needs build/trak92 (make). Usage: tools/make_manual_images.sh
# The pictures are kept in the repository: the manual's page embeds them, and nothing but this script and the program is needed to make them again.
set -euo pipefail
cd "$(dirname "$0")/.."
BIN=build/trak92
[ -x "$BIN" ] || { echo "run make first" >&2; exit 1; }
OUT=docs/images
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$OUT"

# shot NAME SIZE "FLAGS" [x y w h]   (the crop is in the program's own pixels)
shot() {
    local name=$1 size=$2 flags=$3
    shift 3
    # shellcheck disable=SC2086
    "$BIN" --shot "$TMP/$name.bmp" "$size" $flags >/dev/null 2>&1
    python3 -I tools/bmp2png.py "$TMP/$name.bmp" "$OUT/$name.png" 2 "$@"
    echo "  $OUT/$name.png"
}

shot window            900x520 "audio"
shot window-tall       800x480 "tall"
shot transport         800x420 ""            0 362 800 58
shot track-info        800x420 ""            0 36 142 320
shot track-info-audio  800x420 "arm"         0 36 142 330
shot global-lanes      800x420 ""            140 276 660 94
shot folders           800x420 "folder"
shot markers           800x420 "songmarks"   140 36 660 140
shot punch             800x420 "punch"       0 362 800 58
shot key-edit          800x480 "key"
shot drum-edit         800x480 "drum"
shot list-edit         800x480 "list"
shot inspector         800x480 "inspector"
shot midi-mixer        800x420 "faders"      108 68 240 306
shot master-track      800x480 "master"
shot quantize-menu     800x420 "popup"
shot tool-palette      800x420 "toolmenu"
shot fades             800x420 "audio fades"
shot region-fades      800x420 "audio fadepane"
shot automation        800x420 "audio automation"
shot meter             800x420 "meter"       0 36 142 330
shot progress          640x400 "progress"
shot preferences       640x400 "prefs"
shot shortcuts         800x480 "keys"
shot duck              640x400 "duck"
shot metronome         640x400 "metro"
shot time-signature    640x400 "sig"
shot open-dialog       640x400 "open"
shot part-info         640x400 "partinfo"
