#!/usr/bin/env python3
# Exact integer comparison matrix: every pair of the values below, through
# every operand form, with == != < <= > >= <=>. Writes OUT/cmp.strada and its
# Perl twin OUT/cmp.pl; both print one line per (form pair, left value): the
# results for every right value and operator. See run.sh.
#
# usage: gen.py OUTDIR
import sys
out = sys.argv[1]
VALS = ['-9223372036854775808', '-9007199254740993', '-1', '0', '9007199254740992', '9007199254740993',
        '4611686018427387903', '4611686018427387904', '9223372036854775806', '9223372036854775807',
        '9223372036854775808', '18446744073709551615']
OPS = ['==', '!=', '<', '<=', '>', '>=', '<=>']
N = len(VALS)

def prog(perl):
    L = []
    fn = 'sub' if perl else 'func'
    my = 'my'
    def decl_scalar(n, v): return '%s $%s = %s;' % (my, n, v)
    if perl:
        L.append('use strict; use warnings; no warnings "portable";')
    # value tables: numbers, strings, a hash and an array of each
    L.append('%s @nv = (%s);' % (my if perl else 'my array', ', '.join(VALS)))
    L.append('%s @sv = (%s);' % (my if perl else 'my array', ', '.join('"%s"' % v for v in VALS)))
    L.append('%s %%hv = (%s);' % (my if perl else 'my hash', ', '.join('"k%d" => %s' % (i, v) for i, v in enumerate(VALS))))
    if perl:
        L.append('sub getn { my ($i) = @_; return $nv[$i]; }')
        L.append('sub gets { my ($i) = @_; return $sv[$i]; }')
    else:
        L.append('func getn(int $i) scalar { return $nv[$i]; }')
        L.append('func gets(int $i) scalar { return $sv[$i]; }')
    # operand forms that take an index variable
    forms = {
        'var': lambda ix: '$v_%s' % ix,          # an untyped variable (set before use)
        'elem': lambda ix: '$nv[$%s]' % ix,
        'hash': lambda ix: '$hv{"k" . $%s}' % ix,
        'call': lambda ix: 'getn($%s)' % ix,
        'str': lambda ix: '$sv[$%s]' % ix,
        'strcall': lambda ix: 'gets($%s)' % ix,
    }
    names = list(forms)
    body = []
    body.append('%s $i = 0; %s $j = 0; %s $line = "";' % (('my',) * 3 if perl else ('my int', 'my int', 'my str')))
    k = 0
    for lf in names:
        for rf in names:
            body.append('$i = 0;')
            body.append('while ($i < %d) {' % N)
            body.append('    $line = "%s/%s " . $i . ":";' % (lf, rf))
            body.append('    $j = 0;')
            body.append('    while ($j < %d) {' % N)
            body.append('        my $v_i = $nv[$i]; my $v_j = $nv[$j];')
            for op in OPS:
                e = '(%s %s %s)' % (forms[lf]('i'), op, forms[rf]('j'))
                if op == '<=>':
                    body.append('        $line = $line . " " . %s;' % e)
                else:
                    body.append('        $line = $line . (%s ? "1" : "0");' % e)
            # the same comparison as a condition, every operator
            for cop, mark in (('<', 'L'), ('==', 'E'), ('<=', 'l'), ('>', 'G'), ('>=', 'g'), ('!=', 'N')):
                body.append('        if (%s %s %s) { $line = $line . "%s"; }' % (forms[lf]('i'), cop, forms[rf]('j'), mark))
            body.append('        $line = $line . ",";')
            body.append('        $j = $j + 1;')
            body.append('    }')
            body.append('    print($line . "\\n");')
            body.append('    $i = $i + 1;')
            body.append('}')
    # literals on one side, each value against every table entry
    for li, lv in enumerate(VALS):
        for side in ('l', 'r'):
            body.append('$line = "lit%s %d:"; $j = 0;' % (side, li))
            body.append('while ($j < %d) {' % N)
            body.append('    my $v_j = $nv[$j];')
            for op in OPS:
                for other in ('$v_j', '$nv[$j]', 'getn($j)', '$sv[$j]'):
                    e = '(%s %s %s)' % ((lv, op, other) if side == 'l' else (other, op, lv))
                    if op == '<=>':
                        body.append('    $line = $line . " " . %s;' % e)
                    else:
                        body.append('    $line = $line . (%s ? "1" : "0");' % e)
            body.append('    if (%s) { $line = $line . "L"; }' % (('%s < $v_j' % lv) if side == 'l' else ('$v_j < %s' % lv)))
            body.append('    $line = $line . ","; $j = $j + 1;')
            body.append('}')
            body.append('print($line . "\\n");')
    # a local against small constants, as conditions (fused compare-and-branch)
    body.append('$line = "small:"; $j = 0;')
    body.append('while ($j < %d) {' % N)
    body.append('    my $v_j = $nv[$j];')
    for cop, c, mark in (('<', '5', 'a'), ('<=', '-1', 'b'), ('>', '0', 'c'), ('>=', '100', 'd'), ('==', '0', 'e'), ('!=', '3', 'f'),
                         ('<', '2147483647', 'h'), ('<=', '-2147483648', 'i')):
        body.append('    if ($v_j %s %s) { $line = $line . "%s"; }' % (cop, c, mark))
        body.append('    if (%s %s $v_j) { $line = $line . "%s"; }' % (c, cop, mark.upper()))
    body.append('    $line = $line . ","; $j = $j + 1;')
    body.append('}')
    body.append('print($line . "\\n");')
    # hex literals above INT64_MAX
    body.append('$line = "hex:"; $j = 0;')
    body.append('while ($j < %d) {' % N)
    body.append('    my $v_j = $nv[$j];')
    for hx in ('0xFFFFFFFFFFFFFFFF', '0x8000000000000000', '0x7FFFFFFFFFFFFFFF'):
        for op in OPS:
            if op == '<=>':
                body.append('    $line = $line . " " . ($v_j <=> %s) . " " . (%s <=> $nv[$j]);' % (hx, hx))
            else:
                body.append('    $line = $line . (($v_j %s %s) ? "1" : "0") . ((%s %s $nv[$j]) ? "1" : "0");' % (op, hx, hx, op))
        body.append('    if ($v_j < %s) { $line = $line . "L"; }' % hx)
    body.append('    $line = $line . ","; $j = $j + 1;')
    body.append('}')
    body.append('print($line . "\\n");')
    # doubles: a `num` variable (Perl: a float literal) against every value
    # through the value forms, an `int` variable and another `num`
    DVALS = ['9007199254740992.0', '9007199254740993.0', '9223372036854775808.0', '-9223372036854775808.0',
             '18446744073709551616.0', '1.5', '-1.0', '0.0', '4611686018427387904.0']
    for di, dv in enumerate(DVALS):
        body.append('$line = "num %d:"; $j = 0;' % di)
        body.append('while ($j < %d) {' % N)
        body.append('    %s $d = %s; my $v_j = $nv[$j]; %s $e = %s;' % ('my' if perl else 'my num', dv, 'my' if perl else 'my num', DVALS[(di + 1) % len(DVALS)]))
        for op in OPS:
            for a_, b_ in (('$d', '$v_j'), ('$v_j', '$d'), ('$d', '$nv[$j]'), ('$sv[$j]', '$d'), ('$d', 'getn($j)'), ('$d', '$e'),
                           ('$d + 0.5', '$v_j'), ('$v_j', '$d * 1.0')):
                e = '(%s %s %s)' % (a_, op, b_)
                if op == '<=>':
                    body.append('    $line = $line . " " . %s;' % e)
                else:
                    body.append('    $line = $line . (%s ? "1" : "0");' % e)
        body.append('    if ($d < $v_j) { $line = $line . "L"; }')
        body.append('    if ($v_j == $d) { $line = $line . "E"; }')
        body.append('    if ($j < 10) {')
        body.append('        %s $n = $nv[$j];' % ('my' if perl else 'my int'))
        for op in OPS:
            if op == '<=>':
                body.append('        $line = $line . " " . ($d <=> $n) . " " . ($n <=> $d);')
            else:
                body.append('        $line = $line . (($d %s $n) ? "1" : "0") . (($n %s $d) ? "1" : "0");' % (op, op))
        body.append('        if ($n < $d) { $line = $line . "l"; }')
        body.append('    }')
        body.append('    $line = $line . ","; $j = $j + 1;')
        body.append('}')
        body.append('print($line . "\\n");')
    # arithmetic as an operand
    AR = ['$v_i + 0', '$v_i + 1', '$v_i - 1', '$v_i * 1', '$v_i + $one', '1 + $v_i', '$nv[$i] - $one', '$v_i + $v_i - $v_i', '$sv[$i] + 0',
          '-$v_i', '$v_i * 2 - $v_i']
    # not here: `/` and `**` (doubles on both backends; Perl keeps an exact
    # integer quotient or power an integer)
    for ai, ae in enumerate(AR):
        body.append('$i = 0;')
        body.append('while ($i < %d) {' % N)
        body.append('    $line = "arith %d " . $i . ":";' % ai)
        body.append('    $j = 0;')
        body.append('    while ($j < %d) {' % N)
        body.append('        my $v_i = $nv[$i]; my $v_j = $nv[$j]; my $one = 1;')
        for op in OPS:
            for a_, b_ in ((ae, '$v_j'), ('$v_j', ae), (ae, '$v_j + 0'), (ae, '$sv[$j]')):
                e = '(%s %s %s)' % (a_, op, b_)
                if op == '<=>':
                    body.append('        $line = $line . " " . %s;' % e)
                else:
                    body.append('        $line = $line . (%s ? "1" : "0");' % e)
        body.append('        if (%s < $v_j) { $line = $line . "L"; }' % ae)
        body.append('        if ($v_j == %s) { $line = $line . "E"; }' % ae)
        body.append('        $line = $line . ",";')
        body.append('        $j = $j + 1;')
        body.append('    }')
        body.append('    print($line . "\\n");')
        body.append('    $i = $i + 1;')
        body.append('}')
    # a hot loop, so that JIT-compiled code runs the same comparisons
    body.append('%s $acc = 0; %s $rep = 0;' % (('my', 'my') if perl else ('my int', 'my int')))
    body.append('while ($rep < 40) {')
    body.append('    $i = 0;')
    body.append('    while ($i < %d) {' % N)
    body.append('        $j = 0;')
    body.append('        while ($j < %d) {' % N)
    body.append('            my $p = $nv[$i]; my $q = $nv[$j]; my $ps = $sv[$i];')
    wgt = 1
    for cop in ('<', '<=', '>', '>=', '==', '!='):
        body.append('            if ($p %s $q) { $acc = $acc + %d; }' % (cop, wgt)); wgt += 1
        body.append('            $acc = $acc + (($ps %s $q) ? %d : 0);' % (cop, wgt)); wgt += 1
    body.append('            $acc = $acc + ($p <=> $q) + 1;')
    body.append('            $j = $j + 1;')
    body.append('        }')
    body.append('        $i = $i + 1;')
    body.append('    }')
    body.append('    $rep = $rep + 1;')
    body.append('}')
    body.append('print("hot " . $acc . "\\n");')
    body.append('%s @ns = sort { $a <=> $b } (9007199254740993, 9007199254740992, 18446744073709551615, 18446744073709551614, 9223372036854775808, 9223372036854775807);' % ('my' if perl else 'my array'))
    body.append('print("sort2 " . join(" ", @ns) . "\\n");')
    # sort with <=> and the numeric sort builtin's twin
    body.append('%s @so = sort { $a <=> $b } @nv;' % ('my' if perl else 'my array'))
    body.append('print("sort " . join(" ", @so) . "\\n");')
    body.append('%s @ss = sort { $b <=> $a } @sv;' % ('my' if perl else 'my array'))
    body.append('print("sortstr " . join(" ", @ss) . "\\n");')
    if perl:
        L += body
    else:
        # split into functions of a few hundred lines (gcc memory)
        chunks = []; cur = []
        depth = 0
        for n, ln in enumerate(body):
            cur.append(ln)
            depth += ln.count('{') - ln.count('}')
            # a new block starts with `$i = 0;` or `$line = "lit...`
            nxt = body[n + 1] if n + 1 < len(body) else ''
            if depth == 0 and len(cur) >= 150 and (nxt == '$i = 0;' or nxt.startswith('$line = "')):
                chunks.append(cur); cur = []
        if cur: chunks.append(cur)
        for ci, ch in enumerate(chunks):
            L.append('func part%d() void {' % ci)
            if ci > 0: L.append('    my int $i = 0; my int $j = 0; my str $line = "";')
            L += ['    ' + x for x in ch]
            L.append('}')
        L.append('func main() int {')
        for ci in range(len(chunks)): L.append('    part%d();' % ci)
        L.append('    return 0;\n}')
    return '\n'.join(L) + '\n'
open(out + '/cmp.strada', 'w').write(prog(False))
open(out + '/cmp.pl', 'w').write(prog(True))
