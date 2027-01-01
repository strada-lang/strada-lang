#!/bin/bash
# Operand-hold matrix (see gen.py). Not part of the test suite: about 9,750
# programs, built with AddressSanitizer; about 0.08 s of one core each.
# MATRIX_GROUP of them (20) are compiled as one program (group.py), which is
# run once per case: a crash ends that case only. A group that does not
# compile is compiled case by case. MATRIX_GROUP=1: always case by case.
#
#   t/operand_hold_matrix/run.sh [OUTDIR] [GLOB]
#
# Builds the runtime with ASan + UBSan (pools off in the programs:
# `stradac --no-pool`, or the pools hide a freed value), generates the
# programs, runs each one, and prints the cases that are not clean. A case is
# clean when it exits 0 with no sanitizer report, or ends in the error for a
# store into something that is no container. An output directory made here is
# removed when no case fails. The six *_h_each_* cases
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
SAN="-fsanitize=address,undefined -fno-omit-frame-pointer -w -std=gnu99"
CASE_OPT="-O0"
mkdir -p "$OUT/cases" || exit 2
echo "matrix: output in $OUT"
python3 "$HERE/gen.py" "$OUT/cases" > /dev/null || exit 2
# The runtime is one shared library and its header is precompiled: linking and
# reading them again for every program took more than half of the time.
mkdir -p "$OUT/pch"
# shellcheck disable=SC2086
gcc $SAN $CASE_OPT -x c-header "$ROOT/runtime/strada_runtime.h" -I"$ROOT/runtime" -o "$OUT/pch/strada_runtime.h.gch" &
# shellcheck disable=SC2086
gcc $SAN -g -O1 -fPIC -shared $DEFS "$ROOT/runtime/strada_runtime.c" -I"$ROOT/runtime" "$ROOT/vendor/pcre2/libpcre2-8.a" \
    -ldl -lm -lpthread -o "$OUT/libstrada_asan.so" || exit 2
wait

build() {   # C file, program
    # shellcheck disable=SC2086
    gcc $SAN $CASE_OPT "$1" -I"$OUT/pch" -I"$ROOT/runtime" -L"$OUT" -lstrada_asan -Wl,-rpath,"$OUT" \
        -rdynamic -ldl -lm -lpthread -o "$2"
}

run_case() {    # case, command...
    local b="$1" n rc
    n="$(basename "$b")"; shift
    ASAN_OPTIONS=detect_leaks=0 timeout 20 "$@" > "$b.out" 2> "$b.err"; rc=$?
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
}

group() {   # the cases (without .strada) of one group; its results go to a file of its own
    local b i=0 g="$1" cs=()
    exec > "$g.res"
    for b in "$@"; do
        if "$STRADAC" --no-pool "$b.strada" "$b.c" > /dev/null 2> "$b.cerr"; then cs+=("$b")
        else echo "$(basename "$b") COMPILE $(head -1 "$b.cerr" | cut -c1-100)"; fi
    done
    if [ ${#cs[@]} -gt 1 ] && python3 "$HERE/group.py" "$g.group.c" "${cs[@]/%/.c}" 2> "$g.gerr" &&
            build "$g.group.c" "$g.group.bin" 2>> "$g.gerr"; then
        for b in "${cs[@]}"; do run_case "$b" "$g.group.bin" $i; i=$((i+1)); done
    else
        [ ${#cs[@]} -gt 1 ] && : > "$g.alone"
        for b in "${cs[@]}"; do
            if build "$b.c" "$b.bin" 2> "$b.lerr"; then run_case "$b" "$b.bin"
            else echo "$(basename "$b") CC $(grep -m1 error "$b.lerr" | cut -c1-100)"; fi
            rm -f "$b.bin"
        done
    fi
    rm -f "$g.group.bin" "$g.group.c" "${cs[@]/%/.c}"
}
export -f build run_case group
# MATRIX_STRADAC: another compiler binary (to compare with an older one)
STRADAC="${MATRIX_STRADAC:-$ROOT/stradac}"
export HERE ROOT OUT SAN CASE_OPT STRADAC
# Neighbours in the list go to different groups: the cases that run into the
# time limit are neighbours. Their groups are started first.
# shellcheck disable=SC2086
(cd "$OUT/cases" && printf '%s\n' $GLOB.strada) | sed "s|^|$OUT/cases/|; s|\.strada$||" > "$OUT/list.txt"
awk -v size="${MATRIX_GROUP:-20}" '{ c[NR] = $0 }
    END { n = int((NR + size - 1) / size)
          for (i = 1; i <= n; i++) { l = ""; for (j = i; j <= NR; j += n) l = l " " c[j]
                                     print (l ~ /_h_each_/ ? 0 : 1) l } }' "$OUT/list.txt" |
    sort -s -k1,1n | cut -d' ' -f2- | xargs -P "$JOBS" -L 1 bash -c 'group "$@"' group
rm -f "$OUT/results.txt"
find "$OUT/cases" -name '*.res' -exec cat {} + > "$OUT/results.txt"
alone=$(find "$OUT/cases" -name '*.alone' | wc -l)
[ "$alone" = 0 ] || echo "matrix: $alone groups did not compile as one program and were compiled case by case"
total=$(wc -l < "$OUT/results.txt")
clean=$(grep -c " ok " "$OUT/results.txt")
bad=$(grep -v " ok " "$OUT/results.txt" | grep -vc "_h_each_.* RC124")
echo "matrix: $total cases, $clean clean, $bad failing"
grep -v " ok " "$OUT/results.txt" | grep -v "_h_each_.* RC124" | head -40
want=$(wc -l < "$OUT/list.txt")
[ "$total" = "$want" ] || { echo "matrix: $total results for $want cases"; bad=1; }
[ "$bad" -eq 0 ] || { echo "matrix: results kept in $OUT/results.txt"; exit 1; }
[ -n "${1:-}" ] || rm -rf "$OUT"
