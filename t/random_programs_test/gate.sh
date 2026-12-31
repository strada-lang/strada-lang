#!/bin/bash
# The gate's random programs: a fixed range of seeds against compiled code, the
# VM and Perl. Fails on any difference that known.txt does not list (each of
# those was looked at: README.md, "Differences from Perl that are kept").
# GATE_SECS: when to give up; a run that did not reach every seed fails.
cd "$(dirname "${BASH_SOURCE[0]}")/../.." || exit 2
command -v perl > /dev/null && command -v python3 > /dev/null || { echo "needs perl and python3" >&2; exit 2; }
w=$(mktemp -d); trap 'rm -rf "$w"' EXIT
j=$(($(nproc 2>/dev/null || echo 4) / 2)); [ $j -ge 2 ] || j=2     # (each program has a time limit)
JOBS=$j SECS=${GATE_SECS:-1200} T=$PWD W=$w python3 t/random_programs_test/run.py 920000 920150 > "$w/out" 2> "$w/err"; rc=$?
cat "$w/out"; tail -5 "$w/err"
if [ $rc != 0 ] || ! grep -q '^TOTAL' "$w/err"; then echo "FAIL: run.py did not finish"; exit 1; fi
grep -q 'not run: 0$' "$w/err" || { echo "FAIL: not every seed was run (GATE_SECS)"; exit 1; }
sed -n 's/^## //p' "$w/out" | sort -u > "$w/found"
grep -v '^#' t/random_programs_test/known.txt | sort -u > "$w/known"
new=$(comm -23 "$w/found" "$w/known")
if [ -n "$new" ]; then echo "FAIL: differences that known.txt does not list:"; echo "$new"; exit 1; fi
echo "ok: nothing but known differences"
