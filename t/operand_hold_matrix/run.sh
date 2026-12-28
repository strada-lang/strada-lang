#!/bin/bash
# Operand-hold matrix (see gen.py). Not part of the test suite: about 3,800
# programs, each built with AddressSanitizer; about 20 minutes on two idle cores.
#
#   t/operand_hold_matrix/run.sh [OUTDIR] [GLOB]
#
# Builds the runtime with ASan + UBSan (pools off in the programs:
# `stradac --no-pool`, or the pools hide a freed value), generates the
# programs, runs each one, and prints the cases that are not clean. A case is
# clean when it exits 0 with no sanitizer report, or ends in the error for a
# store into something that is no container. The six *_h_each_* cases
# loop forever by construction (the handler refills the hash that `each`
# walks) and are reported as RC124.
#
# Run it after changing how generated code holds borrowed values
# (hold_wanted / hold_mark / gen_assign_pre in compiler/CodeGen.strada,
# strada_hold in the runtime). Exit status 1 when a case fails.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
OUT="${1:-$(mktemp -d /tmp/strada-hold-matrix.XXXXXX)}"
GLOB="${2:-*}"
JOBS="${MATRIX_JOBS:-$(nproc 2>/dev/null || echo 2)}"
DEFS="${MATRIX_DEFS:--DSTRADA_CYCLE_GC -DSTRADA_ARENA -DSTRADA_HAVE_EPOLL -DHAVE_PCRE2 -DPCRE2_STATIC -I$ROOT/vendor/pcre2/src}"
SAN="-fsanitize=address,undefined -fno-omit-frame-pointer -g -w -std=gnu99"
mkdir -p "$OUT/cases" || exit 2
echo "matrix: output in $OUT"
python3 "$HERE/gen.py" "$OUT/cases" > /dev/null || exit 2
# shellcheck disable=SC2086
gcc $SAN -O1 $DEFS -c "$ROOT/runtime/strada_runtime.c" -I"$ROOT/runtime" -o "$OUT/rt_asan.o" || exit 2

one() {
    f="$1"; b="${f%.strada}"; n="$(basename "$b")"
    if ! "$STRADAC" --no-pool "$f" "$b.c" > /dev/null 2> "$b.cerr"; then
        echo "$n COMPILE $(head -1 "$b.cerr" | cut -c1-100)"; return
    fi
    # shellcheck disable=SC2086
    if ! gcc $SAN -O0 "$b.c" "$OUT/rt_asan.o" -I"$ROOT/runtime" "$ROOT/vendor/pcre2/libpcre2-8.a" \
            -rdynamic -ldl -lm -lpthread -o "$b.bin" 2> "$b.lerr"; then
        echo "$n CC $(grep -m1 error "$b.lerr" | cut -c1-100)"; return
    fi
    ASAN_OPTIONS=detect_leaks=0 timeout 20 "$b.bin" > "$b.out" 2> "$b.err"; rc=$?
    if grep -q "ERROR: AddressSanitizer\|runtime error" "$b.err"; then
        echo "$n ASAN $(grep -m1 'ERROR: Addr\|runtime error' "$b.err" | sed 's/.*AddressSanitizer: //' | cut -c1-40) @$(grep -m1 -o ' in [a-zA-Z_0-9]* ' "$b.err")"
    elif [ $rc -eq 1 ] && grep -q "^Uncaught exception: \(Can't use string (.*) as an\? [A-Z]* ref\|Not an\? [A-Z]* reference\)" "$b.err"; then
        # the operand left a string where the statement needs a container
        echo "$n ok (not a container)"
    elif [ $rc -ne 0 ]; then
        echo "$n RC$rc $(tail -1 "$b.err" | cut -c1-80)"
    else
        echo "$n ok $(tr '\n' '|' < "$b.out" | cut -c1-60)"
    fi
    rm -f "$b.bin" "$b.c"
}
export -f one
# MATRIX_STRADAC: another compiler binary (to compare with an older one)
STRADAC="${MATRIX_STRADAC:-$ROOT/stradac}"
export ROOT OUT SAN STRADAC
# shellcheck disable=SC2086
ls "$OUT"/cases/$GLOB.strada | xargs -P "$JOBS" -I{} bash -c 'one {}' > "$OUT/results.txt"
total=$(wc -l < "$OUT/results.txt")
clean=$(grep -c " ok " "$OUT/results.txt")
bad=$(grep -v " ok " "$OUT/results.txt" | grep -vc "_h_each_.* RC124")
echo "matrix: $total cases, $clean clean, $bad failing (results: $OUT/results.txt)"
grep -v " ok " "$OUT/results.txt" | grep -v "_h_each_.* RC124" | head -40
[ "$bad" -eq 0 ]
