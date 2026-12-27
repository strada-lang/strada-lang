#!/bin/bash
#
# HTTP::Server::TLS and IO::Socket::SSL (2026-12-24): tls_server.strada
# serves HTTPS and a websocket over TLS to a forked client (its output is
# tls_server.expected), then serves curl, an outside TLS client, when curl
# is installed. A self-signed certificate is made with the openssl command.
# Compiled only. Skipped (exit 0) without OpenSSL support or the openssl
# command.
#
# Usage: run.sh [--update]   (rewrites tls_server.expected)
# Exits non-zero on any failure.

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
STRADA="$REPO_DIR/strada"
UPDATE=0
[ "${1:-}" = "--update" ] && UPDATE=1
if [ ! -x "$STRADA" ]; then
    echo "Build strada first (run 'make' in $REPO_DIR)" >&2
    exit 2
fi
if ! grep -q '^export STRADA_HAVE_SSL=1' "$REPO_DIR/config.sh" 2>/dev/null; then
    echo "skip - built without OpenSSL"
    exit 0
fi
if ! command -v openssl > /dev/null 2>&1; then
    echo "skip - no openssl command to make a certificate"
    exit 0
fi
WORK="$(mktemp -d)"
SERVER_PID=""
cleanup() {
    [ -n "$SERVER_PID" ] && kill "$SERVER_PID" 2> /dev/null
    rm -rf "$WORK"
}
trap cleanup EXIT
PASS=0; FAILED=0
pass() { PASS=$((PASS + 1)); echo "ok - $1"; }
fail() { FAILED=$((FAILED + 1)); echo "FAIL - $1"; }

if ! openssl req -x509 -newkey rsa:2048 -nodes -keyout "$WORK/key.pem" -out "$WORK/cert.pem" -days 2 -subj "/CN=localhost" > "$WORK/openssl.log" 2>&1; then
    echo "skip - openssl could not make a certificate"
    exit 0
fi
if ! (cd "$SCRIPT_DIR" && "$STRADA" -O0 -o "$WORK/tls_server" tls_server.strada) > "$WORK/build.log" 2>&1; then
    fail "build"; cat "$WORK/build.log"
    echo "passed $PASS, failed $FAILED"; exit 1
fi

timeout 120 "$WORK/tls_server" "$WORK/cert.pem" "$WORK/key.pem" > "$WORK/out" 2>&1
if [ $UPDATE -eq 1 ]; then
    cp "$WORK/out" "$SCRIPT_DIR/tls_server.expected"
    echo "updated tls_server.expected"
elif diff -u "$SCRIPT_DIR/tls_server.expected" "$WORK/out" > "$WORK/diff"; then
    pass "HTTPS, keep-alive, large bodies, stalled clients, websocket over TLS"
else
    fail "tls_server output"; cat "$WORK/diff"
fi

if command -v curl > /dev/null 2>&1; then
    "$WORK/tls_server" "$WORK/cert.pem" "$WORK/key.pem" serve "$WORK/port" > "$WORK/serve.log" 2>&1 &
    SERVER_PID=$!
    i=0
    while [ ! -s "$WORK/port" ] && [ $i -lt 100 ]; do
        perl -e 'select(undef, undef, undef, 0.05)' 2> /dev/null || true
        i=$((i + 1))
    done
    PORT="$(cat "$WORK/port" 2> /dev/null)"
    got="$(curl -sk --max-time 20 "https://127.0.0.1:$PORT/hello/curl")"
    if [ "$got" = "hello curl https secure=1 peer=127.0.0.1" ]; then pass "curl GET"; else fail "curl GET: $got"; fi
    got="$(head -c 200000 /dev/zero | tr '\0' 'a' | curl -sk --max-time 20 --data-binary @- "https://127.0.0.1:$PORT/len")"
    if [ "$got" = "200000" ]; then pass "curl POST of 200000 bytes"; else fail "curl POST: $got"; fi
    got="$(curl -sk --max-time 20 "https://127.0.0.1:$PORT/big" | wc -c | tr -d ' ')"
    if [ "$got" = "300000" ]; then pass "curl large response"; else fail "curl large response: $got bytes"; fi
    got="$(curl -s --max-time 20 --cacert "$WORK/cert.pem" --resolve "localhost:$PORT:127.0.0.1" "https://localhost:$PORT/hello/verified")"
    if [ "$got" = "hello verified https secure=1 peer=127.0.0.1" ]; then pass "curl with the certificate verified"; else fail "curl verified: $got"; fi
    curl -sk --max-time 20 "https://127.0.0.1:$PORT/quit" > /dev/null
    wait "$SERVER_PID" 2> /dev/null
    SERVER_PID=""
else
    echo "skip - curl not installed"
fi

# Closing right after a write: the unread TLS 1.3 session tickets made the
# system send a reset, and a slow peer lost the end of the data.
if command -v python3 > /dev/null 2>&1; then
    if ! (cd "$SCRIPT_DIR" && "$STRADA" -O0 -o "$WORK/upload" upload.strada) > "$WORK/build.log" 2>&1; then
        fail "build of upload"; cat "$WORK/build.log"
    else
        python3 "$SCRIPT_DIR/slow_reader.py" "$WORK/cert.pem" "$WORK/key.pem" > "$WORK/slow" 2>&1 &
        SERVER_PID=$!
        i=0
        while [ ! -s "$WORK/slow" ] && [ $i -lt 100 ]; do
            sleep 0.05
            i=$((i + 1))
        done
        timeout 60 "$WORK/upload" "$(head -1 "$WORK/slow")"
        wait "$SERVER_PID" 2> /dev/null
        SERVER_PID=""
        got="$(tail -1 "$WORK/slow")"
        if [ "$got" = "150001 end" ]; then pass "close after a write loses nothing"; else fail "close after a write: $got"; fi
    fi
    # SSL_reuse_ctx: first connection new, two resumed; another name refused;
    # a closed connection has no session to give
    if ! (cd "$SCRIPT_DIR" && "$STRADA" -O0 -o "$WORK/resume" resume.strada) > "$WORK/build.log" 2>&1; then
        fail "build of resume"; cat "$WORK/build.log"
    else
        for v in 1.2 1.3; do
            : > "$WORK/rport"
            python3 "$SCRIPT_DIR/resume_server.py" "$WORK/cert.pem" "$WORK/key.pem" $v > "$WORK/rport" 2>&1 &
            SERVER_PID=$!
            i=0
            while [ ! -s "$WORK/rport" ] && [ $i -lt 100 ]; do
                sleep 0.05
                i=$((i + 1))
            done
            got="$(timeout 60 "$WORK/resume" "$(head -1 "$WORK/rport")" "$WORK/cert.pem" 2>&1)"
            kill "$SERVER_PID" 2> /dev/null; wait "$SERVER_PID" 2> /dev/null
            SERVER_PID=""
            if [ "$got" = "011 refused 0" ]; then pass "TLS $v session resumed"; else fail "TLS $v session: $got"; fi
        done
    fi
else
    echo "skip - no python3"
fi

echo "passed $PASS, failed $FAILED"
[ $FAILED -eq 0 ]
