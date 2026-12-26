#!/bin/bash
#
# lib/XLSX.strada against openpyxl and xlsxwriter, in both directions, and a
# sheet of 100,000 rows. Skips when Python or one of the modules is missing.
# PYTHON=/path/to/python3 chooses the interpreter that has them.
#
# Exits non-zero on any failure.

set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
PY="${PYTHON:-python3}"
if ! "$PY" -c 'import openpyxl, xlsxwriter' 2>/dev/null; then
    echo "skip - $PY has no openpyxl and xlsxwriter"
    exit 0
fi
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT
FAIL=0
check() { if [ "$1" = 0 ]; then echo "ok - $2"; else echo "not ok - $2"; FAIL=1; fi; }

for p in write read big; do
    "$REPO/strada" -O0 -o "$W/$p" "$HERE/$p.strada" 2>"$W/err" || { cat "$W/err"; echo "not ok - compile $p"; exit 1; }
done
INTERP="$REPO/interpreter/strada-interp"
[ -x "$INTERP" ] || INTERP=""

for i in 1 2 3 4; do
    d1904=0; year=1900
    [ $i = 4 ] && d1904=1 && year=1904
    "$PY" "$HERE/gen.py" $i $year > "$W/list"
    "$W/write" "$W/list" "$W/a.xlsx" $d1904
    "$PY" "$HERE/check_written.py" "$W/list" "$W/a.xlsx"; check $? "random cells $i: openpyxl reads what was written"
    "$W/read" "$W/a.xlsx" | "$PY" "$HERE/check_read.py" "$W/list"; check $? "random cells $i: read back"
done
if [ -n "$INTERP" ]; then
    (cd "$REPO" && "$INTERP" "$HERE/write.strada" "$W/list" "$W/b.xlsx" 1); cmp "$W/a.xlsx" "$W/b.xlsx"; check $? "the VM writes the same bytes"
fi

"$PY" "$HERE/make.py" "$W"; check $? "files by xlsxwriter and openpyxl"
for n in x1 x2 x3 x4; do
    "$PY" -W ignore "$HERE/expect.py" "$W/$n.xlsx" > "$W/$n.e"
    "$W/read" "$W/$n.xlsx" > "$W/$n.g"
    extra=""; [ $n = x3 ] && extra=1904
    "$PY" "$HERE/compare.py" "$W/$n.e" "$W/$n.g" $extra; check $? "$n read as openpyxl does"
    if [ -n "$INTERP" ]; then
        (cd "$REPO" && "$INTERP" "$HERE/read.strada" "$W/$n.xlsx") | cmp - "$W/$n.g"; check $? "$n in the VM"
    fi
done

"$W/big" "$W/big.xlsx" | tee "$W/big.out"; grep -q '^100000 1849981500$' "$W/big.out"; check $? "100000 rows"
exit $FAIL
