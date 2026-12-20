#!/usr/bin/env python3
# Random Strada programs that move objects with a DESTROY between locals,
# parameters, results, containers, closures, globals and exceptions.
# usage: gen.py SEED > prog.strada
import random, sys
seed = int(sys.argv[1]); R = random.Random(seed)
NF = 5
out = []
out.append('package G;')
out.append('our $made = 0;')
out.append('func new(str $n) scalar { my %s = (); $s{"n"} = $n; $s{"kids"} = []; return bless(\\%s, "G"); }')
out.append('func name(scalar $self) str { return $self->{"n"}; }')
out.append('func adopt(scalar $self, scalar $k) void { push(@{$self->{"kids"}}, $k); }')
out.append('func kids(scalar $self) scalar { return $self->{"kids"}; }')
out.append('func DESTROY(scalar $self) void { main::note($self->{"n"}); }')
out.append('package main;')
out.append('our $gl;')
out.append('our @garr;')
out.append('our %ghash;')
out.append('our $dcount = 0;')
out.append('our $seq = 0;')
out.append('func note(str $n) void { $dcount = $dcount + 1; }')
out.append('func mk() scalar { $seq = $seq + 1; return G::new("o" . $seq); }')
out.append('func ident(scalar $o) scalar { return $o; }')
out.append('func kids_of(scalar $o) scalar { my $k = $o->kids(); $o->adopt(mk()); return $k; }')
out.append('func use_it(scalar $o) int { if (defined($o) && ref($o) eq "G") { return length($o->name()); } return 0; }')

def stmts(vars_, depth, level, fidx, in_try):
    body = []
    n = R.randint(2, 6)
    loc = list(vars_)
    newc = [0]
    def v(): return R.choice(loc)
    for _ in range(n):
        k = R.randint(0, 30)
        if k <= 2:
            nm = '$v%d_%d_%d' % (fidx, level, len(loc) + R.randint(0, 9999))
            body.append('my %s = mk();' % nm); loc.append(nm)
        elif k == 3:
            body.append('%s = %s;' % (v(), v()))
        elif k == 4:
            body.append('%s = undef;' % v())
        elif k == 5 and level < 3:
            inner = stmts(loc, depth, level + 1, fidx, in_try)
            body.append('{ ' + ' '.join(inner) + ' }')
        elif k in (6, 7):
            body.append('if (%s > 0) { f%d(%s, %s, %s - 1); }' % ('$d', R.randrange(NF), v(), v(), '$d'))
        elif k == 8:
            body.append('if ($d > 0) { %s = f%d(%s, %s, $d - 1); }' % (v(), R.randrange(NF), v(), v()))
        elif k == 9:
            x = v()
            body.append('if ($d > 0) { f%d(%s, (%s = undef), $d - 1); }' % (R.randrange(NF), x, x))
        elif k == 10:
            body.append('push(@garr, %s);' % v())
        elif k == 11:
            body.append('if (scalar(@garr) > 0) { %s = pop(@garr); }' % v())
        elif k == 12:
            body.append('$ghash{"k%d"} = %s;' % (R.randint(0, 3), v()))
        elif k == 13:
            body.append('delete($ghash{"k%d"});' % R.randint(0, 3))
        elif k == 14:
            body.append('%s = $ghash{"k%d"};' % (v(), R.randint(0, 3)))
        elif k == 15:
            body.append('$gl = %s;' % v())
        elif k == 16:
            body.append('%s = $gl; $gl = undef;' % v())
        elif k == 17:
            x = v(); y = v()
            body.append('{ my $c = func () { return %s; }; %s = $c->(); }' % (x, y))
        elif k == 18:
            body.append('%s = ident(ident(%s));' % (v(), v()))
        elif k == 19:
            x = v(); y = v()
            body.append('if (defined(%s) && ref(%s) eq "G" && defined(%s) && ref(%s) eq "G" && scalar(@{%s->kids()}) < 3) { %s->adopt(%s); }' % (x, x, y, y, x, x, y))
        elif k == 20:
            x = v(); y = v()
            body.append('if (defined(%s) && ref(%s) eq "G" && scalar(@{%s->kids()}) > 0) { %s = shift(@{%s->kids()}); }' % (x, x, x, y, x))
        elif k == 21 and not in_try and level < 3:
            x = v(); y = v()
            inner = stmts(loc, depth, level + 1, fidx, True)
            body.append('try { ' + ' '.join(inner) + ' if ($d > 1) { thrower(%s, $d); } } catch ($e) { %s = $e; }' % (x, y))
        elif k == 22:
            body.append('use_it(%s);' % v())
        elif k == 23:
            x = v()
            body.append('{ my @la = (%s, %s); my %%lh = ("a" => %s); %s = $la[0]; }' % (v(), v(), v(), x))
        elif k == 24:
            body.append('foreach my $it (%s, %s) { use_it($it); }' % (v(), v()))
        elif k == 25:
            x = v()
            body.append('if (defined(%s) && ref(%s) eq "G") { my $kk = %s->kids(); %s = undef; use_it($kk); }' % (x, x, x, x))
        elif k == 28:
            # keep what the object holds, pass the object on and drop it in one statement
            x = v()
            body.append('if ($d > 0 && defined(%s) && ref(%s) eq "G") { my $kk = %s->kids(); f%d(%s, (%s = undef), $d - 1); use_it($kk); if (scalar(@{$kk}) > 0) { use_it($kk->[0]); } }' % (x, x, x, R.randrange(NF), x, x))
        elif k == 29:
            # what a temporary holds, returned out of the frame it dies in
            y = v()
            body.append('{ my $kl = kids_of(mk()); use_it($kl); %s = scalar(@{$kl}) > 0 ? $kl->[0] : undef; }' % y)
        elif k == 30:
            x = v()
            body.append('if (defined(%s) && ref(%s) eq "G") { %s->adopt(mk()); }' % (x, x, x))
        elif k == 26 and level > 0 and fidx != 99:
            body.append('if ($d > 2) { return %s; }' % v())
        else:
            body.append('%s = mk();' % v())
    return body

out.append('func thrower(scalar $o, int $d) void { if ($d > 0) { thrower($o, $d - 1); } throw $o; }')
for i in range(NF):
    b = stmts(['$a', '$b'], 0, 0, i, False)
    out.append('func f%d(scalar $a, scalar $b, int $d) scalar { %s return %s; }' % (i, ' '.join(b), R.choice(['$a', '$b', 'undef', 'mk()'])))
main_body = []
for r in range(R.randint(3, 6)):
    main_body.append('{ my $m1 = mk(); my $m2 = mk(); my int $d = %d; %s }' % (R.randint(1, 4), ' '.join(stmts(['$m1', '$m2'], 0, 1, 99, False))))
out.append('func main() int { %s @garr = (); %%ghash = (); $gl = undef; say("made " . $seq . " destroyed " . $dcount); return 0; }' % ' '.join(main_body))
print('\n'.join(out))
