"""Looks at what client.strada left on the server, with Python's imaplib."""
import imaplib, ssl, sys, hashlib
ctx = ssl.create_default_context(cafile=sys.argv[1])
m = imaplib.IMAP4_SSL("localhost", int(sys.argv[2]), ssl_context=ctx, timeout=15)
m._encoding = "utf-8"
m.authenticate("PLAIN", lambda _: b"\0tester\0" + 'pa"ss\\wörd'.encode())
print("--- imaplib")
for line in sorted(x.decode() for x in m.list()[1]):
    print(line)
for box in ("INBOX", '"Entw&APw-rfe &- mehr"', '"q\\"uo\\\\te"'):
    ok, n = m.select(box, readonly=True)
    print(box, ok, n[0].decode())
    if ok != "OK":
        continue
    for uid in m.uid("SEARCH", "ALL")[1][0].split():
        d = m.uid("FETCH", uid, "(FLAGS INTERNALDATE BODY.PEEK[])")[1]
        meta = d[0][0].decode() + (d[1].decode() if len(d) > 1 and isinstance(d[1], bytes) else "")
        flags = " ".join(sorted(f.decode() for f in imaplib.ParseFlags(meta.encode()) if f != b"\\Recent"))
        when = meta.split('INTERNALDATE "')[1].split('"')[0]
        print(uid.decode(), "[" + flags + "]", when if when.startswith("14-Jul-2017") else "now", len(d[0][1]), hashlib.sha256(d[0][1]).hexdigest()[:16])
m.logout()
