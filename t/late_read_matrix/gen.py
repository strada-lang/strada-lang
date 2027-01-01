#!/usr/bin/env python3
"""Late-operand-read matrix. An operand that is a variable or an element is
read when its operator runs, so it sees what a later operand of the same
operator assigned to it (Perl). Every case is one statement with such an
operand (the victim) and a later operand that assigns it (the trigger).

Writes into the directory given as argv[1], for argv[2] parts N (default 1):
  plain_N.strada    the cases, in programs without `try`
  guarded_N.strada  the same cases, each statement inside a `try` block
  twin.pl           all cases in one Perl program; its output is the expectation
The parts hold the cases in order, so their outputs one after the other are
what one program with all cases prints.
Every program prints one line per case: "<id> <result>"."""
import re, sys

out_dir = sys.argv[1]
parts = int(sys.argv[2]) if len(sys.argv) > 2 else 1

# ---- victims ---------------------------------------------------------------
# name, read expression, modes, kind ('' untyped, 'int', 'num')
GLOBALS = [
    ('gs',  '$gs',            'SN', ''),
    ('go',  '$go',            'SN', ''),
    ('gi',  '$gi',            'N',  'int'),
    ('gn',  '$gn',            'N',  'num'),
    ('ga',  '$ga[0]',         'SN', ''),
    ('gak', '$ga[$gz]',       'SN', ''),
    ('gac', '$ga[ix()]',      'SN', ''),
    ('gh',  '$gh{"k"}',       'SN', ''),
    ('ghk', '$gh{$gkey}',     'SN', ''),
    ('ghc', '$gh{kk()}',      'SN', ''),
    ('gr',  '$gr->[0]',       'SN', ''),
    ('grh', '$grh->{"k"}',    'SN', ''),
    ('gn2', '$gh2{"a"}{"b"}', 'SN', ''),
    ('gaa', '$gaa[1][0]',     'SN', ''),
    ('grr', '$grr->{"a"}[0]', 'SN', ''),
    ('gsr', '$$gsr',          'SN', ''),
    ('ger', '$$ger',          'SN', ''),
]
# name, read expression, modes, kind, declaration (OLD is replaced)
LOCALS = [
    ('lx',  '$lx',          'SN', '',    'my scalar $lx = OLD;'),
    ('li',  '$li',          'N',  'int', 'my int $li = OLD;'),
    ('ln',  '$ln',          'N',  'num', 'my num $ln = OLD;'),
    ('la',  '$la[0]',       'SN', '',    'my array @la = (OLD, "e1");'),
    ('lh',  '$lh{"k"}',     'SN', '',    'my hash %lh = ("k" => OLD, "j" => 1);'),
    ('lr',  '$lr->[0]',     'SN', '',    'my scalar $lr = [OLD, "e1"];'),
    ('lrh', '$lrh->{"k"}',  'SN', '',    'my scalar $lrh = {"k" => OLD};'),
    ('lsr', '$$lsr',        'SN', '',    'my scalar $lsv = OLD; my scalar $lsr = \\$lsv;'),
]

def vals(mode, kind):
    """old, new, what the trigger returns"""
    if mode == 'S':
        return '"apple"', '"melon"', '"F"'
    if kind == 'num':
        return '1.5', '2.5', '5'
    return '12', '24', '5'

# ---- forms -----------------------------------------------------------------
# V the victim, F a trigger that returns "F" / 5, G a trigger that returns
# the new value. The result goes to $y.
FORMS_S = [
    '$y = V . F;',
    '$y = F . V;',
    '$y = V . F . V;',
    '$y = V . "x" . F;',
    '$y = "<" . V . F;',
    '$y = V . (F . "!");',
    '$y = (V eq G) ? "T" : "N";',
    '$y = (V ne G) ? "T" : "N";',
    '$y = (V lt G) ? "T" : "N";',
    '$y = (V ge G) ? "T" : "N";',
    '$y = V cmp G;',
    '@t = (V, F); $y = join(",", @t);',
    '@t = (V, F, V); $y = join(",", @t);',
    '$t = [V, F]; $y = join(",", @{$t});',
    '$t = {"a" => V, "b" => F}; $y = $t->{"a"};',
    '%th = ("a" => V, "b" => F); $y = $th{"a"};',
    '$y = two(V, F);',
    '$y = var3(V, F, V);',
    '$y = $o->m(V, F);',
    '$y = $c2->(V, F);',
    '@t = (); push(@t, V, F); $y = join(",", @t);',
    '($p, $q) = (V, F); $y = $p . $q;',
    '$y = join("-", V, F);',
    '$y = join("-", V, F, V);',
    '$y = sprintf("%s:%s", V, F);',
    '$y = substr(V, (F eq "F" ? 0 : 1), 3);',
    '$y = index(V, G) . "";',
    '$y = uc(V) . F;',
    '$y = V x (F eq "F" ? 2 : 1);',
    '$y = "[" . two(V, F) . "]";',
    '$y = (V, F)[0];',
    '$y = ""; foreach my $e (V, F) { $y = $y . $e; }',
]
FORMS_N = [
    '$y = V + F;',
    '$y = V - F;',
    '$y = V * F;',
    '$y = V / F;',
    '$y = V % F;',
    '$y = V ** F;',
    '$y = F + V;',
    '$y = V + F + V;',
    '$y = V + 1 + F;',
    '$y = V * 2 + F;',
    '$y = -V + F;',
    '$y = (V == G) ? "T" : "N";',
    '$y = (V != G) ? "T" : "N";',
    '$y = (V < G) ? "T" : "N";',
    '$y = (V <= G) ? "T" : "N";',
    '$y = (V > G) ? "T" : "N";',
    '$y = (V >= G) ? "T" : "N";',
    '$y = V <=> G;',
    '$y = abs(V) + F;',
    '@t = (V, F); $y = join(",", @t);',
    '$y = V . F;',
    '$y = join("-", V, F);',
    '$y = ($t = V + F) + 1;',
    'TYPED = V + F; $y = TYPED;',
    'TYPED = V * F + V; $y = TYPED;',
]
FORMS_N_INT = [            # not for num victims
    '$y = join(",", V .. (F + 22));',
    '$y = V & F;',
    '$y = V | F;',
    '$y = V << F;',
    '$y = sprintf("%d:%d", V, F);',
    '$y = add2(V, F);',
]
# compound assignment: the target is the victim, the trigger assigns it
FORMS_C = [
    'V += F; $y = V;',
    'V -= F; $y = V;',
    'V *= F; $y = V;',
    'V .= F; $y = V;',
    'V ||= F; $y = V;',
    'V &&= F; $y = V;',
    'V //= F; $y = V;',
    'V = V + F; $y = V;',
    'V = F + V; $y = V;',
    'V = V . F; $y = V;',
    '$y = (V += F) + 1; $y = $y . "/" . V;',
    '$y = V++ + F; $y = $y . "/" . V;',
]
FORMS_C_FLOAT = [          # not for int victims: the storage truncates
    'V /= F; $y = V;',
]
FORMS_C_INT = [            # not for num victims
    'V %= F; $y = V;',
    'V **= F; $y = V;',
    'V x= F; $y = V;',
]

HEADER = r'''
my scalar $gs = "";
our scalar $go = "";
my int $gi = 0;
my num $gn = 0.0;
my array @ga = ();
my hash %gh = ();
my scalar $gr = 0;
my scalar $grh = 0;
my hash %gh2 = ();
my array @gaa = ();
my scalar $grr = 0;
my scalar $gsv = 0;
my scalar $gsr = 0;
my scalar $ger = 0;
my scalar $gz = 0;
my scalar $gkey = "k";

func ix() int { return 0; }
func kk() str { return "k"; }
func two(scalar $a1, scalar $b1) scalar { return $a1 . "+" . $b1; }
func var3(scalar ...@v) scalar { return join("+", @v); }
func add2(int $a1, int $b1) int { return $a1 * 1000 + $b1; }

func rset(scalar $old) void {
    $gs = $old; $go = $old;
    @ga = ($old, "e1");
    %gh = ("k" => $old, "n" => 1);
    $gr = [$old, "e1"];
    $grh = {"k" => $old};
    %gh2 = ("a" => {"b" => $old});
    @gaa = ([0], [$old]);
    $grr = {"a" => [$old]};
    $gz = 0; $gkey = "k";
    $gsv = $old; $gsr = \$gsv; $ger = \$ga[0];
}

package O;
func new() scalar { my hash %s = (); return bless(\%s, "O"); }
func m(scalar $self, scalar $a1, scalar $b1) scalar { return $a1 . "~" . $b1; }
package main;
'''

def assign_target(read):
    # the trigger assigns the element the read names
    return read.replace('ix()', '0').replace('kk()', '"k"')

cases = []      # (id, [setup lines], statement)
trig_defs = []
seen_trig = set()

def global_trigger(name, read, mode, kind, ret_new, scalar_ret):
    old, new, ret = vals(mode, kind)
    fn = 'f' + mode + ('2' if ret_new else '') + ('s' if scalar_ret else '') + '_' + name
    if fn not in seen_trig:
        seen_trig.add(fn)
        rtype = 'scalar'
        if mode == 'N' and not scalar_ret:
            rtype = 'num' if (kind == 'num' and ret_new) else 'int'
        trig_defs.append('func %s() %s { %s = %s; return %s; }'
                         % (fn, rtype, assign_target(read), new, new if ret_new else ret))
    return fn + '()'

def inline_trigger(read, mode, kind, ret_new):
    old, new, ret = vals(mode, kind)
    return '(do { %s = %s; %s; })' % (assign_target(read), new, new if ret_new else ret)

def forms_for(mode, kind):
    if mode == 'S':
        return [('S', f) for f in FORMS_S]
    out = [('N', f) for f in FORMS_N]
    if kind != 'num':
        out += [('N', f) for f in FORMS_N_INT]
    out += [('C', f) for f in FORMS_C]
    if kind != 'int':
        out += [('C', f) for f in FORMS_C_FLOAT]
    if kind != 'num':
        out += [('C', f) for f in FORMS_C_INT]
    return out

def add_case(cid, setup, form, read, F, G, kind):
    st = form
    if 'TYPED' in st:
        tv = '$ty'
        setup = setup + ['my %s $ty = 0;' % (kind if kind else 'int')]
        st = st.replace('TYPED', tv)
    def sub_tok(text, tok, rep):
        return re.sub(r'(?<![\w"$])' + tok + r'(?![\w"])', lambda m: rep, text)
    st = sub_tok(st, 'G', '\x02')
    st = sub_tok(st, 'F', '\x03')
    st = sub_tok(st, 'V', read)
    st = st.replace('\x02', G).replace('\x03', F)
    cases.append((cid, setup, st))

n = 0
for (name, read, modes, kind) in GLOBALS:
    for mode in modes:
        old, new, ret = vals(mode, kind)
        trigs = [('fn', 0)]
        if kind:
            trigs.append(('fs', 1))
        trigs.append(('in', 0))
        for (tname, sret) in trigs:
            for fi, (grp, form) in enumerate(forms_for(mode, kind)):
                if tname == 'in':
                    F = inline_trigger(read, mode, kind, 0)
                    G = inline_trigger(read, mode, kind, 1)
                else:
                    F = global_trigger(name, read, mode, kind, 0, sret)
                    G = global_trigger(name, read, mode, kind, 1, sret)
                setup = ['rset(%s);' % old]
                if kind == 'int':
                    setup.append('$gi = %s;' % old)
                if kind == 'num':
                    setup.append('$gn = %s;' % old)
                n += 1
                add_case('%s.%s.%s.%s%d' % (mode, name, tname, grp, fi), setup, form, read, F, G, kind)

for (name, read, modes, kind, decl) in LOCALS:
    for mode in modes:
        old, new, ret = vals(mode, kind)
        for tname in ('cl', 'in'):
            for fi, (grp, form) in enumerate(forms_for(mode, kind)):
                setup = ['rset(%s);' % old, decl.replace('OLD', old)]
                if tname == 'cl':
                    setup.append('my scalar $cl = func () scalar { %s = %s; return %s; };' % (read, new, ret))
                    setup.append('my scalar $cg = func () scalar { %s = %s; return %s; };' % (read, new, new))
                    F, G = '$cl->()', '$cg->()'
                else:
                    F = inline_trigger(read, mode, kind, 0)
                    G = inline_trigger(read, mode, kind, 1)
                add_case('%s.%s.%s.%s%d' % (mode, name, tname, grp, fi), setup, form, read, F, G, kind)

COMMON_DECL = ['my scalar $y = "";', 'my scalar $t = 0;', 'my array @t = ();', 'my hash %th = ();',
               'my scalar $p = "";', 'my scalar $q = "";']

def body(cid, setup, st, guarded):
    lines = list(setup)
    for d in COMMON_DECL:
        var = d.split()[2]
        if var in st or var == '$y':
            lines.append(d)
    if '$o->' in st:
        lines.append('my scalar $o = O::new();')
    if '$c2->' in st:
        lines.append('my scalar $c2 = func (scalar $a1, scalar $b1) scalar { return $a1 . "^" . $b1; };')
    if guarded:
        lines.append('try { ' + st + ' } catch ($e) { $y = "THROW"; }')
    else:
        lines.append(st)
    lines.append('say("%s " . $y);' % cid)
    return lines

def program(guarded, lo, hi):
    used = []
    for i in range(lo, hi):
        cid, setup, st = cases[i]
        used.append('func c%d() void {' % i)
        used += ['    ' + l for l in body(cid, setup, st, guarded)]
        used.append('}')
    text = '\n'.join(used)
    called = set(re.findall(r'\b(f[SN]\w*)\(', text))
    out = [HEADER]
    out += [d for d in trig_defs if re.match(r'func (\w+)', d).group(1) in called]
    out.append('')
    out.append(text)
    out.append('func main() int {')
    for i in range(lo, hi):
        out.append('    c%d();' % i)
    out.append('    return 0;')
    out.append('}')
    return '\n'.join(out) + '\n'

def to_perl(src):
    s = src
    def params(p):
        p = re.sub(r'\b(scalar|int|num|str|array|hash)\s+\.\.\.@', '@', p)
        p = re.sub(r'\b(scalar|int|num|str|array|hash)\s+', '', p)
        return p
    s = re.sub(r'\bfunc (\w+)\(([^)]*)\) \w+ \{', lambda m: 'sub %s(%s) {' % (m.group(1), params(m.group(2))), s)
    s = re.sub(r'\bfunc \(([^)]*)\) \w+ \{', lambda m: 'sub (%s) {' % params(m.group(1)), s)
    s = re.sub(r'\b(my|our) (scalar|int|num|str|array|hash) ', r'\1 ', s)
    return 'use v5.36;\nno warnings;\n' + s + '\nmain();\n'

for n in range(parts):
    lo, hi = len(cases) * n // parts, len(cases) * (n + 1) // parts
    for name, guarded in (('plain', False), ('guarded', True)):
        with open('%s/%s_%d.strada' % (out_dir, name, n + 1), 'w') as f:
            f.write(program(guarded, lo, hi))
with open(out_dir + '/twin.pl', 'w') as f:
    f.write(to_perl(program(False, 0, len(cases))))
print('%d cases' % len(cases))
