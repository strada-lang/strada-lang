#!/bin/bash
# bench_gate.sh [--update] [--threshold PCT] [--compiled-only|--vm-only] [--no-cache]
#
# Performance gate: instruction counts (cachegrind) of every benchmark, compiled
# at -O2 and in the VM, against benchmarks/gate_baseline-ARCH.txt. Fails when any
# benchmark needs more than PCT percent (default 1) more instructions than the
# baseline. Instruction counts do not depend on machine load, so this can run
# next to other work. Two identical runs differ by less than 0.1%. It runs one
# benchmark per core at a time (BENCH_GATE_JOBS=N: another number).
#
#   --update   rewrite the baseline from this build. Do it in the same commit
#              as an intended change (and say why in the commit message).
#
# Compiled runs use the benchmarks as they are. VM runs use scaled copies
# (integer literals >= 10000 divided by 10, fib(35) -> fib(30)): the VM under
# valgrind would otherwise take an hour. Scaled counts track full runs within
# about 2 points, which is enough to catch a regression.
#
# Counts are remembered by what was measured: a compiled benchmark by the
# hash of its binary (the runtime is linked into it), a VM benchmark by the
# hash of strada-interp and of the scaled program. A change that leaves a
# benchmark's binary byte-identical therefore costs a build and no valgrind
# run. The cache is $STRADA_BENCH_CACHE_DIR, default ~/.cache/strada/bench-gate
# (safe to delete); --no-cache measures everything.
#
# The counts depend on the C compiler and libc, so the baseline belongs to the
# machine that wrote it (recorded in its header; one file per processor type).
# On another machine run --update on the commit before your change first.

cd "$(dirname "$0")/.." || exit 1
ROOT=$PWD
BASE=$ROOT/benchmarks/gate_baseline-$(uname -m).txt
THRESH=1
UPDATE=0
DO_C=1
DO_VM=1
NOCACHE=0
JOBS=${BENCH_GATE_JOBS:-$(nproc 2>/dev/null || echo 2)}
while [ $# -gt 0 ]; do
    case $1 in
        --update) UPDATE=1 ;;
        --threshold) THRESH=$2; shift ;;
        --compiled-only) DO_VM=0 ;;
        --vm-only) DO_C=0 ;;
        --no-cache) NOCACHE=1 ;;
        *) echo "usage: $0 [--update] [--threshold PCT] [--compiled-only|--vm-only] [--no-cache]" >&2; exit 2 ;;
    esac
    shift
done

command -v valgrind >/dev/null || { echo "bench_gate: valgrind not found" >&2; exit 2; }
[ -x ./strada ] || { echo "bench_gate: ./strada not built" >&2; exit 2; }
INTERP=$ROOT/interpreter/strada-interp
if [ $DO_VM = 1 ] && [ ! -x "$INTERP" ]; then echo "bench_gate: $INTERP not built" >&2; exit 2; fi

W=$(mktemp -d "${TMPDIR:-/tmp}/strada-bench-gate.XXXXXX") || exit 2
trap 'rm -rf "$W"' EXIT
mkdir -p "$W/bin" "$W/scaled"

# Left out: bench_oop_so* need a companion library build; bench_async starts
# threads, whose interleaving changes the count from run to run.
skip_bench() {
    case $1 in bench_oop_so|bench_oop_so_lib|bench_async) return 0 ;; esac
    return 1
}

# cachegrind without its cache simulation only counts, two to three times as
# fast as callgrind (the counts agree within 0.05%). callgrind also follows
# calls, and on ARM lost its way in programs that use setjmp / longjmp:
# bench_exceptions never ended.
icount() {  # icount CMD... -> instruction count on stdout, empty on failure
    local out
    # a fixed environment: every variable costs the program's start about 500
    # instructions, and bench_startup in the VM moved by 1.6% with the shell
    # the gate was called from
    out=$(cd "$ROOT/benchmarks" && env -i PATH=/usr/local/bin:/usr/bin:/bin HOME="$W" LC_ALL=C.UTF-8 timeout 1800 valgrind --tool=cachegrind --cache-sim=no --cachegrind-out-file=/dev/null "$@" 2>&1 >/dev/null) || return 1
    echo "$out" | grep -o "refs: *[0-9,]*" | tail -1 | tr -dc 0-9
}

CACHE=${STRADA_BENCH_CACHE_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/strada/bench-gate}
[ $NOCACHE = 1 ] || mkdir -p "$CACHE" 2>/dev/null || NOCACHE=1
VG_ID="$(valgrind --version 2>/dev/null) cachegrind"

# cached_count KIND NAME FILE... -> the remembered count for these files, or
# nothing. The key covers the files' contents and the valgrind version.
cache_key() {
    { echo "$VG_ID env-i"; cat "$@" | sha256sum; } | sha256sum | cut -c1-40
}
cached_count() {  # cached_count KEY
    [ $NOCACHE = 1 ] && return 1
    [ -s "$CACHE/$1" ] || return 1
    cat "$CACHE/$1"
}
cache_store() {  # cache_store KEY COUNT
    [ $NOCACHE = 1 ] && return 0
    case $2 in ''|*[!0-9]*) return 0 ;; esac
    echo "$2" > "$CACHE/$1.$$.tmp" && mv "$CACHE/$1.$$.tmp" "$CACHE/$1"
}

NAMES=()
for f in benchmarks/bench_*.strada; do
    b=$(basename "$f" .strada)
    skip_bench "$b" || NAMES+=("$b")
done

run_compiled() {  # run_compiled BENCHMARK -> one line "c:NAME COUNT"
    local b=$1 k n
    if ! ./strada -O2 -o "$W/bin/$b" "benchmarks/$b.strada" >/dev/null 2>&1; then
        echo "c:$b BUILDFAIL"; return
    fi
    k=c-$(cache_key "$W/bin/$b")
    if n=$(cached_count "$k"); then echo "c:$b $n"; echo "c:$b" >> "$W/hits.txt"; return; fi
    n=$(icount "$W/bin/$b")
    cache_store "$k" "$n"
    echo "c:$b ${n:-RUNFAIL}"
}

run_vm() {  # run_vm BENCHMARK -> one line "v:NAME COUNT"
    local b=$1 k n m mf mods
    perl -pe 's/(?<![\w.])(\d{5,})(?![\w.])/int($1\/10)/ge' "benchmarks/$b.strada" > "$W/scaled/$b.strada"
    [ "$b" = bench_compute ] && sed -i 's/fib(35)/fib(30)/' "$W/scaled/$b.strada"
    # the VM reads `use`d modules from source: they are part of the key
    mods=()
    for m in $(sed -n 's/^use  *\([A-Za-z_][A-Za-z0-9_:]*\).*/\1/p' "benchmarks/$b.strada"); do
        mf=lib/$(echo "$m" | sed 's|::|/|g').strada
        [ -f "$mf" ] && mods+=("$mf")
    done
    k=v-$(cache_key "$INTERP" "$W/scaled/$b.strada" "${mods[@]}")
    if n=$(cached_count "$k"); then echo "v:$b $n"; echo "v:$b" >> "$W/hits.txt"; return; fi
    n=$(icount "$INTERP" "$W/scaled/$b.strada")
    cache_store "$k" "$n"
    echo "v:$b ${n:-RUNFAIL}"
}

# One job per run, JOBS at a time, the longest first (by the baseline's
# counts), so that no long one is left for the end. bench_data writes a fixed
# /tmp file: its two runs are one job, one after the other.
run_job() {
    case $1 in
        both:*) run_compiled "${1#both:}"; run_vm "${1#both:}" ;;
        c:*) run_compiled "${1#c:}" ;;
        v:*) run_vm "${1#v:}" ;;
    esac
}
job_list() {
    local b
    for b in "${NAMES[@]}"; do
        if [ "$b" = bench_data ] && [ $DO_C = 1 ] && [ $DO_VM = 1 ]; then echo "both:$b"; continue; fi
        if [ $DO_C = 1 ]; then echo "c:$b"; fi
        if [ $DO_VM = 1 ]; then echo "v:$b"; fi
    done | while read -r job; do
        n=$(awk -v k="$job" '$1 == k && $2 ~ /^[0-9]+$/ {print $2; exit}' "$BASE" 2>/dev/null)
        echo "${n:-99999999999999} $job"
    done | sort -rn | cut -d' ' -f2
}

if [ -n "$BENCH_GATE_COUNTS" ]; then
    # Compare a saved set of counts instead of measuring (for testing this script).
    cp "$BENCH_GATE_COUNTS" "$W/now.txt" || exit 2
else
mkdir -p "$W/out"
while read -r job; do
    while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n; done
    run_job "$job" > "$W/out/$job" < /dev/null &
done < <(job_list)
wait
cat "$W/out/"* | sort > "$W/now.txt"
fi
if [ -s "$W/hits.txt" ]; then
    echo "bench_gate: $(wc -l < "$W/hits.txt") of $(wc -l < "$W/now.txt") counts from the cache (binary unchanged)"
fi

if [ $UPDATE = 1 ]; then
    if grep -q "FAIL$" "$W/now.txt" && [ $DO_C = 1 ] && grep -q "^c:.*FAIL$" "$W/now.txt"; then
        echo "bench_gate: a compiled benchmark failed; baseline not written" >&2
        grep "^c:.*FAIL$" "$W/now.txt" >&2
        exit 1
    fi
    {
        echo "# Instruction counts for t/bench_gate.sh. Regenerate with: t/bench_gate.sh --update"
        echo "# commit: $(git rev-parse --short HEAD 2>/dev/null)$(git diff --quiet 2>/dev/null || echo ' + uncommitted changes')"
        echo "# host: $(uname -m), $(${CC:-gcc} --version | head -1), $(ldd --version 2>/dev/null | head -1)"
        echo "# c: = compiled at -O2, full benchmark.  v: = VM, scaled copy.  A VM line"
        echo "# ending in FAIL is a benchmark the VM cannot run under valgrind: not gated."
        if [ $DO_C = 0 ] && [ -f "$BASE" ]; then grep "^c:" "$BASE"; fi
        if [ $DO_VM = 0 ] && [ -f "$BASE" ]; then grep "^v:" "$BASE"; fi
        cat "$W/now.txt"
    } > "$W/base.new"
    mv "$W/base.new" "$BASE"
    echo "bench_gate: baseline written ($(grep -c '^[cv]:' "$BASE") entries)"
    exit 0
fi

[ -f "$BASE" ] || { echo "bench_gate: no baseline ($BASE); run with --update" >&2; exit 2; }

awk -v thresh="$THRESH" -v doc=$DO_C -v dov=$DO_VM '
    FNR == NR { if ($1 ~ /^[cv]:/) base[$1] = $2; next }
    { now[$1] = $2 }
    END {
        bad = 0; better = 0; n = 0
        for (k in base) {
            if (k ~ /^c:/ && !doc) continue
            if (k ~ /^v:/ && !dov) continue
            if (base[k] ~ /FAIL$/) continue
            n++
            if (!(k in now) || now[k] ~ /FAIL$/) {
                printf "FAIL  %-28s %s (baseline %d)\n", k, (k in now) ? now[k] : "missing", base[k]; bad++; continue
            }
            d = (now[k] - base[k]) * 100.0 / base[k]
            if (d > thresh) { printf "FAIL  %-28s %+.2f%%  (%d -> %d)\n", k, d, base[k], now[k]; bad++ }
            else if (d < -thresh) { printf "note  %-28s %+.2f%%  (%d -> %d)\n", k, d, base[k], now[k]; better++ }
            else if (d > thresh / 2 || d < -thresh / 2) printf "      %-28s %+.2f%%\n", k, d
        }
        for (k in now) if (!(k in base)) printf "note  %-28s new, not in the baseline\n", k
        printf "Bench gate: %d compared, %d regressed more than %s%%, %d improved more than %s%%\n", n, bad, thresh, better, thresh
        if (better && !bad) print "Improvements: run t/bench_gate.sh --update to make them the new baseline."
        exit bad ? 1 : 0
    }
' "$BASE" "$W/now.txt"
