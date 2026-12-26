#!/bin/bash
# lib/SFTP.strada against OpenSSH's sftp-server, directly and through ssh
# and an sshd of its own (this user, a free port, throwaway keys; ~/.ssh is
# not used), and against a server that misbehaves (hostile.py).
# --update writes the expected file.
cd "$(dirname "$0")" || exit 1
SERVER=
for s in /usr/lib/openssh/sftp-server /usr/libexec/openssh/sftp-server /usr/lib/ssh/sftp-server /usr/libexec/sftp-server; do [ -x "$s" ] && SERVER=$s && break; done
SSHD=$(command -v sshd || echo /usr/sbin/sshd)
if [ -z "$SERVER" ] || [ ! -x "$SSHD" ] || ! command -v ssh >/dev/null || ! command -v ssh-keygen >/dev/null || ! command -v python3 >/dev/null; then
    echo "SKIP: SFTP (needs OpenSSH's ssh, sshd and sftp-server, and python3)"
    exit 0
fi
T=$(mktemp -d "${TMPDIR:-/tmp}/sftp_test.XXXXXX") || exit 1
trap '[ -n "$PID" ] && kill "$PID" 2>/dev/null; rm -rf "$T"' EXIT
../../strada -O0 --no-use-artifacts -o "$T/client" client.strada >"$T/build" 2>&1 || { cat "$T/build"; echo "not ok - SFTP: does not compile"; exit 1; }
umask 022
for k in host key key2; do ssh-keygen -q -t ed25519 -N '' -C test -f "$T/$k"; done
cp "$T/key.pub" "$T/authorized"; chmod 600 "$T/authorized"
: >"$T/empty"
head -c 60000000 /dev/zero >"$T/large"
PORT=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
echo "[127.0.0.1]:$PORT $(cut -d' ' -f1,2 "$T/host.pub")" >"$T/known"
echo "[127.0.0.1]:$PORT $(cut -d' ' -f1,2 "$T/key.pub")" >"$T/wrong"
cat >"$T/sshd_config" <<END
Port $PORT
ListenAddress 127.0.0.1
HostKey $T/host
AuthorizedKeysFile $T/authorized
PidFile none
StrictModes no
PasswordAuthentication no
KbdInteractiveAuthentication no
PermitUserRC no
Subsystem sftp internal-sftp
END
cat >"$T/ssh_config" <<END
Host *
  GlobalKnownHostsFile /dev/null
  UserKnownHostsFile $T/known
  IdentitiesOnly yes
  IdentityAgent none
  IdentityFile $T/none
END
"$SSHD" -D -e -f "$T/sshd_config" 2>"$T/sshd.log" &
PID=$!
for i in $(seq 50); do (exec 3<>"/dev/tcp/127.0.0.1/$PORT") 2>/dev/null && break; sleep 0.1; done
ME=$(id -un)
timeout 150 "$T/client" "$T" "$PORT" "$ME" "$SERVER" 2>&1 | sed "s#$T#TMP#g; s#$PORT#PORT#g; s#$SERVER#SERVER#g; s#\b$ME@#ME@#g; s#\.[0-9]*\.part#.PID.part#g; s#SHA256:[A-Za-z0-9+/]*#SHA256:X#g" >"$T/out"
if [ "$1" = "--update" ]; then cp "$T/out" client.expected; fi
if diff client.expected "$T/out"; then echo "ok - SFTP"; else echo "not ok - SFTP"; tail -5 "$T/sshd.log"; exit 1; fi
