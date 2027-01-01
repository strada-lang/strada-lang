#!/usr/bin/env python3
"""run.py FIRST LAST [NFUNCS]: make the programs of these seeds and compare compiled
code, the VM, the VM without the JIT, and Perl.
Environment: T toolchain directory (needed), W where the programs go (a new
directory by default), MODES gen.py modes taken in turn (comma list of letters:
x the full grammar, t typed variables, n no try/catch, b no try around the
statements, o build at -O2), SECS deadline, JOBS programs at a time (2), NOPERL=1 leave Perl out."""
import sys, os, subprocess, re, concurrent.futures as cf
T = os.environ['T']; D = os.path.dirname(os.path.abspath(__file__)); W = os.environ.get('W') or __import__('tempfile').mkdtemp(prefix='strada-fuzz.'); NOPERL = os.environ.get('NOPERL')
MODES = os.environ.get('MODES', ',t,nb,tnb').split(',')
N = int(sys.argv[3]) if len(sys.argv) > 3 else 40
def sh(cmd, t=4):
    try:
        p = subprocess.run(cmd, capture_output=True, timeout=t, cwd=W, preexec_fn=lambda: __import__('resource').setrlimit(__import__('resource').RLIMIT_AS, (3 << 30, 3 << 30)))
        return p.returncode, p.stdout.decode('utf8', 'replace'), p.stderr.decode('utf8', 'replace')
    except subprocess.TimeoutExpired as e: return -99, (e.stdout or b'').decode('utf8', 'replace'), 'TIMEOUT'
# (no address randomization, where the system allows it: a text made of an
# address can match a pattern in one run and not in the next)
FIX = ['setarch', '-R']
try: FIX = FIX if subprocess.run(FIX + ['true'], capture_output=True).returncode == 0 else []
except OSError: FIX = []
def split(out):
    m = {}
    for l in out.split('\n'):
        k = re.match(r'(\d+)\.(\d+) ', l)
        if k: m[(int(k[1]), int(k[2]))] = re.sub(r'0x[0-9a-fA-F]+', '0x', l)
    return m
END = __import__('time').time() + float(os.environ.get('SECS', '45'))
def one(seed):
    if __import__('time').time() > END: return [('SKIP', seed, 0, 0, '')]
    b = '%s/s%d' % (W, seed); res = []; drop = set()
    mode = MODES[seed % len(MODES)]; opt = '-O2' if 'o' in mode else '-O0'
    if 'b' in mode:   # no try: leave out the functions where something dies
        subprocess.run([sys.executable, D + '/gen.py', str(seed), str(N), b, '', mode.replace('b', '')], check=True)
        rc, o, e = sh(['perl', b + '.pl'])
        for m in re.finditer(r'^died (\d+)$', o, re.M): drop.add(int(m[1]))
    for _ in range(12):
        only = ','.join('%d.%d' % (n, m) for n in range(N) if n not in drop for m in range(6))
        subprocess.run([sys.executable, D + '/gen.py', str(seed), str(N), b, only, mode], check=True)
        rc, o, e = sh([T + '/strada', opt] + ([] if 'o' in mode else ['--tcc']) + [b + '.strada', '-o', b + '.x'], 60)
        if rc == 0: break
        src = open(b + '.strada').read().split('\n'); hit = 0
        for m in re.finditer(r'\.strada:(\d+)[:\d]*: (.*)', e + o):
            i = int(m[1]) - 1
            while i > 0 and not src[i].startswith('func c'): i -= 1
            k = re.match(r'func c(\d+)', src[i])
            if k and int(k[1]) not in drop:
                drop.add(int(k[1])); hit = 1; res.append(('COMPILE', seed, int(k[1]), 0, m[2] + '\n   ' + src[int(m[1]) - 1].strip()[:600]))
        if not hit: res.append(('COMPILE?', seed, 0, 0, (e + o)[:600])); return res
    r = {'c': sh(FIX + [b + '.x']), 'vm': sh(FIX + [T + '/interpreter/strada-interp', b + '.strada']), 'nj': sh(FIX + [T + '/interpreter/strada-interp', '--no-jit', b + '.strada']), 'pl': (0, '', '') if NOPERL else sh(['perl', b + '.pl'])}
    src = open(b + '.strada').read(); m = {k: split(v[1]) for k, v in r.items()}
    if all(v[0] == -99 for v in r.values()): return [('ALLTIMEOUT', seed, 0, 0, '')]
    for k, v in r.items():
        if v[0] != 0 and 'Deep recursion' not in r['vm'][2]: res.append(('EXIT', seed, 0, 0, '%s rc=%s last=%s err=%s' % (k, v[0], v[1].strip().split('\n')[-1][:60], v[2][-200:])))
    for n in range(N):
        for q in range(6):
            v = [m[k].get((n, q)) for k in ('c', 'vm', 'nj', 'pl')]
            if NOPERL: v[3] = v[1]
            if 't' in mode and 'x' in mode: v[3] = v[1] if v[1] == v[2] else v[0]   # typed variables convert; Perl's do not
            if len(set(v)) > 1 and None not in v and not re.search(r"'-?\d{10,}", ' '.join(v)):
                kind = 'PERL' if v[0] == v[1] == v[2] else ('VM' if v[0] == v[3] and v[1] == v[2] else 'COMP' if v[1] == v[2] == v[3] else 'JIT' if v[1] != v[2] else 'ALL')
                body = src[src.index('func c%d()' % n):].split('\n'); line = body[2 + 2 * q].strip()
                prev = m['c'].get((n, q - 1), '') if q else ''
                res.append((kind, seed, n, q, '%s\n  before %s\n  c    %s\n  vm   %s\n  perl %s' % (line, prev, v[0], v[1], v[3]))); break
    return res
tot = {}
# (processes, not threads: one program's huge output would keep the others from
# being read in time)
with cf.ProcessPoolExecutor(int(os.environ.get('JOBS', '2'))) as ex:
    for r in ex.map(one, range(int(sys.argv[1]), int(sys.argv[2]) + 1)):
        for k in r:
            tot[k[0]] = tot.get(k[0], 0) + 1
            if k[0] != 'SKIP': print('## %s %d c%d.%d\n%s' % k, flush=True)
if 'W' not in os.environ: __import__('shutil').rmtree(W, ignore_errors=True)   # W=DIR keeps the programs
print('TOTAL', {k: v for k, v in tot.items() if k != 'SKIP'}, 'not run: %d' % tot.get('SKIP', 0), file=sys.stderr)
