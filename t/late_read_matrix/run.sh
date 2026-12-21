#!/bin/bash
# Late-operand-read matrix: an operand that is a variable or an element is
# read when its operator runs (Perl), so it sees what a later operand of
# the same operator assigned. The expected output is Perl's own, from the
# generated twin program. Compared: compiled at -O0 and -O2, the VM with
# and without JIT, with clang when installed; once in a program without
# `try` and once with every statement inside one.
# Usage: t/late_read_matrix/run.sh [WORKDIR]   (needs perl 5.36 or later)
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="${STRADA_ROOT:-$(cd "$HERE/../.." && pwd)}"
W="${1:-$(mktemp -d)}"
mkdir -p "$W"
python3 "$HERE/gen.py" "$W" > "$W/gen.out" || exit 2
perl "$W/twin.pl" > "$W/expected.txt" 2> "$W/perl.err" || { echo "FAIL: the Perl twin does not run"; head -3 "$W/perl.err"; exit 2; }
total=$(wc -l < "$W/expected.txt")
bad=0
check() {   # label, output file
    local d
    d=$(diff "$W/expected.txt" "$2" | grep -c '^>')
    if [ "$d" != 0 ] || ! cmp -s "$W/expected.txt" "$2"; then
        [ "$d" = 0 ] && d=1
        echo "FAIL: $1: $d cases differ from Perl"
        diff "$W/expected.txt" "$2" | grep '^[<>]' | head -6
        bad=$((bad+d))
    fi
}
for p in plain guarded; do
    src="$W/$p.strada"
    if "$ROOT/strada" -O0 -o "$W/${p}_g0" "$src" > "$W/$p.build0" 2>&1; then
        "$W/${p}_g0" > "$W/$p.g0" 2>&1; check "$p gcc -O0" "$W/$p.g0"
    else echo "FAIL: $p does not compile at -O0"; grep -m3 error "$W/$p.build0"; bad=$((bad+1)); fi
    if "$ROOT/strada" -O2 -o "$W/${p}_g2" "$src" > "$W/$p.build2" 2>&1; then
        "$W/${p}_g2" > "$W/$p.g2" 2>&1; check "$p gcc -O2" "$W/$p.g2"
    else echo "FAIL: $p does not compile at -O2"; bad=$((bad+1)); fi
    "$ROOT/interpreter/strada-interp" "$src" > "$W/$p.vm" 2>&1; check "$p VM" "$W/$p.vm"
    "$ROOT/interpreter/strada-interp" --no-jit "$src" > "$W/$p.vmn" 2>&1; check "$p VM --no-jit" "$W/$p.vmn"
    if command -v clang > /dev/null 2>&1; then
        if CC=clang "$ROOT/strada" -O0 -o "$W/${p}_cl" "$src" > "$W/$p.buildcl" 2>&1; then
            "$W/${p}_cl" > "$W/$p.cl" 2>&1; check "$p clang" "$W/$p.cl"
        fi
    fi
done
echo "matrix: $total cases, $bad differ"
[ "$bad" = 0 ]
