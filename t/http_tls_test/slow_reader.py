# A TLS server that reads slowly: prints its port, then the bytes it received
# and "end", or the error the connection broke with.
import socket, ssl, sys, time
s = socket.create_server(("127.0.0.1", 0))
print(s.getsockname()[1], flush=True)
s.settimeout(30)
c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
c.load_cert_chain(sys.argv[1], sys.argv[2])
k, _ = s.accept()
k.settimeout(30)
k = c.wrap_socket(k, server_side=True, suppress_ragged_eofs=False)
time.sleep(0.5)
n = 0
try:
    while True:
        b = k.recv(4096)
        if not b:
            print(n, "end")
            break
        n += len(b)
        time.sleep(0.002)
except Exception as e:
    print(n, repr(e))
