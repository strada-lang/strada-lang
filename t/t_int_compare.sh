#!/bin/bash
# t_int_compare.sh — numeric comparison is exact for integers
#
# Delegates to t/int_compare_test/run.sh: every pair of twelve integers
# around 2^53, 2^62, 2^63 and 2^64, through every operand form and
# operator, compiled and in the VM, against Perl's output.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
ts_script="$SCRIPT_DIR/int_compare_test/run.sh"
if [ ! -x "$ts_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "int-compare" "runner not executable: $ts_script"
else
    ts_log="$BUILD_DIR/int_compare.log"
    if "$ts_script" > "$ts_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "int-compare (integers compare exactly; matches Perl)"
    else
        FAILED=$((FAILED + 1))
        log_fail "int-compare" "see $ts_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$ts_log"
        fi
    fi
fi
