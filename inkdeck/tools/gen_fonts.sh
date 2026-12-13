#!/usr/bin/env bash
# Regenerates inkdeck/lib/InkDeck/src/fonts/*.h from IBM Plex Mono (SIL OFL 1.1, see
# inkdeck/licenses/OFL-IBMPlexMono.txt). The headers are committed; run this
# only to change sizes or weights. Needs python3 + pillow.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
GEN="$ROOT/freeink-sdk/libs/ui/FreeInkUI/tools/gen_font.py"
OUT="$HERE/../lib/InkDeck/src/fonts"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

curl -sSL -o "$WORK/plex.zip" \
  "https://github.com/IBM/plex/releases/download/%40ibm%2Fplex-mono%401.1.0/ibm-plex-mono.zip"
unzip -q "$WORK/plex.zip" 'ibm-plex-mono/fonts/complete/ttf/*' -d "$WORK"
TTF="$WORK/ibm-plex-mono/fonts/complete/ttf"

gen() {  # gen <weight> <size> <name> <first> <last>
  # BASIC layout: raqm refuses the C1 control codepoints inside 0x20..0xFF.
  python3 -I -c 'import runpy, sys
from PIL import ImageFont
_tt = ImageFont.truetype
ImageFont.truetype = lambda f, s: _tt(f, s, layout_engine=ImageFont.Layout.BASIC)
sys.argv = sys.argv[1:]
runpy.run_path(sys.argv[0], run_name="__main__")' "$GEN" --ttf "$TTF/IBMPlexMono-$1.ttf" --size "$2" --name "$3" \
    --first "$4" --last "$5" --out "$OUT/$3Font.h"
  # gen_font.py echoes each glyph as a comment; drop them so control and
  # non-ASCII codepoints never land in the source, and the temp path with them.
  python3 -I - "$OUT/$3Font.h" <<'PY'
import re, sys
p = sys.argv[1]
s = open(p, encoding="utf-8").read()
s = re.sub(r"\},  // .*\n", "},\n", s)
s = s.replace("// Confirm the source font's license permits embedding rasterized bitmaps.",
              "// SIL OFL 1.1: see inkdeck/licenses/OFL-IBMPlexMono.txt.")
s = re.sub(r"// Source: .*/(IBMPlexMono-[A-Za-z]+\.ttf)", r"// Source: \1 (IBM Plex Mono, SIL OFL 1.1)", s)
open(p, "w", encoding="utf-8").write(s)
PY
}

# Editor text: printable ASCII plus Latin-1 so existing notes with accents render.
gen Regular 20 InkText20 0x20 0xFF
gen SemiBold 20 InkTextBold20 0x20 0xFF
# Interface chrome.
gen Regular 16 InkUi16 0x20 0x7E
gen Medium 22 InkUi22 0x20 0x7E
gen SemiBold 34 InkTitle34 0x20 0x7E
# Timer digits ('0'..':').
gen Light 132 InkDigits132 0x30 0x3A
