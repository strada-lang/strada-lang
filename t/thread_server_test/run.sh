#!/bin/bash
# server.strada, compiled and in the VM (with and without its JIT): right
# answers, every object destroyed, memory that does not grow.
cd "$(dirname "$0")/../.." || exit 1
. ./config.sh
if [ "$STRADA_HAVE_SQLITE" != "1" ]; then echo "skipped: no SQLite"; exit 0; fi
secs=${SERVER_TEST_SECS:-4}
w=$(mktemp -d); trap 'rm -rf "$w"' EXIT
fail=0
t=t/thread_server_test/server.strada
STRADA_DEFAULT_OPT=${STRADA_DEFAULT_OPT:-0} ./strada -o "$w/server" "$t" > "$w/build" 2>&1 || { cat "$w/build"; exit 1; }
timeout -k 5 120 "$w/server" "$secs" 80 > "$w/c" 2>&1 || { echo "FAIL compiled"; cut -c1-300 "$w/c" | tail -20; fail=1; }
grep '^served' "$w/c"
if [ -x interpreter/strada-interp ]; then
    for m in "" --no-jit; do
        timeout -k 5 120 ./interpreter/strada-interp $m "$t" "$secs" 100 > "$w/v" 2>&1 || { echo "FAIL VM $m"; cut -c1-300 "$w/v" | tail -20; fail=1; }
        grep '^served' "$w/v"
    done
fi
exit $fail
