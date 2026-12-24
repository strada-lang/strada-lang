#!/bin/bash
# t_tools.sh — strada-fmt, strada-lint, strada-lsp
#
# Delegates to t/tools_test/run.sh: the formatter keeps every token, the
# linter's rules and exit status, a language-server session.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
ts_script="$SCRIPT_DIR/tools_test/run.sh"
if [ ! -x "$ts_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "tools" "runner not executable: $ts_script"
else
    ts_log="$BUILD_DIR/tools_test.log"
    if "$ts_script" > "$ts_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "tools (formatter, linter, language server)"
    else
        FAILED=$((FAILED + 1))
        log_fail "tools" "see $ts_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$ts_log"
        fi
    fi
fi
