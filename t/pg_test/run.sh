#!/bin/bash
#
# DBI's Postgres driver, DBI::Pool, Nesso and Jobs on a real Postgres server
# (2026-12-26). Starts a server of its own in a temporary directory, on a free
# port of 127.0.0.1, and removes it. Skipped (exit 0) unless initdb, postgres
# and libpq with its headers are found.
#
# Usage: run.sh
# Looks for the programs on PATH, in `pg_config --bindir` and in
# /usr/lib/postgresql/*/bin. Exits non-zero on any failure.

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
STRADA="$REPO_DIR/strada"
if [ ! -x "$STRADA" ]; then
    echo "Build strada first (run 'make' in $REPO_DIR)" >&2
    exit 2
fi
BIN=""
for d in "$(dirname "$(command -v initdb 2> /dev/null || echo /)")" "$(pg_config --bindir 2> /dev/null)" $(ls -d /usr/lib/postgresql/*/bin 2> /dev/null | sort -V -r); do
    if [ -n "$d" ] && [ -x "$d/initdb" ] && [ -x "$d/postgres" ]; then BIN="$d"; break; fi
done
if [ -z "$BIN" ]; then echo "skip - no initdb and postgres"; exit 0; fi
INC="$(pg_config --includedir 2> /dev/null)"
LIB="$(pg_config --libdir 2> /dev/null)"
if [ -z "$INC" ] || [ ! -f "$INC/libpq-fe.h" ] || ! ls "$LIB"/libpq.* > /dev/null 2>&1; then
    echo "skip - no libpq headers (pg_config)"
    exit 0
fi
if [ "$(id -u)" = 0 ]; then echo "skip - postgres does not run as root"; exit 0; fi

WORK="$(mktemp -d)"
SERVER_PID=""
cleanup() {
    if [ -n "$SERVER_PID" ]; then
        kill -INT "$SERVER_PID" 2> /dev/null
        wait "$SERVER_PID" 2> /dev/null
    fi
    rm -rf "$WORK"
}
trap cleanup EXIT
trap 'exit 1' INT TERM
PASS=0; FAILED=0
pass() { PASS=$((PASS + 1)); echo "ok - $1"; }
fail() { FAILED=$((FAILED + 1)); echo "FAIL - $1"; }

if ! "$BIN/initdb" -D "$WORK/data" -U tester -A trust -E UTF8 --no-locale -N > "$WORK/initdb.log" 2>&1; then
    echo "skip - initdb does not run here: $(tail -1 "$WORK/initdb.log")"
    exit 0
fi
# A free port; another program may take it first, so a few tries
PORT=""
for try in 1 2 3 4 5; do
    p=$((20000 + (RANDOM % 20000)))
    (exec 3<> "/dev/tcp/127.0.0.1/$p") 2> /dev/null && continue
    "$BIN/postgres" -D "$WORK/data" -c listen_addresses=127.0.0.1 -p "$p" -k "$WORK" -c fsync=off > "$WORK/server.log" 2>&1 &
    SERVER_PID=$!
    for i in $(seq 1 100); do
        kill -0 "$SERVER_PID" 2> /dev/null || break
        if grep -q "ready to accept connections" "$WORK/server.log"; then PORT=$p; break; fi
        sleep 0.1
    done
    [ -n "$PORT" ] && break
    kill -INT "$SERVER_PID" 2> /dev/null
    wait "$SERVER_PID" 2> /dev/null
    SERVER_PID=""
done
if [ -z "$PORT" ]; then
    fail "the server does not start"; tail -5 "$WORK/server.log"
    echo "passed $PASS, failed $FAILED"; exit 1
fi

# The programs are run from $WORK, so that nothing is left in the repository
build() {   # NAME SOURCE
    (cd "$REPO_DIR" && "$STRADA" -O0 --no-use-artifacts -DHAVE_POSTGRES -I"$INC" -o "$WORK/$1" "$2" -- "-L$LIB" -lpq) > "$WORK/$1.build" 2>&1 && return 0
    fail "build $1"; tail -20 "$WORK/$1.build"
    return 1
}
sql() {     # a statement as the owner, through the driver under test
    PG_TEST_DSN="dbi:Pg:dbname=postgres;host=127.0.0.1;port=$PORT" PG_TEST_USER=tester "$WORK/sql" "$1"
}
run() {     # NAME WHAT PATTERN [ARGS]
    local name="$1" what="$2" want="$3"; shift 3
    local db="nesso_test_$name"
    sql "CREATE DATABASE $db" > "$WORK/$name.log" 2>&1
    local dsn="dbi:Pg:dbname=$db;host=127.0.0.1;port=$PORT"
    if (cd "$WORK" && PG_TEST_DSN="$dsn" PG_TEST_USER=tester NESSO_TEST_DSN="$dsn" NESSO_TEST_USER=tester \
            timeout 180 "$WORK/$name" "$@") > "$WORK/$name.log" 2>&1 && grep -q "$want" "$WORK/$name.log"; then
        pass "$what"
    else
        fail "$what"; grep -A3 -i "fail" "$WORK/$name.log" | head -20; tail -5 "$WORK/$name.log"
    fi
}
export LD_LIBRARY_PATH="$LIB${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

build sql "$SCRIPT_DIR/sql.strada" || { echo "passed $PASS, failed $FAILED"; exit 1; }
build dbi "$SCRIPT_DIR/dbi_pg.strada" && run dbi "DBI on Postgres" "^PASS"
build pool "$REPO_DIR/t/jobs_test/dbi_pool.strada" && run pool "DBI::Pool on Postgres" "^PASS"
build v3 "$REPO_DIR/lib/Nesso/test_nesso_v3.strada" && run v3 "Nesso on Postgres" "^PASS: All Nesso"
build pg "$REPO_DIR/lib/Nesso/test_nesso_pg.strada" && run pg "Nesso: what only Postgres shows" "^PASS: All Nesso"
build jobs "$REPO_DIR/t/jobs_test/jobs_workers.strada" && run jobs "Jobs with several workers on Postgres" "^PASS" "$WORK/jobs.trace"

echo "passed $PASS, failed $FAILED"
[ $FAILED -eq 0 ]
