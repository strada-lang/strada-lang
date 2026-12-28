#!/bin/bash
# t_perl_forms.sh — common Perl forms give what Perl gives
#
# Delegates to t/perl_forms_test/run.sh: one line per case,
# compiled and through the VM (JIT on and off), against the output of the
# same programs in Perl.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
pf_script="$SCRIPT_DIR/perl_forms_test/run.sh"
if [ ! -x "$pf_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "perl-forms" "runner not executable: $pf_script"
else
    pf_log="$BUILD_DIR/perl_forms.log"
    if "$pf_script" > "$pf_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "perl-forms (aliasing, contexts, interpolation, loop control as in Perl: cases compiled and in the VM)"
    else
        FAILED=$((FAILED + 1))
        log_fail "perl-forms" "see $pf_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$pf_log"
        fi
    fi
fi
