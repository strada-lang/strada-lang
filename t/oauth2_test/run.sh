#!/bin/bash
#
# lib/OAuth2.strada (2026-12-26): oauth2.strada logs in with a provider that
# runs in a child process on a free port of 127.0.0.1: the logins that must
# work and one for each thing a provider or somebody between can do wrong.
# Compiled and in the VM. Skipped (exit 0) without OpenSSL support; the
# https checks need the openssl command, which makes their certificate.
#
# Usage: run.sh        Exits non-zero on any failure.

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
STRADA="$REPO_DIR/strada"
INTERP="$REPO_DIR/interpreter/strada-interp"
if [ ! -x "$STRADA" ]; then
    echo "Build strada first (run 'make' in $REPO_DIR)" >&2
    exit 2
fi
if ! grep -q '^export STRADA_HAVE_SSL=1' "$REPO_DIR/config.sh" 2>/dev/null; then
    echo "skip - built without OpenSSL"
    exit 0
fi
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
PASS=0; FAILED=0
pass() { PASS=$((PASS + 1)); echo "ok - $1"; }
fail() { FAILED=$((FAILED + 1)); echo "FAIL - $1"; }
cd "$SCRIPT_DIR" || exit 2

# check NAME COMMAND...: the command must succeed; its failures are shown
check() {
    local name="$1"; shift
    if timeout 300 "$@" > "$WORK/out" 2>&1; then
        pass "$name ($(grep -c '^ok' "$WORK/out") checks)"
    else
        fail "$name"; grep -v '^ok' "$WORK/out" | head -40
    fi
}

CERT=()
if openssl req -x509 -newkey rsa:2048 -nodes -keyout "$WORK/key.pem" -out "$WORK/cert.pem" -days 2 \
        -subj /CN=localhost -addext subjectAltName=DNS:localhost > /dev/null 2>&1; then
    CERT=("$WORK/cert.pem" "$WORK/key.pem")
else
    echo "skip - https checks (no openssl command)"
fi
if "$STRADA" -O0 -o "$WORK/oauth2" oauth2.strada > "$WORK/build.log" 2>&1; then
    check "logins, compiled" "$WORK/oauth2" "${CERT[@]}"
else
    fail "build oauth2.strada"; head -20 "$WORK/build.log"
fi
if [ -x "$INTERP" ]; then
    check "logins, VM" "$INTERP" oauth2.strada "${CERT[@]}"
fi

echo "passed $PASS, failed $FAILED"
[ $FAILED -eq 0 ]
