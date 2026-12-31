#!/bin/bash
# t_data_services.sh: DBI and Nesso on Postgres, Redis, DBI::Pool, Jobs, a threaded server
#
# Each runner skips (and passes) what it needs and does not find, and counts
# as one test.

for sv_name in pg redis jobs thread_server; do
    TOTAL=$((TOTAL + 1))
    sv_script="$SCRIPT_DIR/${sv_name}_test/run.sh"
    if [ ! -x "$sv_script" ]; then
        FAILED=$((FAILED + 1))
        log_fail "$sv_name" "runner not executable: $sv_script"
        continue
    fi
    sv_log="$BUILD_DIR/${sv_name}_test.log"
    if "$sv_script" > "$sv_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "$sv_name (a server of its own)"
    else
        FAILED=$((FAILED + 1))
        log_fail "$sv_name" "see $sv_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$sv_log"
        fi
    fi
done
