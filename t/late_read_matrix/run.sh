#!/bin/bash
# Late-operand-read matrix: an operand that is a variable or an element is
# read when its operator runs (Perl), so it sees what a later operand of
# the same operator assigned. The expected output is Perl's own, from the
# generated twin program. Compared: compiled at -O0 and -O2, the VM with
# and without JIT, with clang when installed; once in a program without
# `try` and once with every statement inside one. The cases are spread over
# several programs (MATRIX_PARTS) that are built and run MATRIX_JOBS at a time.
# Usage: t/late_read_matrix/run.sh [WORKDIR]   (needs perl 5.36 or later)
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="${STRADA_ROOT:-$(cd "$HERE/../.." && pwd)}"
W="${1:-$(mktemp -d)}"     # one made here is removed after a pass
JOBS="${MATRIX_JOBS:-$(nproc 2>/dev/null || echo 2)}"
PARTS="${MATRIX_PARTS:-8}"
mkdir -p "$W"
python3 "$HERE/gen.py" "$W" "$PARTS" > "$W/gen.out" || exit 2
perl "$W/twin.pl" > "$W/expected.txt" 2> "$W/perl.err" || { echo "FAIL: the Perl twin does not run"; head -3 "$W/perl.err"; exit 2; }
total=$(wc -l < "$W/expected.txt")
variants="g2 g0 vm vmn"
if command -v clang > /dev/null 2>&1; then variants="$variants cl"; fi
. "$HERE/../matrix_jobs.sh"
for v in $variants; do for p in guarded plain; do for ((n = 1; n <= PARTS; n++)); do echo "${p}_$n $v"; done; done; done |
    matrix_jobs "$JOBS"
bad=0
check() {   # label, program, variant: its parts one after the other against Perl
    local d n out="$W/$2.$3"
    : > "$out"
    for ((n = 1; n <= PARTS; n++)); do
        if [ -f "$W/$2_$n.$3.nobuild" ]; then
            [ "$3" = cl ] && return     # clang is an extra
            echo "FAIL: $1: part $n does not compile"; grep -m3 error "$W/$2_$n.$3.build"; bad=$((bad+1))
            return
        fi
        cat "$W/$2_$n.$3" >> "$out"
    done
    d=$(diff "$W/expected.txt" "$out" | grep -c '^>')
    if [ "$d" != 0 ] || ! cmp -s "$W/expected.txt" "$out"; then
        [ "$d" = 0 ] && d=1
        echo "FAIL: $1: $d cases differ from Perl"
        diff "$W/expected.txt" "$out" | grep '^[<>]' | head -6
        bad=$((bad+d))
    fi
}
for p in plain guarded; do
    check "$p gcc -O0" $p g0
    check "$p gcc -O2" $p g2
    check "$p VM" $p vm
    check "$p VM --no-jit" $p vmn
    case " $variants " in *" cl "*) check "$p clang" $p cl ;; esac
done
echo "matrix: $total cases, $bad differ"
[ "$bad" = 0 ] || { echo "matrix: output kept in $W"; exit 1; }
[ -n "${1:-}" ] || rm -rf "$W"
