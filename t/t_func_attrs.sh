#!/bin/bash
# t_func_attrs.sh — function attributes across files
#
# Delegates to t/func_attrs_test/run.sh: an inherited handler across modules,
# compiled and in the VM, inside a shared library, and the refusal of
# attributes in a module object.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
fa_script="$SCRIPT_DIR/func_attrs_test/run.sh"
if [ ! -x "$fa_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "function attributes across files" "runner not executable: $fa_script"
else
    fa_log="$BUILD_DIR/func_attrs_test.log"
    if "$fa_script" > "$fa_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "function attributes across files"
    else
        FAILED=$((FAILED + 1))
        log_fail "function attributes across files" "see $fa_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$fa_log"
        fi
    fi
fi
