#!/bin/bash
# t_extensions.sh — source files named .strada, .sa and .sm
#
# Delegates to t/extensions_test/run.sh: programs and modules
# under each name, their objects, the tools, and the mistakes.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
ex_script="$SCRIPT_DIR/extensions_test/run.sh"
if [ ! -x "$ex_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "extensions" "runner not executable: $ex_script"
else
    ex_log="$BUILD_DIR/extensions.log"
    if "$ex_script" > "$ex_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "extensions (.strada, .sa for programs, .sm for modules: compiler, interpreter, objects, tools)"
    else
        FAILED=$((FAILED + 1))
        log_fail "extensions" "see $ex_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$ex_log"
        fi
    fi
fi
