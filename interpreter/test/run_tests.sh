#!/bin/bash
# Test runner for the Strada interpreter
# Usage: ./run_tests.sh [-v] [--no-jit] [--default] [pattern]
#   --no-jit                  Run every test with strada-interp --no-jit
#   -v                        Verbose output
#   --cached                  Do not run unchanged tests that passed before
#   -j N                      Tests at a time (default: STRADA_TEST_JOBS, else the cores)
#   --default, --default-opt  Build helper .so libs with compiler default params (instead of -O0)
#   pattern                   Only run tests matching pattern

INTERP="${INTERP:-$(dirname "$0")/../strada-interp}"
TEST_DIR="$(dirname "$0")"
PASS=0
FAIL=0
SKIP=0
VERBOSE=0
DEFAULT_OPT=0
PATTERN=""
JOBS="${STRADA_TEST_JOBS:-$(nproc 2>/dev/null || echo 2)}"

# Parse args
while [ $# -gt 0 ]; do
    case "$1" in
        -v) VERBOSE=1; shift ;;
        --no-jit) INTERP="$INTERP --no-jit"; shift ;;
        --cached) export STRADA_TEST_CACHED=1; shift ;;
        --default|--default-opt) DEFAULT_OPT=1; shift ;;
        -j) JOBS="$2"; shift 2 ;;
        *)  PATTERN="$1"; shift ;;
    esac
done

if [ -n "${STRADA_TEST_DEFAULT_OPT:-}" ] && [ "$STRADA_TEST_DEFAULT_OPT" != "0" ]; then
    DEFAULT_OPT=1
fi
if [ "$DEFAULT_OPT" -eq 0 ]; then
    export STRADA_DEFAULT_OPT="${STRADA_DEFAULT_OPT:-0}"
fi

. "$TEST_DIR/../../t/pass_cache.sh"
OUT_DIR="$(mktemp -d)"
PC_HITS="$OUT_DIR/hits"
: > "$PC_HITS"
trap 'rm -rf "$OUT_DIR"' EXIT
pc_init "vm|$INTERP|$(pc_lib_id "$TEST_DIR/../../lib")" ${INTERP%% *}

# Colors
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[0;33m'
NC='\033[0m'

# Run one test in the background, JOBS at a time. What it prints and its counts
# go to files; collect_tests shows them in the order the tests were started.
# (Two different tests never use the same /tmp file; two runs of one test do,
# so the runs with and without --no-jit must not overlap.)
N_STARTED=0
start_test() {
    N_STARTED=$((N_STARTED + 1))
    while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n; done
    (
        PASS=0; FAIL=0; SKIP=0
        "$@"
        echo "$PASS $FAIL $SKIP" > "$OUT_DIR/$N_STARTED.res"
    ) > "$OUT_DIR/$N_STARTED.out" 2>&1 &
}

collect_tests() {
    local i p f s
    wait
    for ((i = 1; i <= N_STARTED; i++)); do
        cat "$OUT_DIR/$i.out"
        if read -r p f s < "$OUT_DIR/$i.res"; then
            PASS=$((PASS + p)); FAIL=$((FAIL + f)); SKIP=$((SKIP + s))
        else
            echo "  FAIL: test number $i ended without a result"
            FAIL=$((FAIL + 1))
        fi
    done
}

# Run a test that checks output
# test_output <name> <file> <expected_output>
test_output() {
    local name="$1"
    local file="$2"
    local expected="$3"

    if [ -n "$PATTERN" ] && ! echo "$name" | grep -q "$PATTERN"; then
        return
    fi

    # test_X.stdin feeds standard input; with test_X.stdout_only the
    # expected output is stdout alone (stderr must not leak into it)
    local base="${file%.strada}"
    local stdin_file="/dev/null"
    [ -f "$base.stdin" ] && stdin_file="$base.stdin"
    PC_KEY=""
    if [ "$stdin_file" = /dev/null ] && pc_own_text "$file" && pc_pure_src "$file"; then pc_key "vm|$expected" "$file"; fi
    if pc_hit; then
        echo -e "  ${GREEN}PASS${NC}: $name"
        PASS=$((PASS + 1))
        return
    fi
    local actual
    if [ -f "$base.stdout_only" ]; then
        actual=$($INTERP "$file" < "$stdin_file" 2>/dev/null)
    else
        actual=$($INTERP "$file" < "$stdin_file" 2>&1)
    fi
    local exit_code=$?

    if [ "$actual" = "$expected" ]; then
        pc_store
        echo -e "  ${GREEN}PASS${NC}: $name"
        PASS=$((PASS + 1))
    else
        echo -e "  ${RED}FAIL${NC}: $name"
        if [ $VERBOSE -eq 1 ]; then
            echo "    expected: $(echo "$expected" | head -3)"
            echo "    actual:   $(echo "$actual" | head -3)"
        fi
        FAIL=$((FAIL + 1))
    fi
}

# Run a test that checks output contains a string
# test_output_contains <name> <file> <expected_substring>
test_output_contains() {
    local name="$1"
    local file="$2"
    local expected="$3"

    if [ -n "$PATTERN" ] && ! echo "$name" | grep -q "$PATTERN"; then
        return
    fi

    local actual
    actual=$($INTERP "$file" 2>&1)

    if echo "$actual" | grep -qF "$expected"; then
        echo -e "  ${GREEN}PASS${NC}: $name"
        PASS=$((PASS + 1))
    else
        echo -e "  ${RED}FAIL${NC}: $name"
        if [ $VERBOSE -eq 1 ]; then
            echo "    expected to contain: $expected"
            echo "    actual: $(echo "$actual" | head -5)"
        fi
        FAIL=$((FAIL + 1))
    fi
}

# Run a test that checks exit code
# test_exit_code <name> <file> <expected_code>
test_exit_code() {
    local name="$1"
    local file="$2"
    local expected="$3"

    if [ -n "$PATTERN" ] && ! echo "$name" | grep -q "$PATTERN"; then
        return
    fi

    $INTERP "$file" > /dev/null 2>&1
    local actual=$?

    if [ "$actual" -eq "$expected" ]; then
        echo -e "  ${GREEN}PASS${NC}: $name"
        PASS=$((PASS + 1))
    else
        echo -e "  ${RED}FAIL${NC}: $name"
        if [ $VERBOSE -eq 1 ]; then
            echo "    expected exit code: $expected, got: $actual"
        fi
        FAIL=$((FAIL + 1))
    fi
}

# Run a test that should compile and run without error
# test_run <name> <file>
test_run() {
    local name="$1"
    local file="$2"

    if [ -n "$PATTERN" ] && ! echo "$name" | grep -q "$PATTERN"; then
        return
    fi

    local actual
    actual=$($INTERP "$file" 2>&1)
    local exit_code=$?

    if [ $exit_code -eq 0 ]; then
        echo -e "  ${GREEN}PASS${NC}: $name"
        PASS=$((PASS + 1))
    else
        echo -e "  ${RED}FAIL${NC}: $name (exit code $exit_code)"
        if [ $VERBOSE -eq 1 ]; then
            echo "    output: $(echo "$actual" | head -5)"
        fi
        FAIL=$((FAIL + 1))
    fi
}

echo "=== Strada Interpreter Test Suite ==="
echo ""

# The import_lib tests use libraries built here from source (the .so files next
# to the sources are for one processor type). They run in a directory of their
# own that holds them where the tests look: interpreter/test/lib.
STRADA_ROOT="$(cd "$TEST_DIR/../.." && pwd)"
# Strada::JIT and some scripts run the first stradac / strada on PATH: this
# tree's, not an installed one
export PATH="$STRADA_ROOT:$PATH"
case "$INTERP" in /*) ;; *) INTERP="$PWD/$INTERP" ;; esac
IL_DIR="$OUT_DIR/import_lib"
mkdir -p "$IL_DIR/interpreter/test/lib"
if [ -x "$STRADA_ROOT/strada" ] && { [ -z "$PATTERN" ] || echo "test_import_lib_oop" | grep -q "$PATTERN"; }; then
    for lib_src in "$STRADA_ROOT/lib/MathLib.strada" "$TEST_DIR/lib/CounterLib.strada"; do
        "$STRADA_ROOT/strada" -O0 --shared "$lib_src" -o "$IL_DIR/interpreter/test/lib/$(basename "$lib_src" .strada).so" > /dev/null 2>&1 &
    done
    wait
fi
test_output_in() {   # DIR NAME FILE EXPECTED
    cd "$1" || return
    shift
    test_output "$@"
}

# Known skip list (tests requiring features not yet available in the VM)
SKIP_TESTS=""

# Discover and run all test files
for test_file in "$TEST_DIR"/test_*.strada; do
    [ -f "$test_file" ] || continue
    test_name=$(basename "$test_file" .strada)

    if [ -n "$PATTERN" ] && ! echo "$test_name" | grep -q "$PATTERN"; then
        continue
    fi

    # Skip known failing tests
    if echo "$SKIP_TESTS" | grep -qw "$test_name"; then
        echo "  SKIP: $test_name (known: compiler slot optimization incompatible with VM)"
        SKIP=$((SKIP + 1))
        continue
    fi

    # Check for expected output file
    expected_file="${test_file%.strada}.expected"
    if [ -f "$expected_file" ]; then
        expected=$(cat "$expected_file")
        case "$test_name" in
            test_import_lib*)
                cp "$test_file" "$IL_DIR/"
                start_test test_output_in "$IL_DIR" "$test_name" "$IL_DIR/$test_name.strada" "$expected" ;;
            *) start_test test_output "$test_name" "$test_file" "$expected" ;;
        esac
    else
        # Just test that it runs
        start_test test_run "$test_name" "$test_file"
    fi
done

# REPL sessions: repl_X.input is typed into the interpreter (no file
# argument); the transcript must equal repl_X.expected
test_repl() {
    local repl_name="$1" repl_in="$2" repl_expected repl_actual
    repl_expected="${repl_in%.input}.expected"
    repl_actual=$($INTERP < "$repl_in" 2>&1)
    if [ -f "$repl_expected" ] && [ "$repl_actual" = "$(cat "$repl_expected")" ]; then
        echo -e "  ${GREEN}PASS${NC}: $repl_name"
        PASS=$((PASS + 1))
    else
        echo -e "  ${RED}FAIL${NC}: $repl_name"
        if [ $VERBOSE -eq 1 ]; then
            echo "    actual: $(echo "$repl_actual" | head -8)"
        fi
        FAIL=$((FAIL + 1))
    fi
}
for repl_in in "$TEST_DIR"/repl_*.input; do
    [ -f "$repl_in" ] || continue
    repl_name=$(basename "$repl_in" .input)
    if [ -n "$PATTERN" ] && ! echo "$repl_name" | grep -q "$PATTERN"; then
        continue
    fi
    start_test test_repl "$repl_name" "$repl_in"
done
collect_tests

echo ""
[ "$PC_ON" = 1 ] && echo "$(wc -l < "$PC_HITS") tests not run: unchanged since they passed"
echo "=== Results: ${PASS} passed, ${FAIL} failed, ${SKIP} skipped ==="

if [ $FAIL -gt 0 ]; then
    exit 1
fi
exit 0
