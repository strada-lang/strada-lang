#!/usr/bin/env python3
"""Short Perl cases, compiled and in the VM, against Perl's output.

cases.txt      one case per line, valid as Perl and (after `sub` -> `func`,
               "$x" -> "${x}") as Strada; prints with p(...)
more.txt       the same, sampled from generated grids: every way of changing
               a variable or element, one-value contexts, variables declared
               in loops and kept, loop aliases, container functions, formats
grid_*.txt     every kind of value (grid_kinds.txt) in every place a list is
               taken (grid_places.txt, @@ is the value)
set_*.txt      sampled grids with helper classes of their own (the s= / p=
               lines on top of the file): overloads, dispatch, tie, files
expected.txt   Perl's output; known.txt: where Strada differs, and how
               (false is 0, a match as an argument is one value, ...)

run.py [--update]     --update writes expected.txt and known.txt (needs perl)
Look at every line --update changes in known.txt before keeping it."""
import json, os, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
D = os.path.dirname(os.path.abspath(__file__)); R = os.path.dirname(os.path.dirname(D))
JOBS = int(os.environ.get('PC_JOBS') or os.cpu_count() or 2); PER = 270
lines = lambda n: [l.rstrip('\n') for l in open(os.path.join(D, n), encoding='utf8') if l.strip() and not l.startswith('##')]
def heads(ls):
    return [l[2:] for l in ls if l[:2] == 's='], [l[2:] for l in ls if l[:2] == 'p=']
pre = ''.join(l[1:] + ' ' for l in lines('grid_head.txt') if l[:2] not in ('s=', 'p='))
cases = lines('cases.txt') + lines('more.txt') + [pre + p.replace('@@', k) for p in lines('grid_places.txt') for k in lines('grid_kinds.txt')
                              if not ('..' in k and p.startswith('my $t = (@@)'))]   # a range as one value is an error
parts = [(heads(lines('grid_head.txt')), list(range(n, min(n + PER, len(cases))))) for n in range(0, len(cases), PER)]
for f in sorted(os.listdir(D)):
    if f.startswith('set_'):
        ls = lines(f); new = [l for l in ls if l[:2] not in ('s=', 'p=')]; n = len(cases); cases += new
        parts += [(heads(ls), list(range(n + i, n + min(i + PER, len(new))))) for i in range(0, len(new), PER)]

def strada(c):
    dq = lambda m: re.sub(r'(?<![\\$@{])\$([A-Za-z_]\w*)(?![\[{])', r'${\1}', m[0])
    return re.sub(r'\bsub\b(?= *(\{|\w+ *\{))', 'func', re.sub(r'"(?:[^"\\]|\\.)*"', dq, c))
def perl(c): return re.sub(r'\bfunc\b', 'sub', re.sub(r'\bmy (int|num|str|scalar) ', 'my ', c))
def run(cmd):
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300); return p.returncode, p.stdout.decode('utf8', 'replace')
def blocks(out):
    r = {}; k = None
    for l in out.split('\n'):
        m = re.match(r'^#(\d+)#$', l)
        if m: k = int(m[1]); r[k] = []
        elif k is not None: r[k].append(re.sub(r'\(0x[0-9a-f]+\)', '(0x)', l))
    return {k: '\n'.join(v).rstrip('\n') for k, v in r.items()}

def part(W, no, head, ids, update):
    sh_, ph_ = head; b = os.path.join(W, 'c%d' % no); out = {}
    s = 'func p(...@v) void { print(join("|", map { defined($_) ? "" . $_ : "undef" } @v) . "\\n"); }\n' + '\n'.join(sh_) + '\n'
    s += ''.join('func c%d() void { %s }\n' % (i, strada(cases[i])) for i in ids)
    s += 'func main() int {\n' + ''.join('say("#%d#"); try { c%d(); } catch ($e) { print("died: " . $e . "\\n"); }\n' % (i, i) for i in ids) + 'return 0; }\n'
    open(b + '.strada', 'w', encoding='utf8').write(s)
    rc, o = run([R + '/strada', '--tcc', '-O0', b + '.strada', '-o', b])
    if rc: return {'fail': 'does not compile:\n' + o[:1500]}
    out['c'] = blocks(run([b])[1])
    out['v'] = blocks(run([R + '/interpreter/strada-interp', b + '.strada'])[1])
    if update:
        q = 'use strict; no strict "refs"; no warnings; use utf8; binmode(STDOUT, ":utf8"); sub p { print(join("|", map { defined($_) ? "" . $_ : "undef" } @_) . "\\n"); }\n' + '\n'.join(ph_) + '\n'
        for i in ids:
            q += 'print "#%d#\\n"; eval <<\\EOCASE or do { my $e = $@; $e =~ s/ at \\(eval.*//s; $e =~ s/ at \\S+ line \\d+.*//s; print("died: " . $e . "\\n"); };\nno strict; { %s; }\n1;\nEOCASE\n' % (i, perl(cases[i]))
        open(b + '.pl', 'w', encoding='utf8').write(q); out['p'] = blocks(run(['perl', b + '.pl'])[1])
    return out

update = '--update' in sys.argv; ids = list(range(len(cases))); bad = 0
got = {'c': {}, 'v': {}, 'p': {}}
with tempfile.TemporaryDirectory() as W, ThreadPoolExecutor(JOBS) as ex:
    for r in ex.map(lambda n: part(W, n, parts[n][0], parts[n][1], update), range(len(parts))):
        if 'fail' in r: print('FAIL:', r['fail']); bad += 1; continue
        for k in r: got[k].update(r[k])
if bad: sys.exit(1)
X, K = os.path.join(D, 'expected.txt'), os.path.join(D, 'known.txt')
if update:
    open(X, 'w', encoding='utf8').write(''.join(json.dumps(got['p'].get(i), ensure_ascii=False) + '\n' for i in ids))
    kn = [(cases[i], got['c'].get(i)) for i in ids if got['c'].get(i) != got['p'].get(i)]
    open(K, 'w', encoding='utf8').write(''.join(json.dumps(k, ensure_ascii=False) + '\n' for k in kn)); print('known differences:', len(kn))
exp = [json.loads(l) for l in open(X, encoding='utf8')]; known = dict(json.loads(l) for l in open(K, encoding='utf8'))
if len(exp) != len(cases): print('FAIL: expected.txt has %d entries for %d cases (run --update)' % (len(exp), len(cases))); sys.exit(1)
for name, k in (('compiled', 'c'), ('VM', 'v')):
    d = [i for i in ids if got[k].get(i) != known.get(cases[i], exp[i])]
    print('%s: %s (%d cases)' % ('FAIL' if d else 'PASS', name, len(ids)))
    for i in d[:10]: print('  ', cases[i], '\n     want %r\n     got  %r' % (known.get(cases[i], exp[i]), got[k].get(i)))
    bad += len(d)
sys.exit(1 if bad else 0)
