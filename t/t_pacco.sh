#!/bin/bash
# t_pacco.sh: the package manager, from end to end (t/pacco_test/run.sh, offline).
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
pk_script="$SCRIPT_DIR/pacco_test/run.sh"
if [ ! -x "$pk_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "pacco" "runner not executable: $pk_script"
else
    pk_log="$BUILD_DIR/pacco_test.log"
    if "$pk_script" > "$pk_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "pacco (packages: publish, install, update, registry check)"
    else
        FAILED=$((FAILED + 1))
        log_fail "pacco" "see $pk_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$pk_log"
        fi
    fi
fi
