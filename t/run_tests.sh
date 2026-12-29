#!/bin/bash
#
# Strada Test Suite Runner
#
# Usage: ./t/run_tests.sh [options] [test_pattern]
#
# Options:
#   -v, --verbose       Show detailed output
#   -k, --keep          Keep generated files
#   -t, --tap           Output in TAP format
#   -c, --compile       Only run compile tests
#   --default, --default-opt  Use compiler default params (-O2/LTO) instead of -O0
#   --cached            Skip tests that passed before and cannot have changed (t/pass_cache.sh)
#   -h, --help          Show this help
#
# Examples:
#   ./t/run_tests.sh                    # Run all tests
#   ./t/run_tests.sh -v test_strings    # Run test_strings with verbose output
#   ./t/run_tests.sh -t                 # TAP format for CI/CD
#

# Note: Don't use set -e, as we need to handle non-zero exit codes in tests

# The test suite builds and links the project's OWN libraries (DBI, crypt, ssl,
# Nesso, ...) as precompiled sibling .o/.so and relies on `use Foo;` linking
# them. That auto-detection is now opt-in (it runs an artifact's code at compile
# time); this is a trusted in-tree build, so opt in for the whole suite.
export STRADA_USE_ARTIFACTS=1

# Configuration
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
# Strada::JIT and some scripts run the first stradac / strada on PATH: this
# tree's, not an installed one
export PATH="$PROJECT_DIR:$PATH"
STRADAC="$PROJECT_DIR/stradac"
RUNTIME="$PROJECT_DIR/runtime/strada_runtime.o"
RUNTIME_H="$PROJECT_DIR/runtime"
EXAMPLES_DIR="$PROJECT_DIR/examples"
BUILD_DIR="/tmp/strada_tests_$$"

# Use ccache if installed (caches gcc output by input+flags hash, so
# repeated identical compiles return the cached .o instantly). Falls
# back to plain gcc if ccache isn't on PATH or CCACHE_DISABLE=1 is set.
GCC="${STRADA_TEST_CC:-gcc}"
if [ -z "${STRADA_TEST_CC:-}" ] && [ -z "${CCACHE_DISABLE:-}" ] && command -v ccache >/dev/null 2>&1; then
    GCC="ccache gcc"
fi

# Source config.sh for optional dependency flags (PCRE2, etc.)
if [ -f "$PROJECT_DIR/config.sh" ]; then
    . "$PROJECT_DIR/config.sh"
fi

# Set EXTRA_LDFLAGS for optional libraries linked into the runtime
EXTRA_LDFLAGS=""
if [ "${STRADA_HAVE_PCRE2:-0}" = "1" ]; then
    EXTRA_LDFLAGS="$EXTRA_LDFLAGS $STRADA_PCRE2_LIBS"
fi

# Speed knobs (env):
#   STRADA_TEST_JOBS=N        suite-file parallelism (default: nproc; 1 = serial)
#   STRADA_TEST_TCC=1         compile tests with tcc, link with gcc (~24% faster;
#                             default off so the suite keeps exercising the gcc
#                             backend users ship with; falls back to gcc per-test)
#   STRADA_TEST_NO_FASTLD=1   don't use a faster linker (lld/gold)
#
# Use a faster linker (lld > gold > ld) when available — the link is the
# dominant step of a small test's compile. Opt out with STRADA_TEST_NO_FASTLD=1.
FASTLD=""
if [ -z "${STRADA_TEST_NO_FASTLD:-}" ]; then
    if command -v ld.lld >/dev/null 2>&1; then FASTLD="-fuse-ld=lld"
    elif command -v ld.gold >/dev/null 2>&1; then FASTLD="-fuse-ld=gold"
    fi
fi

# QUICK=1 (unset, empty or 0 = off): trade gcc backend coverage for speed
#   by compiling single-file tests with tcc (falling back to gcc per-test).
# `-O0` is used across all tests by default unless --default /
# STRADA_TEST_DEFAULT_OPT=1 is given (or STRADA_DEFAULT_OPT is set explicitly).
if [ -n "${QUICK:-}" ] && [ "$QUICK" != "0" ]; then
    export STRADA_TEST_TCC="${STRADA_TEST_TCC:-1}"
    export STRADA_DEFAULT_OPT="${STRADA_DEFAULT_OPT:-0}"
fi

# Parallelism: run each t_*.sh suite file concurrently (default = nproc).
# Set STRADA_TEST_JOBS=1 to force sequential.
TEST_JOBS="${STRADA_TEST_JOBS:-$(nproc 2>/dev/null || echo 2)}"

# Memory limit for compiler processes (in KB). Prevents runaway memory from
# killing the system. 2 GB should be more than enough for any test program.
STRADAC_MEM_LIMIT_KB=$((2 * 1024 * 1024))  # 2 GB

# Colors (disabled if not a terminal)
if [ -t 1 ]; then
    RED='\033[0;31m'
    GREEN='\033[0;32m'
    YELLOW='\033[0;33m'
    BLUE='\033[0;34m'
    NC='\033[0m' # No Color
else
    RED=''
    GREEN=''
    YELLOW=''
    BLUE=''
    NC=''
fi

# Options
VERBOSE=0
KEEP_FILES=0
TAP_FORMAT=0
COMPILE_ONLY=0
DEFAULT_OPT=0
TEST_PATTERN=""

# Statistics
TOTAL=0
PASSED=0
FAILED=0
SKIPPED=0

# Parse arguments
while [[ $# -gt 0 ]]; do
    case $1 in
        -v|--verbose)
            VERBOSE=1
            shift
            ;;
        -k|--keep)
            KEEP_FILES=1
            shift
            ;;
        -t|--tap)
            TAP_FORMAT=1
            shift
            ;;
        -c|--compile)
            COMPILE_ONLY=1
            shift
            ;;
        --default|--default-opt)
            DEFAULT_OPT=1
            shift
            ;;
        --cached)
            export STRADA_TEST_CACHED=1
            shift
            ;;
        -h|--help)
            head -20 "$0" | tail -19
            exit 0
            ;;
        *)
            TEST_PATTERN="$1"
            shift
            ;;
    esac
done

if [ -n "${STRADA_TEST_DEFAULT_OPT:-}" ] && [ "$STRADA_TEST_DEFAULT_OPT" != "0" ]; then
    DEFAULT_OPT=1
fi
if [ "$DEFAULT_OPT" -eq 1 ]; then
    export STRADA_TEST_DEFAULT_OPT=1
    export STRADA_TEST_AUDIT_OPTS="${STRADA_TEST_AUDIT_OPTS:--O0 -O2}"
    export STRADA_TEST_GCC_OPT="${STRADA_TEST_GCC_OPT:--O2}"
else
    export STRADA_TEST_DEFAULT_OPT=0
    export STRADA_DEFAULT_OPT="${STRADA_DEFAULT_OPT:-0}"
    export STRADA_TEST_AUDIT_OPTS="${STRADA_TEST_AUDIT_OPTS:--O0}"
    export STRADA_TEST_GCC_OPT="${STRADA_TEST_GCC_OPT:--O0}"
fi

# Create build directory
mkdir -p "$BUILD_DIR"

# Tests that passed before (see pass_cache.sh)
. "$SCRIPT_DIR/pass_cache.sh"
PC_HITS="$BUILD_DIR/cache_hits"

# Cleanup function
cleanup() {
    if [ $KEEP_FILES -eq 0 ]; then
        rm -rf "$BUILD_DIR"
    else
        echo "Test files kept in: $BUILD_DIR"
    fi
}
trap cleanup EXIT

# Logging functions
# A suite file with a line "# PARTS: N" runs as N jobs at the same time, each
# taking every N-th test. The test_* helpers ask here whose turn it is; tests
# written out in such a file must ask too (if suite_turn; then ...).
SUITE_PART=0
SUITE_PARTS=1
SUITE_COUNT=0
suite_turn() {
    SUITE_COUNT=$((SUITE_COUNT + 1))
    [ $(((SUITE_COUNT - 1) % SUITE_PARTS)) -eq "$SUITE_PART" ]
}

log_info() {
    if [ $TAP_FORMAT -eq 0 ]; then
        echo -e "${BLUE}[INFO]${NC} $1"
    fi
}

log_pass() {
    if [ $TAP_FORMAT -eq 1 ]; then
        echo "ok $TOTAL - $1"
    else
        echo -e "${GREEN}[PASS]${NC} $1"
    fi
}

log_fail() {
    if [ $TAP_FORMAT -eq 1 ]; then
        echo "not ok $TOTAL - $1"
        if [ -n "$2" ]; then
            echo "  # $2"
        fi
    else
        echo -e "${RED}[FAIL]${NC} $1"
        if [ -n "$2" ]; then
            echo -e "       ${RED}$2${NC}"
            # a delegated script's log is deleted with the build directory:
            # keep what failed in the suite's own output
            local lf_log="${2#see }"
            if [ "$lf_log" != "$2" ] && [ -f "$lf_log" ]; then
                grep -E '^(FAIL|not ok|\[FAIL\])' -A 3 "$lf_log" | head -40 | cut -c1-600 | sed 's/^/         | /'
            fi
        fi
    fi
}

log_skip() {
    if [ $TAP_FORMAT -eq 1 ]; then
        echo "ok $TOTAL - $1 # SKIP $2"
    else
        echo -e "${YELLOW}[SKIP]${NC} $1 - $2"
    fi
}

# Check if stradac exists
check_compiler() {
    if [ ! -x "$STRADAC" ]; then
        echo "Error: Strada compiler not found at $STRADAC"
        echo "Run 'make' first to build the compiler."
        exit 1
    fi
}

# Compile a Strada file
# Returns: 0 on success, 1 on failure
# PC_WHAT (set by the caller): what is checked about the program, with the
# expected result; empty: always run
compile_strada() {
    local src="$1"
    local name="$2"
    local c_file="$BUILD_DIR/${name}.c"
    local exe_file="$BUILD_DIR/${name}"

    # Same compiler, test and library as when it passed: not even compiled to C
    PC_SKIP=0
    PC_KEY=""
    PC_KEY2=""
    if [ -n "$PC_WHAT" ] && pc_own_text "$src" && pc_pure_src "$src"; then
        pc_key "source|$PC_COMPILER|$PC_WHAT|$STRADAC_TEST_FLAGS|$name" "$src"
        if pc_hit; then PC_SKIP=1; return 0; fi
        PC_KEY2="$PC_KEY"
        PC_KEY=""
    fi

    # Compile Strada to C (with memory limit to prevent OOM)
    if ! timeout 30 bash -c "ulimit -v $STRADAC_MEM_LIMIT_KB 2>/dev/null; exec \"\$@\"" _ "$STRADAC" $STRADAC_TEST_FLAGS "$src" "$c_file" > "$BUILD_DIR/${name}_strada.log" 2>&1; then
        return 1
    fi

    # Pick up import_object/import_archive sibling files so `use Foo;`
    # auto-detected libs link cleanly (mirrors the strada driver's logic).
    local extra_link=""
    if grep -q '__STRADA_OBJECT_FILES__:' "$c_file" 2>/dev/null; then
        extra_link="$extra_link $(grep '__STRADA_OBJECT_FILES__:' "$c_file" | sed 's/.*__STRADA_OBJECT_FILES__: *//' | sed 's/ *\*\///')"
    fi
    if grep -q '__STRADA_ARCHIVE_FILES__:' "$c_file" 2>/dev/null; then
        extra_link="$extra_link $(grep '__STRADA_ARCHIVE_FILES__:' "$c_file" | sed 's/.*__STRADA_ARCHIVE_FILES__: *//' | sed 's/ *\*\///')"
    fi
    # And extern-C library deps the source advertised via link_lib.
    if grep -q '__STRADA_LINK_LIBS__:' "$c_file" 2>/dev/null; then
        for lib in $(grep '__STRADA_LINK_LIBS__:' "$c_file" | sed 's/.*__STRADA_LINK_LIBS__: *//' | sed 's/ *\*\///'); do
            extra_link="$extra_link -l$lib"
        done
    fi
    # If Eval.o/Eval.a is linked or generated C uses VM APIs, also link the
    # pre-compiled VM objects (mirrors strada-driver.strada).
    if [[ " $extra_link " == *"/Eval.o "* || " $extra_link " == *" Eval.o "* || \
          " $extra_link " == *"/Eval.a "* || " $extra_link " == *" Eval.a "* ]] || \
       grep -qE '(#include[[:space:]]*"vm(_compiler)?\.h"|vm_compile_program|vm_execute|vm_new\()' "$c_file" 2>/dev/null; then
        if [ -f "$PROJECT_DIR/runtime/vm.o" ] && [ -f "$PROJECT_DIR/runtime/vm_compiler.o" ]; then
            extra_link="$extra_link $PROJECT_DIR/runtime/vm.o $PROJECT_DIR/runtime/vm_compiler.o"
            case " ${EXTRA_LDFLAGS:-} $extra_link " in
                *" -lpthread "*) ;;
                *) extra_link="$extra_link -lpthread" ;;
            esac
        fi
    fi

    # An unchanged test that passed: the caller sees PC_SKIP=1 and does not run it
    # (the C holds every function of the modules it uses; a test whose own text
    # does nothing outside does not call theirs that do)
    if [ -n "$PC_WHAT" ] && { pc_pure "$c_file" || pc_pure_src "$src"; }; then
        local link_files=""
        for lf in $extra_link; do [ -f "$lf" ] && link_files="$link_files $lf"; done
        pc_key "$PC_WHAT|$extra_link" "$c_file" $link_files
        if pc_hit; then pc_store; PC_SKIP=1; return 0; fi
    fi

    # Fast path: compile with tcc (≈100x faster than gcc), link with gcc.
    # Mirrors the `strada --tcc` driver path: swap the runtime header for the
    # stripped tcc-parsable one, tcc -c, re-weaken the OOP-init hook symbols
    # tcc drops, then gcc links the object against the real (gcc-built) runtime.
    # ANY failure falls through to the gcc path below, so tcc-incompatible
    # generated C still compiles correctly. Enable with STRADA_TEST_TCC=1.
    if [ "${STRADA_TEST_TCC:-0}" = "1" ] && command -v tcc >/dev/null 2>&1; then
        local tcc_c="$BUILD_DIR/${name}.tcc.c"
        local tcc_o="$BUILD_DIR/${name}.tcc.o"
        sed 's/strada_runtime\.h/strada_runtime_tcc.h/' "$c_file" > "$tcc_c"
        if tcc -c "$tcc_c" -I"$RUNTIME_H" -o "$tcc_o" > "$BUILD_DIR/${name}_tcc.log" 2>&1; then
            if command -v objcopy >/dev/null 2>&1; then
                for ws in $(grep '__attribute__((weak))' "$tcc_c" 2>/dev/null | grep -oE '[A-Za-z_][A-Za-z0-9_]*\(' | tr -d '(' | grep -v '^__attribute__$' | sort -u); do
                    objcopy --weaken-symbol="$ws" "$tcc_o" 2>/dev/null
                done
            fi
            if $GCC -fno-lto $FASTLD -rdynamic -Wl,-z,noexecstack -o "$exe_file" "$tcc_o" $extra_link "$RUNTIME" -I"$RUNTIME_H" -ldl -lm -lpthread ${EXTRA_LDFLAGS:-} > "$BUILD_DIR/${name}_gcc.log" 2>&1; then
                return 0
            fi
        fi
        # tcc compile or link failed — fall through to the gcc path.
    fi

    # Compile C to executable.
    # -rdynamic: exports symbols so shared libraries can use the executable's runtime.
    # Speed flags (safe at gcc-default -O0 with no -g):
    #   -pipe                              pipes between gcc passes (no temp files)
    #   -fno-var-tracking{,-assignments}   skip debug variable tracking
    #   -fno-stack-protector               skip stack canary instrumentation
    #   -fno-asynchronous-unwind-tables    skip C++ unwind info
    # Cuts ~30-60s off the full 148-test suite vs the pre-flags default.
    # Compiled and linked as two commands: ccache never caches a command that
    # links. The compile runs from inside BUILD_DIR on a relative file name,
    # because BUILD_DIR contains this run's PID and an absolute path would
    # change the preprocessed line markers (a cache miss) on every run.
    local cflags="-fno-lto -pipe -fno-var-tracking -fno-var-tracking-assignments -fno-stack-protector -fno-asynchronous-unwind-tables"
    if ! (cd "$BUILD_DIR" && $GCC $cflags -c "${name}.c" -o "${name}.o" -I"$RUNTIME_H") > "$BUILD_DIR/${name}_gcc.log" 2>&1; then
        return 2
    fi
    if ! $GCC -fno-lto $FASTLD -rdynamic -o "$exe_file" "$BUILD_DIR/${name}.o" $extra_link "$RUNTIME" -ldl -lm ${EXTRA_LDFLAGS:-} >> "$BUILD_DIR/${name}_gcc.log" 2>&1; then
        return 2
    fi

    return 0
}

# Run a compiled program
# Returns: exit code of the program
run_program() {
    local name="$1"
    shift
    local exe_file="$BUILD_DIR/${name}"
    local timeout_secs="${1:-5}"

    timeout "$timeout_secs" "$exe_file" > "$BUILD_DIR/${name}.out" 2>&1
    return $?
}

# Compare output with expected
# Returns: 0 if match, 1 if different
compare_output() {
    local name="$1"
    local expected="$2"
    local actual="$BUILD_DIR/${name}.out"

    if [ -f "$expected" ]; then
        diff -q "$expected" "$actual" > /dev/null 2>&1
        return $?
    else
        # Expected is a string
        echo "$expected" | diff -q - "$actual" > /dev/null 2>&1
        return $?
    fi
}

# ============================================================
# Test Types
# ============================================================

# Test: Compile only (no execution)
test_compile() {
    suite_turn || return 0
    local src="$1"
    local name="$2"
    local desc="${3:-$name}"

    TOTAL=$((TOTAL + 1))

    PC_WHAT="compile"
    if compile_strada "$src" "$name"; then
        PC_WHAT=""
        pc_store
        PASSED=$((PASSED + 1))
        log_pass "compile: $desc"
        return 0
    else
        PC_WHAT=""
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${name}_strada.log" 2>/dev/null | head -1)
        log_fail "compile: $desc" "$err"
        return 1
    fi
}

# Test: Compile and run (expect exit 0)
test_run() {
    suite_turn || return 0
    local src="$1"
    local name="$2"
    local desc="${3:-$name}"
    local timeout="${4:-5}"

    TOTAL=$((TOTAL + 1))

    PC_WHAT="run"
    if ! compile_strada "$src" "$name"; then
        PC_WHAT=""
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${name}_strada.log" 2>/dev/null | head -1)
        log_fail "run: $desc" "Compile failed: $err"
        return 1
    fi
    PC_WHAT=""
    if [ "$PC_SKIP" = 1 ]; then
        PASSED=$((PASSED + 1))
        log_pass "run: $desc"
        return 0
    fi

    if run_program "$name" "$timeout"; then
        PASSED=$((PASSED + 1))
        pc_store
        log_pass "run: $desc"
        return 0
    else
        local exit_code=$?
        FAILED=$((FAILED + 1))
        if [ $exit_code -eq 124 ]; then
            log_fail "run: $desc" "Timeout after ${timeout}s"
        else
            log_fail "run: $desc" "Exit code: $exit_code"
        fi
        return 1
    fi
}

# Test: Compile, run, and check output
test_output() {
    suite_turn || return 0
    local src="$1"
    local name="$2"
    local expected="$3"
    local desc="${4:-$name}"
    local timeout="${5:-5}"

    TOTAL=$((TOTAL + 1))

    PC_WHAT="output|$( [ -f "$expected" ] && cat "$expected" || echo "$expected" )"
    if ! compile_strada "$src" "$name"; then
        PC_WHAT=""
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${name}_strada.log" 2>/dev/null | head -1)
        log_fail "output: $desc" "Compile failed: $err"
        return 1
    fi
    PC_WHAT=""
    if [ "$PC_SKIP" = 1 ]; then
        PASSED=$((PASSED + 1))
        log_pass "output: $desc"
        return 0
    fi

    run_program "$name" "$timeout"
    local exit_code=$?

    if [ $exit_code -eq 124 ]; then
        FAILED=$((FAILED + 1))
        log_fail "output: $desc" "Timeout after ${timeout}s"
        return 1
    fi

    if compare_output "$name" "$expected"; then
        PASSED=$((PASSED + 1))
        pc_store
        log_pass "output: $desc"
        return 0
    else
        FAILED=$((FAILED + 1))
        log_fail "output: $desc" "Output mismatch"
        if [ $VERBOSE -eq 1 ]; then
            echo "Expected:"
            echo "$expected" | head -5
            echo "Got:"
            cat "$BUILD_DIR/${name}.out" | head -5
        fi
        return 1
    fi
}

# Test: Check specific exit code
test_exit_code() {
    suite_turn || return 0
    local src="$1"
    local name="$2"
    local expected_code="$3"
    local desc="${4:-$name}"

    TOTAL=$((TOTAL + 1))

    PC_WHAT="exit|$expected_code"
    if ! compile_strada "$src" "$name"; then
        PC_WHAT=""
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${name}_strada.log" 2>/dev/null | head -1)
        log_fail "exit: $desc" "Compile failed: $err"
        return 1
    fi
    PC_WHAT=""
    if [ "$PC_SKIP" = 1 ]; then
        PASSED=$((PASSED + 1))
        log_pass "exit: $desc (code=$expected_code)"
        return 0
    fi

    run_program "$name" 5
    local actual_code=$?

    if [ $actual_code -eq $expected_code ]; then
        PASSED=$((PASSED + 1))
        pc_store
        log_pass "exit: $desc (code=$expected_code)"
        return 0
    else
        FAILED=$((FAILED + 1))
        log_fail "exit: $desc" "Expected exit $expected_code, got $actual_code"
        return 1
    fi
}

# Test: Check output contains pattern
test_output_contains() {
    suite_turn || return 0
    local src="$1"
    local name="$2"
    local pattern="$3"
    local desc="${4:-$name}"

    TOTAL=$((TOTAL + 1))

    PC_WHAT="contains|$pattern"
    if ! compile_strada "$src" "$name"; then
        PC_WHAT=""
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${name}_strada.log" 2>/dev/null | head -1)
        log_fail "contains: $desc" "Compile failed: $err"
        return 1
    fi
    PC_WHAT=""
    if [ "$PC_SKIP" = 1 ]; then
        PASSED=$((PASSED + 1))
        log_pass "contains: $desc"
        return 0
    fi

    run_program "$name" 5

    if grep -q "$pattern" "$BUILD_DIR/${name}.out" 2>/dev/null; then
        PASSED=$((PASSED + 1))
        pc_store
        log_pass "contains: $desc"
        return 0
    else
        FAILED=$((FAILED + 1))
        log_fail "contains: $desc" "Pattern not found: $pattern"
        return 1
    fi
}

# Test: Check that program fails with expected stderr pattern (for exception tests)
test_exception_output() {
    suite_turn || return 0
    local src="$1"
    local name="$2"
    local pattern="$3"
    local desc="${4:-$name}"

    TOTAL=$((TOTAL + 1))

    PC_WHAT="exception|$pattern"
    if ! compile_strada "$src" "$name"; then
        PC_WHAT=""
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${name}_strada.log" 2>/dev/null | head -1)
        log_fail "exception: $desc" "Compile failed: $err"
        return 1
    fi
    PC_WHAT=""
    if [ "$PC_SKIP" = 1 ]; then
        PASSED=$((PASSED + 1))
        log_pass "exception: $desc"
        return 0
    fi

    run_program "$name" 5
    local exit_code=$?

    # Check that the program exited with non-zero (exception was thrown)
    if [ $exit_code -eq 0 ]; then
        FAILED=$((FAILED + 1))
        log_fail "exception: $desc" "Expected non-zero exit, got 0"
        return 1
    fi

    # Check that output contains the expected pattern
    if grep -q "$pattern" "$BUILD_DIR/${name}.out" 2>/dev/null; then
        PASSED=$((PASSED + 1))
        pc_store
        log_pass "exception: $desc"
        return 0
    else
        FAILED=$((FAILED + 1))
        log_fail "exception: $desc" "Pattern not found: $pattern"
        if [ $VERBOSE -eq 1 ]; then
            echo "  Actual output:"
            cat "$BUILD_DIR/${name}.out" 2>/dev/null | head -20 | sed 's/^/    /'
        fi
        return 1
    fi
}

# Skip a test
test_skip() {
    suite_turn || return 0
    local name="$1"
    local reason="$2"

    TOTAL=$((TOTAL + 1))
    SKIPPED=$((SKIPPED + 1))
    log_skip "$name" "$reason"
}

# Test: import_lib test (requires compiling a library to .so first)
test_import_lib() {
    suite_turn || return 0
    local src="$1"
    local name="$2"
    local lib_src="$3"
    local lib_name="$4"
    local desc="${5:-$name}"
    local timeout_secs="${6:-5}"

    TOTAL=$((TOTAL + 1))

    # First compile the library to .so file in examples dir
    local lib_c="$EXAMPLES_DIR/${lib_name}.c"
    local lib_so="$EXAMPLES_DIR/${lib_name}.so"

    # Compile library source to C
    if ! timeout 30 bash -c "ulimit -v $STRADAC_MEM_LIMIT_KB 2>/dev/null; exec \"\$@\"" _ "$STRADAC" "$lib_src" "$lib_c" > "$BUILD_DIR/${lib_name}_strada.log" 2>&1; then
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${lib_name}_strada.log" 2>/dev/null | head -1)
        log_fail "run: $desc" "Library compile failed: $err"
        return 1
    fi

    # Compile library C to .so
    # Note: Don't include runtime source - the library uses the executable's runtime symbols
    # Speed flags (same as the main compile above) — safe at gcc-default -O0 / no -g.
    if ! $GCC -shared -fPIC -pipe -fno-var-tracking -fno-var-tracking-assignments -fno-stack-protector -fno-asynchronous-unwind-tables "$lib_c" -o "$lib_so" -I"$RUNTIME_H" -ldl -lm > "$BUILD_DIR/${lib_name}_gcc.log" 2>&1; then
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${lib_name}_gcc.log" 2>/dev/null | head -1)
        log_fail "run: $desc" "Library .so compile failed: $err"
        return 1
    fi

    # Create examples directory in BUILD_DIR and symlink the .so file
    # This ensures the relative path "examples/LibName.so" works when running from BUILD_DIR
    mkdir -p "$BUILD_DIR/examples"
    ln -sf "$lib_so" "$BUILD_DIR/examples/${lib_name}.so"

    # Now compile and run the test
    if ! compile_strada "$src" "$name"; then
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${name}_strada.log" 2>/dev/null | head -1)
        log_fail "run: $desc" "Compile failed: $err"
        return 1
    fi

    run_program "$name" "$timeout_secs"
    local exit_code=$?

    if [ $exit_code -eq 0 ]; then
        PASSED=$((PASSED + 1))
        log_pass "run: $desc"
        return 0
    else
        FAILED=$((FAILED + 1))
        log_fail "run: $desc" "Exit code: $exit_code"
        if [ $VERBOSE -eq 1 ]; then
            cat "$BUILD_DIR/${name}.out" | head -20
        fi
        return 1
    fi
}

# Test: import_object test (requires compiling a library to .o first)
test_import_object() {
    suite_turn || return 0
    local src="$1"
    local name="$2"
    local lib_src="$3"
    local lib_name="$4"
    local desc="${5:-$name}"
    local timeout_secs="${6:-5}"

    TOTAL=$((TOTAL + 1))

    # First compile the library to .o file in examples dir
    local lib_c="$EXAMPLES_DIR/${lib_name}.c"
    local lib_o="$EXAMPLES_DIR/${lib_name}.o"

    # Compile library source to C
    if ! timeout 30 bash -c "ulimit -v $STRADAC_MEM_LIMIT_KB 2>/dev/null; exec \"\$@\"" _ "$STRADAC" "$lib_src" "$lib_c" > "$BUILD_DIR/${lib_name}_strada.log" 2>&1; then
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${lib_name}_strada.log" 2>/dev/null | head -1)
        log_fail "run: $desc" "Library compile failed: $err"
        return 1
    fi

    # Compile library C to .o
    if ! gcc -c -fPIC "$lib_c" -o "$lib_o" -I"$RUNTIME_H" > "$BUILD_DIR/${lib_name}_gcc.log" 2>&1; then
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${lib_name}_gcc.log" 2>/dev/null | head -1)
        log_fail "run: $desc" "Library .o compile failed: $err"
        return 1
    fi

    # Compile test source to C
    local c_file="$BUILD_DIR/${name}.c"
    local exe_file="$BUILD_DIR/${name}"

    if ! timeout 30 bash -c "ulimit -v $STRADAC_MEM_LIMIT_KB 2>/dev/null; exec \"\$@\"" _ "$STRADAC" $STRADAC_TEST_FLAGS "$src" "$c_file" > "$BUILD_DIR/${name}_strada.log" 2>&1; then
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${name}_strada.log" 2>/dev/null | head -1)
        log_fail "run: $desc" "Compile failed: $err"
        return 1
    fi

    # Compile C to executable - INCLUDE the .o file
    if ! gcc -fno-lto -o "$exe_file" "$c_file" "$lib_o" "$RUNTIME" -I"$RUNTIME_H" -ldl -lm ${EXTRA_LDFLAGS:-} > "$BUILD_DIR/${name}_gcc.log" 2>&1; then
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${name}_gcc.log" 2>/dev/null | head -1)
        log_fail "run: $desc" "GCC compile failed: $err"
        return 1
    fi

    run_program "$name" "$timeout_secs"
    local exit_code=$?

    if [ $exit_code -eq 0 ]; then
        PASSED=$((PASSED + 1))
        log_pass "run: $desc"
        return 0
    else
        FAILED=$((FAILED + 1))
        log_fail "run: $desc" "Exit code: $exit_code"
        if [ $VERBOSE -eq 1 ]; then
            cat "$BUILD_DIR/${name}.out" | head -20
        fi
        return 1
    fi
}

# Test: import_archive test (requires compiling a library to .a first)
test_import_archive() {
    suite_turn || return 0
    local src="$1"
    local name="$2"
    local lib_src="$3"
    local lib_name="$4"
    local desc="${5:-$name}"
    local timeout_secs="${6:-5}"

    TOTAL=$((TOTAL + 1))

    # First compile the library to .a file in examples dir
    local lib_c="$EXAMPLES_DIR/${lib_name}.c"
    local lib_o="$EXAMPLES_DIR/${lib_name}.o"
    local lib_runtime_o="$EXAMPLES_DIR/${lib_name}_runtime.o"
    local lib_a="$EXAMPLES_DIR/${lib_name}.a"

    # Compile library source to C
    if ! timeout 30 bash -c "ulimit -v $STRADAC_MEM_LIMIT_KB 2>/dev/null; exec \"\$@\"" _ "$STRADAC" "$lib_src" "$lib_c" > "$BUILD_DIR/${lib_name}_strada.log" 2>&1; then
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${lib_name}_strada.log" 2>/dev/null | head -1)
        log_fail "run: $desc" "Library compile failed: $err"
        return 1
    fi

    # Compile library C to .o
    if ! gcc -c -fPIC "$lib_c" -o "$lib_o" -I"$RUNTIME_H" > "$BUILD_DIR/${lib_name}_gcc.log" 2>&1; then
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${lib_name}_gcc.log" 2>/dev/null | head -1)
        log_fail "run: $desc" "Library .o compile failed: $err"
        return 1
    fi

    # Use pre-built runtime .o (may have PCRE2 embedded via --static-pcre2)
    cp "$RUNTIME" "$lib_runtime_o"

    # Create archive
    if ! ar rcs "$lib_a" "$lib_o" "$lib_runtime_o" > "$BUILD_DIR/${lib_name}_ar.log" 2>&1; then
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${lib_name}_ar.log" 2>/dev/null | head -1)
        log_fail "run: $desc" "Archive creation failed: $err"
        return 1
    fi

    # Compile test source to C
    local c_file="$BUILD_DIR/${name}.c"
    local exe_file="$BUILD_DIR/${name}"

    if ! timeout 30 bash -c "ulimit -v $STRADAC_MEM_LIMIT_KB 2>/dev/null; exec \"\$@\"" _ "$STRADAC" $STRADAC_TEST_FLAGS "$src" "$c_file" > "$BUILD_DIR/${name}_strada.log" 2>&1; then
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${name}_strada.log" 2>/dev/null | head -1)
        log_fail "run: $desc" "Compile failed: $err"
        return 1
    fi

    # Compile C to executable - archive includes runtime, so skip separate runtime
    if ! gcc -fno-lto -rdynamic -o "$exe_file" "$c_file" "$lib_a" -I"$RUNTIME_H" -ldl -lm -lpthread ${EXTRA_LDFLAGS:-} > "$BUILD_DIR/${name}_gcc.log" 2>&1; then
        FAILED=$((FAILED + 1))
        local err=$(cat "$BUILD_DIR/${name}_gcc.log" 2>/dev/null | head -1)
        log_fail "run: $desc" "GCC compile failed: $err"
        return 1
    fi

    run_program "$name" "$timeout_secs"
    local exit_code=$?

    if [ $exit_code -eq 0 ]; then
        PASSED=$((PASSED + 1))
        log_pass "run: $desc"
        return 0
    else
        FAILED=$((FAILED + 1))
        log_fail "run: $desc" "Exit code: $exit_code"
        if [ $VERBOSE -eq 1 ]; then
            cat "$BUILD_DIR/${name}.out" | head -20
        fi
        return 1
    fi
}

# ============================================================
# Main Test Execution
# ============================================================

check_compiler

if [ $TAP_FORMAT -eq 1 ]; then
    echo "TAP version 13"
fi

# what every compiled test depends on; the interpreter is added for the VM tests
pc_init "suite|$GCC|$FASTLD|$EXTRA_LDFLAGS|${STRADA_TEST_TCC:-0}|$($GCC --version 2>/dev/null | head -1)" \
    "$RUNTIME" "$RUNTIME_H/strada_runtime.h" "$RUNTIME_H/strada_runtime_tcc.h" "$PROJECT_DIR/runtime/vm.o" "$PROJECT_DIR/runtime/vm_compiler.o"

PC_COMPILER="$(sha256sum < "$STRADAC") $(pc_lib_id "$PROJECT_DIR/lib")"

log_info "Starting Strada test suite"
log_info "Compiler: $STRADAC"
log_info "Build dir: $BUILD_DIR"

# Source test definitions. Each t_*.sh suite file runs concurrently (TEST_JOBS):
# in its own subshell with a private BUILD_DIR (so per-test generated files
# never collide), reporting its counts + output to files, aggregated in stable
# order afterward. STRADA_TEST_JOBS=1 forces the old sequential path.
declare -a TEST_FILES=()
for test_file in "$SCRIPT_DIR"/t_*.sh; do
    [ -f "$test_file" ] || continue
    if [ -z "$TEST_PATTERN" ] || [[ "$(basename "$test_file")" == *"$TEST_PATTERN"* ]]; then
        TEST_FILES+=("$test_file")
    fi
done

# A job is "NAME" or "NAME~PART~PARTS" (see suite_turn)
declare -a SUITE_JOBS=()
for tf in "${TEST_FILES[@]}"; do
    b=$(basename "$tf" .sh)
    parts=$(sed -n 's/^# PARTS: \([0-9][0-9]*\)$/\1/p' "$tf" | head -1)
    if [ -z "$parts" ]; then SUITE_JOBS+=("$b"); continue; fi
    for ((k = 0; k < parts; k++)); do SUITE_JOBS+=("$b~$k~$parts"); done
done

# The slowest jobs first (times of the last run), so that no long one is left
# for the end; jobs without a time go first
SUITE_TIMES="$PC_DIR/../suite-times"
if [ "${#SUITE_JOBS[@]}" -gt 1 ] && [ -f "$SUITE_TIMES" ]; then
    mapfile -t JOB_ORDER < <(for b in "${SUITE_JOBS[@]}"; do
        t=$(awk -v n="$b" '$2 == n {print $1; exit}' "$SUITE_TIMES")
        echo "${t:-9999} $b"
    done | sort -rn | cut -d' ' -f2-)
else
    JOB_ORDER=("${SUITE_JOBS[@]}")
fi

run_suite_job() {   # $1 = job, $2 = result-counts file (stdout already redirected)
    PASSED=0; FAILED=0; SKIPPED=0; TOTAL=0
    local rs_t0="$EPOCHREALTIME" rs_file="${1%%~*}"
    if [ "$rs_file" != "$1" ]; then
        SUITE_PARTS="${1##*~}"
        SUITE_PART="${1#*~}"; SUITE_PART="${SUITE_PART%~*}"
    fi
    BUILD_DIR="$BUILD_DIR/$1"
    mkdir -p "$BUILD_DIR"
    source "$SCRIPT_DIR/$rs_file.sh"
    echo "$PASSED $FAILED $SKIPPED $TOTAL" > "$2"
    echo "$rs_t0 $EPOCHREALTIME $1" > "${2%.res}.time"
}

# Parallel only when not emitting TAP — parallel restarts per-file test
# numbering, which a TAP consumer would mis-read; TAP runs stay sequential.
if [ "${#TEST_FILES[@]}" -gt 0 ] && [ "$TEST_JOBS" -gt 1 ] && [ "${TAP_FORMAT:-0}" -ne 1 ]; then
    active=0
    for b in "${JOB_ORDER[@]}"; do
        run_suite_job "$b" "$BUILD_DIR/$b.res" > "$BUILD_DIR/$b.out" 2>&1 &
        active=$((active + 1))
        if [ "$active" -ge "$TEST_JOBS" ]; then wait -n 2>/dev/null || wait; active=$((active - 1)); fi
    done
    wait
    for b in "${SUITE_JOBS[@]}"; do
        [ -f "$BUILD_DIR/$b.out" ] && cat "$BUILD_DIR/$b.out"
        if [ -f "$BUILD_DIR/$b.res" ]; then
            read p f s t < "$BUILD_DIR/$b.res"
            PASSED=$((PASSED + p)); FAILED=$((FAILED + f)); SKIPPED=$((SKIPPED + s)); TOTAL=$((TOTAL + t))
        else
            log_fail "$b" "ended without a result"
            FAILED=$((FAILED + 1)); TOTAL=$((TOTAL + 1))
        fi
    done
else
    for tf in "${TEST_FILES[@]}"; do source "$tf"; done
fi

# If no test files found, run default tests on examples
if [ $TOTAL -eq 0 ]; then
    log_info "Running compile tests on all examples..."

    for src in "$EXAMPLES_DIR"/*.strada; do
        name=$(basename "$src" .strada)

        # Skip if pattern doesn't match
        if [ -n "$TEST_PATTERN" ] && [[ "$name" != *"$TEST_PATTERN"* ]]; then
            continue
        fi

        # Skip server programs (they run indefinitely)
        case "$name" in
            prefork_server|simple_select_server|web_server|web_server_select|test_socket_server)
                test_skip "$name" "Server program (runs indefinitely)"
                continue
                ;;
            test_test_framework_fails|test_exit_error)
                test_skip "$name" "Intentionally exits nonzero (covered by registered exit-code tests)"
                continue
                ;;
        esac

        if [ $COMPILE_ONLY -eq 1 ]; then
            test_compile "$src" "$name"
        else
            test_run "$src" "$name" "$name" 3
        fi
    done
fi

if [ "$PC_ON" = 1 ]; then
    log_info "$(cat "$PC_HITS" 2>/dev/null | wc -l) tests not run: unchanged since they passed"
fi
# Seconds per suite file, slowest first (complete runs only)
if [ -z "$TEST_PATTERN" ] && ls "$BUILD_DIR"/*.time > /dev/null 2>&1; then
    cat "$BUILD_DIR"/*.time | awk '{printf "%.1f %s\n", $2 - $1, $3}' | sort -rn > "$SUITE_TIMES.$$" && mv "$SUITE_TIMES.$$" "$SUITE_TIMES"
    log_info "Slowest: $(head -8 "$SUITE_TIMES" | awk '{printf "%s%s %ss", (NR > 1 ? ", " : ""), $2, $1}')"
fi

# Print summary
echo ""
if [ $TAP_FORMAT -eq 1 ]; then
    echo "1..$TOTAL"
else
    echo "========================================"
    echo -e "Tests: $TOTAL  ${GREEN}Passed: $PASSED${NC}  ${RED}Failed: $FAILED${NC}  ${YELLOW}Skipped: $SKIPPED${NC}"
    echo "========================================"
fi

# Exit with failure if any tests failed
if [ $FAILED -gt 0 ]; then
    exit 1
fi
exit 0
