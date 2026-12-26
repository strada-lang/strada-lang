#!/bin/bash
#
# HTTP::Tiny: proxies (tinyproxy, with and without a password), CONNECT
# tunnels, IPv6, and certificate checks. client.strada runs its own HTTP and
# HTTPS servers. The expected output was written by hand from what
# HTTP::Tiny 0.082 (Perl 5.38) documents. Compiled only.
# Skipped (exit 0) without OpenSSL, the openssl command or tinyproxy
# (looked for in PATH, or named by TINYPROXY).
#
# Usage: run.sh [--update]   (rewrites client.expected)

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
STRADA="$REPO_DIR/strada"
if ! grep -q '^export STRADA_HAVE_SSL=1' "$REPO_DIR/config.sh" 2>/dev/null; then echo "skip - built without OpenSSL"; exit 0; fi
if ! command -v openssl > /dev/null 2>&1; then echo "skip - no openssl command"; exit 0; fi
TINYPROXY="${TINYPROXY:-$(command -v tinyproxy)}"
if [ -z "$TINYPROXY" ] || [ ! -x "$TINYPROXY" ]; then echo "skip - no tinyproxy"; exit 0; fi
if ! (exec 3<> /dev/tcp/::1/1) 2>&1 | grep -q refused; then echo "skip - no IPv6 loopback"; exit 0; fi
WORK="$(mktemp -d)"
P1=""; P2=""
cleanup() {
    [ -n "$P1" ] && kill "$P1" 2> /dev/null
    [ -n "$P2" ] && kill "$P2" 2> /dev/null
    wait 2> /dev/null
    rm -rf "$WORK"
}
trap cleanup EXIT

mkcert() {
    openssl req -x509 -newkey rsa:2048 -nodes -keyout "$WORK/$1.key" -out "$WORK/$1.pem" -days 2 -subj "/CN=localhost" \
        -addext "subjectAltName=DNS:localhost,IP:127.0.0.1" > "$WORK/openssl.log" 2>&1
}
if ! mkcert a || ! mkcert b; then echo "skip - openssl could not make a certificate"; exit 0; fi
if ! (cd "$SCRIPT_DIR" && "$STRADA" -O0 -o "$WORK/client" client.strada) > "$WORK/build.log" 2>&1; then
    echo "FAIL - build"; cat "$WORK/build.log"; exit 1
fi

# start_proxy NAME EXTRA: a tinyproxy on a free port; sets PORT and PID
start_proxy() {
    local try
    for try in 1 2 3 4 5 6 7 8; do
        PORT=$((20000 + RANDOM % 12000))
        printf 'Port %s\nListen 127.0.0.1\nTimeout 20\nLogFile "%s/%s.log"\nLogLevel Info\nMaxClients 20\nAllow 127.0.0.1\n%s\n' "$PORT" "$WORK" "$1" "$2" > "$WORK/$1.conf"
        "$TINYPROXY" -d -c "$WORK/$1.conf" > "$WORK/$1.out" 2>&1 &
        PID=$!
        for _ in $(seq 60); do
            kill -0 "$PID" 2> /dev/null || break
            if (exec 3<> "/dev/tcp/127.0.0.1/$PORT") 2> /dev/null; then return 0; fi
            sleep 0.05
        done
        kill "$PID" 2> /dev/null
    done
    return 1
}
if ! start_proxy open ""; then echo "FAIL - tinyproxy does not start"; cat "$WORK/open.out"; exit 1; fi
P1=$PID; PP=$PORT
if ! start_proxy auth 'BasicAuth bob pw1'; then echo "FAIL - tinyproxy does not start"; cat "$WORK/auth.out"; exit 1; fi
P2=$PID; AP=$PORT

timeout 100 "$WORK/client" "$PP" "$AP" "$WORK/a.pem" "$WORK/a.key" "$WORK/b.pem" "$WORK" > "$WORK/out" 2>&1
if [ "${1:-}" = "--update" ]; then
    cp "$WORK/out" "$SCRIPT_DIR/client.expected"; echo "updated client.expected"; exit 0
fi
if diff -u "$SCRIPT_DIR/client.expected" "$WORK/out"; then echo "ok - proxies, IPv6, certificates"; else echo "FAIL - output"; exit 1; fi
