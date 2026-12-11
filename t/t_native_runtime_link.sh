#!/bin/bash
# t_native_runtime_link.sh — library-loading programs link native runtime code
#
# Delegates to t/native_runtime_link_test/run.sh: an import_lib host built at
# -O2 links runtime/strada_runtime_native.o (no LTO bitcode, so the link does
# not recompile the whole exported runtime); -O0 and ordinary programs link
# strada_runtime.o.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
ts_script="$SCRIPT_DIR/native_runtime_link_test/run.sh"
if [ ! -x "$ts_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "native-runtime-link" "runner not executable: $ts_script"
else
    ts_log="$BUILD_DIR/native_runtime_link.log"
    if "$ts_script" > "$ts_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "native-runtime-link (library-loading -O2 programs skip runtime LTO)"
    else
        FAILED=$((FAILED + 1))
        log_fail "native-runtime-link" "see $ts_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$ts_log"
        fi
    fi
fi
