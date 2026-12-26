# Interoperation of lib/Crypto.strada with Python's cryptography package and
# the openssl command, in both directions. The two text formats of
# Crypto::encrypt are written here again from the module's documentation.
# usage: interop.py STRADA_PROGRAM DIR
import base64, hashlib, hmac, json, os, subprocess, sys
from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization as ser
from cryptography.hazmat.primitives.asymmetric import ec, ed25519, ed448, rsa, padding, x25519
from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature, encode_dss_signature
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from cryptography.hazmat.primitives.kdf.hkdf import HKDF
from cryptography.hazmat.primitives.kdf.scrypt import Scrypt

prog, d = sys.argv[1:3]
failed = 0

def ok(good, name):
    global failed
    failed += not good
    print(('ok - ' if good else 'not ok - ') + name, flush=True)

def b64(b): return base64.urlsafe_b64encode(b).rstrip(b'=').decode()
def unb64(s): return base64.urlsafe_b64decode(s + '=' * (-len(s) % 4))
H = {'sha256': hashes.SHA256(), 'sha384': hashes.SHA384(), 'sha512': hashes.SHA512()}

def box(key, text, aad, nonce=None):
    nonce = nonce or os.urandom(12)
    return b64(nonce + AESGCM(key).encrypt(nonce, text, aad))
def unbox(key, s, aad):
    r = unb64(s)
    return AESGCM(key).decrypt(r[:12], r[12:], aad)
def pwkey(pw, salt, ln): return Scrypt(salt=salt, length=32, n=2 ** ln, r=8, p=1).derive(pw)

def pads(o, h):
    if o['padding'] == 'pss': return padding.PSS(padding.MGF1(h), h.digest_size)
    return padding.PKCS1v15()

def verifies(pub, sig, data, o):
    try:
        if isinstance(pub, rsa.RSAPublicKey): pub.verify(sig, data, pads(o, H[o['hash']]), H[o['hash']])
        elif isinstance(pub, ed25519.Ed25519PublicKey): pub.verify(sig, data)
        else:
            if o['format'] == 'raw':
                f = len(sig) // 2
                sig = encode_dss_signature(int.from_bytes(sig[:f], 'big'), int.from_bytes(sig[f:], 'big'))
            pub.verify(sig, data, ec.ECDSA(H[o['hash']]))
        return True
    except InvalidSignature:
        return False

def jwk(pub):
    n = pub.public_numbers() if not isinstance(pub, ed25519.Ed25519PublicKey) else None
    if n is None: return {'kty': 'OKP', 'crv': 'Ed25519', 'x': b64(pub.public_bytes(ser.Encoding.Raw, ser.PublicFormat.Raw))}
    if isinstance(pub, rsa.RSAPublicKey):
        i = lambda v: b64(v.to_bytes((v.bit_length() + 7) // 8, 'big'))
        return {'kty': 'RSA', 'n': i(n.n), 'e': i(n.e)}
    f = (pub.curve.key_size + 7) // 8
    return {'kty': 'EC', 'crv': 'P-%d' % pub.curve.key_size, 'x': b64(n.x.to_bytes(f, 'big')), 'y': b64(n.y.to_bytes(f, 'big'))}

def spki(pub): return pub.public_bytes(ser.Encoding.PEM, ser.PublicFormat.SubjectPublicKeyInfo).decode()

data = bytes(range(256)) * 5 + 'häßlich'.encode()
open(d + '/data', 'wb').write(data)

# ---- Strada makes, Python and openssl read
subprocess.run([prog, 'make', d], check=True)
s = json.load(open(d + '/strada.json'))
assert s['box'].startswith('s1.')
ok(unbox(unb64(s['key']), s['box'][3:], b's1\0the context') == data, 'Python decrypts encrypt()')
v, cost, salt, rest = s['pwbox'].split('.')
ok(v == 'p1' and unbox(pwkey(b'pass word', unb64(salt), int(cost)), rest, ('p1.%s.%s' % (cost, salt)).encode() + b'\0the context') == data,
   'Python decrypts encrypt_password()')
for k in s['keys']:
    n = k['type'] + ' ' + k['curve']
    priv = ser.load_pem_private_key(k['pem'].encode(), None)
    enc = ser.load_pem_private_key(k['enc'].encode(), b's3cret')
    pub = ser.load_pem_public_key(k['pub'].encode())
    ok(spki(priv.public_key()) == spki(enc.public_key()) == spki(pub) and jwk(pub) == k['jwk'], n + ': Python reads PEM, encrypted PEM and JWK')
    canon = json.dumps(jwk(pub), sort_keys=True, separators=(',', ':')).encode()
    ok(b64(hashlib.sha256(canon).digest()) == k['thumb'], n + ': thumbprint')
    ok(all(verifies(pub, bytes.fromhex(x['sig']), data, x['opts']) for x in k['sigs']) and
       not any(verifies(pub, bytes.fromhex(x['sig']), data + b'x', x['opts']) for x in k['sigs']), n + ': Python verifies the signatures')
    open(d + '/pub.pem', 'w').write(k['pub'])
    open(d + '/sig', 'wb').write(bytes.fromhex(k['sigs'][0]['sig']))
    cmd = ['openssl', 'pkeyutl', '-verify', '-pubin', '-inkey', d + '/pub.pem', '-rawin', '-in', d + '/data', '-sigfile', d + '/sig']
    if k['type'] == 'rsa': cmd += ['-digest', 'sha256', '-pkeyopt', 'rsa_padding_mode:pss', '-pkeyopt', 'rsa_pss_saltlen:digest']
    if k['type'] == 'ec': cmd += ['-digest', 'sha256']
    ok(subprocess.run(cmd, capture_output=True).returncode == 0, n + ': openssl verifies the first signature')

# ---- Python and openssl make, Strada reads
out = {'kdf': [], 'keys': [], 'bad_keys': []}
key = os.urandom(32)
out['key'] = b64(key)
out['box'] = 's1.' + box(key, data, b's1\0the context')
salt = os.urandom(16)
head = 'p1.15.' + b64(salt)
out['pwbox'] = head + '.' + box(pwkey(b'pass word', salt, 15), data, head.encode() + b'\0the context')
for i in range(12):
    h = ['sha256', 'sha384', 'sha512'][i % 3]
    k, sa, info, t = os.urandom(1 + i * 13), os.urandom(i * 7), os.urandom(i * 5), os.urandom(i * 11)
    ln = 1 + i * 37
    out['kdf'].append(dict(f='hkdf', name=str(i), hash=h, key=k.hex(), salt=sa.hex(), info=info.hex(), len=ln,
                           want=HKDF(H[h], ln, sa, info).derive(k).hex()))
    out['kdf'].append(dict(f='pbkdf2', name=str(i), hash=h, key=k.hex(), salt=sa.hex(), n=1 + i * 50, len=ln,
                           want=hashlib.pbkdf2_hmac(h, k, sa, 1 + i * 50, ln).hex()))
    out['kdf'].append(dict(f='hmac', name=str(i), hash=h, key=k.hex(), text=t.hex(), want=hmac.new(k, t, h).hexdigest()))
    out['kdf'].append(dict(f='scrypt', name=str(i), key=k.hex(), salt=sa.hex(), n=2 ** (1 + i), r=1 + i % 4, p=1 + i % 3, len=ln,
                           want=hashlib.scrypt(k, salt=sa, n=2 ** (1 + i), r=1 + i % 4, p=1 + i % 3, dklen=ln).hex()))
    gk, nonce = os.urandom([16, 24, 32][i % 3]), os.urandom(12)
    out['kdf'].append(dict(f='gcm', name=str(i), key=gk.hex(), salt=nonce.hex(), text=t.hex(), info=info.hex(),
                           want=AESGCM(gk).encrypt(nonce, t, info).hex()))

def add(name, priv, fmt, pw=''):
    e = ser.BestAvailableEncryption(pw.encode()) if pw else ser.NoEncryption()
    pub, sigs = priv.public_key(), []
    if isinstance(priv, rsa.RSAPrivateKey):
        for h in H:
            for p in ('pss', 'pkcs1'):
                o = {'hash': h, 'padding': p}
                sigs.append({'opts': o, 'sig': priv.sign(data, pads(o, H[h]), H[h]).hex()})
    elif isinstance(priv, ed25519.Ed25519PrivateKey):
        sigs.append({'opts': {}, 'sig': priv.sign(data).hex()})
    else:
        f = priv.curve.key_size // 8
        for h in H:
            x = priv.sign(data, ec.ECDSA(H[h]))
            r, t = decode_dss_signature(x)
            sigs.append({'opts': {'hash': h, 'format': 'der'}, 'sig': x.hex()})
            sigs.append({'opts': {'hash': h, 'format': 'raw'}, 'sig': (r.to_bytes(f, 'big') + t.to_bytes(f, 'big')).hex()})
    out['keys'].append(dict(name=name, **{'pass': pw}, pem=priv.private_bytes(ser.Encoding.PEM, fmt, e).decode(), pub=spki(pub), jwk=jwk(pub), sigs=sigs))
    return pub

P8, OLD = ser.PrivateFormat.PKCS8, ser.PrivateFormat.TraditionalOpenSSL
r2 = rsa.generate_private_key(65537, 2048)
p = add('RSA PKCS#8', r2, P8)
out['keys'][-1]['pub'] = p.public_bytes(ser.Encoding.PEM, ser.PublicFormat.PKCS1).decode()
add('RSA PKCS#1', r2, OLD)
add('RSA encrypted', rsa.generate_private_key(3, 3072), P8, 'pw')
add('EC P-256', ec.generate_private_key(ec.SECP256R1()), P8)
for i in range(6): add('EC P-256 SEC1 %d' % i, ec.generate_private_key(ec.SECP256R1()), OLD, 'x' if i % 2 else '')
add('EC P-384', ec.generate_private_key(ec.SECP384R1()), P8)
add('Ed25519', ed25519.Ed25519PrivateKey.generate(), P8)
def bad(name, pub): out['bad_keys'].append({'name': name, 'pem': spki(pub) if not isinstance(pub, str) else pub})
bad('secp256k1', ec.generate_private_key(ec.SECP256K1()).public_key())
bad('P-521', ec.generate_private_key(ec.SECP521R1()).public_key())
bad('X25519', x25519.X25519PrivateKey.generate().public_key())
bad('Ed448', ed448.Ed448PrivateKey.generate().public_key())
good = spki(p)
bad('cut short', good[:200] + '\n-----END PUBLIC KEY-----\n')
bad('empty', '')
subprocess.run(['openssl', 'ecparam', '-name', 'prime256v1', '-genkey', '-param_enc', 'explicit', '-noout', '-out', d + '/k3.pem'], check=True, capture_output=True)
bad('P-256 written out in numbers', subprocess.run(['openssl', 'ec', '-in', d + '/k3.pem', '-pubout', '-param_enc', 'explicit'], check=True, capture_output=True, text=True).stdout)
# a certificate and keys written by the openssl command
subprocess.run(['openssl', 'req', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:P-256', '-nodes', '-keyout', d + '/k.pem',
                '-out', d + '/c.pem', '-days', '2', '-subj', '/CN=test'], check=True, capture_output=True)
pv = ser.load_pem_private_key(open(d + '/k.pem', 'rb').read(), None)
add('key and certificate by openssl', pv, P8)
out['keys'][-1]['pub'] = open(d + '/c.pem').read()
subprocess.run(['openssl', 'ecparam', '-name', 'prime256v1', '-genkey', '-out', d + '/k2.pem'], check=True, capture_output=True)
add('openssl ecparam -genkey', ser.load_pem_private_key(open(d + '/k2.pem', 'rb').read(), None), P8)
out['keys'][-1]['pem'] = open(d + '/k2.pem').read()     # EC PARAMETERS in front of the key
json.dump(out, open(d + '/python.json', 'w'))
rc = subprocess.run([prog, 'check', d]).returncode
sys.exit(1 if failed or rc else 0)
