#!/bin/bash
# Prints build/Miditrak-Manual.html (make manual) to build/Miditrak-Manual.pdf with whichever Chromium-based browser is installed
# (Chrome, Brave, Edge, Chromium). Nothing else here can lay out a page, and the PDF is optional: the HTML is the manual that the
# program opens. Usage: make manual-pdf
set -euo pipefail
cd "$(dirname "$0")/.."
HTML=build/Miditrak-Manual.html
PDF=build/Miditrak-Manual.pdf
[ -f "$HTML" ] || { echo "run make manual first" >&2; exit 1; }
BROWSER=""
for b in "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" "/Applications/Brave Browser.app/Contents/MacOS/Brave Browser" \
         "/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge" "/Applications/Chromium.app/Contents/MacOS/Chromium"; do
    [ -x "$b" ] && { BROWSER=$b; break; }
done
if [ -z "$BROWSER" ]; then
    for c in google-chrome chromium chromium-browser brave-browser microsoft-edge; do
        command -v "$c" >/dev/null 2>&1 && { BROWSER=$(command -v "$c"); break; }
    done
fi
[ -n "$BROWSER" ] || { echo "no Chrome, Brave, Edge or Chromium found: open $HTML in a browser and print it to PDF instead" >&2; exit 1; }
rm -f "$PDF"
"$BROWSER" --headless=new --disable-gpu --no-pdf-header-footer --print-to-pdf="$PDF" "file://$PWD/$HTML" >/dev/null 2>&1 || true
[ -s "$PDF" ] || { echo "$BROWSER did not make $PDF" >&2; exit 1; }
echo "built $PDF"
