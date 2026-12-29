#!/bin/bash
# Examples parity sweep: every examples/*.strada is compiled and run, and also
# run through the bytecode VM (interpreter/strada-interp); stdout+stderr and
# the exit status must match. Examples that cannot be compared (servers,
# output that legitimately differs run to run, compiled-only features) are
# listed in t/examples_parity_skip.txt with a reason.
#
# Usage: t/examples_parity.sh [-v] [--no-jit] [--jit-both] [NAME-FILTER]
#   -v          show the first lines of each difference
#   --jit-both  compile each example once and compare it with the VM run
#               twice, with the JIT off (strada-interp --no-jit) and on; counts
#               are per run.
#   --no-jit    one VM run per example, with the JIT off
#   --cached    do not run unchanged examples that matched before
# Exit status: number of mismatching examples (0 = all match).

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
# Strada::JIT and some scripts run the first stradac / strada on PATH: this
# tree's, not an installed one
export PATH="$PROJECT_DIR:$PATH"
VERBOSE=0
FILTER=""
JIT_MODES="0"
JIT_TAGS=0
for a in "$@"; do
    case "$a" in
        -v) VERBOSE=1 ;;
        --jit-both) JIT_MODES="1 0"; JIT_TAGS=1 ;;
        --no-jit) JIT_MODES="1" ;;
        --cached) export STRADA_TEST_CACHED=1 ;;
        *) FILTER="$a" ;;
    esac
done

INTERP="$PROJECT_DIR/interpreter/strada-interp"
if [ ! -x "$INTERP" ]; then
    echo "examples_parity: $INTERP not built (make interpreter)" >&2
    exit 1
fi
WORK="$(mktemp -d "${TMPDIR:-/tmp}/strada_parity.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

declare -A SKIP
if [ -f "$SCRIPT_DIR/examples_parity_skip.txt" ]; then
    while IFS= read -r line; do
        case "$line" in ''|'#'*) continue ;; esac
        name="${line%%[[:space:]]*}"
        SKIP["$name"]=1
    done < "$SCRIPT_DIR/examples_parity_skip.txt"
fi

total=0; same=0; diff=0; skipped=0
JOBS="${PARITY_JOBS:-$(nproc 2>/dev/null || echo 2)}"
cd "$PROJECT_DIR" || exit 1
. t/pass_cache.sh
PC_HITS="$WORK/cache_hits"
pc_init "parity|$JIT_MODES|$(pc_lib_id lib)" "$INTERP"

# Compile every example first, in parallel (PARITY_JOBS, default nproc):
# compiles write only their own output dir and per-source scratch files.
# The programs then run JOBS at a time too: no two examples use the same /tmp
# path. The runs of ONE example share theirs, so those stay in sequence.
compile_one() {
    local f="$1" b
    b="$(basename "$f" .strada)"
    mkdir -p "$WORK/$b"
    if ./strada -O0 -L lib "$f" -o "$WORK/$b/bin" > "$WORK/$b/cerr" 2>&1; then
        : > "$WORK/$b/compiled"
    fi
}
export -f compile_one
export WORK
for f in examples/*.strada; do
    b="$(basename "$f" .strada)"
    if [ -n "$FILTER" ] && [[ "$b" != *"$FILTER"* ]]; then continue; fi
    if [ -n "${SKIP[$b]}" ]; then continue; fi
    printf '%s\0' "$f"
done | xargs -0 -r -n 1 -P "$JOBS" bash -c 'compile_one "$1"' _

# compare_one FILE NAME: the compiled run, then the VM runs, one after another
# (they use the same files). Prints the differences; counts go to NAME/counts.
compare_one() {
    local f="$1" b="$2" total=0 same=0 diff=0 crc vrc m tag jflag
    PC_KEY=""
    if [ -e "$WORK/$b/compiled" ] && pc_own_text "$f" && pc_pure_src "$f"; then pc_key "parity|$b" "$WORK/$b/bin" "$f"; fi
    if pc_hit; then
        for m in $JIT_MODES; do total=$((total + 1)); same=$((same + 1)); done
        echo "$total $same $diff" > "$WORK/$b/counts"
        return
    fi
    if [ -e "$WORK/$b/compiled" ]; then
        (cd "$WORK/$b" && timeout 20 ./bin < /dev/null > c.out 2>&1); crc=$?
    else
        crc="compile-error"
        cp "$WORK/$b/cerr" "$WORK/$b/c.out"
    fi
    for m in $JIT_MODES; do
        total=$((total + 1))
        tag=""; jflag=""
        if [ "$m" = 1 ]; then jflag="--no-jit"; fi
        if [ "$JIT_TAGS" = 1 ]; then
            if [ "$m" = 1 ]; then tag=", JIT off"; else tag=", JIT on"; fi
        fi
        (cd "$WORK/$b" && timeout 20 "$INTERP" $jflag "$PROJECT_DIR/$f" < /dev/null > v.out 2>&1); vrc=$?
        if [ "$crc" = "$vrc" ] && cmp -s "$WORK/$b/c.out" "$WORK/$b/v.out"; then
            same=$((same + 1))
        else
            diff=$((diff + 1))
            echo "[DIFF] $b (compiled exit $crc, VM exit $vrc$tag)"
            if [ $VERBOSE -eq 1 ]; then
                diff "$WORK/$b/c.out" "$WORK/$b/v.out" | head -8 | sed 's/^/       /'
            fi
        fi
    done
    if [ $diff -eq 0 ] && [ -e "$WORK/$b/compiled" ]; then pc_store; fi
    echo "$total $same $diff" > "$WORK/$b/counts"
}

names=()
for f in examples/*.strada; do
    b="$(basename "$f" .strada)"
    if [ -n "$FILTER" ] && [[ "$b" != *"$FILTER"* ]]; then continue; fi
    if [ -n "${SKIP[$b]}" ]; then skipped=$((skipped + 1)); continue; fi
    names+=("$b")
    while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n; done
    compare_one "$f" "$b" > "$WORK/$b/report" 2>&1 &
done
wait
for b in "${names[@]}"; do
    cat "$WORK/$b/report"
    if read -r n_t n_s n_d < "$WORK/$b/counts"; then
        total=$((total + n_t)); same=$((same + n_s)); diff=$((diff + n_d))
    else
        echo "[DIFF] $b: no result"; total=$((total + 1)); diff=$((diff + 1))
    fi
done

if [ "$PC_ON" = 1 ]; then echo "$(cat "$PC_HITS" 2>/dev/null | wc -l) examples not run: unchanged since they matched"; fi
echo "Examples parity: $total compared, $same match, $diff differ, $skipped skipped"
exit $diff
