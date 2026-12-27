#!/bin/bash
# t_bits.sh — unsigned bit operators
#
# Delegates to t/bits_test/run.sh: bit operators and % on values around the
# 64-bit limits, untyped and `int`, compiled and in the VM, against Perl.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
ts_script="$SCRIPT_DIR/bits_test/run.sh"
if [ ! -x "$ts_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "bits" "runner not executable: $ts_script"
else
    ts_log="$BUILD_DIR/bits.log"
    if "$ts_script" > "$ts_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "bits (unsigned bit operators and %; matches Perl)"
    else
        FAILED=$((FAILED + 1))
        log_fail "bits" "see $ts_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$ts_log"
        fi
    fi
fi
