# lib/JWT.strada and PyJWT (with Python's cryptography package): every
# algorithm in both directions, keys looked up in a JWK Set made by Python.
# usage: interop.py STRADA_PROGRAM DIR
import base64, json, os, random, subprocess, sys
import jwt
from cryptography.hazmat.primitives import serialization as ser
from cryptography.hazmat.primitives.asymmetric import ec, ed25519, rsa

prog, d = sys.argv[1:3]
failed = 0
def ok(good, name):
    global failed
    failed += not good
    print(('ok - ' if good else 'not ok - ') + name, flush=True)
def b64(b): return base64.urlsafe_b64encode(b).rstrip(b'=').decode()
def pem(k): return k.private_bytes(ser.Encoding.PEM, ser.PrivateFormat.PKCS8, ser.NoEncryption()).decode()
def run(mode, data):
    json.dump(data, open(d + '/in.json', 'w'))
    subprocess.run([prog, mode, d], check=True)
    return json.load(open(d + '/out.json'))

keys = {'rsa': rsa.generate_private_key(65537, 2048), 'p256': ec.generate_private_key(ec.SECP256R1()),
        'p384': ec.generate_private_key(ec.SECP384R1()), 'ed': ed25519.Ed25519PrivateKey.generate()}
secret = b64(os.urandom(48))
def key_of(alg):
    if alg[0] == 'H': return 'hs'
    if alg[:2] == 'ES': return 'p' + alg[2:]
    return 'ed' if alg == 'EdDSA' else 'rsa'
algs = ['HS256', 'HS384', 'HS512', 'RS256', 'RS384', 'RS512', 'PS256', 'PS384', 'PS512', 'ES256', 'ES384', 'EdDSA']
def claims(i):
    return {'iss': 'https://py.example', 'aud': random.choice(['api', ['x', 'api']]), 'iat': 1000, 'exp': 2000, 'i': i,
            'text': random.choice(['', 'a"b\\c/\n\t\x01', 'ünï¢ode ✓ 𝄞', 'x' * 500]), 'deep': {'a': [1, -2.5, None, True, {'b': []}]}, 'big': 2 ** 62}

# Strada signs, PyJWT checks
cases = []
for n in range(5):
    for a in algs:
        k = key_of(a)
        cases.append({'alg': a, 'kid': k, 'key': secret if k == 'hs' else pem(keys[k]), 'claims': claims(n)})
opt = {'verify_exp': False}
for c, t in zip(cases, run('make', {'make': cases})):
    k = c['key'].encode() if c['kid'] == 'hs' else keys[c['kid']].public_key()
    try: good = jwt.decode(t, k, algorithms=[c['alg']], audience='api', issuer='https://py.example', options=opt) == c['claims']
    except Exception as e: good = False; print('#', repr(e))
    ok(good and jwt.get_unverified_header(t) == {'alg': c['alg'], 'kid': c['kid'], 'typ': 'JWT'}, 'PyJWT reads ' + c['alg'])

# PyJWT signs, Strada checks
def num(v, n=None): return b64(v.to_bytes(n or (v.bit_length() + 7) // 8, 'big'))
r, p2, p3 = (keys[k].public_key().public_numbers() for k in ('rsa', 'p256', 'p384'))
jwks = {'keys': [
    {'kty': 'RSA', 'kid': 'rsa', 'use': 'sig', 'n': num(r.n), 'e': num(r.e), 'x5t': 'ignored'},
    {'kty': 'EC', 'kid': 'p256', 'crv': 'P-256', 'key_ops': ['verify'], 'x': num(p2.x, 32), 'y': num(p2.y, 32)},
    {'kty': 'EC', 'kid': 'p384', 'crv': 'P-384', 'alg': 'ES384', 'x': num(p3.x, 48), 'y': num(p3.y, 48)},
    {'kty': 'OKP', 'kid': 'ed', 'crv': 'Ed25519', 'x': b64(keys['ed'].public_key().public_bytes(ser.Encoding.Raw, ser.PublicFormat.Raw))}]}
cases, want = [], []
for n in range(5):
    for a in algs:
        k = key_of(a)
        c = claims(n)
        what = random.choice(['good'] * 3 + ['expired', 'audience', 'issuer', 'signature', 'algorithm', 'key'])
        now = 1500
        kid, enc_alg = k, a
        if what == 'expired': now = 2000
        if what == 'audience': c['aud'] = 'apis'
        if what == 'issuer': c['iss'] += '/'
        if what == 'key':
            if k == 'hs': what = 'good'
            else: kid = 'nobody'
        t = jwt.encode(c, secret if k == 'hs' else keys[k], algorithm=a, headers={'kid': kid})
        if what == 'signature':
            h, b, s = t.split('.')
            t = '.'.join([h, b64(json.dumps(dict(c, admin=True)).encode()), s])
        if what == 'algorithm': a = 'RS256' if a != 'RS256' else 'ES256'
        cases.append({'alg': a, 'key': secret, 'token': t, 'now': now})
        want.append((enc_alg, what, c))
for (a, w, c), got in zip(want, run('check', {'jwks': jwks, 'check': cases})):
    ok(json.loads(got) == c if w == 'good' and got[:1] == '{' else got == w, 'Strada reads %s: %s' % (a, w))
sys.exit(1 if failed else 0)
