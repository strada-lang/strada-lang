#!/bin/bash
# t_perl_cases.sh — short Perl cases and the value/place grid
#
# Delegates to t/perl_cases_test/run.sh: 4,898 cases against Perl's output,
# compiled and through the VM.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
pc_t_script="$SCRIPT_DIR/perl_cases_test/run.sh"
if [ ! -x "$pc_t_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "perl-cases" "runner not executable: $pc_t_script"
else
    pc_t_log="$BUILD_DIR/perl_cases.log"
    if "$pc_t_script" > "$pc_t_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "perl-cases (4,898 short cases give what Perl gives, compiled and VM)"
    else
        FAILED=$((FAILED + 1))
        log_fail "perl-cases" "see $pc_t_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$pc_t_log"
        fi
    fi
fi
