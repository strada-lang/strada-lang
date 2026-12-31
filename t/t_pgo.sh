#!/bin/bash
# t_pgo.sh — profile-guided builds (--pgo-record, --pgo-use)
#
# Delegates to t/pgo_test/run.sh.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
ts_script="$SCRIPT_DIR/pgo_test/run.sh"
if [ ! -x "$ts_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "pgo" "runner not executable: $ts_script"
else
    ts_log="$BUILD_DIR/pgo.log"
    if "$ts_script" > "$ts_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "pgo (--pgo-record, --pgo-use)"
    else
        FAILED=$((FAILED + 1))
        log_fail "pgo" "see $ts_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$ts_log"
        fi
    fi
fi
