# TLS server for resume.strada: resume_server.py CERT KEY VERSION(1.2 or 1.3);
# prints its port. Answers one line per connection, which then stays open.
import socket, ssl, sys, threading
c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
c.load_cert_chain(sys.argv[1], sys.argv[2])
v = ssl.TLSVersion.TLSv1_2 if sys.argv[3] == "1.2" else ssl.TLSVersion.TLSv1_3
c.minimum_version = c.maximum_version = v
s = socket.create_server(("127.0.0.1", 0))
print(s.getsockname()[1], flush=True)
def serve(k):
    try:
        k.settimeout(30)
        k = c.wrap_socket(k, server_side=True)
        k.recv(1000)
        k.sendall(b"hello\n")
        k.recv(1000)
        k.close()
    except OSError:
        pass
while True:
    k, _ = s.accept()
    threading.Thread(target=serve, args=(k,), daemon=True).start()
