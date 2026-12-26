#!/bin/bash
#
# Files written by lib/PDF.strada, read by other programs: pdftotext, pdffonts,
# pdftoppm and pdfinfo (poppler), qpdf, and python3 for the comparing.
# Skips when pdftotext, pdftoppm or python3 is missing; qpdf is used when it is
# there. FONT=/path/to/font.ttf chooses the TrueType font.
#
# Exits non-zero on any failure.

set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
for t in pdftotext pdftoppm pdffonts python3; do
    command -v $t >/dev/null 2>&1 || { echo "skip - no $t"; exit 0; }
done
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT
FAIL=0
check() { if [ "$1" = 0 ]; then echo "ok - $2"; else echo "not ok - $2"; FAIL=1; fi; }
valid() {
    command -v qpdf >/dev/null 2>&1 || return 0
    qpdf --check "$1" > "$W/qpdf" 2>&1 || { cat "$W/qpdf"; check 1 "qpdf --check $2"; return; }
    check 0 "qpdf --check $2"
}

for p in widths unicode images layout; do
    "$REPO/strada" -O0 -o "$W/$p" "$HERE/$p.strada" 2>"$W/err" || { cat "$W/err"; echo "not ok - compile $p"; exit 1; }
done
INTERP="$REPO/interpreter/strada-interp"

"$W/widths" "$W/w.pdf" > "$W/w.txt"
valid "$W/w.pdf" "the standard fonts"
pdftotext -bbox "$W/w.pdf" - | python3 "$HERE/widths.py" "$W/w.txt"; check $? "widths and texts of the standard fonts"

mkdir "$W/i"
python3 "$HERE/images.py" make "$W/i"
"$W/images" "$W/i.pdf" "$W"/i/*.png
valid "$W/i.pdf" "PNG pictures"
pdftoppm -r 432 "$W/i.pdf" "$W/i/page"
python3 "$HERE/images.py" check "$W/i"; check $? "PNG pictures look as they should"
if [ -x "$INTERP" ]; then
    (cd "$REPO" && "$INTERP" "$HERE/images.strada" "$W/i2.pdf" "$W"/i/*.png); cmp "$W/i.pdf" "$W/i2.pdf"; check $? "the VM writes the same file"
fi

FONT="${FONT:-}"
if [ -z "$FONT" ]; then
    for f in /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf /usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf /usr/share/fonts/dejavu/DejaVuSans.ttf; do
        [ -f "$f" ] && { FONT="$f"; break; }
    done
fi
if [ -z "$FONT" ]; then
    echo "skip - no TrueType font found (give one with FONT=)"
    exit $FAIL
fi
"$W/unicode" "$FONT" "$W/u.pdf" "$W/u.txt"
valid "$W/u.pdf" "a TrueType font"
pdftotext -raw "$W/u.pdf" - | python3 "$HERE/unicode.py" "$W/u.txt"; check $? "text in a TrueType font is copied as it was written"
pdffonts "$W/u.pdf" | tail -1 | grep -q ' yes yes yes '; check $? "the font is embedded, a subset and has a Unicode map"

"$W/layout" "$W/l.pdf" "$FONT" "$W/i/p060.png" 2000
valid "$W/l.pdf" "text, drawing and tables"
pdftotext -layout "$W/l.pdf" - | python3 "$HERE/layout.py" 2000; check $? "tables and paragraphs over pages"
exit $FAIL
