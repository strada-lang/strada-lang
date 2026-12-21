#!/bin/bash
# Operand-order matrix: every form must log its operands in the same order
# compiled with gcc at -O0 and -O2 (gcc runs C call arguments right to
# left, so a site that leaves the order to C shows up here) and in the VM
# with and without JIT. With clang on PATH the -O0 build is repeated with
# it. Usage: t/operand_order_matrix/run.sh [WORKDIR]
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="${STRADA_ROOT:-$(cd "$HERE/../.." && pwd)}"
W="${1:-$(mktemp -d)}"
mkdir -p "$W"
python3 "$HERE/gen.py" "$W" || exit 2
bad=0
total=0
for p in plain guarded typed; do
    src="$W/$p.strada"
    "$ROOT/strada" -O0 -o "$W/${p}_g0" "$src" > "$W/$p.build0" 2>&1 || { echo "FAIL: $p does not compile at -O0"; grep -m3 error "$W/$p.build0"; bad=$((bad+1)); continue; }
    "$ROOT/strada" -O2 -o "$W/${p}_g2" "$src" > "$W/$p.build2" 2>&1 || { echo "FAIL: $p does not compile at -O2"; bad=$((bad+1)); continue; }
    "$W/${p}_g0" > "$W/$p.g0" 2>&1
    "$W/${p}_g2" > "$W/$p.g2" 2>&1
    "$ROOT/interpreter/strada-interp" "$src" > "$W/$p.vm" 2>&1
    "$ROOT/interpreter/strada-interp" --no-jit "$src" > "$W/$p.vmn" 2>&1
    runs="$W/$p.g0 $W/$p.g2 $W/$p.vm $W/$p.vmn"
    if command -v clang > /dev/null 2>&1; then
        if CC=clang "$ROOT/strada" -O0 -o "$W/${p}_cl" "$src" > "$W/$p.buildcl" 2>&1; then
            "$W/${p}_cl" > "$W/$p.cl" 2>&1
            runs="$runs $W/$p.cl"
        fi
    fi
    n=$(wc -l < "$W/$p.g0")
    total=$((total+n))
    # addresses printed by a few forms differ per run: compare the logs only
    for r in $runs; do sed -e 's/ = .*$//' "$r" > "$r.log"; done
    first="$W/$p.g0.log"
    for r in $runs; do
        if ! cmp -s "$first" "$r.log"; then
            d=$(diff "$first" "$r.log" | grep -c '^<')
            echo "FAIL: $p: $d forms differ between $(basename $first) and $(basename $r.log)"
            diff "$first" "$r.log" | head -6
            bad=$((bad+d))
        fi
    done
done
echo "matrix: $total forms, $bad differ"
[ "$bad" = 0 ]
