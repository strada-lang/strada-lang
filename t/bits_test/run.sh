#!/bin/bash
#
# Bit operators and % on values of 64 unsigned bits (2026-12-27).
#
# & | ^ ~ << >> gave signed results for every operand. They follow Perl for
# values without a declared type, and stay signed between `int` operands
# (the rows made with `use integer` in the Perl program). gen.py writes the
# Strada program and its Perl twin; expected.txt is Perl 5.38's output. The
# program must print the same compiled, in the VM, and without the JIT.
#
#   t/bits_test/run.sh            compare with expected.txt
#   t/bits_test/run.sh --perl     also regenerate expected.txt with perl
#
# Exits non-zero on any failure.
set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
STRADA="$REPO_DIR/strada"
INTERP="$REPO_DIR/interpreter/strada-interp"
[ -x "$STRADA" ] || { echo "Build strada first (run 'make' in $REPO_DIR)" >&2; exit 2; }
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
export TMPDIR="$WORK"
fail() { echo "FAIL: $*"; exit 1; }
python3 "$SCRIPT_DIR/gen.py" "$WORK" || fail "generator"
if [ "${1:-}" = "--perl" ]; then
    perl "$WORK/bits.pl" > "$SCRIPT_DIR/expected.txt" 2> "$WORK/perl.err" || fail "perl: $(head -3 "$WORK/perl.err")"
    echo "expected.txt regenerated ($(wc -l < "$SCRIPT_DIR/expected.txt") lines)"
fi
[ -f "$SCRIPT_DIR/expected.txt" ] || fail "no expected.txt (run with --perl)"
# first differing row, for the message
firstdiff() { diff "$SCRIPT_DIR/expected.txt" "$1" | grep '^<' | head -1 | cut -c3-40; }

"$STRADA" -O0 -o "$WORK/cmp" "$WORK/bits.strada" > "$WORK/build.log" 2>&1 || fail "compile: $(tail -3 "$WORK/build.log")"
grep -q "warning" "$WORK/build.log" && fail "C compiler warning: $(grep -m1 warning "$WORK/build.log")"
"$WORK/cmp" > "$WORK/c.out" 2>&1
cmp -s "$SCRIPT_DIR/expected.txt" "$WORK/c.out" || fail "compiled output differs from Perl at: $(firstdiff "$WORK/c.out")"
echo "PASS compiled"
"$STRADA" -O2 -o "$WORK/cmp2" "$WORK/bits.strada" > "$WORK/build2.log" 2>&1 || fail "compile -O2: $(tail -3 "$WORK/build2.log")"
"$WORK/cmp2" > "$WORK/c2.out" 2>&1
cmp -s "$SCRIPT_DIR/expected.txt" "$WORK/c2.out" || fail "compiled -O2 output differs from Perl at: $(firstdiff "$WORK/c2.out")"
echo "PASS compiled -O2"
if [ -x "$INTERP" ]; then
    "$INTERP" "$WORK/bits.strada" > "$WORK/vm.out" 2>&1
    cmp -s "$SCRIPT_DIR/expected.txt" "$WORK/vm.out" || fail "VM output differs from Perl at: $(firstdiff "$WORK/vm.out")"
    echo "PASS VM"
    "$INTERP" --no-jit "$WORK/bits.strada" > "$WORK/vmnj.out" 2>&1
    cmp -s "$SCRIPT_DIR/expected.txt" "$WORK/vmnj.out" || fail "VM --no-jit output differs from Perl at: $(firstdiff "$WORK/vmnj.out")"
    echo "PASS VM without JIT"
else
    echo "SKIP VM (no strada-interp)"
fi
echo "ALL PASS"
