#!/bin/bash
#
# lib/IMAP.strada against a real Dovecot started as this user on free
# ports: TLS, STARTTLS and plain logins, folders, search, fetch, flags,
# copy, move, append, expunge, IDLE. What client.strada stores is checked
# with Python's imaplib as well (check.py).
# Skipped (exit 0) without OpenSSL, the openssl command, python3 or dovecot
# (looked for in PATH and /usr/sbin, or named by DOVECOT).
#
# Usage: run.sh [--update]   (rewrites client.expected)

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
if ! grep -q '^export STRADA_HAVE_SSL=1' "$REPO_DIR/config.sh" 2>/dev/null; then echo "skip - built without OpenSSL"; exit 0; fi
for tool in openssl python3; do
    if ! command -v $tool > /dev/null 2>&1; then echo "skip - no $tool command"; exit 0; fi
done
DOVECOT="${DOVECOT:-$(PATH="$PATH:/usr/sbin:/usr/local/sbin" command -v dovecot)}"
if [ -z "$DOVECOT" ] || [ ! -x "$DOVECOT" ]; then echo "skip - no dovecot"; exit 0; fi
# an unpacked package: its programs and libraries are next to it
LIBEXEC="$(cd "$(dirname "$DOVECOT")/.." && pwd)/lib/dovecot"
[ -d "$LIBEXEC" ] || LIBEXEC="$(cd "$(dirname "$DOVECOT")/.." && pwd)/libexec/dovecot"
DLIB="$LIBEXEC"
MODULES="$LIBEXEC/modules"
DOVECONF="$(cd "$(dirname "$DOVECOT")/.." && pwd)/bin/doveconf"
if [ ! -d "$LIBEXEC" ]; then echo "skip - dovecot's programs were not found"; exit 0; fi
if ! LD_LIBRARY_PATH="$DLIB:$DLIB/old-stats:$MODULES/old-stats:$DLIB/../x86_64-linux-gnu" "$DOVECOT" --version 2> /dev/null | grep -q '^2\.3'; then echo "skip - needs dovecot 2.3"; exit 0; fi

WORK="$(mktemp -d)"
PID=""
cleanup() {
    [ -s "$WORK/base/master.pid" ] && kill "$(cat "$WORK/base/master.pid")" 2> /dev/null
    [ -n "$PID" ] && kill "$PID" 2> /dev/null
    wait 2> /dev/null
    rm -rf "$WORK"
}
trap cleanup EXIT
if ! openssl req -x509 -newkey rsa:2048 -nodes -keyout "$WORK/key" -out "$WORK/cert" -days 2 -subj "/CN=localhost" \
        -addext "subjectAltName=DNS:localhost" > "$WORK/openssl.log" 2>&1; then echo "skip - openssl could not make a certificate"; exit 0; fi
if ! (cd "$SCRIPT_DIR" && "$REPO_DIR/strada" -O0 -o "$WORK/client" client.strada) > "$WORK/build.log" 2>&1; then
    echo "FAIL - build"; cat "$WORK/build.log"; exit 1
fi
mkdir -p "$WORK/mail"
PRE=""
if [ ! -d /usr/lib/dovecot/modules ] && [ "$MODULES" != /usr/lib/dovecot/modules ]; then
    if ! ${CC:-cc} -shared -fPIC -o "$WORK/relocate.so" "$SCRIPT_DIR/relocate.c" -ldl 2> /dev/null; then echo "skip - no C compiler for an unpacked dovecot"; exit 0; fi
    PRE="$WORK/relocate.so"
fi
ME="$(id -un)"; GR="$(id -gn)"
echo 'tester:{PLAIN}pa"ss\wörd::::::' > "$WORK/users"
started=0
for try in 1 2 3 4 5; do
    P=$((20000 + RANDOM % 12000)); T=$((P + 1)); U=$((P + 2))
    cat > "$WORK/dovecot.conf" <<CONF
base_dir = $WORK/base
state_dir = $WORK/state
libexec_dir = $LIBEXEC
mail_plugin_dir = $MODULES
login_plugin_dir = $MODULES/login
log_path = $WORK/log
default_internal_user = $ME
default_internal_group = $GR
default_login_user = $ME
import_environment = TZ LD_LIBRARY_PATH LD_PRELOAD DOVECOT_MODULES
protocols = imap
listen = 127.0.0.1
mail_location = maildir:$WORK/mail/%u:LAYOUT=fs
namespace inbox {
  inbox = yes
  separator = /
}
first_valid_uid = 1
ssl = required
ssl_cert = <$WORK/cert
ssl_key = <$WORK/key
ssl_client_ca_dir =
auth_mechanisms = plain
passdb {
  driver = passwd-file
  args = $WORK/users
}
userdb {
  driver = static
  args = uid=$(id -u) gid=$(id -g) home=$WORK/mail/%u
}
service anvil {
  chroot =
}
service imap-login {
  chroot =
  inet_listener imap {
    port = $P
  }
  inet_listener imaps {
    port = $T
    ssl = yes
  }
}
service stats {
  chroot =
}
CONF
    # started through doveconf, as dovecot does itself, but with the one beside it
    LD_LIBRARY_PATH="$DLIB:$DLIB/old-stats:$MODULES/old-stats:$DLIB/../x86_64-linux-gnu" TZ=UTC LD_PRELOAD="$PRE" DOVECOT_MODULES="$MODULES" "$DOVECONF" -f service=master -c "$WORK/dovecot.conf" -m master \
        -e "$DOVECOT" -F -c "$WORK/dovecot.conf" > "$WORK/dovecot.out" 2>&1 &
    PID=$!
    for _ in $(seq 60); do
        kill -0 "$PID" 2> /dev/null || break
        if (exec 3<> "/dev/tcp/127.0.0.1/$T") 2> /dev/null; then started=1; break; fi
        sleep 0.1
    done
    [ $started = 1 ] && break
    kill "$PID" 2> /dev/null; PID=""
done
if [ $started = 0 ]; then echo "FAIL - dovecot does not start"; cat "$WORK/dovecot.out" "$WORK/log" 2> /dev/null; exit 1; fi

timeout 100 "$WORK/client" "$WORK/cert" "$P" "$T" "$WORK" > "$WORK/out" 2>&1
timeout 30 python3 "$SCRIPT_DIR/check.py" "$WORK/cert" "$T" >> "$WORK/out" 2>&1
[ -n "${KEEP:-}" ] && cp "$WORK/log" "$KEEP"
if [ "${1:-}" = "--update" ]; then cp "$WORK/out" "$SCRIPT_DIR/client.expected"; echo "updated client.expected"; exit 0; fi
if diff -u "$SCRIPT_DIR/client.expected" "$WORK/out"; then echo "ok - IMAP with dovecot"; else echo "FAIL - output"; tail -5 "$WORK/log"; exit 1; fi
