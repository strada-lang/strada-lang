#!/bin/bash
# t_logic_list.sh — A && LIST, A || LIST, A // LIST follow Perl
#
# Delegates to t/logic_list_test/run.sh: 3870 generated cases against the
# output of the same program in Perl, compiled and through the VM.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
ll_script="$SCRIPT_DIR/logic_list_test/run.sh"
if [ ! -x "$ll_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "logic-list" "runner not executable: $ll_script"
else
    ll_log="$BUILD_DIR/logic_list.log"
    if "$ll_script" > "$ll_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "logic-list (&& || // in list positions follow Perl: 3870 cases, compiled and VM)"
    else
        FAILED=$((FAILED + 1))
        log_fail "logic-list" "see $ll_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$ll_log"
        fi
    fi
fi
