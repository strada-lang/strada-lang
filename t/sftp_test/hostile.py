"""An SFTP server that misbehaves: hostile.py MODE, on stdin and stdout."""
import os, struct, sys, time
mode = sys.argv[1]
sys.excepthook = lambda *a: os._exit(1)      # the client has left
i, o = sys.stdin.buffer, sys.stdout.buffer
S = lambda b: struct.pack('>I', len(b)) + b
def send(body, length=None):
    o.write(struct.pack('>I', len(body) if length is None else length) + body)
    o.flush()
def recv():
    h = i.read(4)
    if len(h) < 4:
        sys.exit(0)
    return i.read(struct.unpack('>I', h)[0])
def status(rid, code, text=b''):
    send(b'\x65' + rid + struct.pack('>I', code) + S(text) + S(b''))
FILE = struct.pack('>IQI', 5, 100000, 0o100644)
if mode == 'text': o.write(b'Welcome to the machine!\r\n'); o.flush(); recv(); time.sleep(5)
if mode == 'huge': o.write(b'\xff\xff\xff\xff\x02'); o.flush(); time.sleep(5)
if mode == 'exit': sys.stderr.write('go away\x07\n'); sys.exit(3)
if mode == 'silent': time.sleep(60)
recv()
if mode == 'version2': send(b'\x02' + struct.pack('>I', 2))
if mode == 'notversion': send(b'\x65' + struct.pack('>I', 3))
if mode == 'shortext': send(b'\x02' + struct.pack('>I', 3) + struct.pack('>I', 99) + b'abc')
send(b'\x02' + struct.pack('>I', 3))
data = bytes(range(256)) * 400          # 102400, more than the size it says
held = []
while True:
    p = recv()
    t, rid, rest = p[0], p[1:5], p[5:]
    if mode == 'hang': time.sleep(60)
    if mode == 'dies': sys.stderr.write('Connection to host closed by remote host.\n'); sys.exit(255)
    if mode == 'wrongid': status(b'\0\0\0\x63', 0); continue
    if mode == 'wrongtype': send(b'\x69' + rid + FILE); continue
    if mode == 'okfordata': status(rid, 0); continue
    if mode == 'stub': send(b'\x65' + rid); continue
    if mode == 'nomessage': send(b'\x65' + rid + struct.pack('>I', 3)); continue
    if mode == 'longhandle': send(b'\x66' + rid + S(b'x' * 300)); continue
    if t in (3, 11): send(b'\x66' + rid + S(b'h'))
    elif t == 4: status(rid, 0)
    elif t in (8, 17, 7):
        send(b'\x69' + rid + (struct.pack('>IQ', 1, 1 << 63) if mode == 'bigsize' else struct.pack('>II', 0x80000000, 0xffffffff) if mode == 'manyext' else FILE))
    elif t == 12:
        n = {'slash': b'../../x', 'dotdot': b'..', 'nul': b'a\0b', 'emptyname': b''}.get(mode, b'f')
        if mode == 'manynames': send(b'\x68' + rid + struct.pack('>I', 0xffffffff) + S(n) + S(n) + FILE)
        elif held: status(rid, 1)
        else: held.append(1); send(b'\x68' + rid + struct.pack('>I', 1) + S(n) + S(n) + FILE)
    elif t == 5:
        _, off, want = struct.unpack('>5sQI', rest)
        d = data[off:off + want]
        if mode == 'toolong': send(b'\x67' + rid + S(b'x' * (want + 1)))
        elif mode == 'nodata': send(b'\x67' + rid + S(b''))
        elif mode == 'lyinglength': send(b'\x67' + rid + struct.pack('>I', 50000) + b'abc')
        elif mode == 'readerror' and off >= 65536: status(rid, 4, b'disk\x1b[31m on fire')
        elif mode == 'short': send(b'\x67' + rid + S(d[:7001])) if d else status(rid, 1)
        elif mode == 'backwards':
            # answers in reverse order, as soon as the client has asked for everything
            held.append((rid, d))
            if off + want >= 100000 or not d:
                for r, x in reversed(held):
                    send(b'\x67' + r + S(x)) if x else status(r, 1)
                held = []
        elif d: send(b'\x67' + rid + S(d))
        else: status(rid, 1)
    elif t == 6:
        off = struct.unpack('>Q', rest[5:13])[0]
        if mode == 'full' and off >= 65536: status(rid, 4, b'No space left on device')
        else: status(rid, 0)
    else: status(rid, 8)
