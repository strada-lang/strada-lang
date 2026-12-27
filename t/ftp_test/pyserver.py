# pyftpdlib for run.sh: pyserver.py DIR PORTFILE
import logging
import os
import sys

from pyftpdlib.authorizers import DummyAuthorizer
from pyftpdlib.handlers import FTPHandler
from pyftpdlib.servers import FTPServer

logging.basicConfig(level=logging.ERROR)
root, portfile = sys.argv[1:3]
FTPHandler.authorizer = DummyAuthorizer()
FTPHandler.authorizer.add_user("user", "secret", root, perm="elradfmwMT")
server = FTPServer(("127.0.0.1", 0), FTPHandler)
with open(portfile + ".new", "w") as f:
    f.write(str(server.socket.getsockname()[1]))
os.rename(portfile + ".new", portfile)
server.serve_forever()
