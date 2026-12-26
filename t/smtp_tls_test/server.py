"""A small SMTP server for the tests: plain, STARTTLS or TLS from the start.

server.py CERT KEY LOGFILE   prints one line with four ports:
  tls       TLS from the first byte
  starttls  offers STARTTLS; AUTH only after it
  none      offers no STARTTLS
  refuse    offers STARTTLS and refuses it
  inject    answers STARTTLS with extra clear-text data in the same packet
Everything a client says is written to LOGFILE ("PORTNAME c|t LINE", t =
inside TLS). User "me", password "p ss\u00e9" are accepted.
"""
import base64, socket, ssl, sys, threading

cert, key, logname = sys.argv[1:4]
log = open(logname, "a", encoding="utf-8")
lock = threading.Lock()
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
ctx.load_cert_chain(cert, key)
GOOD = ("me\0me\0p ss\u00e9".encode(), "\0me\0p ss\u00e9".encode())


def serve(conn, name):
    tls = name == "tls"
    try:
        if tls:
            conn = ctx.wrap_socket(conn, server_side=True)
        f = conn.makefile("rb")

        def say(text):
            conn.sendall(text.encode() + b"\r\n")

        def note(line):
            with lock:
                log.write("%s %s %s\n" % (name, "t" if tls else "c", line))
                log.flush()

        say("220 test ESMTP")
        while True:
            raw = f.readline()
            if not raw:
                return
            if raw[:1] == b"\x16":
                note("(a TLS handshake)")
                return
            line = raw.decode("utf-8", "replace").rstrip("\r\n")
            note(line)
            verb = line.split(" ")[0].upper()
            if verb == "EHLO":
                ext = ["test"]
                if name not in ("tls", "none") and not tls:
                    ext.append("STARTTLS")
                if tls:
                    ext.append("AUTH LOGIN PLAIN")
                ext.append("8BITMIME")
                conn.sendall("".join("250%s%s\r\n" % ("-" if i < len(ext) - 1 else " ", e) for i, e in enumerate(ext)).encode())
            elif verb == "STARTTLS":
                if name == "refuse":
                    say("454 TLS not available")
                    continue
                if name == "inject":
                    conn.sendall(b"220 go\r\n250 injected\r\n")
                else:
                    say("220 go")
                conn = ctx.wrap_socket(conn, server_side=True)
                f = conn.makefile("rb")
                tls = True
            elif verb == "AUTH":
                ok = tls and base64.b64decode(line.split(" ")[2]) in GOOD
                say("235 ok" if ok else "535 no such user")
            elif verb == "DATA":
                say("354 go")
                while True:
                    d = f.readline()
                    if not d:
                        note("(cut off)")
                        return
                    note("> " + d.decode("utf-8", "replace").replace("\r\n", "$").replace("\r", "<CR>").replace("\n", "<LF>"))
                    if d == b".\r\n":
                        break
                say("250 queued")
            elif verb == "QUIT":
                say("221 bye")
                return
            else:
                say("250 ok")
    except (OSError, ssl.SSLError):
        pass  # the client broke it off
    finally:
        conn.close()


def listen(name):
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    s.listen(5)

    def loop():
        while True:
            c, _ = s.accept()
            c.settimeout(20)
            threading.Thread(target=serve, args=(c, name), daemon=True).start()

    threading.Thread(target=loop, daemon=True).start()
    return str(s.getsockname()[1])


print(" ".join(listen(n) for n in ("tls", "starttls", "none", "refuse", "inject")), flush=True)
sys.stdin.read()  # until the test ends
