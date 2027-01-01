#!/usr/bin/env python3
"""Operand-order matrix: one-statement forms whose operands are calls that
append their name to a log. Writes three programs into the directory given
as argv[1]:
  plain.strada   forms with str operands; the program has no `try`
  guarded.strada the same forms, each once more inside a `try` block
  typed_N.strada int / num / str / untyped / borrowed-element operands, in
                 argv[2] parts (default 1)
Every program prints one line per form: "<n> <log>"; NAME.count holds how many."""
import re, sys, os

out_dir = sys.argv[1]
parts = int(sys.argv[2]) if len(sys.argv) > 2 else 1

PRE_A = r'''
my scalar $log = "";
func t(str $n) str { $log = $log . $n; return $n; }
func N(str $n) int { return 1; }
func three(scalar $x, scalar $y, scalar $z) str { return "" . $x . $y . $z; }
func var(scalar ...@v) str { return join("", @v); }
func sb3 { return join("", @_); }
func return_list(scalar $x, scalar $y, scalar $z) array { return ($x, $y, $z); }
func wc(scalar $x, scalar $y) dynamic { if (core::wantarray()) { return ($x, $y); } return $x; }
func ctx(scalar $x, scalar $y, scalar $z) scalar { return [$x, $y, $z]; }
package O;
func new() scalar { my hash %s = (); return bless(\%s, "O"); }
func m(scalar $self, scalar $x, scalar $y, scalar $z) str { return "" . $x . $y . $z; }
func v(scalar $self, scalar ...@v) str { return join("", @v); }
func sm(scalar $x, scalar $y, scalar $z) str { return "" . $x . $y . $z; }
package P;
has rw str $x = "";
has rw str $y = "";
package Q;
has rw int $x = 0;
has rw str $y = "";
package main;
'''
DECL_A = '''    my array @x = (); my array @y = (1, 2, 3, 4); my hash %hh = (); my scalar $r = 0; my scalar $s = 0; my scalar $u = 0; my scalar $mn = "m";
    my scalar $o = O::new(); my scalar $hr = {}; my scalar $ar = [[1, 2], [3, 4]];
    my scalar $f = func (scalar $x1, scalar $y1, scalar $z1) str { return "" . $x1 . $y1 . $z1; };
    my scalar $fv = func (scalar ...@vv) str { return join("", @vv); };
    my scalar $fh = core::open("/dev/null", "w");
'''
FORMS_A = r'''
@x = (A, B, C);
$r = [A, B, C];
$r = {"p" => A, "q" => B, "s" => C};
%hh = ("p" => A, "q" => B);
$r = {A => B, C => D};
%hh = (A => B, C => D);
$r = [A, [B, C], {"k" => D}];
$r = {"k" => [A, B], "j" => {"z" => C, "y" => D}};
@x = (A, @y, B);
$r = [A, @y, B];
@x = (A, (B, C), D);
($s, $u) = (A, B);
my ($v1, $v2, $v3) = (A, B, C);
@x = @y[N(A), N(B)];
@x = @hh{A, B};
@y[N(A), N(B)] = (C, D);
@hh{A, B} = (C, D);
$s = three(A, B, C);
$s = var(A, B, C);
$s = var(A, @y, B);
$s = $o->m(A, B, C);
$s = $o->v(A, B, C);
$s = $o->v(A, @y, B);
$s = $f->(A, B, C);
$s = $fv->(A, B, C);
$s = O::sm(A, B, C);
$mn = "m"; $s = $o->$mn(A, B, C);
$s = A . B . C . D;
$s = A . B;
$s = N(A) + N(B) * N(C);
$s = N(A) - N(B);
$s = N(A) / N(B);
$s = N(A) % N(B);
$s = N(A) ** N(B);
$s = A x N(B);
@x = (A) x N(B);
@x = (A, B) x N(C);
$s = A eq B;
$s = A lt B;
$s = A cmp B;
$s = N(A) <=> N(B);
$s = N(A) == N(B);
$s = N(A) < N(B);
$s = (N(A) + 1 < N(B) * 2);
$s = A || B;
$s = A // B;
$s = A ? B : C;
$s = N(A) & N(B);
$s = N(A) | N(B);
$s = N(A) << N(B);
@x = (N(A) .. N(B));
foreach my $q (N(A) .. N(B)) { }
$s = substr(A . "xyz", N(B), N(C));
$s = substr(A . "xyz", N(B), N(C), D);
$s = core::set_byte(A . "bc", N(B), N(C) + 64);
$s = core::byte_substr(A . "bcdef", N(B), N(C));
$hh{"p_" . A} = B;
$s = index(A . "b", B);
$s = index(A . "b", B, N(C));
$s = rindex(A . "b", B);
$s = join(A, B, C);
$s = sprintf(A . "%s%s", B, C);
$s = sprintf("%s%s%s", A, B, C);
push(@y, A, B, C);
unshift(@y, A, B, C);
@x = splice(@y, N(A) - 1, N(B), C, D);
@x = reverse(A, B, C);
@x = sort(A, B, C);
@x = map { $_ } (A, B, C);
@x = grep { 1 } (A, B, C);
$s = core::pack("a2a2", A, B);
$s = math::pow(N(A), N(B));
$s = math::atan2(N(A), N(B));
$s = re::replace(A . "b", B, C);
$s = re::match(A, B);
$s = str::replace(A . "b", B, C);
$hh{A} = B;
$hh{A}{B} = C;
$y[N(A)] = B;
$hh{A} .= B;
$y[N(A)] += N(B);
$s = $hh{A} . $y[N(B)];
$s = $hh{A}{B};
$s = exists($hh{A}{B});
delete($hh{A}{B});
say($fh, A, B);
print($fh, A, B);
$s = sb3(A, B, C);
$s = bless({"a" => A, "b" => B}, C . "x");
$s = P::new("x", A, "y", B);
$s = P::new("y", A, "x", B);
$s = Q::new("x", A, "y", B);
$s = uc(A) . lc(B) . ucfirst(C);
$s = length(A) + length(B);
$s = [A, B]->[N(C) - 1];
$s = {"k" => A, "j" => B}->{C};
$s = (A, B, C)[1];
$s = scalar(@{[A, B]});
$s = join(",", map { $_ . A } (B, C));
$s = defined(A) && defined(B);
$s = !A . !B;
$s = -N(A) + -N(B);
$s = chr(N(A) + 64) . chr(N(B) + 64);
$s = three(A, var(B, C), D);
$s = A . three(B, C, D) . E;
$s = [A, three(B, C, D), E];
$r = {"a" => A, "b" => [B, C], "c" => three(D, E, A)};
@x = (A x N(B), C);
$s = N(A) + N(B) + N(C) + N(D);
$s = N(A) * N(B) - N(C) / N(D);
$s = (N(A) < N(B)) + (N(C) > N(D));
$s = A . (B eq C ? D : E);
return_list(A, B, C);
$s = wc(A, B);
$s = ctx(A, B, C);
$s = $o->{A} . $o->{B};
$hr->{A} = B;
$hr->{A}{B} = C;
$ar->[N(A)] = B;
$ar->[N(A)][N(B)] = C;
$s = $ar->[N(A)] . $ar->[N(B)];
($hh{A}, $hh{B}) = (C, D);
$s = A =~ /a/ ? B : C;
$s = join(A, split(B, C . ",x"));
'''.strip().split('\n')

def inst_a(f):
    o = f
    for L in "ABCDE":
        o = o.replace("N(%s)" % L, 'N(t("%s"))' % L.lower())
    for L in "ABCDE":
        o = re.sub(r'(?<![A-Za-z_":$])%s(?![A-Za-z_":(])' % L, 't("%s")' % L.lower(), o)
    return o

def count(name, n):
    with open(os.path.join(out_dir, name.replace(".strada", ".count")), "w") as f:
        f.write("%d\n" % n)

def write_a(name, with_try):
    funcs, calls = [], []
    for i, f in enumerate(FORMS_A):
        code = inst_a(f)
        funcs.append("func c%d() void {\n%s    %s\n}\n" % (i, DECL_A, code))
        calls.append('    $log = ""; c%d(); say("%d " . $log);' % (i, i))
        if with_try:
            funcs.append("func g%d() void {\n%s    try { %s } catch ($e) { say(\"EXC \" . $e); }\n}\n" % (i, DECL_A, code))
            calls.append('    $log = ""; g%d(); say("%dt " . $log);' % (i, i))
    open(os.path.join(out_dir, name), "w").write(
        PRE_A + "".join(funcs) + "func main() int {\n" + "\n".join(calls) + "\n    return 0;\n}\n")
    count(name, len(calls))

PRE_B = r'''
my scalar $log = "";
func I(str $n) int { $log = $log . $n; return 1; }
func F(str $n) num { $log = $log . $n; return 1.5; }
func S(str $n) str { $log = $log . $n; return "1"; }
func U($n) { $log = $log . $n; return 1; }
func three(scalar $x, scalar $y, scalar $z) str { return "" . $x . $y . $z; }
func threei(int $x, int $y, int $z) int { return $x * 100 + $y * 10 + $z; }
func threen(num $x, num $y, num $z) num { return $x * 100 + $y * 10 + $z; }
func return_i(int $x, int $y) int { return $x - $y; }
package O;
func new() scalar { my hash %s = (); return bless(\%s, "O"); }
func mi(scalar $self, int $x, int $y, int $z) int { return $x * 100 + $y * 10 + $z; }
func set2(scalar $self, int $x, num $y) void { }
func ia(scalar $self) int { $log = $log . "a"; return 1; }
func ib(scalar $self) int { $log = $log . "b"; return 2; }
func na(scalar $self) num { $log = $log . "a"; return 1.5; }
func nb(scalar $self) num { $log = $log . "b"; return 2.5; }
package P;
has rw str $x = "";
has rw str $y = "";
package Q;
has rw int $x = 3;
has rw num $y = 0;
package main;
'''
DECL_B = '''    my array @x = (); my array @y = (1, 2, 3, 4, 5, 6); my array<int> @z = (1, 2, 3); my array<num> @w = (1.5, 2.5, 3.5); my hash %hh = ("1" => {"1" => 7}); my hash %hh2 = ("1" => 4); my scalar $r = 0; my scalar $s = 0;
    my scalar $o = O::new(); my scalar $q = Q::new(); my scalar $ar = [[1, 2], [3, 4]]; my scalar $hr = {"1" => 5};
    my scalar $fi = func (int $x1, int $y1, int $z1) int { return $x1 * 100 + $y1 * 10 + $z1; };
'''

def forms_b():
    fs = []
    arith = ['+', '-', '*', '/', '%', '**', '&', '|', '^', '<<', '>>']
    cmpo = ['==', '!=', '<', '<=', '>', '>=', '<=>']
    stro = ['.', 'eq', 'ne', 'lt', 'gt', 'le', 'ge', 'cmp', 'x']
    for K in ('I', 'F', 'S', 'U'):
        for op in arith + cmpo + stro:
            if K == 'F' and op in ('&', '|', '^', '<<', '>>', '%'):
                continue
            fs.append('$s = %s(a) %s %s(b);' % (K, op, K))
            if op in ('+', '-', '*', '/', '%', '&', '|', '^', '.'):
                fs.append('$s = %s(a) %s %s(b) %s %s(c);' % (K, op, K, op, K))
        for op in cmpo:
            fs.append('if (%s(a) %s %s(b)) { $s = 1; }' % (K, op, K))
            fs.append('$s = (%s(a) + 1 %s %s(b) * 2) ? 1 : 0;' % (K, op, K))
        for t in ['my int $n = %s(a) + %s(b); $s = $n;', 'my num $n = %s(a) / %s(b); $s = $n;',
                  'my int $n = 1; $n += %s(a) + %s(b); $s = $n;',
                  '$s = $y[%s(a)] + $y[%s(b)];', '$s = $y[%s(a)] . $y[%s(b)];',
                  '$s = substr("abcdef", %s(a), %s(b));', '@x = (%s(a) .. %s(b));',
                  'foreach my $qq (%s(a) .. %s(b)) { $s = $qq; }', '@x = map { $_ } (%s(a) .. %s(b));',
                  '$s = "ab" x %s(a) . "c" x %s(b);', '$s = -%s(a) + -%s(b);', '$s = !%s(a) . !%s(b);',
                  '$s = math::pow(%s(a), %s(b));', '$s = math::atan2(%s(a), %s(b));',
                  '$s = int(%s(a)) + int(%s(b));', '$s = abs(%s(a)) + abs(%s(b));',
                  '$s = chr(%s(a) + 64) . chr(%s(b) + 64);', '$s = sprintf("%%d %%d", %s(a), %s(b));',
                  '$s = join("", %s(a), %s(b));', '$r = [%s(a), %s(b)];', '$r = {"p" => %s(a), "q" => %s(b)};',
                  '$y[%s(a)] = %s(b);', '$y[%s(a)] += %s(b);', '$hh2{%s(a)} = %s(b);', '$hh2{%s(a)} .= %s(b);',
                  '$s = $ar->[%s(a)][%s(b)];', '$s = $hh{%s(a)}{%s(b)};',
                  '$s = exists($hh{%s(a)}{%s(b)}) ? 1 : 0;', 'push(@y, %s(a), %s(b));',
                  '@x = splice(@y, %s(a), %s(b));', '$s = P::new("x", %s(a), "y", %s(b));',
                  '$s = Q::new("x", %s(a), "y", %s(b));', '$s = Q::new("y", %s(a), "x", %s(b));',
                  '$o->set2(%s(a), %s(b));', 'return_i(%s(a), %s(b));', '$s = core::pack("NN", %s(a), %s(b));',
                  '$s = ($s = %s(a)) + %s(b);']:
            fs.append(t % (K, K))
        for t in ['my int $n = %s(a) - %s(b) * %s(c); $s = $n;', 'my num $n = %s(a) * %s(b) + %s(c); $s = $n;',
                  '$s = three(%s(a), %s(b), %s(c));', '$s = threei(%s(a), %s(b), %s(c));',
                  '$s = threen(%s(a), %s(b), %s(c));', '$s = $o->mi(%s(a), %s(b), %s(c));',
                  '$s = $fi->(%s(a), %s(b), %s(c));', '$s = %s(a) ? %s(b) : %s(c);',
                  '$s = (%s(a) && %s(b)) || %s(c);', '@x = (%s(a), %s(b), %s(c));',
                  '$ar->[%s(a)][%s(b)] = %s(c);', '$hh{%s(a)}{%s(b)} = %s(c);']:
            fs.append(t % (K, K, K))
        fs.append('$s = %s(a) + $o->ia() * %s(b);' % (K, K))
    B = lambda c: '$y[I(%s)]' % c
    for op in arith + cmpo + stro + ['||', '&&', '//']:
        fs += ['$s = %s %s %s;' % (B('a'), op, B('b')), 'if (%s %s %s) { $s = 1; }' % (B('a'), op, B('b')),
               'my int $n = %s %s %s; $s = $n;' % (B('a'), op, B('b')),
               'my num $n = %s %s %s; $s = $n;' % (B('a'), op, B('b')),
               '$s = I(a) %s %s;' % (op, B('b')), '$s = %s %s I(b);' % (B('a'), op),
               '$s = %s %s S(b);' % (B('a'), op), '$s = S(a) %s %s;' % (op, B('b')),
               '$s = F(a) %s I(b);' % op, '$s = I(a) %s F(b);' % op,
               '$s = $z[I(a)] %s $z[I(b)];' % op, '$s = $w[I(a)] %s $w[I(b)];' % op,
               '$s = $o->ia() %s $o->ib();' % op, '$s = $o->na() %s $o->nb();' % op,
               '$s = $q->x() %s I(b);' % op, 'while (I(a) %s I(b)) { last; }' % op,
               'return I(a) %s I(b);' % op, 'return F(a) %s F(b);' % op]
    fs += ['$s = three($y[I(a)], $y[I(b)], $y[I(c)]);', '$s = join("", $y[I(a)], $y[I(b)], $y[I(c)]);',
           '@x = ($y[I(a)], $y[I(b)]);', '$r = [$y[I(a)], $y[I(b)]];', '$r = {"p" => $y[I(a)], "q" => $y[I(b)]};',
           '$r = {$y[I(a)] => $y[I(b)]};', 'push(@x, $y[I(a)], $y[I(b)]);', '$hh2{$y[I(a)]} = $y[I(b)];',
           '$y[I(a)] = $y[I(b)];', '$s = $y[$y[I(a)]] . $y[$y[I(b)]];', '$s = $y[I(a)] . "-" . $y[I(b)];',
           '$s = uc($y[I(a)]) . lc($y[I(b)]);', '$s = math::pow($y[I(a)], $y[I(b)]);',
           '@x = ($y[I(a)]) x $y[I(b)];', '@x = ($y[I(a)] .. $y[I(b)]);',
           '$s = $ar->[I(a)]->[0] + $ar->[I(b)]->[1];', '$s = $ar->[I(a)]->[0] . $ar->[I(b)]->[1];',
           '$s = $hr->{S(a)} . $hr->{S(b)};', '$s = $hr->{S(a)} == $hr->{S(b)};', '$s = $hr->{S(a)} eq $hr->{S(b)};',
           'my int $i = 0; $s = $y[$i++] . $y[$i++];', 'my int $i = 0; $s = $y[$i++] + $y[$i++];',
           'my int $i = 0; $s = $i++ + $i++ * 2;', 'my int $i = 0; $s = three($i++, $i++, $i++);',
           'my int $i = 0; $s = threei($i++, $i++, $i++);',
           'my int $i = 0; @x = ($i++, $i++, $i++); $s = join("", @x);',
           'my int $i = 0; $r = [$i++, $i++]; $s = join("", @{$r});',
           'my $i = 0; $s = three($i++, $i++, $i++);', 'my $i = 0; @x = ($i++, $i++, $i++); $s = join("", @x);',
           'my $i = 0; $s = $i++ . $i++ . $i++;', 'my $i = 0; $s = ($i++) - ($i++);',
           'my int $i = 0; $s = ($i++) - ($i++);', '$s = shift(@y) - shift(@y);', '$s = shift(@y) . shift(@y);',
           '@x = (shift(@y), shift(@y)); $s = join("", @x);', '$r = [shift(@y), pop(@y)]; $s = join("", @{$r});',
           '$s = three(shift(@y), shift(@y), shift(@y));']
    seen = set()
    return [f for f in fs if not (f in seen or seen.add(f))]

def write_b(name, lo, hi):
    funcs, calls = [], []
    for i, f in list(enumerate(forms_b()))[lo:hi]:
        code = re.sub(r'\b([IFSU])\(([a-c])\)', r'\1("\2")', f)
        funcs.append("func c%d() scalar {\n%s    %s\n    if (is_ref($s)) { return \"R\"; } return $s;\n}\n" % (i, DECL_B, code))
        calls.append('    $log = ""; $v = c%d(); if (is_ref($v)) { $v = "R"; } say("%d " . $log . " = " . $v);' % (i, i))
    open(os.path.join(out_dir, name), "w").write(
        PRE_B + "".join(funcs) + "func main() int {\n    my scalar $v = 0;\n" + "\n".join(calls) + "\n    return 0;\n}\n")
    count(name, len(calls))

write_a("plain.strada", False)
write_a("guarded.strada", True)
open(os.path.join(out_dir, "plain.strada.forms"), "w").write("\n".join(FORMS_A) + "\n")
total = len(forms_b())
for n in range(parts):
    write_b("typed_%d.strada" % (n + 1), total * n // parts, total * (n + 1) // parts)
open(os.path.join(out_dir, "typed.strada.forms"), "w").write("\n".join(forms_b()) + "\n")
print("forms: %d plain, %d guarded, %d typed" % (len(FORMS_A), 2 * len(FORMS_A), len(forms_b())))
