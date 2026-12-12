#!/bin/bash
# t_arg_rules.sh — argument passing follows Perl
#
# Delegates to t/arg_rules_test/run.sh: parameter lists x argument forms
# for functions, methods, closures and methods called by name, compiled and
# through the VM (JIT on and off), against the output of the same program in
# Perl.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
ar_script="$SCRIPT_DIR/arg_rules_test/run.sh"
if [ ! -x "$ar_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "arg-rules" "runner not executable: $ar_script"
else
    ar_log="$BUILD_DIR/arg_rules.log"
    if "$ar_script" > "$ar_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "arg-rules (argument passing follows Perl: 1354 calls, compiled and VM)"
    else
        FAILED=$((FAILED + 1))
        log_fail "arg-rules" "see $ar_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$ar_log"
        fi
    fi
fi
