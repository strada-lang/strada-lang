"""A stand-in for S3, in memory, that checks every signature with botocore.

server.py PORTFILE LOG; credentials AKTEST / se/cret+key, region eu-test-1.
"""
import hashlib, sys, base64, re, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlsplit, unquote, parse_qsl, quote
from xml.sax.saxutils import escape
import xml.etree.ElementTree as ET
from botocore.auth import S3SigV4Auth, S3SigV4QueryAuth
from botocore.awsrequest import AWSRequest
from botocore.credentials import Credentials

KEY, SECRET, REGION = 'AKTEST', 'se/cret+key', 'eu-test-1'
buckets, uploads, count = {}, {}, {}
log = open(sys.argv[2], 'w')
NS = 'xmlns="http://s3.amazonaws.com/doc/2006-03-01/"'
tag = lambda b: '"' + hashlib.md5(b).hexdigest() + '"'


class H(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def reply(self, status, body=b'', headers=None, length=None):
        if isinstance(body, str):
            body = body.encode()
        self.send_response(status)
        for k, v in (headers or {}).items():
            self.send_header(k, v)
        if status != 204:
            self.send_header('Content-Length', str(len(body) if length is None else length))
        self.end_headers()
        if self.command != 'HEAD':
            self.wfile.write(body)

    def error(self, status, code, msg=''):
        self.reply(status, f'<?xml version="1.0"?><Error><Code>{code}</Code><Message>{escape(msg)}</Message></Error>')

    def check(self, body):
        url = f'http://{self.headers["Host"]}{self.path}'
        q = dict(parse_qsl(urlsplit(url).query, keep_blank_values=True))
        cred = Credentials(KEY, SECRET)
        if 'X-Amz-Signature' in q:
            raw = re.sub(r'&X-Amz-Signature=[0-9a-f]+$', '', url)
            auth = S3SigV4QueryAuth(cred, 's3', REGION, expires=int(q['X-Amz-Expires']))
            r = AWSRequest(method=self.command, url=raw, headers={'host': self.headers['Host']})
            got, date, scope = q['X-Amz-Signature'], q['X-Amz-Date'], q['X-Amz-Credential']
        else:
            m = re.fullmatch(r'AWS4-HMAC-SHA256 Credential=([^,]+),SignedHeaders=([^,]+),Signature=([0-9a-f]{64})', self.headers.get('Authorization', ''))
            if not m:
                return 'no authorization'
            scope, names, got = m.groups()
            names = names.split(';')
            for h in self.headers:
                h = h.lower()
                if (h.startswith('x-amz-') or h in ('host', 'content-type', 'content-md5', 'range')) and h not in names:
                    return 'not signed: ' + h
            if self.headers['x-amz-content-sha256'] != hashlib.sha256(body).hexdigest():
                return 'checksum of the body'
            r = AWSRequest(method=self.command, url=url, data=body, headers={n: self.headers[n] for n in names})
            auth = S3SigV4Auth(cred, 's3', REGION)
            date = self.headers['x-amz-date']
        if scope != f'{KEY}/{date[:8]}/{REGION}/s3/aws4_request':
            return 'scope ' + scope
        r.context['timestamp'] = date
        want = auth.signature(auth.string_to_sign(r, auth.canonical_request(r)), r)
        return '' if want == got else 'signature'

    def handle_one(self):
        te = self.headers.get('Transfer-Encoding')
        body = self.rfile.read(int(self.headers.get('Content-Length') or 0))
        bad = 'chunked' if te else self.check(body)
        raw, _, qs = self.path.partition('?')
        q = dict(parse_qsl(qs, keep_blank_values=True))
        parts = raw.split('/', 2)
        b, k = unquote(parts[1]), unquote(parts[2], errors='surrogateescape') if len(parts) > 2 else ''
        # what the client really asked, for the run's log
        shown = ' '.join(sorted(x for x in q if not x.startswith('X-Amz')))
        if not k.startswith('k/'):
            print(self.command, re.sub(r'\s', '_', raw), shown, 'BAD ' + bad if bad else 'signed', file=log, flush=True)
        if bad:
            return self.error(403, 'SignatureDoesNotMatch', bad)
        count[(self.command, k)] = n = count.get((self.command, k), 0) + 1
        if k == 'fault/503-once' and n == 1:
            return self.error(503, 'SlowDown', 'Reduce your request rate')
        if k == 'fault/500':
            return self.error(500, 'InternalError', 'we\nare\x07sorry')
        if k == 'fault/drop' and n == 1 or k == 'fault/drop-always':
            self.reply(200, b'x' * 70000, length=100000)
            self.close_connection = True
            return
        if k == 'fault/drop':
            return self.reply(200, b'whole')
        if k == 'fault/region':
            return self.reply(301, b'', {'x-amz-bucket-region': 'eu-west-9', 'Location': 'http://127.0.0.1:1/'})
        if b == 'loop':
            return self.reply(200, f'<ListBucketResult {NS}><IsTruncated>true</IsTruncated><NextContinuationToken>x</NextContinuationToken></ListBucketResult>')
        if b == 'garbage':
            return self.reply(200, '<html><p>hello')
        if b == '':
            return self.reply(200, f'<ListAllMyBucketsResult {NS}><Owner><ID>1</ID></Owner><Buckets>' + ''.join(f'<Bucket><Name>{x}</Name></Bucket>' for x in sorted(buckets)) + '</Buckets></ListAllMyBucketsResult>')
        return getattr(self, 'on_' + self.command)(b, k, q, body)

    do_GET = do_PUT = do_POST = do_HEAD = do_DELETE = handle_one

    def meta(self):
        return {h.lower(): v for h, v in self.headers.items() if h.lower().startswith('x-amz-meta-') or h.lower() in ('content-type', 'cache-control')}

    def on_PUT(self, b, k, q, body):
        if not k:
            if b in buckets:
                return self.error(409, 'BucketAlreadyOwnedByYou', 'yours')
            if ET.fromstring(body)[0].text != REGION:
                return self.error(400, 'IllegalLocationConstraintException')
            buckets[b] = {}
            return self.reply(200)
        if b not in buckets:
            return self.error(404, 'NoSuchBucket', 'The specified bucket does not exist')
        if 'uploadId' in q:
            if k == 'fault/part2' and q['partNumber'] == '2':
                return self.error(400, 'EntityTooSmall', 'no')
            uploads[q['uploadId']][2][int(q['partNumber'])] = body
            return self.reply(200, b'', {'ETag': tag(body)})
        src = self.headers.get('x-amz-copy-source')
        if src:
            if k == 'fault/copy':
                return self.error(200, 'InternalError', 'copy failed late')
            _, sb, sk = src.split('/', 2)
            old = buckets.get(sb, {}).get(unquote(sk))
            if not old:
                return self.error(404, 'NoSuchKey', 'The specified key does not exist.')
            meta = self.meta() if self.headers.get('x-amz-metadata-directive') == 'REPLACE' else old[1]
            buckets[b][k] = (old[0], meta)
            return self.reply(200, f'<CopyObjectResult {NS}><ETag>{escape(tag(old[0]))}</ETag></CopyObjectResult>')
        buckets[b][k] = (body, self.meta())
        self.reply(200, b'', {'ETag': tag(body)})

    def on_POST(self, b, k, q, body):
        if 'uploads' in q:
            i = 'up/+ =' + str(len(uploads))
            uploads[i] = (b, k, {}, self.meta())
            return self.reply(200, f'<InitiateMultipartUploadResult {NS}><UploadId>{i}</UploadId></InitiateMultipartUploadResult>')
        if 'uploadId' in q:
            ub, uk, parts, meta = uploads[q['uploadId']]
            want = [(int(p[0].text), p[1].text) for p in ET.fromstring(body)]
            if want != [(n, tag(d)) for n, d in sorted(parts.items())] or min([len(d) for n, d in sorted(parts.items())][:-1] or [5 << 20]) < 5 << 20:
                return self.error(400, 'InvalidPart', 'parts')
            data = b''.join(d for n, d in sorted(parts.items()))
            del uploads[q['uploadId']]
            buckets[b][k] = (data, meta)
            return self.reply(200, f'\n<CompleteMultipartUploadResult {NS}><ETag>&quot;{hashlib.md5(data).hexdigest()}-{len(want)}&quot;</ETag></CompleteMultipartUploadResult>')
        if self.headers['content-md5'] != base64.b64encode(hashlib.md5(body).digest()).decode():
            return self.error(400, 'BadDigest')
        out = ''
        for o in ET.fromstring(body).iter('{http://s3.amazonaws.com/doc/2006-03-01/}Key'):
            if o.text == 'fault/undeletable':
                out += f'<Error><Key>{o.text}</Key><Code>AccessDenied</Code><Message>Access Denied</Message></Error>'
            elif buckets[b].pop(o.text, None) is None:
                print('delete of an unknown key', ascii(o.text), file=log, flush=True)
        self.reply(200, f'<DeleteResult {NS}>{out}</DeleteResult>')

    def on_HEAD(self, b, k, q, body):
        self.on_GET(b, k, q, body)

    def on_GET(self, b, k, q, body):
        if b not in buckets:
            return self.error(404, 'NoSuchBucket', 'The specified bucket does not exist')
        if k:
            o = buckets[b].get(k)
            if not o:
                return self.error(404, 'NoSuchKey', 'The specified key does not exist.')
            data, h = o[0], dict(o[1], ETag=tag(o[0]))
            if 'response-content-disposition' in q:
                h['Content-Disposition'] = q['response-content-disposition']
            m = re.fullmatch(r'bytes=(\d*)-(\d*)', self.headers.get('Range', ''))
            if m:
                a, z = m.groups()
                data = data[-int(z):] if a == '' else data[int(a):int(z) + 1 if z else None]
                if not data:
                    return self.error(416, 'InvalidRange', 'The requested range is not satisfiable')
            return self.reply(206 if m else 200, data, h)
        size = min(int(q.get('max-keys', 1000)), 70)
        after, d, pre = q.get('continuation-token', '')[2:] or q.get('start-after', ''), q.get('delimiter'), q.get('prefix', '')
        items, seen, more = [], [], ''
        last = ''
        for key in sorted(buckets[b], key=lambda x: x.encode('utf-8', 'surrogateescape')):
            enc = lambda x: x.encode('utf-8', 'surrogateescape')
            if not key.startswith(pre) or (after and enc(key) <= enc(after)):
                continue
            if d and d in key[len(pre):]:
                c = pre + key[len(pre):].split(d)[0] + d
                if c not in seen:
                    seen.append(c)
                continue
            if len(items) == size:
                more = last
                break
            items.append(key)
            last = key
        e = lambda x: quote(x, safe='/', errors='surrogateescape').replace('%20', '+')
        self.reply(200, f'<?xml version="1.0" encoding="UTF-8"?>\n<ListBucketResult {NS}><Name>{b}</Name><EncodingType>url</EncodingType><IsTruncated>{"true" if more else "false"}</IsTruncated>'
                   + (f'<NextContinuationToken>{escape("t+" + more)}</NextContinuationToken>' if more else '')
                   + ''.join(f'<Contents><Key>{e(x)}</Key><LastModified>2026-01-02T03:04:05.000Z</LastModified><ETag>{escape(tag(buckets[b][x][0]))}</ETag><Size>{len(buckets[b][x][0])}</Size><StorageClass>STANDARD</StorageClass></Contents>' for x in items)
                   + ''.join(f'<CommonPrefixes><Prefix>{e(x)}</Prefix></CommonPrefixes>' for x in seen) + '</ListBucketResult>')

    def on_DELETE(self, b, k, q, body):
        if 'uploadId' in q:
            uploads.pop(q['uploadId'])
            return self.reply(204)
        if k:
            buckets[b].pop(k, None)
            return self.reply(204)
        if b not in buckets:
            return self.error(404, 'NoSuchBucket', 'The specified bucket does not exist')
        if buckets[b]:
            return self.error(409, 'BucketNotEmpty', 'The bucket you tried to delete is not empty')
        del buckets[b]
        self.reply(204)


s = ThreadingHTTPServer(('127.0.0.1', 0), H)
s.daemon_threads = True
open(sys.argv[1], 'w').write(str(s.server_port))
threading.Timer(300, lambda: __import__('os')._exit(1)).start()
s.serve_forever()
