#!/bin/bash
#
# lib/Redis.strada and Cache::Redis on a real Redis server (2026-12-26). Starts
# a server of its own, in a temporary directory on a free port of 127.0.0.1,
# with a password. Skipped (exit 0) when redis-server is not on PATH.
#
# Usage: run.sh
# Exits non-zero on any failure.

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
STRADA="$REPO_DIR/strada"
if [ ! -x "$STRADA" ]; then
    echo "Build strada first (run 'make' in $REPO_DIR)" >&2
    exit 2
fi
if ! command -v redis-server > /dev/null 2>&1; then
    echo "skip - no redis-server"
    exit 0
fi
WORK="$(mktemp -d)"
SERVER_PID=""
stop_server() {
    if [ -n "$SERVER_PID" ]; then
        kill "$SERVER_PID" 2> /dev/null
        wait "$SERVER_PID" 2> /dev/null
        SERVER_PID=""
    fi
}
cleanup() { stop_server; rm -rf "$WORK"; }
trap cleanup EXIT
trap 'exit 1' INT TERM
PASS=0; FAILED=0
pass() { PASS=$((PASS + 1)); echo "ok - $1"; }
fail() { FAILED=$((FAILED + 1)); echo "FAIL - $1"; }

PORT=""
start_server() {
    PORT=""
    for try in 1 2 3 4 5; do
        p=$((20000 + (RANDOM % 20000)))
        (exec 3<> "/dev/tcp/127.0.0.1/$p") 2> /dev/null && continue
        redis-server --bind 127.0.0.1 --port "$p" --unixsocket "$WORK/redis.sock" --requirepass "for-the-test" \
            --save "" --appendonly no --dir "$WORK" --enable-debug-command yes > "$WORK/server.log" 2>&1 &
        SERVER_PID=$!
        for i in $(seq 1 100); do
            kill -0 "$SERVER_PID" 2> /dev/null || break
            if grep -qi "ready to accept connections" "$WORK/server.log"; then PORT=$p; return 0; fi
            sleep 0.05
        done
        stop_server
    done
    fail "the server does not start"; tail -5 "$WORK/server.log"
    return 1
}
for t in redis_real cache_redis; do
    [ -f "$SCRIPT_DIR/$t.strada" ] || continue
    if ! (cd "$REPO_DIR" && "$STRADA" -O0 --no-use-artifacts -o "$WORK/$t" "$SCRIPT_DIR/$t.strada") > "$WORK/build.log" 2>&1; then
        fail "build $t"; tail -20 "$WORK/build.log"; continue
    fi
    for mode in compiled vm; do
        start_server || break
        cmd=("$WORK/$t")
        if [ $mode = vm ]; then
            cmd=("$REPO_DIR/interpreter/strada-interp" "$SCRIPT_DIR/$t.strada")
            if [ ! -x "${cmd[0]}" ]; then stop_server; continue; fi
        fi
        if (cd "$REPO_DIR" && timeout 120 "${cmd[@]}" "127.0.0.1:$PORT" "$WORK/redis.sock" "for-the-test") > "$WORK/out" 2>&1 && grep -q "^PASS" "$WORK/out"; then
            pass "$t ($mode, $(grep -c '^ok' "$WORK/out") checks)"
        else
            fail "$t ($mode)"; grep -v "^ok" "$WORK/out" | head -30
        fi
        stop_server
    done
done
echo "passed $PASS, failed $FAILED"
[ $FAILED -eq 0 ]
