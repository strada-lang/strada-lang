#!/bin/bash
#
# Finds of random-program testing, and the tools that make them.
#   cases/NAME.strada    reduced programs; NAME.expected is their output, equal
#                        to Perl 5.38's for the same program except where
#                        README.md says Strada differs on purpose
#   gen.py, run.py       random programs, as Strada and as Perl; run.py compares
#                        compiled code, the VM with and without the JIT, and Perl
#   show.py, reduce.py   read run.py's output; cut a find down
# This script checks the cases, then a fixed sample of random programs in which
# compiled code and the VM must agree (FUZZ_LAST=N for more of them).
#
# Exits non-zero on any failure.

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
INTERP="$REPO_DIR/interpreter/strada-interp"
if [ ! -x "$REPO_DIR/strada" ]; then
    echo "Build strada first (run 'make' in $REPO_DIR)" >&2
    exit 2
fi
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

one_case() {
    local src="$1" name want
    name="$(basename "$src" .strada)"
    want="${src%.strada}.expected"
    if "$REPO_DIR/strada" -O0 -o "$WORK/$name.bin" "$src" > "$WORK/$name.build" 2>&1; then
        "$WORK/$name.bin" > "$WORK/$name.c" 2>&1
        if cmp -s "$want" "$WORK/$name.c"; then echo "ok - $name (compiled)"
        else echo "not ok - $name (compiled)"; diff "$want" "$WORK/$name.c" | head -10; fi
    else
        echo "not ok - $name (compiled): build failed"; head -10 "$WORK/$name.build"
    fi
    [ -x "$INTERP" ] || return 0
    for flag in "" --no-jit; do
        "$INTERP" $flag "$src" > "$WORK/$name.vm" 2>&1
        if cmp -s "$want" "$WORK/$name.vm"; then echo "ok - $name (VM $flag)"
        else echo "not ok - $name (VM $flag)"; diff "$want" "$WORK/$name.vm" | head -10; fi
    done
}

{
    running=0
    for src in "$SCRIPT_DIR"/cases/*.strada; do
        one_case "$src" > "$WORK/$(basename "$src" .strada).log" 2>&1 &
        running=$((running + 1))
        if [ $running -ge 2 ]; then wait -n; running=$((running - 1)); fi
    done
    wait
}
cat "$WORK"/*.log | tee "$WORK/all.txt"

if command -v python3 > /dev/null 2>&1 && [ -x "$INTERP" ]; then
    mkdir "$WORK/fuzz"
    T="$REPO_DIR" W="$WORK/fuzz" NOPERL=1 SECS="${FUZZ_SECS:-40}" MODES=x,,tx,t \
        python3 "$SCRIPT_DIR/run.py" 1 "${FUZZ_LAST:-8}" 15 > "$WORK/fuzz.txt" 2> "$WORK/fuzz.err"
    if [ -s "$WORK/fuzz.txt" ] || ! grep -q '^TOTAL {}' "$WORK/fuzz.err"; then
        echo "not ok - random programs: compiled code and the VM differ" | tee -a "$WORK/all.txt"
        cut -c1-600 "$WORK/fuzz.txt" | head -40; tail -5 "$WORK/fuzz.err"
    else
        echo "ok - random programs: compiled code and the VM agree"
    fi
fi
if grep -q '^not ok' "$WORK/all.txt"; then exit 1; fi
exit 0
