#!/bin/bash
# Operand-order matrix: every form must log its operands in the same order
# compiled with gcc at -O0 and -O2 (gcc runs C call arguments right to
# left, so a site that leaves the order to C shows up here) and in the VM
# with and without JIT. With clang on PATH the -O0 build is repeated with
# it. The typed forms are spread over several programs (MATRIX_PARTS);
# MATRIX_JOBS programs are built and run at a time.
# Usage: t/operand_order_matrix/run.sh [WORKDIR]
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="${STRADA_ROOT:-$(cd "$HERE/../.." && pwd)}"
W="${1:-$(mktemp -d)}"     # one made here is removed after a pass
JOBS="${MATRIX_JOBS:-$(nproc 2>/dev/null || echo 2)}"
PARTS="${MATRIX_PARTS:-12}"
mkdir -p "$W"
python3 "$HERE/gen.py" "$W" "$PARTS" || exit 2
variants="g2 g0 vm vmn"
if command -v clang > /dev/null 2>&1; then variants="$variants cl"; fi
. "$HERE/../matrix_jobs.sh"
programs="guarded plain"
for ((n = 1; n <= PARTS; n++)); do programs="$programs typed_$n"; done
for v in $variants; do for p in $programs; do echo "$p $v"; done; done | matrix_jobs "$JOBS"
bad=0
total=0
for p in $programs; do
    for v in $variants; do
        [ -f "$W/$p.$v.nobuild" ] || continue
        [ "$v" = cl ] && continue       # clang is an extra
        echo "FAIL: $p does not compile ($v)"; grep -m3 error "$W/$p.$v.build"; bad=$((bad+1))
        continue 2
    done
    want=$(cat "$W/$p.count")
    n=$(wc -l < "$W/$p.g0")
    total=$((total+n))
    # all of them stopping at the same form would agree with each other
    [ "$n" = "$want" ] || { echo "FAIL: $p printed $n of $want forms"; bad=$((bad+1)); }
    # addresses printed by a few forms differ per run: compare the logs only
    sed -e 's/ = .*$//' "$W/$p.g0" > "$W/$p.g0.log"
    for v in $variants; do
        [ "$v" != g0 ] && [ -f "$W/$p.$v" ] || continue
        sed -e 's/ = .*$//' "$W/$p.$v" > "$W/$p.$v.log"
        if ! cmp -s "$W/$p.g0.log" "$W/$p.$v.log"; then
            d=$(diff "$W/$p.g0.log" "$W/$p.$v.log" | grep -c '^[<>]')
            [ "$d" = 0 ] && d=1
            echo "FAIL: $p: $d lines differ between $p.g0.log and $p.$v.log"
            diff "$W/$p.g0.log" "$W/$p.$v.log" | head -6
            bad=$((bad+d))
        fi
    done
done
echo "matrix: $total forms, $bad differ"
[ "$bad" = 0 ] || { echo "matrix: output kept in $W"; exit 1; }
[ -n "${1:-}" ] || rm -rf "$W"
