#!/bin/bash
# The full gate: everything that must pass before a push (CLAUDE.md, "The full gate").
#
#   t/gate.sh               all steps (about 17 minutes on 16 cores)
#   t/gate.sh --main        without the slower checks (about 5 minutes)
#   t/gate.sh --only A,B    these steps; "build" is always run first
#   t/gate.sh --list        the names of the steps
#   t/gate.sh --tested [REV]  was exactly this commit tested? (default HEAD; exit 0 yes)
#
# It tests a copy, so that work can go on in this tree: the files as they are
# when it starts, new ones that git does not ignore included. The copy is kept
# in ~/.cache/strada/gate (GATE_DIR; the next run rebuilds only what changed).
# Results: GATE_DIR/log/sum and one log per step. Exit 0 only when every step
# it ran passed. Commit what was tested, then ask with --tested.
# GATE_CONFIGURE: arguments for ./configure in a new copy.
set -u
REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
GATE=${GATE_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/strada/gate}
TREE=$GATE/tree LOG=$GATE/log
MAIN="build bench suite vm vmnojit leaks parity selfhost"
SLOW="late order random hold"

step() {
    case $1 in
    build)    make STRADAC_OPT=-O0 && make interpreter STRADAC_OPT=-O0 && make lib/Eval.o tools libs STRADAC_OPT=-O0 ;;
    bench)    env -u STRADA_DEFAULT_OPT t/bench_gate.sh ;;
    suite)    ./t/run_tests.sh ;;
    vm)       ./interpreter/test/run_tests.sh ;;
    vmnojit)  ./interpreter/test/run_tests.sh --no-jit ;;
    leaks)    ./t/leak_tests/run_leak_tests.sh ;;
    parity)   ./t/examples_parity.sh --jit-both ;;
    selfhost) make test-selfhost STRADAC_OPT=-O0 ;;
    late)     t/late_read_matrix/run.sh ;;
    order)    t/operand_order_matrix/run.sh ;;
    random)   t/random_programs_test/gate.sh ;;
    hold)     t/operand_hold_matrix/run.sh ;;
    esac
}
if [ "${1:-}" = "--step" ]; then step "$2"; exit; fi    # (this script again, under timeout)

steps="$MAIN $SLOW"
case ${1:-} in
"") ;;
--main) steps=$MAIN ;;
--only)
    [ -n "${2:-}" ] || { echo "gate: --only needs names of steps (--list)" >&2; exit 2; }
    steps=build
    for s in ${2//,/ }; do
        case " $MAIN $SLOW " in *" $s "*) ;; *) echo "gate: no step '$s' (--list)" >&2; exit 2 ;; esac
        [ "$s" = build ] || steps="$steps $s"
    done ;;
--list) echo "$MAIN"; echo "slower: $SLOW"; exit 0 ;;
--tested)
    t=$(git -C "$REPO" rev-parse "${2:-HEAD}^{tree}") || exit 2
    if grep -qx "$t" "$GATE/passed" 2>/dev/null; then echo "tested: the full gate passed for these files"; exit 0; fi
    echo "NOT tested: no full gate has passed for these files"; exit 1 ;;
-h|--help) sed -n '2,17s/^# \{0,1\}//p' "${BASH_SOURCE[0]}"; exit 0 ;;
*) echo "gate: unknown option $1 (--help)" >&2; exit 2 ;;
esac

mkdir -p "$TREE" "$LOG" || exit 2
exec 9> "$GATE/lock"
flock -n 9 || { echo "gate: another gate is running in $GATE" >&2; exit 2; }

# the files as one git tree object, through an index of our own
export GIT_DIR; GIT_DIR=$(git -C "$REPO" rev-parse --absolute-git-dir) || exit 2
rm -f "$GATE/snap"
id=$(cd "$REPO" && export GIT_INDEX_FILE=$GATE/snap GIT_WORK_TREE=$REPO &&
     git read-tree HEAD && git add -A && git write-tree) || exit 2
# only files that changed are written, so make rebuilds only those
(cd "$TREE" && export GIT_INDEX_FILE=$GATE/index GIT_WORK_TREE=$TREE &&
 git read-tree --reset -u "$id" && git diff-files --quiet) || { echo "gate: the copy in $TREE is not right" >&2; exit 2; }
unset GIT_DIR

cd "$TREE" || exit 2
# nothing that would skip or shorten a test
unset QUICK DEV STRADA_TEST_TCC STRADA_CHECK_CLEANUP STRADA_USE_ARTIFACTS
export STRADA_DEFAULT_OPT=0
rm -f "$LOG"/*.log "$LOG/sum"
echo "gate: files $id, copy $TREE"
if [ ! -f config.mk ]; then
    # shellcheck disable=SC2086
    ./configure ${GATE_CONFIGURE:-} > "$LOG/configure.log" 2>&1 || { echo "gate: configure failed, see $LOG/configure.log"; exit 1; }
fi
failed=0
for s in $steps; do
    t0=$(date +%s)
    timeout -k 10 1800 bash t/gate.sh --step "$s" > "$LOG/$s.log" 2>&1 < /dev/null 9>&-; rc=$?
    echo "$s rc=$rc $(($(date +%s) - t0))s" | tee -a "$LOG/sum"
    if [ $rc != 0 ]; then
        failed=1; tail -15 "$LOG/$s.log" | cut -c1-200 | sed 's/^/    /'; echo "    see $LOG/$s.log"
        [ "$s" = build ] && break
    fi
done
if [ $failed = 1 ]; then r="GATE FAILED"
elif [ "$steps" = "$MAIN $SLOW" ]; then r="GATE PASSED"; echo "$id" >> "$GATE/passed"
else r="PASSED, but not the full gate: only $steps"; fi
echo "$r" | tee -a "$LOG/sum"
exit $failed
