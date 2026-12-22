#!/bin/bash
# t_pch.sh — precompiled runtime header
#
# Delegates to t/pch_test/run.sh: compiles of generated C without debug
# information and without LTO use a precompiled strada_runtime.h (gcc and,
# when installed, clang); same objects, fallbacks, concurrent first use.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
ts_script="$SCRIPT_DIR/pch_test/run.sh"
if [ ! -x "$ts_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "precompiled-header" "runner not executable: $ts_script"
else
    ts_log="$BUILD_DIR/pch_test.log"
    if "$ts_script" > "$ts_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "precompiled-header (runtime header precompiled per compiler and flag set)"
    else
        FAILED=$((FAILED + 1))
        log_fail "precompiled-header" "see $ts_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$ts_log"
        fi
    fi
fi
