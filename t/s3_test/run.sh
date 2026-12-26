#!/bin/bash
# lib/S3.strada against a stand-in server that checks every signature with
# botocore, and its signed URLs against botocore's own. Needs python3 with
# botocore; skips without. Nothing leaves this machine.
# --update writes the expected file.
cd "$(dirname "$0")" || exit 1
if ! python3 -c 'import botocore.auth' 2>/dev/null; then
    echo "SKIP: S3 (needs python3 with botocore)"
    exit 0
fi
T=$(mktemp -d "${TMPDIR:-/tmp}/s3_test.XXXXXX") || exit 1
trap '[ -n "$PID" ] && kill "$PID" 2>/dev/null; rm -rf "$T"' EXIT
../../strada -O0 --no-use-artifacts -o "$T/client" client.strada >"$T/build" 2>&1 || { cat "$T/build"; echo "not ok - S3: does not compile"; exit 1; }
python3 check.py keys 250 "$T/keys"
python3 server.py "$T/port" "$T/log" 2>"$T/server.err" &
PID=$!
for i in $(seq 100); do [ -s "$T/port" ] && break; sleep 0.1; done
PORT=$(cat "$T/port")
{
    timeout 120 "$T/client" "http://127.0.0.1:$PORT" "$T/keys" "$T" 2>&1 || echo "client: exit status $?"
    python3 check.py urls "$T/keys" "$T/urls" 2>&1
    echo "--- requests"
    cat "$T/log" "$T/server.err"
} | sed "s#$T#TMP#g; s#:$PORT#:PORT#g; s#\.[0-9]*\.part#.PID.part#g" >"$T/out"
if [ "$1" = "--update" ]; then cp "$T/out" client.expected; fi
if diff client.expected "$T/out"; then echo "ok - S3"; else echo "not ok - S3"; exit 1; fi
