#!/usr/bin/env python3
# Writes bits.strada (untyped + int-typed) and bits.pl: the same bit operations
# on edge values. Untyped rows must equal Perl; int rows equal Perl's `use integer`.
import sys, itertools
D = sys.argv[1]
vals = ["0", "1", "5", "255", "-1", "-8", "9223372036854775807", "9223372036854775808",
        "18446744073709551615", "4611686018427387904", "-9223372036854775807",
        '"18446744073709551615"', '"12abc"', '"-1"', "1.9", "-1.9", "1e19", "3e19"]
ivals = ["0", "1", "5", "255", "-1", "-8", "9223372036854775807", "4611686018427387904", "-9223372036854775807"]
ops = ["&", "|", "^"]
sh = ["<<", ">>"]
cnt = ["0", "1", "7", "31", "62", "63", "64"]
S, P = [], []
fn = 0
import re
def pn(s): return re.sub(r"(= )(\"[^\"]*\");", r"\g<1>0 + \2;", s)
def emit(lines_s, lines_p):
    global fn
    S.append("func t%d() void {\n%s\n}\n" % (fn, "\n".join("    " + l for l in lines_s)))
    P.append("sub t%d {\n%s\n}\n" % (fn, "\n".join("    " + (pn(l) if k == 0 else l) for k, l in enumerate(lines_p))))
    fn += 1
def row(tag, decl_s, decl_p, forms, integer=False):
    ls, lp = [decl_s], ["no warnings; " + ("use integer; " if integer else "") + decl_p]
    for f in forms:
        if isinstance(f, tuple): fs, fp = f
        else: fs = fp = f
        ls.append('say("%s " . (%s));' % (tag.replace('"', "'"), fs))
        lp.append('print("%s " . (%s) . "\\n");' % (tag.replace('"', "'"), fp))
    emit(ls, lp)
for a in vals:
    fs = ["~$x", "$x & 255", "255 & $x", "$x & -8", "($x & 15) + 1", "$x | 0", "$x ^ 1", "-(~$x & 7)", "~$x & 255", "($x >> 3) + 1",
          "($x | 1) > 5 ? 'a' : 'b'", "($x | 1) == ($x | 1) + 0 ? 'a' : 'b'", "($x >> 1) / 2", "$h{k} | 1", "$l[0] >> 2",
          "(($x & 65535) << 4) | 3", "length(\"\" . (~$x))", "($x >> 60) . 'z'"]
    row("u %s" % a, "my $x = %s; my %%h = (k => $x); my @l = ($x);" % a, "my $x = %s; my %%h = (k => $x); my @l = ($x);" % a, fs)
    for b in vals:
        row("u2 %s %s" % (a, b), "my $x = %s; my $y = %s;" % (a, b), "my $x = %s; my $y = %s;" % (a, b),
            ["$x %s $y" % o for o in ops] + ["($x %s $y) %% 1000" % o for o in ["&"]] + ["($x | $y) < 10 ? 1 : 0"])
    for c in cnt:
        row("us %s %s" % (a, c), "my $x = %s; my $n = %s;" % (a, c), "my $x = %s; my $n = %s;" % (a, c),
            ["$x %s $n" % o for o in sh] + ["$x %s %s" % (o, c) for o in sh])
    # compound assignment on every kind of target
    for o, r in [("&=", "-8"), ("|=", "6"), ("^=", "3"), ("<<=", "3"), (">>=", "3")]:
        d = "my $x = %s; my %%%%h = (k => $x); my @l = ($x); $g = $x; my $c = $x; my $f = %%s { $c %s %s; }; " % (a, o, r)
        body = "$h{k} %s %s; $l[0] %s %s; $g %s %s; $f->(); $x %s %s;" % ((o, r) * 4)
        d2 = " my $q = $h{k}; my $rr = \\$q; $q = %s; $$rr %s %s;" % (a, o, r)
        row("uc %s %s" % (a, o), (d % "func ()") + body + d2, (d % "sub") + body + d2, ["$x", "$h{k}", "$l[0]", "$g", "$c", "$q"])
for a in ivals:
    fs = ["~$i", "$i & 255", "$i & -8", "$i | 0", "$i ^ 1", "$i >> 3", "($i >> 3) + 1", "$i >> 63", "($i | 1) > 5 ? 'a' : 'b'",
          ("$gi >> 1", "$gi >> 1"), ("fi() >> 2", "fi() >> 2"), ("fc($i)->()", "fc($i)->()"), "-$i | 1", "($i % 7) << 2" if not a.startswith("-") else "$i << 2"]
    row("i %s" % a, "my int $i = %s; $gi = $i;" % a, "my $i = %s; $gi = $i;" % a, fs, True)
    for b in ivals:
        row("i2 %s %s" % (a, b), "my int $i = %s; my int $j = %s;" % (a, b), "my $i = %s; my $j = %s;" % (a, b), ["$i %s $j" % o for o in ops], True)
    for o, r in [("&=", "-8"), ("|=", "6"), ("^=", "3"), ("<<=", "3"), (">>=", "3")]:
        d = "my int $i = %s; $gi = $i; my int $c = $i; my $f = %%s { $c %s %s; }; $f->(); $gi %s %s; $i %s %s;" % ((a,) + (o, r) * 3)
        row("ic %s %s" % (a, o), d % "func ()", (d % "sub").replace("my int", "my"), ["$i", "$gi", "$c"], True)
lits = ["~0", "~5", "1 << 63", "(1 << 63) - 1", "1 << 62", "-1 >> 1", "-1 & 255", "-1 | 0", "0xFFFFFFFFFFFFFFFF", "~0 >> 1", "~0 & 0xFF", "(1 << 63) | 1", "0xFF << 56", "0x7F << 56", "1 << 64"]
row("en", "my int $i = -8; my int $c = -1; my $x = -8;", "my $i = -8; my $c = -1; my $x = -8;", [("$i | Fl::B", "-6"), ("$i & KM", "$i & -4 | ~0 << 63 && -8"), ("$x | Fl::B", "18446744073709551610"), ("$x %% 1000", "992")][:1] + [("$x | Fl::B", "18446744073709551610"), ("$i & $KM", "-8"), ("$x & $KM", "18446744073709551608")])
for a in ["-1", "~0", "18446744073709551615", "9223372036854775808", "9223372036854775807", "-9223372036854775807", "17", "-17", "1.8e19", '"18446744073709551610"', '"-5"']:
    for b in ["7", "-7", "18446744073709551615", "9223372036854775808", "1000", "-1", "1e19", '"18446744073709551611"']:
        row("mod %s %s" % (a, b), "my $x = %s; my $y = %s; my %%h = (k => $x); my @l = ($x); my $r = \\$x; $h{k} %%= $y; $l[0] %%= $y; $g = $x; $g %%= $y; my int $m = $x %% 1000;" % (a, b), "my $x = %s; my $y = %s; my %%h = (k => $x); my @l = ($x); $h{k} %%= $y; $l[0] %%= $y; $g = $x; $g %%= $y; my $m = $x %% 1000;" % (a, b), ["$x % $y", "$h{k}", "$l[0]", "$g", "$m"])
row("lit", "", "", lits)
row("sto", "my int $k = ~0; my int $m = 1 << 63; my num $n = ~0; my str $t = ~0; my $b = 18446744073709551615; my int $s = $b >> 1; my int $z = $b | 1;",
    "my $k = -1; my $m = -9223372036854775807 - 1; my $n = 1.8446744073709551616e19; my $t = ~0; my $s = 9223372036854775807; my $z = -1;",
    ["$k", "$m", "$n", "$t", "$s", "$z"])
row("pk", "my $b = 18446744073709551615;", "my $b = 18446744073709551615;",
    [("(core::unpack(\"%s\", core::pack(\"%s\", %s)))[0]" % (f, f, v), "(unpack(\"%s\", pack(\"%s\", %s)))[0]" % (f, f, v))
     for f in ["Q", "J", "Q>", "Q<", "q"] for v in ["$b", "5", "9223372036854775808", "-2"]])
calls = "\n".join("    t%d();" % i for i in range(fn))
open(D + "/bits.strada", "w").write("enum Fl { A = 1, B = 2 }\nconst int KM = -4;\nour $g = 0;\nour int $gi = 0;\nfunc fi() int { return $gi; }\nfunc fc(int $v) scalar { return func () { return $v >> 1; }; }\n" + "".join(S) + "func main() int {\n" + calls + "\n    return 0;\n}\n")
open(D + "/bits.pl", "w").write("no strict; our $g = 0; our $gi = 0;\nsub fi { return $gi; }\nsub fc { use integer; my $v = shift; return sub { return $v >> 1; }; }\n" + "".join(P) + calls + "\n")
