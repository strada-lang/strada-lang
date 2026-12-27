#!/bin/bash
# A && LIST, A || LIST, A // LIST in list positions: 3867 generated cases,
# compiled and in the VM against expected.txt (Perl 5.38's output; the few
# known differences are listed in known.txt). --update rewrites both from perl.
# Usage: t/logic_list_test/run.sh [--update]
cd "$(dirname "$0")/../.." || exit 1
D=t/logic_list_test
W=$(mktemp -d) || exit 1
trap 'rm -r "$W"' EXIT
python3 $D/gen.py "$W" >/dev/null || exit 1
norm() { sed 's/ sub (/ func () (/; s/(0x[0-9a-f]*)//g'; }
if [ "$1" = "--update" ]; then
    perl "$W/m.pl" 2>/dev/null | norm > $D/expected.txt
fi
./strada -O0 -o "$W/m" "$W/m.strada" >"$W/log" 2>&1 || { echo "FAIL: compile"; head -5 "$W/log"; exit 1; }
"$W/m" 2>&1 | norm > "$W/c" &
interpreter/strada-interp "$W/m.strada" 2>&1 | norm > "$W/v" &
wait
diff $D/expected.txt "$W/c" | grep '^>' > "$W/kc"
if [ "$1" = "--update" ]; then cp "$W/kc" $D/known.txt; echo "known differences: $(wc -l < $D/known.txt)"; fi
rc=0
cmp -s "$W/kc" $D/known.txt && echo "PASS: compiled" || { echo "FAIL: compiled"; diff "$W/kc" $D/known.txt | head -10; rc=1; }
cmp -s "$W/c" "$W/v" && echo "PASS: VM equals compiled" || { echo "FAIL: VM"; diff "$W/c" "$W/v" | head -10; rc=1; }
exit $rc
