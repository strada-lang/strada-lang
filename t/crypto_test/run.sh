#!/bin/bash
#
# lib/Crypto.strada (2026-12-26): crypto.strada checks published vectors and
# the module's rules, compiled and in the VM; interop.py exchanges keys,
# signatures and encrypted texts with Python's cryptography package and the
# openssl command, in both directions. Skipped (exit 0) without OpenSSL
# support; the interop part is skipped without that package.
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

if "$STRADA" -O0 -o "$WORK/crypto" crypto.strada > "$WORK/build.log" 2>&1; then
    check "vectors and rules, compiled" "$WORK/crypto"
else
    fail "build crypto.strada"; head -20 "$WORK/build.log"
fi
if [ -x "$INTERP" ]; then
    check "vectors and rules, VM" "$INTERP" crypto.strada
fi
if ! command -v openssl > /dev/null 2>&1 || ! python3 -c 'import cryptography' > /dev/null 2>&1; then
    echo "skip - interop needs the openssl command and Python's cryptography package"
elif "$STRADA" -O0 -o "$WORK/interop" interop.strada > "$WORK/build.log" 2>&1; then
    mkdir "$WORK/io"
    check "interop with Python and openssl" python3 interop.py "$WORK/interop" "$WORK/io"
else
    fail "build interop.strada"; head -20 "$WORK/build.log"
fi

echo "passed $PASS, failed $FAILED"
[ $FAILED -eq 0 ]
