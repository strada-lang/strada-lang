#!/bin/bash
#
# lib/JWT.strada (2026-12-26): jwt.strada checks the tokens of RFC 7515 and
# RFC 8037, the module's rules and the known attacks, compiled and in the
# VM; interop.py exchanges tokens of every algorithm with PyJWT in both
# directions. Skipped (exit 0) without OpenSSL support; the interop part is
# skipped without PyJWT and Python's cryptography package.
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

if "$STRADA" -O0 -o "$WORK/jwt" jwt.strada > "$WORK/build.log" 2>&1; then
    check "tokens, rules and attacks, compiled" "$WORK/jwt"
else
    fail "build jwt.strada"; head -20 "$WORK/build.log"
fi
if [ -x "$INTERP" ]; then
    check "tokens, rules and attacks, VM" "$INTERP" jwt.strada
fi
if ! python3 -c 'import jwt, cryptography' > /dev/null 2>&1; then
    echo "skip - interop needs PyJWT and Python's cryptography package"
elif "$STRADA" -O0 -o "$WORK/interop" interop.strada > "$WORK/build.log" 2>&1; then
    mkdir "$WORK/io"
    check "interop with PyJWT" python3 interop.py "$WORK/interop" "$WORK/io"
else
    fail "build interop.strada"; head -20 "$WORK/build.log"
fi

echo "passed $PASS, failed $FAILED"
[ $FAILED -eq 0 ]
