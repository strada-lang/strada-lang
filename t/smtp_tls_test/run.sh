#!/bin/bash
#
# Mail over TLS: MIME::Lite's SSL => 1 and SSL => "starttls", and
# Net::SMTP_SSL, against server.py (Python's ssl module). Checks that a
# missing, refused or tampered STARTTLS never falls back to clear text, and
# that addresses cannot add commands. Compiled only. Skipped (exit 0)
# without OpenSSL, the openssl command or python3.
#
# Usage: run.sh [--update]   (rewrites expected)

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
if ! grep -q '^export STRADA_HAVE_SSL=1' "$REPO_DIR/config.sh" 2>/dev/null; then echo "skip - built without OpenSSL"; exit 0; fi
for tool in openssl python3; do
    if ! command -v $tool > /dev/null 2>&1; then echo "skip - no $tool command"; exit 0; fi
done
WORK="$(mktemp -d)"
SRV=""
cleanup() { [ -n "$SRV" ] && kill "$SRV" 2> /dev/null; wait 2> /dev/null; rm -rf "$WORK"; }
trap cleanup EXIT
if ! openssl req -x509 -newkey rsa:2048 -nodes -keyout "$WORK/key" -out "$WORK/cert" -days 2 -subj "/CN=localhost" \
        -addext "subjectAltName=DNS:localhost" > "$WORK/openssl.log" 2>&1; then echo "skip - openssl could not make a certificate"; exit 0; fi
if ! (cd "$SCRIPT_DIR" && "$REPO_DIR/strada" -O0 -o "$WORK/client" client.strada) > "$WORK/build.log" 2>&1; then
    echo "FAIL - build"; cat "$WORK/build.log"; exit 1
fi
mkfifo "$WORK/hold"
python3 "$SCRIPT_DIR/server.py" "$WORK/cert" "$WORK/key" "$WORK/log" < "$WORK/hold" > "$WORK/ports" 2> "$WORK/server.err" &
SRV=$!
exec 9> "$WORK/hold"
for _ in $(seq 100); do [ -s "$WORK/ports" ] && break; sleep 0.1; done
# shellcheck disable=SC2046
timeout 60 "$WORK/client" "$WORK/cert" $(cat "$WORK/ports") > "$WORK/out" 2>&1
{ cat "$WORK/out"; echo "--- what the server saw ---"; for n in tls starttls none refuse inject; do grep -a "^$n " "$WORK/log"; done; } > "$WORK/all"
if [ "${1:-}" = "--update" ]; then cp "$WORK/all" "$SCRIPT_DIR/expected"; echo "updated expected"; exit 0; fi
if ! diff -u "$SCRIPT_DIR/expected" "$WORK/all"; then echo "FAIL - output"; exit 1; fi
if grep -aE '^[a-z]+ c (AUTH|bWU)' "$WORK/log"; then echo "FAIL - credentials in clear text"; exit 1; fi
echo "ok - mail over TLS"
