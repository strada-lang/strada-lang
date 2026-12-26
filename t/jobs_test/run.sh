#!/bin/bash
#
# DBI::Pool and Jobs on SQLite (2026-12-26), compiled and under strada-interp:
# threads sharing connections, forked worker processes, one of them killed.
# t/pg_test runs the same programs on Postgres. Skipped (exit 0) when DBI is
# built without SQLite.
#
# Usage: run.sh
# Exits non-zero on any failure.

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
STRADA="$REPO_DIR/strada"
INTERP="$REPO_DIR/interpreter/strada-interp"
if [ ! -x "$STRADA" ]; then
    echo "Build strada first (run 'make' in $REPO_DIR)" >&2
    exit 2
fi
if ! grep -q HAVE_SQLITE3 "$REPO_DIR/lib/strada_config.inc" 2> /dev/null; then
    echo "skip - DBI is built without SQLite"
    exit 0
fi
unset PG_TEST_DSN DB_TEST_DSN
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
# one NAME: compiled and in the VM; the result lines go to $WORK/NAME.res
one() {
    local t="$1" mode cmd args
    if ! (cd "$REPO_DIR" && "$STRADA" -O0 --no-use-artifacts -o "$WORK/$t" "$SCRIPT_DIR/$t.strada") > "$WORK/$t.build" 2>&1; then
        echo "FAIL - build $t"; tail -20 "$WORK/$t.build"; return
    fi
    for mode in compiled vm; do
        cmd=("$WORK/$t")
        if [ $mode = vm ]; then
            [ -x "$INTERP" ] || continue
            cmd=("$INTERP" "$SCRIPT_DIR/$t.strada")
        fi
        args=("$WORK/$t-$mode.db")
        [ $t = jobs_workers ] && args=("$WORK/$mode.trace" "$WORK/$t-$mode.db")
        (
            if (cd "$REPO_DIR" && timeout 180 "${cmd[@]}" "${args[@]}") > "$WORK/$t-$mode.out" 2>&1 && grep -q "^PASS" "$WORK/$t-$mode.out"; then
                echo "ok - $t ($mode, $(grep -c '^ok' "$WORK/$t-$mode.out") checks)"
            else
                echo "FAIL - $t ($mode)"; grep -v "^ok" "$WORK/$t-$mode.out" | head -30
            fi
        ) &
    done
    wait
}
# mostly waiting, so all of them at once
for t in dbi_pool jobs_workers; do one $t > "$WORK/$t.res" 2>&1 & done
wait
cat "$WORK"/*.res
FAILED=$(cat "$WORK"/*.res | grep -c "^FAIL")
PASS=$(cat "$WORK"/*.res | grep -c "^ok")
echo "passed $PASS, failed $FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASS" -gt 0 ]
