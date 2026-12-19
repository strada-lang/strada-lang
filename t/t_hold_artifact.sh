#!/bin/bash
# t_hold_artifact.sh — operand holding across compile units
#
# Delegates to t/hold_artifact_test/run.sh: a module object built without
# holding is not linked into a program with overloads or tie, an explicit
# import_object of one warns, an object with overloads makes its consumer
# hold, and a unit without main() assumes a DESTROY exists.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
ts_script="$SCRIPT_DIR/hold_artifact_test/run.sh"
if [ ! -x "$ts_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "hold-artifact" "runner not executable: $ts_script"
else
    ts_log="$BUILD_DIR/hold_artifact.log"
    if "$ts_script" > "$ts_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "hold-artifact (operand holding across compile units)"
    else
        FAILED=$((FAILED + 1))
        log_fail "hold-artifact" "see $ts_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$ts_log"
        fi
    fi
fi
