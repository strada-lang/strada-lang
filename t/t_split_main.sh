#!/bin/bash
# t_split_main.sh — `strada --split-main` (sharded C) builds
#
# Delegates to t/split_main_test/run.sh: builds a program and a --shared
# library with --split-main (the C written as up to 25 files, compiled in
# parallel) and checks they behave like the one-file build, that rebuilds
# recompile only changed shards, and that conflicting options are errors.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
ts_script="$SCRIPT_DIR/split_main_test/run.sh"
if [ ! -x "$ts_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "split-main" "runner not executable: $ts_script"
else
    ts_log="$BUILD_DIR/split_main.log"
    if "$ts_script" > "$ts_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "split-main (sharded executable and --shared match the one-file build)"
    else
        FAILED=$((FAILED + 1))
        log_fail "split-main" "see $ts_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$ts_log"
        fi
    fi
fi
