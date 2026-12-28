#!/bin/bash
# t_random_programs.sh — finds of random-program testing
#
# Delegates to t/random_programs_test/run.sh: reduced cases
# compiled and through the VM (JIT on and off), then a fixed sample of
# random programs in which both must agree.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
rp_script="$SCRIPT_DIR/random_programs_test/run.sh"
if [ ! -x "$rp_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "random-programs" "runner not executable: $rp_script"
else
    rp_log="$BUILD_DIR/random_programs.log"
    if "$rp_script" > "$rp_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "random-programs (reduced finds compiled and in the VM; a sample of random programs agrees)"
    else
        FAILED=$((FAILED + 1))
        log_fail "random-programs" "see $rp_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$rp_log"
        fi
    fi
fi
