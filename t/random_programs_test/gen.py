#!/usr/bin/env python3
"""Random programs in Strada and Perl. gen.py SEED NFUNCS OUTBASE [skip,skip...]
Each case is one function cN with its own variables; the output after every
statement is the state of all of them. Expressions carry a (strada, perl) pair."""
import random, sys

class P(tuple):
    """a pair of source texts; + joins, strings are common to both"""
    def __new__(c, s, p=None): return tuple.__new__(c, (s, s if p is None else p))
    def __add__(a, b): b = b if isinstance(b, P) else P(b); return P(a[0]+b[0], a[1]+b[1])
    def __radd__(b, a): return P(a) + b
def J(sep, xs):
    r = P('')
    for i, x in enumerate(xs): r = r + (sep if i else '') + x
    return r

PRE_S = r'''
package Obj;
func new($v) { my $s = { v => $v, l => [1, 2] }; return bless($s, "Obj"); }
func v($s) { return $s->{"v"}; }
func set($s, $v) { $s->{"v"} = $v; return $s; }
func l($s) { return @{$s->{"l"}}; }
func add($s, @x) { push(@{$s->{"l"}}, @x); return scalar(@x); }
func ctx($s) { return core::wantarray() ? "L" : "S"; }
package Kid;
extends Obj;
func new($v) { my $s = Obj::new($v); return bless($s, "Kid"); }
func v($s) { return "k" . SUPER::v($s); }
package main;
our $g = 1; our @ga = (3, 1, 2); our %gh = (a => 1);
func d($v) {
    if (!defined($v)) { return "u"; }
    my $r = reftype($v);
    if (!defined($r) || $r eq "") { return "'" . $v . "'"; }
    my $b = blessed($v); my $p = defined($b) && $b ne "" ? $b : "";
    if ($r eq "ARRAY") { return $p . "[" . join(",", map { d($_); } @{$v}) . "]"; }
    if ($r eq "HASH") { return $p . "{" . join(",", map { $_ . "=" . d($v->{$_}); } sort(keys(%{$v}))) . "}"; }
    if ($r eq "CODE") { return "code"; }
    return $p . "\\" . d($$v);
}
func one($x) { return $x; }
func lst(@x) { return @x; }
func two($x, $y) { return ($y, $x); }
func none() { return; }
func cnt(@x) { return scalar(@x); }
func aref(@x) { return [@x]; }
func hsh(%h) { return %h; }
func ctx() { return core::wantarray() ? "L" : "S"; }
func tern($c, @x) { return $c ? @x : "no"; }
func gset($v) { $g = $v; return $v; }
func gpush($v) { push(@ga, $v); return scalar(@ga); }
func boom($v) { die("boom" . $v . "\n"); }
'''
PRE_P = r'''
use strict; no warnings; use Scalar::Util qw(reftype blessed); no warnings 'recursion';
package Obj;
sub new { my ($v) = @_; my $s = { v => $v, l => [1, 2] }; return bless($s, "Obj"); }
sub v { my ($s) = @_; return $s->{"v"}; }
sub set { my ($s, $v) = @_; $s->{"v"} = $v; return $s; }
sub l { my ($s) = @_; return @{$s->{"l"}}; }
sub add { my ($s, @x) = @_; push(@{$s->{"l"}}, @x); return scalar(@x); }
sub ctx { return wantarray() ? "L" : "S"; }
package Kid;
our @ISA = ("Obj");
sub new { my ($v) = @_; my $s = Obj::new($v); return bless($s, "Kid"); }
sub v { my ($s) = @_; return "k" . $s->SUPER::v(); }
package main;
$| = 1;
sub say { print @_, "\n"; }
our $g = 1; our @ga = (3, 1, 2); our %gh = (a => 1);
sub d { my ($v) = @_;
    if (!defined($v)) { return "u"; }
    my $r = reftype($v);
    if (!defined($r)) { return "'" . $v . "'"; }
    my $b = blessed($v); my $p = defined($b) ? $b : "";
    if ($r eq "ARRAY") { return $p . "[" . join(",", map { d($_); } @{$v}) . "]"; }
    if ($r eq "HASH") { return $p . "{" . join(",", map { $_ . "=" . d($v->{$_}); } sort(keys(%{$v}))) . "}"; }
    if ($r eq "CODE") { return "code"; }
    return $p . "\\" . d($$v);
}
sub one { my ($x) = @_; return $x; }
sub lst { my (@x) = @_; return @x; }
sub two { my ($x, $y) = @_; return ($y, $x); }
sub none { return; }
sub cnt { my (@x) = @_; return scalar(@x); }
sub aref { my (@x) = @_; return [@x]; }
sub hsh { my (%h) = @_; return %h; }
sub ctx { return wantarray() ? "L" : "S"; }
sub tern { my ($c, @x) = @_; return $c ? @x : "no"; }
sub gset { my ($v) = @_; $g = $v; return $v; }
sub gpush { my ($v) = @_; push(@ga, $v); return scalar(@ga); }
sub boom { my ($v) = @_; die("boom" . $v . "\n"); }
'''

NOTRY = False; EXT = False
class G:
    def __init__(s, r): s.r = r; s.n = 0; s.depth = 0; s.loop = 0; s.tmp = []; s.ns = 0
    def c(s, *xs): return s.r.choice(xs)
    def name(s): s.n += 1; return 'v%d' % s.n
    # one plain value
    def I(s, d=3):
        r = s.r
        if EXT and d > 0 and r.random() < .15: return s.I2(d - 1)
        if d <= 0: return P(s.c('$i', '$j', '$g', '0', '1', '2', '7', '-3', '10', *['length(d(%s))' % t for t in s.tmp]))
        d -= 1
        k = r.randrange(24)
        if k < 5: return s.I(0)
        if k < 9: return '(' + s.I(d) + ' ' + s.c('+', '-', '*', '+', '-') + ' ' + s.I(d) + ')'
        if k == 9: return 'length(' + s.S(d) + ')'
        if k == 10: return 'scalar(' + s.AV(d) + ')'
        if k == 11: return 'cnt(' + s.LI(d) + ')'
        if k == 12: return '(' + s.B(d) + ' ? ' + s.I(d) + ' : ' + s.I(d) + ')'
        if k == 13: return 'int(' + s.I(d) + ' / ' + s.c('2', '3', '-4') + ')'
        if k == 14: return '(' + s.I(d) + ' % ' + s.c('2', '3', '7') + ')'
        if k == 15: return '(' + s.lvI() + ' ' + s.c('+=', '-=', '*=', '=') + ' ' + s.I(d) + ')' if r.random() < .5 else P(s.c('$i++', '++$i', '$j--', '--$j'))
        if k == 16: return 'gset(' + s.I(d) + ')'
        if k == 17: return 'index(' + s.S(d) + ', ' + s.S(0) + ')'
        if k == 18: return 'abs(' + s.I(d) + ')'
        if k == 19: return '(' + s.I(d) + ' ' + s.c('&', '|', '^') + ' ' + s.I(0) + ')' if 0 else 'gpush(' + s.I(0) + ')'
        if k == 20: return 'one(' + s.I(d) + ')'
        if k == 21: return '(' + s.I(d) + ' <=> ' + s.I(d) + ')'
        if k == 22: return P('scalar(keys(%h))')
        return '(' + s.X(d) + ' + ' + s.I(0) + ')' if 0 else '$o->add(' + s.LI(d) + ')'
    def lvI(s): return P(s.c('$i', '$j', '$g'))
    def S(s, d=3):
        r = s.r
        if EXT and d > 0 and r.random() < .15: return s.S2(d - 1)
        if d <= 0: return P(s.c('$s', '$t', '"a"', '"b"', '"abc"', '""', '"0"', '"10"', '"x y"'))
        d -= 1
        k = r.randrange(22)
        if k < 4: return s.S(0)
        if k < 8: return '(' + s.S(d) + ' . d(' + s.X(d) + '))' if r.random() < .5 else '(' + s.S(d) + ' . ' + s.S(d) + ')'
        if k == 8: return 'join(' + s.c('","', '"-"', '""') + P(', map { d($_); } (') + s.LI(d) + '))'
        if k == 9: return s.c('uc', 'lc', 'ucfirst', 'lcfirst') + P('(') + s.S(d) + ')'
        if k == 10: return 'substr(' + s.S(d) + ', ' + s.c('0', '1', '-1') + ', ' + s.c('1', '2') + ')' if 0 else 'substr("hello" . ' + s.S(d) + ', ' + s.c('0', '1', '-2', '2') + ', ' + s.c('1', '2', '-1') + ')'
        if k == 11: return '("" . ' + s.S(d) + ' x ' + s.c('2', '3', '0') + ')'
        if k == 12: return '(' + s.B(d) + ' ? ' + s.S(d) + ' : ' + s.S(d) + ')'
        if k == 13: return '(' + s.S(d) + ' ' + s.c('||', '&&', '//') + ' ' + s.S(d) + ')'
        if k == 14: return 'sprintf("%s-%03d", ' + s.S(d) + ', ' + s.I(d) + ')'
        if k == 15: return 'd(' + s.X(d) + ')'
        if k == 16: return s.c('$s', '$t') + P(s.c(' .= ', ' = ')) + s.S(d) if 0 else '(' + s.c('$s', '$t') + P(s.c(' .= ', ' = ')) + s.S(d) + ')'
        if k == 17: return 'scalar(reverse(' + s.S(d) + '))'
        if k == 18: return P('d($o->v())')
        if k == 19: return P('(do { my $z = ') + s.S(d) + '; $z =~ s/' + s.c('a', '[a-c]', 'b*', '(.)') + '/' + s.c('Q', '', 'zz') + '/' + s.c('', 'g') + '; $z; })'
        if k == 20: return 'sprintf("%s", ' + s.I(d) + ')'
        return 'd(' + s.EL(d) + ')'
    def EL(s, d):
        "an element or other scalar place"
        k = s.r.randrange(9)
        if k < 2: return P('$a[') + s.IX(d) + ']'
        if k == 2: return P('$h{') + s.K(d) + '}'
        if k == 3: return P('$r->[') + s.IX(d) + ']'
        if k == 4: return P('$q->{') + s.K(d) + '}'
        if k == 5: return P('$ga[') + s.IX(d) + ']'
        if k == 6: return P('$gh{') + s.K(d) + '}'
        if k == 7: return P('$x')
        return P('$$p')
    def IX(s, d): return P(s.c('0', '1', '2', '-1', '3')) if s.r.random() < .75 else 'abs(' + s.I(min(d, 1)) + ' % 4)'
    def K(s, d): return P(s.c('"a"', '"b"', '"c"', '"k"')) if s.r.random() < .75 else s.S(min(d, 1))
    def X(s, d=3):
        "any one value"
        if EXT and d > 0 and s.r.random() < .15: return s.X2(d - 1)
        k = s.r.randrange(26)
        if d <= 0 or k < 5: return s.EL(0) if s.r.random() < .5 else P(s.c(*s.tmp)) if s.tmp and s.r.random() < .5 else s.I(0)
        d -= 1
        if k < 8: return s.I(d)
        if k < 11: return s.S(d)
        if k == 11: return '[' + s.LI(d) + ']'
        if k == 12: return s.HR(d)
        if k == 13: return '(' + s.X(d) + ' ' + s.c('||', '&&', '//') + ' ' + s.X(d) + ')'
        if k == 14: return '(' + s.B(d) + ' ? ' + s.X(d) + ' : ' + s.X(d) + ')'
        if k == 15: return '(' + s.EL(d) + ' = ' + s.X(d) + ')'
        if k == 16: return P(s.c('shift', 'pop')) + '(' + s.AC() + ')'
        if k == 17: return 'delete(' + s.c('$h{', '$q->{', '$gh{') + s.K(d) + '})'
        if k == 18: return P('undef')
        if k == 19: return 'one(' + s.X(d) + ')'
        if k == 20: return P(s.c('scalar(ctx())', 'scalar($o->ctx())'))
        if k == 21: return s.CL(d) + '->(' + s.LI(d) + ')' if 0 else '(do { my $z = ' + s.CL(d) + '->(' + s.LI(d) + '); $z; })'
        if k == 22: return s.OB(d)
        if k == 23: return 'aref(' + s.LI(d) + ')'
        if k == 24: return '(' + s.LI(d) + ', ' + s.X(d) + ')[' + s.c('0', '-1') + ']'
        return s.EL(d)
    def HR(s, d): return '{ ' + J(', ', [s.K(0) + ' => ' + s.X(d) for _ in range(s.r.randrange(1, 4))]) + ' }'
    def OB(s, d): return s.c('Obj', 'Kid') + P('::new(') + s.X(d) + ')' if s.r.random() < .5 else '$o->set(' + s.X(0) + ')'
    def CL(s, d):
        v = s.name(); b = s.c(0, 1, 2)
        s.tmp.append('$' + v)
        e = s.X(min(d, 2)) if b else s.I(min(d, 2))
        if b == 2: s.ns += 1; e = '(' + s.LI(min(d, 1)) + ')'; s.ns -= 1
        s.tmp.pop()
        return P('(func (@r%s) { my $%s = $r%s[0]; return ' % (v, v, v), '(sub { my (@r%s) = @_; my $%s = $r%s[0]; return ' % (v, v, v)) + e + '; })'
    def B(s, d=2):
        if EXT and d > 0 and s.r.random() < .15: return s.B2(d - 1)
        k = s.r.randrange(13)
        if d <= 0: return P(s.c('$i', '$s', '$x', '@a', '%h', '$i > 2', 'defined($x)'))
        d -= 1
        if k < 3: return '(' + s.I(d) + ' ' + s.c('<', '>', '<=', '>=', '==', '!=') + ' ' + s.I(d) + ')'
        if k < 5: return '(' + s.S(d) + ' ' + s.c('eq', 'ne', 'lt', 'gt') + ' ' + s.S(d) + ')'
        if k == 5: return '!' + s.B(d) if 0 else '!(' + s.B(d) + ')'
        if k == 6: return '(' + s.B(d) + ' ' + s.c('&&', '||') + ' ' + s.B(d) + ')'
        if k == 7: return 'defined(' + s.EL(d) + ')'
        if k == 8: return 'exists(' + s.c('$h{', '$q->{') + s.K(d) + '})'
        if k == 9: return '(' + s.S(d) + ' =~ /' + s.c('a', '^a', 'b$', '[0-9]+', '(a)(b)?') + '/)'
        if k == 10: return P('@a')
        return s.B(0)
    def AC(s): return P(s.c('@a', '@b', '@{$r}', '@ga', '@a'))
    def AV(s, d):
        return s.AC()
    def LI(s, d=2):
        "a list of items"
        if EXT and not s.ns and s.r.random() < .15: return s.L2(d)
        return J(', ', [s.L1(d) for _ in range(s.c(1, 1, 2, 2, 3))])
    def L1(s, d):
        k = s.r.randrange(30)
        if d <= 0 or k < 7: return s.XL(max(d - 1, 0))
        d -= 1
        if k < 11: return s.AC()
        if k == 11: return '(' + s.LI(d) + ')'
        if k == 12: return 'lst(' + s.LI(d) + ')'
        if k == 13: return 'two(' + s.X(d) + ', ' + s.X(d) + ')'
        if k == 14: return P('none()')
        if k == 15: return P('map { ') + s.c('$_', '($_, 1)', '[$_]', 'one($_)', 'lst($_, $_)', '"m" . d($_)') + '; } ' + s.LP(d)
        if k == 16: return P('grep { ') + s.c('defined($_)', '$_', 'd($_) ne "u"') + '; } lst(' + s.LI(d) + ')'
        if k == 17: return 'reverse(' + s.LI(d) + ')'
        if k in (18, 21, 22, 26, 28) and s.ns: return s.AC()   # Perl's scalar reading differs or is undefined
        if k == 18: return '(sort { d($a) cmp d($b) } ' + s.LP(d) + ')' if 0 else P('(sort { d($a) cmp d($b); } ') + s.LP(d) + ')'
        if k == 19: return '(' + s.B(d) + ' ? ' + s.L1(d) + ' : ' + s.L1(d) + ')'
        if k == 20: return P(s.c('ctx()', '$o->ctx()', '$o->l()'))
        if k == 21: z = s.c('@a[0, 1]', '@h{"a", "b"}', '@{$r}[1, 0]', '@{$q}{"a", "k"}', '@ga[-1, 0]'); return P(z, '(do { my @z = %s; @z; })' % z)
        if k == 22: return '((' + s.LI(d) + ') x ' + s.c('2', '0', '3') + ')' if 0 else P('((') + s.LI(d) + ') x ' + s.c('2', '3') + ')'
        if k == 23: return 'splice(' + s.AC() + ', ' + s.c('0', '1', '-1') + ', ' + s.c('1', '2', '0') + (P(')') if s.r.random() < .5 else ', ' + s.LI(d) + ')')
        if k == 24: return 'tern(' + s.I(d) + ', ' + s.LI(d) + ')'
        if k == 25: return s.CL(d) + '->(' + s.LI(d) + ')'
        if k == 26: return P('(1 .. ') + s.c('3', '0', '2') + ')'
        if k == 27: return P('split(/,/, ') + s.S(d) + ')'
        if k == 28: return '(' + s.B(d) + ' ' + s.c('&&', '||') + ' ' + s.L1(d) + ')' if 0 else P('(sort(keys(%h)))')
        return s.XL(d)
    def XL(s, d):
        x = s.X(d)
        return 'one(' + x + ')' if x[0][0] in '($' and x[0] not in ('$x', '$i', '$j', '$g') else x
    def LP(s, d): return P('(') + s.LI(d) + ')'
    # statements
    def ST(s, d=2):
        r = s.r; k = r.randrange(40)
        E = P(';')
        if EXT and r.random() < .5: return s.ST2(d)
        if k < 5: return s.EL(2) + ' = ' + s.X() + E
        if k < 8: return (P(s.c('$x', '$y')) + ' = ' + s.X() + E) if r.random() < .5 else (P(s.c('$s', '$t')) + ' = ' + s.S() + E)
        if k < 11: return P(s.c('@a', '@b', '@{$r}', '@ga')) + ' = (' + s.LI(3) + ');'
        if k == 11: return P(s.c('%h', '%{$q}', '%gh')) + ' = (' + J(', ', [s.K(1) + ' => ' + s.X(2) for _ in range(r.randrange(0, 4))]) + ');'
        if k == 12: return P(s.c('push', 'unshift')) + '(' + s.AC() + ', ' + s.LI(3) + ');'
        if k == 13: return 'splice(' + s.AC() + ', ' + s.c('0', '1', '-1') + ', ' + s.c('0', '1', '2') + ', ' + s.LI(2) + ');'
        if k == 14: return P(s.c('$i', '$j', '$g')) + ' ' + s.c('+=', '-=', '*=') + ' ' + s.I(3) + E
        if k == 15: return P(s.c('$s', '$t')) + ' .= d(' + s.S(3) + ')' + E
        if k == 16: return P(s.c('$x', '$y')) + ' &&= ' + s.X(2) + E if r.random() < .2 else s.EL(1) + ' ' + s.c('||=', '//=') + ' ' + s.X(2) + E
        if k == 17: return P('($x, $y) = (') + s.LI(3) + ');'
        if k == 18: return P('($i, @b) = (') + s.I(2) + ', ' + s.LI(2) + ');'
        if k == 19: return P('$r = [') + s.LI(3) + '];'
        if k == 20: return P('$q = ') + s.HR(2) + E
        if k == 21: return P('$p = \\') + s.c('$x', '$y', '$a[0]', '$h{"a"}') + E
        if k == 22: return P('$$p = ') + s.X(2) + E
        if k == 23: return P('$n = ') + s.c('@a', '(@a, @b)', 'lst(@a)', '$o->l()', '@{$r}', 'two(1, 2)', 'none()', 'tern($i, @a)') + E if 0 else P('$y = ') + s.c('@a', 'lst(@a)', '$o->l()', '@{$r}', 'two(1, 2)', 'none()', 'tern($i, @a)', 'keys(%h)', 'hsh(%h)') + E
        if k == 24: return P('$o = ') + s.c('Obj', 'Kid') + '::new(' + s.X(2) + ');'
        if k == 25: return P('{ local $g = ') + s.I(1) + '; ' + s.ST(0) + ' }'
        if k == 26: return P('$s =~ s/') + s.c('a', '(.)', '[a-z]+', '^', '$') + '/' + s.c('Q', '', 'xy') + '/' + s.c('', 'g') + E
        if k == 27:
            v, w = s.name(), s.name()
            return P('my ($%s, @%s) = (' % (v, w)) + s.LI(3) + '); $y = $%s; @b = @%s;' % (v, w)
        if d <= 0: return P('$y = ') + s.X(2) + E
        if k < 30: return P('if (') + s.B(3) + ') { ' + s.BL(d) + ' }' + (P(' else { ') + s.BL(d) + ' }' if r.random() < .6 else '')
        if k < 34:
            v = '$' + s.name(); s.tmp.append(v); s.loop += 1
            src = s.c(None, None, 'lst(@a)', '1 .. 3', 'lst(@{$r})', 'lst(@b)')
            b = s.BL(d, src in ('@a', '@{$r}', '@b'))
            s.loop -= 1; s.tmp.pop()
            return P('foreach my %s (' % v) + (P(src) if src else 'lst(' + s.LI(2) + ')') + ') { $cc++; if ($cc > 12) { last; } ' + b + ' }'
        if k == 34 or (k == 35 and NOTRY):
            v = '$' + s.name(); s.tmp.append(v); s.loop += 1; b = s.BL(d); s.loop -= 1; s.tmp.pop()
            return P('for (my %s = 0; %s < 3; %s++) { ' % (v, v, v)) + b + ' }'
        if k == 35:
            b = s.BL(d); f = s.r.random() < .5
            v = s.name()
            return P('try { ' + '', 'eval { ') + b + P(' die("e" . d($x) . "\\n"); } catch ($%s) { $y = "c"; }' % v, ' die("e" . d($x) . "\\n"); 1; } or do { $y = "c"; };')
        if k == 36: return P('$f = ') + s.CL(2) + '; $y = $f->(' + s.LI(2) + ');'
        if k == 37: v = s.name(); return P('foreach my $%s (@a) { $%s = ' % (v, v)) + s.c('$i', '$s . "q"', '[$i]', 'd($%s)' % v, '$j++') + '; }'
        if k == 38 and s.loop: return P('if (') + s.B(2) + ') { ' + s.c('next', 'last') + '; }'
        return P('$y = [') + s.LI(3) + '];'
    # the extended grammar (mode x)
    def I2(s, d):
        k = s.r.randrange(14)
        if k == 0: return 'rindex(' + s.S(d) + ', ' + s.S(0) + ')'
        if k == 1: return 'ord(' + s.S(d) + ' . "z")'
        if k == 2: return '(' + s.I(d) + ' / ' + s.c('4', '2', '-8', '0.5') + ')'
        if k == 3: return '(abs(' + s.I(d) + ' % 100) ' + s.c('&', '|', '^', '<<') + ' ' + s.c('1', '3', '6') + ')'
        if k == 4: return P(s.c('scalar(@a)', '$#a', '$#{$r}', '$#ga', 'scalar(@{$r})'))
        if k == 5: return P(s.c('1.5', '0.25', '-2.5', '1e3', '"3abc"', '"1e2"', '" 4 "', '"-7"', '".5"', '"0x1A"', '""', '"abc"')) + ' + ' + s.I(0) if 0 else '(' + s.c('1.5', '0.25', '-2.5', '1e3', '"3abc"', '"1e2"', '" 4 "', '"-7"', '".5"', '"0x1A"', '"abc"') + ' ' + s.c('+', '*', '-') + ' ' + s.I(0) + ')'
        if k == 6: return P('(abs(') + s.I(d) + ' % 5) ** ' + s.c('2', '3', '0') + ')'
        if k == 7: return '(' + s.I(d) + ' % ' + s.c('-3', '-7', '5') + ')'
        if k == 8: return P('(my @z%s = (' % s.name() + '', None) + s.LI(d) + '))' if 0 else 'scalar(aref(' + s.LI(d) + ') ? 1 : 0)'
        if k == 9: return '(' + s.S(d) + ' cmp ' + s.S(d) + ')'
        if k == 10: return '(- ' + s.I(d) + ')'
        if k == 11: return P('scalar(grep { d($_) ne "u"; } (') + s.LI(d) + '))'
        if k == 12: return P('scalar(map { ($_, 1); } (') + s.LI(d) + '))'
        return 'int(' + s.c('"12abc"', '-3.7', '3.999', '"-0.5"') + ')'
    def S2(s, d):
        k = s.r.randrange(12)
        if k == 0: return 'chr(97 + abs(' + s.I(d) + ' % 26))'
        if k == 1: return '(lc(' + s.S(d) + ') . uc(' + s.S(d) + '))'
        if k == 2: return P('join("|", split(') + s.c('//', '/a/', '/(,)/', '/,/', '" "') + ', ' + s.S(d) + s.c('', '', ', 2', ', -1') + '))'
        if k == 3: return '(do { my $z = ' + s.S(d) + '; $z =~ s/' + s.c('(.)', '([a-z])([a-z])?', '(b)') + '/' + s.c('uc($1)', 'd($1)', '$1 . $1', 'd($2)', 'one($i)') + '/' + s.c('e', 'ge') + '; $z; })'
        if k == 4: return '(do { my $z = ' + s.S(d) + '; $z =~ tr/' + s.c('a-c/A-C', 'a-z/b-za', 'a/b') + '/; $z; })'
        if k == 5: return '(do { my $z = ' + s.S(d) + '; ' + s.c('chop($z)', 'chomp($z)', '$z++', 'substr($z, 0, 1) = "W"', 'substr($z, 0, 0, "V")', '$z x= 2', '$z .= $z') + '; $z; })'
        if k == 6: return 'sprintf("' + s.c('%5s|', '%-5s|', '%.2s|', '%05d|', '%x|', '%.2f|', '%+d|', '%e|', '%g|', '%c|') + '", ' + s.I(d) + ')'
        if k == 7: return 'ref(' + s.X(d) + ')'
        if k == 8: return 'join(",", sort(keys(%{$q})))'
        if k == 9: return '((' + s.S(d) + ' =~ /' + s.c('(a)(b)?', '(.)(.)', '([0-9]+)') + '/) ? d($1) . d($2) : "nm")'
        if k == 10: return 'lcfirst(ucfirst(' + s.S(d) + '))'
        return '(' + s.S(d) + ' . ' + s.I(d) + ' . ' + s.S(d) + ')'
    def B2(s, d):
        k = s.r.randrange(8)
        if k == 0: return '(' + s.S(d) + ' !~ /' + s.c('a', '^$', 'c$') + '/)'
        if k == 1: return '(not (' + s.B(d) + '))'
        if k == 2: return '(' + s.B(d) + ' xor ' + s.B(d) + ')'
        if k == 3: return 'exists($a[' + s.c('0', '5', '-1') + '])'
        if k == 4: return 'defined(' + s.X(d) + ')'
        if k == 5: return P(s.c('@{$r}', '%{$q}', '@ga', '%gh', '!@a', '!%h'))
        if k == 6: return P('$o->isa("Kid")')
        return '(' + s.B(d) + ' and ' + s.B(d) + ')'
    def X2(s, d):
        k = s.r.randrange(13)
        if k == 0: return P(s.c('\\@a', '\\%h', '\\@ga', '\\$x', '$r', '$q', '$o', '$p'))
        if k == 1: return P('(ref($q->{"n"}) eq "HASH" ? $q->{"n"}{') + s.K(0) + '} : 0)'
        if k == 2: return P(s.c('$a[$#a]', '$r->[$#{$r}]', '$ga[$#ga]'))
        if k == 3: return '(' + s.EL(d) + ' ' + s.c('||=', '//=') + ' ' + s.X(d) + ')'
        if k == 4: return P('{ map { d($_) => 1; } (') + s.LI(d) + ') }' if 0 else P('(do { my %z = map { d($_) => 1; } (') + s.LI(d) + '); \\%z; })'
        if k == 5: return P('(do { my $n = () = (') + s.LI(d) + '); $n; })'
        if k == 6: return P('(do { my ($m, $n) = (') + s.LI(d) + '); [$n, $m]; })'
        if k == 7: return '{ %h, ' + s.K(0) + ' => ' + s.X(d) + ' }'
        if k == 8: return P('(do { my @z = ') + s.S(d) + ' =~ /' + s.c('(.)', '(a)|(b)', '[a-c]', '(.)(.)') + '/' + s.c('', 'g') + '; [@z]; })'
        if k == 9: return s.c('$o->{"l"}', '$o->{"v"}') + P('')
        if k == 10: return 'one(one(' + s.X(d) + '))'
        if k == 11: return '(do { my $z = ' + s.X(d) + '; ref($z) eq "ARRAY" ? scalar(@{$z}) : $z; })'
        return P('(do { my $c = 0; my $z = ') + P('func', 'sub') + ' { $c++; return $c + $i; }; $z->(); $z->(); })'
    def L2(s, d):
        d = max(d - 1, 0); k = s.r.randrange(15)
        if k == 0: return P('(sort { $a <=> $b; } (map { length(d($_)); } (') + s.LI(d) + ')))'
        if k == 1: return P('(sort { $b cmp $a; } (map { d($_); } (') + s.LI(d) + ')))'
        if k == 2: return P('reverse(sort(map { d($_); } (') + s.LI(d) + ')))'
        if k == 3: return P('@a[') + s.c('0 .. 1', '1, 2', '-1', '0 .. $#a') + ']' if 0 else P('lst(@{$r}[0 .. $#{$r}])')
        if k == 4: return 'split(' + s.c('//', '/,/', '/b/') + ', ' + s.S(d) + ')'
        if k == 5: return P('map { my $z = $_; map { d($z) . $_; } (1, 2); } (') + s.LI(d) + ')'
        if k == 6: return P('map { ') + s.c('push(@b, 1) if d($_) eq "u"; $_', 'my @w = ($_, 2); @w', 'one($_) || ()', '$_ ? ($_) : ()', '{ a => $_ }' if 0 else '[d($_), $i]') + '; } (' + s.LI(d) + ')'
        if k == 7: return P('grep { !(d($_) =~ /1/); } (') + s.LI(d) + ')'
        if k == 8: return P('(do { my @z = (') + s.LI(d) + '); push(@z, 9); @z; })'
        if k == 9: return 'delete(@h{"a", "b"})' + P('') if 0 else P('(map { ($_, $h{$_}); } sort(keys(%h)))')
        if k == 10: return P('@{[') + s.LI(d) + ']}'
        if k == 11: return P('@{aref(') + s.LI(d) + ')}'
        if k == 12: return '(' + s.B(d) + ' ? (' + s.LI(d) + ') : ())'
        if k == 13: return P('("a" .. ') + s.c('"c"', '"e"', '"a"') + ')'
        return P('(') + s.LI(d) + ')[' + s.c('0, 1', '1, 0', '-1, 0') + ']' if 0 else P('two(@{$r}[0, 1])')
    def ST2(s, d):
        r = s.r; k = r.randrange(32)
        if k == 0: return P(s.c('chop($s);', 'chomp($t);', '$s++;', '$s x= 2;', '$t .= $s . $t;', '$s = $s . $t . $s;', '$i **= 2;', '$i %= 7;', '$i /= 2;'))
        if k == 1: return '$s =~ tr/' + s.c('a-c/A-C', 'a-z//d' if 0 else 'a/z', 'a-z/b-za') + '/;'
        if k == 2: return P('{ local @ga = (') + s.LI(2) + '); ' + s.ST(0) + ' $y = [@ga]; }'
        if k == 3: return P('{ local %gh = (') + s.K(0) + ' => ' + s.X(2) + '); ' + s.ST(0) + ' $y = {%gh}; }'
        if k == 4: return P(s.c('@a[0, 1]', '@a[1, 3]', '@{$r}[0, 1]', '@ga[1, 0]', '@h{"a", "c"}', '@{$q}{"a", "b"}', '@gh{"a", "k"}')) + ' = (' + s.LI(3) + ');'
        if k == 5: return P(s.c('($a[0], $h{"b"})', '($a[0], $a[1])', '($x, @a)', '($s, %h)' if 0 else '($r->[1], $q->{"z"})', '($x, undef, $y)', '($i, $j)')) + ' = (' + (P(s.c('$a[1], $a[0]', '$j, $i', '$y, $x')) if r.random() < .3 else s.LI(3)) + ');'
        if k == 6: return P('unless (') + s.B(3) + ') { ' + s.BL(d) + ' }' + (' elsif (' + s.B(2) + ') { ' + s.BL(d) + ' }' if r.random() < .4 else '') + ' else { ' + s.BL(d) + ' }' if d > 0 else P('$i++ unless ') + s.B(2) + ';'
        if k == 7: return s.SIMPLE() + ' ' + s.c('if', 'unless') + ' ' + s.B(3) + ';'
        if k == 8: return s.SIMPLE(True) + ' for (' + s.LI(3) + ');'
        if k == 9: return P('$q->{"n"}') + s.c('{"m"}', '{"m"}[1]', '[2]', '[1]{"z"}') + ' = ' + s.X(2) + ';'
        if k == 10: return P('push(@{$q->{') + s.c('"l"', '"k"', '"n"') + '}}, ' + s.LI(2) + ');'
        if k == 11: return P(s.c('delete($q->{"n"});', 'delete($h{"a"});', 'undef($y);' if 0 else '$y = undef;', '@a = ();', '%h = ();', '@{$r} = ();'))
        if k == 12: return 'substr($s, ' + s.c('0', '1', '-1') + ', ' + s.c('0', '1', '2') + s.c(') = ', ') .= ' if 0 else ') = ') + s.S(2) + ';'
        if k == 13: return P('$y = substr($s, ') + s.c('0', '1') + ', ' + s.c('0', '1') + ', ' + s.S(2) + ');'
        if k == 14: return P('$x = \\@a; push(@{$x}, ') + s.LI(2) + '); $x = 0;'
        if k == 15: return P('$y = $x = ') + s.X(2) + ';'
        if k == 16: return P('if ($s =~ /') + s.c('(a)(b)?', '(.)$', '^(.)(.)') + '/) { $y = [$1, $2]; ' + s.ST(0) + ' }'
        if k == 17: return P('$_ .= "x" for @b; $_++ for @ga;')
        if k == 18: return P('@b = map { my $z = $_; $z =~ s/') + s.c('[0-9]', 'a', '^') + '/#/; $z; } map { d($_); } (' + s.LI(2) + ');'
        if k == 19: v = s.name(); return P('my @%s = (' % v) + s.LI(3) + P('); $y = [scalar(@%s), $#%s, @%s];' % (v, v, v))
        if k == 20: v = s.name(); return P('my %%%s = (%%h, ' % v) + s.K(0) + ' => ' + s.X(2) + P(', %%gh); $y = {%%%s}; $%s{"q"} = 1; $j = scalar(keys(%%%s));' % (v, v, v))
        if k == 21: return P('$a[') + s.IX(1) + s.c(']++;', ']--;', '] .= "z";', '] += 2;', '] x= 2;')
        if k == 22: return s.c('$h{', '$q->{', '$gh{') + s.K(1) + s.c('}++;', '} .= "z";', '} -= 1;', '} *= 3;')
        if k == 23: return P('@a = sort { ') + s.c('d($a) cmp d($b)', 'd($b) cmp d($a)', 'length(d($a)) <=> length(d($b)) || d($a) cmp d($b)') + '; } @a;'
        if k == 24: return P('@a = reverse(@a); @ga = (@ga, ') + s.LI(1) + ')' + ';'
        if d <= 0: return P('$x = ') + s.X2(1) + ';'
        if k == 25:
            v = '$' + s.name(); s.tmp.append(v); b = s.BL(d); s.tmp.pop()
            return P('while (defined(my %s = shift(%s))) { $cc++; if ($cc > 12) { last; } ' % (v, s.c('@a', '@b', '@ga'))) + b + ' }'
        if k == 26:
            v, w = '$' + s.name(), '$' + s.name(); L = 'L%d' % s.n
            s.tmp += [v, w]; s.loop += 1; b = s.BL(d - 1); c = s.B(2); s.loop -= 1; s.tmp.pop(); s.tmp.pop()
            return P('%s: foreach my %s (1 .. 3) { foreach my %s (lst(' % (L, v, w)) + s.LI(2) + P(')) { $cc++; if ($cc > 12) { last %s; } ' % L) + b + ' ' + s.c('next ', 'last ') + L + ' if ' + c + '; $j++; } $i++; }'
        if k == 27: return P('do { $cc++; ') + s.BL(d) + ' } while ($cc < 4 && ' + s.B(2) + ');'
        if k == 28:
            v, w = s.name(), s.name()
            return P('my @%s; foreach my $%s (' % (v, w)) + s.LI(2) + P(') { my $w = $%s; push(@%s, ' % (w, v)) + P('func', 'sub') + P(' { $w .= "+"; $j++; return $w; }); if (scalar(@%s) > 6) { last; } } $y = [map { $_->(); } (@%s, @%s)];' % (v, v, v))
        if k == 29 and not NOTRY:
            v = s.name()
            return P('try { ', 'eval { ') + s.BL(d) + ' die(' + s.c('{ c => $i }', '[1, $s]', '$o') + ')' + P('; } catch ($%s) { $y = $%s; }' % (v, v), '; 1; } or do { $y = $@; };')
        if k == 30:
            v = '$' + s.name(); s.tmp.append(v); b = s.BL(d); s.tmp.pop()
            return P('{ my %s = ' % v) + s.X(2) + '; my $z = ' + P('func', 'sub') + ' { ' + b + P(' return %s; }; $y = $z->(); %s = 3; $x = $z->(); }' % (v, v))
        return P('{ my $x = ') + s.X(2) + '; my @a = (' + s.LI(2) + '); ' + s.BL(d) + ' $y = [$x, @a]; }'
    def SIMPLE(s, u=False):
        "a simple statement, without its semicolon (u: may use $_)"
        a = s.c('push(@b, ', 'unshift(@a, ', '$y = one(', '$j += length(d(', '$s .= d(')
        x = P(s.c('$_', '$_')) if u else s.X(2)
        return P(a) + x + (')' if a.count('(') == 1 else '))')
    def BL(s, d, small=False): return J(' ', [s.ST(d - 1) for _ in range(s.r.randrange(1, 4))])

DUMP = '''say("%s " . join(" ", d($i), d($j), d($s), d($t), d($x), d($y), d(\\@a), d(\\@b), d(\\%%h), d($r), d($q), d($g), d(\\@ga), d(\\%%gh), d($o)));'''
VARS = 'my $i = 5; my $j = 2; my $s = "abc"; my $t = "t"; my $x = 4; my $y; my @a = (1, 2, 3); my @b = ("p", "q"); my %h = (a => 1, b => "two"); my $r = [7, 8]; my $q = { a => 5, k => [1] }; my $o = Obj::new(9); my $p = \\$x; my $f; my $cc = 0; $g = 1; @ga = (3, 1, 2); %gh = (a => 1);'

def main():
    global NOTRY, EXT, PRE_S, PRE_P
    seed, nf, out = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
    mode = sys.argv[5] if len(sys.argv) > 5 else ''
    NOTRY = 'n' in mode; EXT = 'x' in mode; typed = 't' in mode; bare = 'b' in mode
    vs = VARS
    if EXT:
        PRE_S = PRE_S.replace('func d($v) {', 'our $dd = 0;\nfunc d($v) { if ($dd > 5) { return "~"; } $dd = $dd + 1; my $z = d0($v); $dd = $dd - 1; return $z; }\nfunc d0($v) {')
        PRE_P = PRE_P.replace('sub d { my ($v) = @_;', 'our $dd = 0;\nsub d { my ($v) = @_; if ($dd > 5) { return "~"; } $dd = $dd + 1; my $z = d0($v); $dd = $dd - 1; return $z; }\nsub d0 { my ($v) = @_;')
    if typed: vs = P(vs.replace('my $i', 'my int $i').replace('my $j', 'my int $j').replace('my $s ', 'my str $s ').replace('my $t ', 'my str $t ').replace('my @a', 'my array @a').replace('my %h', 'my hash %h'), vs)
    only = None if len(sys.argv) < 5 or not sys.argv[4] else set(sys.argv[4].split(','))
    S, L = [PRE_S if not typed else PRE_S.replace('func one($x) {', 'func one(scalar $x) scalar {').replace('func cnt(@x) {', 'func cnt(array @x) int {').replace('func gset($v)', 'func gset(int $v)').replace('func gpush($v) {', 'func gpush($v) int {').replace('func lst(@x) {', 'func lst(array @x) array {').replace('func d($v) {', 'func d($v) str {').replace('our $g = 1', 'our int $g = 1')], [PRE_P]; names = []
    for n in range(nf):
        g = G(random.Random(seed * 100003 + n)); st = [g.ST() for _ in range(6)]
        body = [P('', '') + vs]
        for m, x in enumerate(st):
            key = '%d.%d' % (n, m)
            if only is not None and key not in only: continue
            body.append(P('', '') + x if bare else P('try { ', 'eval { ') + x + P(' } catch ($e%d) { say("died %d"); }' % (m, n), ' 1; } or do { say("died %d"); };' % n))
            body.append(P(DUMP % key))
        if len(body) == 1: continue
        names.append('c%d' % n)
        S.append('func c%d() void {\n    %s\n}' % (n, '\n    '.join(b[0] for b in body)))
        L.append('sub c%d {\n    %s\n}' % (n, '\n    '.join(b[1] for b in body)))
    S.append('func main() int { %s return 0; }' % ' '.join(x + '();' for x in names)); L.append(' '.join(x + '();' for x in names))
    open(out + '.strada', 'w').write('\n'.join(S) + '\n'); open(out + '.pl', 'w').write('\n'.join(L) + '\n')
main()
