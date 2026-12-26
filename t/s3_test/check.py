"""check.py keys N FILE: N random keys, one per line in hex.
check.py urls KEYS URLS: the client's presigned URLs against botocore's own."""
import random, re, sys
from datetime import datetime
from urllib.parse import parse_qs, urlsplit

if sys.argv[1] == 'keys':
    r = random.Random(7)
    fixed = [' ', '+', ' lead', 'trail ', 'a//b', '/abs', '.', '..', 'a/../b', './x', '%41', '%', 'a%2Fb', '?x=1&y', '#f', 'a\nb', '\r', '\x01', '\x7f', '~-._', '"\'<>&', 'ü', '\U0001f600/☃', 'é', '*', '\\', 'x' * 1000, 'a:b', '=', ';', '\u2028', '\ufffe']
    odd = 'aZ09 +%/?#&=;:@!$\'()*,~-._"<>\\^`{|}[]\n\t\x01\x7füßЖ中☃\U0001f600\u0301'
    keys = {'k/' + k for k in fixed}
    while len(keys) < int(sys.argv[2]):
        keys.add('k/' + ''.join(r.choice(odd) for _ in range(r.randint(1, 30))))
    open(sys.argv[3], 'w').write(''.join(k.encode().hex() + '\n' for k in sorted(keys)))
    sys.exit()

import botocore.auth, botocore.session
from botocore.config import Config
now = [None]
if hasattr(botocore.auth, 'get_current_datetime'):
    botocore.auth.get_current_datetime = lambda remove_tzinfo=True: now[0]
else:
    class D(datetime):
        @classmethod
        def utcnow(cls):
            return now[0]
    botocore.auth.datetime.datetime = D
clients = {}
def client(kind, token):
    if (kind, token) not in clients:
        kw = {'endpoint_url': 'http://localhost:9000'} if kind == 'path' else {}
        clients[kind, token] = botocore.session.Session().create_client('s3', region_name='eu-test-1', aws_access_key_id='AKTEST', aws_secret_access_key='se/cret+key', aws_session_token=token or None,
            config=Config(signature_version='s3v4', s3={'addressing_style': 'path' if kind == 'path' else 'virtual', 'payload_signing_enabled': True}), **kw)
    return clients[kind, token]
split = lambda u: (urlsplit(u)[:3], sorted(urlsplit(u).query.split('&')))
bad = n = 0
for line in open(sys.argv[3]):
    kind, token, op, key, url = line.rstrip('\n').split(' ')
    key = bytes.fromhex(key).decode()
    token = '' if token == '-' else token
    q = parse_qs(urlsplit(url).query)
    now[0] = datetime.strptime(q['X-Amz-Date'][0], '%Y%m%dT%H%M%SZ')
    params = {'Bucket': 'bkt', 'Key': key}
    if op == 'get_object':
        params['ResponseContentDisposition'] = 'attachment; filename="a b+c.txt"'
    want = client(kind, token).generate_presigned_url(op, params, int(q['X-Amz-Expires'][0]))
    n += 1
    if split(want) != split(url):
        bad += 1
        if bad < 4:
            print('DIFFERS', ascii(key), url, want, sep='\n  ')
print(f'{n} signed URLs compared with botocore, {bad} differ')
