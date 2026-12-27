#!/bin/bash
#
# Net::FTP (lib/Net/FTP.strada) against server.strada, a small FTP server,
# on a free port: passive and active, IPv4 and IPv6, compiled and in the VM,
# and with OpenSSL explicit and implicit TLS. client.expected is the output of
# client.pl, the same session with Perl's own Net::FTP; where Perl has it, client.pl is
# run too, and where curl is installed it checks the server. Where python3
# has pyftpdlib (PYTHON=... chooses another python3), files are copied to and
# from that server as well.
#
# Usage: run.sh [--update]   (rewrites client.expected; needs Perl)
# Exits non-zero on any failure.

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
STRADA="$REPO_DIR/strada"
INTERP="$REPO_DIR/interpreter/strada-interp"
PYTHON="${PYTHON:-python3}"
UPDATE=0
[ "${1:-}" = "--update" ] && UPDATE=1
if [ ! -x "$STRADA" ]; then
    echo "Build strada first (run 'make' in $REPO_DIR)" >&2
    exit 2
fi
WORK="$(mktemp -d)"
SERVER_PID=""
stop_server() {
    [ -n "$SERVER_PID" ] && kill "$SERVER_PID" 2> /dev/null && wait "$SERVER_PID" 2> /dev/null
    SERVER_PID=""
}
cleanup() {
    stop_server
    rm -rf "$WORK"
}
trap cleanup EXIT
PASS=0; FAILED=0
pass() { PASS=$((PASS + 1)); echo "ok - $1"; }
fail() { FAILED=$((FAILED + 1)); echo "FAIL - $1"; }
skip() { echo "skip - $1"; }

if [ $UPDATE -eq 1 ] && ! perl -MNet::FTP -e 1 2> /dev/null; then
    echo "--update needs Perl with Net::FTP: the expected output is Perl's" >&2
    exit 2
fi

TLS=0
if ! grep -q '^export STRADA_HAVE_SSL=1' "$REPO_DIR/config.sh" 2> /dev/null; then
    skip "TLS: built without OpenSSL"
elif ! openssl req -x509 -newkey rsa:2048 -nodes -keyout "$WORK/key.pem" -out "$WORK/cert.pem" -days 2 -subj "/CN=localhost" > "$WORK/openssl.log" 2>&1; then
    skip "TLS: no openssl command to make a certificate"
else
    TLS=1
fi

build() {  # NAME SOURCE [FLAG]
    if ! (cd "$SCRIPT_DIR" && "$STRADA" -O0 ${3:-} -o "$WORK/$1" "$2") > "$WORK/build.log" 2>&1; then
        fail "build of $1"; cat "$WORK/build.log"
        echo "passed $PASS, failed $FAILED"; exit 1
    fi
}
build server server.strada
build client client.strada
if [ $TLS -eq 1 ]; then
    build server_tls server.strada -DTLS
    build client_tls client.strada -DTLS
fi

# The files of a session, in an empty directory each time
files() {
    rm -rf "$WORK/root" "$WORK/files" "$WORK/port"
    mkdir "$WORK/root" "$WORK/files"
    awk 'BEGIN { for (i = 0; i < 37500; i++) printf "%07d\r", (i * 7919) % 9999991 }' > "$WORK/files/big"
    awk 'BEGIN { for (i = 0; i < 3000; i++) printf "line %d\n\n", i }' > "$WORK/files/text"
    awk 'BEGIN { printf "a\r\nb\rc\n\r\r\n"; for (i = 0; i < 10231; i++) printf "x"; printf "\r\ny\r" }' > "$WORK/files/mixed"
    : > "$WORK/files/empty"
    echo "this is sent by half" > "$WORK/root/cut"
}

wait_port() {
    local i=0
    while [ ! -s "$WORK/port" ] && [ $i -lt 200 ]; do
        sleep 0.05
        i=$((i + 1))
    done
    PORT="$(cat "$WORK/port" 2> /dev/null)"
    [ -n "$PORT" ]
}

serve() {  # MODE
    stop_server
    files
    case "$1" in
        plain) "$WORK/server" "$WORK/root" "$WORK/port" 127.0.0.1 > "$WORK/server.log" 2>&1 & ;;
        v6) "$WORK/server" "$WORK/root" "$WORK/port" ::1 > "$WORK/server.log" 2>&1 & ;;
        tls) "$WORK/server_tls" "$WORK/root" "$WORK/port" 127.0.0.1 "$WORK/cert.pem" "$WORK/key.pem" > "$WORK/server.log" 2>&1 & ;;
        implicit) "$WORK/server_tls" "$WORK/root" "$WORK/port" 127.0.0.1 "$WORK/cert.pem" "$WORK/key.pem" implicit > "$WORK/server.log" 2>&1 & ;;
    esac
    SERVER_PID=$!
    wait_port
}

# session LABEL MODE PASSIVE COMMAND...
session() {
    local label="$1" mode="$2" passive="$3"
    shift 3
    if ! serve "$mode"; then
        if [ "$mode" = v6 ]; then skip "$label: no IPv6"; else fail "$label: no server"; cat "$WORK/server.log"; fi
        return
    fi
    (cd "$SCRIPT_DIR" && timeout 120 "$@" "$PORT" "$WORK/files" "$mode" "$passive" "$WORK/cert.pem") > "$WORK/out" 2> "$WORK/err"
    [ "$1" = perl ] && : > "$WORK/err"          # it prints warnings
    # what ASCII mode left on both sides
    (cd "$WORK/files" && cksum mixed.a mixed.raw text.raw) >> "$WORK/out" 2>&1
    if [ $UPDATE -eq 1 ]; then
        cp "$WORK/out" "$SCRIPT_DIR/client.expected"
        echo "updated client.expected"
        exit 0
    fi
    if diff -u "$SCRIPT_DIR/client.expected" "$WORK/out" > "$WORK/diff" && [ ! -s "$WORK/err" ]; then
        pass "$label"
    else
        fail "$label"; head -40 "$WORK/diff"; cat "$WORK/err"
    fi
}

if perl -MNet::FTP -e 1 2> /dev/null; then
    session "Perl's Net::FTP" plain 1 perl client.pl
else
    skip "no Perl with Net::FTP"
fi
session "passive" plain 1 "$WORK/client"
session "active" plain 0 "$WORK/client"
session "IPv6, passive" v6 1 "$WORK/client"
session "IPv6, active" v6 0 "$WORK/client"
if [ -x "$INTERP" ]; then
    session "strada-interp" plain 1 "$INTERP" client.strada
else
    skip "strada-interp is not built"
fi
if [ $TLS -eq 1 ]; then
    session "explicit TLS" tls 1 "$WORK/client_tls"
    session "explicit TLS, active" tls 0 "$WORK/client_tls"
    session "implicit TLS" implicit 1 "$WORK/client_tls"

    # what must not work
    serve tls
    (cd "$SCRIPT_DIR" && timeout 60 "$WORK/client_tls" "$PORT" "$WORK/files" tls 1 "") > "$WORK/out" 2>&1
    if grep -q "^starttls: TLS: .*certificate" "$WORK/out"; then pass "an unknown certificate is refused"; else fail "an unknown certificate is refused"; cat "$WORK/out"; fi
    (cd "$SCRIPT_DIR" && timeout 60 "$WORK/client_tls" "$PORT" "$WORK/files" tls 1 "$WORK/cert.pem" 127.0.0.1) > "$WORK/out" 2>&1
    if grep -q "^starttls: TLS: .*" "$WORK/out"; then pass "a certificate for another name is refused"; else fail "a certificate for another name is refused"; cat "$WORK/out"; fi
    serve plain
    (cd "$SCRIPT_DIR" && timeout 60 "$WORK/client_tls" "$PORT" "$WORK/files" tls 1 "$WORK/cert.pem") > "$WORK/out" 2>&1
    if grep -q "server refused TLS: 502" "$WORK/out"; then pass "a server without TLS is an error"; else fail "a server without TLS is an error"; cat "$WORK/out"; fi
fi

if command -v curl > /dev/null 2>&1 && serve plain; then
    U="ftp://user:secret@127.0.0.1:$PORT"
    C="curl -sS --max-time 30"
    if $C -T "$WORK/files/big" "$U/up" && cmp "$WORK/files/big" "$WORK/root/up" \
        && $C -o "$WORK/down" "$U/up" && cmp "$WORK/files/big" "$WORK/down" \
        && $C -P - -o "$WORK/down" "$U/up" && cmp "$WORK/files/big" "$WORK/down" \
        && [ "$($C -l "$U/" | tr -d '\r' | tr '\n' ' ')" = "cut up " ] && ! $C "$U/cut" > /dev/null 2>&1; then
        pass "curl agrees with the server"
    else
        fail "curl agrees with the server"
    fi
else
    skip "no curl"
fi

if "$PYTHON" -c 'import pyftpdlib' 2> /dev/null; then
    stop_server
    files
    "$PYTHON" "$SCRIPT_DIR/pyserver.py" "$WORK/root" "$WORK/port" > "$WORK/server.log" 2>&1 &
    SERVER_PID=$!
    build copy copy.strada
    if wait_port && (cd "$SCRIPT_DIR" && timeout 60 "$WORK/copy" "$PORT" "$WORK/files/big" "$WORK/back" > "$WORK/out" 2>&1) \
        && cmp "$WORK/files/big" "$WORK/back" && [ "$(cat "$WORK/out")" = "ok" ]; then
        pass "pyftpdlib"
    else
        fail "pyftpdlib"; cat "$WORK/out" "$WORK/server.log"
    fi
else
    skip "no pyftpdlib"
fi

# vsftpd with TLS as it is by default: data connections must resume the session
# (VSFTPD=... names the program; it runs as this user)
VSFTPD="${VSFTPD:-$(command -v vsftpd)}"
if [ $TLS -eq 1 ] && [ -n "$VSFTPD" ] && command -v python3 > /dev/null 2>&1; then
    stop_server
    mkdir -p "$WORK/vs/up" "$WORK/none"
    chmod 555 "$WORK/vs"
    PORT="$(python3 -c 'import socket; s = socket.create_server(("127.0.0.1", 0)); print(s.getsockname()[1])')"
    cat "$WORK/key.pem" "$WORK/cert.pem" > "$WORK/both.pem"
    printf '%s\n' listen=YES listen_address=127.0.0.1 listen_port=$PORT background=NO run_as_launching_user=YES \
        anonymous_enable=YES no_anon_password=YES anon_root="$WORK/vs" write_enable=YES anon_upload_enable=YES \
        anon_other_write_enable=YES anon_world_readable_only=NO secure_chroot_dir="$WORK/none" ssl_enable=YES \
        allow_anon_ssl=YES force_anon_logins_ssl=YES force_anon_data_ssl=YES require_ssl_reuse=YES \
        rsa_cert_file="$WORK/both.pem" xferlog_enable=NO ftp_username="$(id -un)" > "$WORK/vs.conf"
    build vsftpd_copy vsftpd.strada
    "$VSFTPD" "$WORK/vs.conf" > "$WORK/server.log" 2>&1 &
    SERVER_PID=$!
    sleep 1
    if [ "$(timeout 60 "$WORK/vsftpd_copy" "$PORT" "$WORK/cert.pem" 2>&1 | tee "$WORK/out")" = "ok ok" ]; then
        pass "vsftpd, session reuse required"
    else
        fail "vsftpd, session reuse required"; cat "$WORK/out" "$WORK/server.log"
    fi
    stop_server
    chmod 755 "$WORK/vs"
else
    skip "no vsftpd"
fi

echo "passed $PASS, failed $FAILED"
[ $FAILED -eq 0 ]
