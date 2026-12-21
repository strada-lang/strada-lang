#!/usr/bin/env python3
# Operand-hold matrix: one small program per (form, storage that is
# reassigned, trigger). See run.sh, and "Operand holding in generated code"
# in CLAUDE_DEEP_DIVE.md.
#
# Each program reads a value (a captured variable, an array element, a
# dereference, a container) and, in the same statement, runs code that
# reassigns the storage it was read from. The trigger is
#   call_*  an ordinary closure call in another operand,
#   ov_*    an object whose "" / 0+ overload runs the code,
#   tie_*   a tied scalar whose FETCH runs it,
#   inl_* / inln_*  an assignment written in another operand of the same
#           statement, on a plain local (see the end of this file).
# Every program whose victim is a `my` declaration is also written with that
# declaration at file level (names starting with fl).
# A missing hold shows only under AddressSanitizer: run.sh builds every
# program with ASan + UBSan against a runtime compiled the same way.
#
# usage: gen.py OUTDIR
import os, re, sys
out = sys.argv[1]
OV = '''package MutStr;
func new($val, $cb) { my %h = ("val" => $val, "cb" => $cb); return bless(\\%h, "MutStr"); }
func as_str($self) { my $fn = $self->{"cb"}; if (defined($fn)) { $fn->(); } return $self->{"val"}; }
func as_num($self) { my $fn = $self->{"cb"}; if (defined($fn)) { $fn->(); } return $self->{"val"} + 0; }
use overload '""' => "as_str", "0+" => "as_num";
'''
TIE = '''package TS;
func TIESCALAR($class, $val, $cb) { my %h = ("val" => $val, "cb" => $cb); return bless(\\%h, "TS"); }
func FETCH($self) { my $fn = $self->{"cb"}; if (defined($fn)) { $fn->(); } return $self->{"val"}; }
func STORE($self, $v) { $self->{"val"} = $v; }
'''
HELP = '''package main;
our str $gv = "";
func two($p, $q) str { return "" . $p . "|" . $q; }
func three($p, $q, $r) str { return "" . $p . "|" . $q . "|" . $r; }
package K; func new() { my %s = (); return bless(\\%s, "K"); } func m2($self, $p, $q) str { return "" . $p . "|" . $q; }
package main;
'''
# victims: name -> (decl, read expr, clobber)
SV = {
 'cs': ('my str $v = "abc" . "abc";', '$v', '$v = "re" . "placed";'),
 'cu': ('my scalar $v = "abc" . "abc";', '$v', '$v = "re" . "placed";'),
 'ae': ('my array @va = ("abc" . "abc", "q" . "q");', '$va[0]', '@va = ();'),
 'ae2':('my array @va = ("abc" . "abc", "q" . "q");', '$va[0]', '$va[0] = "re" . "placed";'),
 'ar': ('my scalar $vr = ["abc" . "abc", "q" . "q"];', '$vr->[0]', '$vr = ["n" . "ew"];'),
 'hr': ('my scalar $vh = {"k" => "abc" . "abc"};', '$vh->{"k"}', '$vh = {"k" => "n" . "ew"};'),
 'sr': ('my str $vs = "abc" . "abc"; my scalar $vp = \\$vs;', '$$vp', '$vs = "re" . "placed";'),
 'og': ('', '$gv', '$gv = "re" . "placed";'),
}
NV = {  # numeric victims
 'cs': ('my scalar $v = "1" . "0";', '$v', '$v = "9" . "9";'),
 'ae': ('my array @va = ("1" . "0", "2" . "0");', '$va[0]', '@va = ();'),
 'ar': ('my scalar $vr = ["1" . "0", "2" . "0"];', '$vr->[0]', '$vr = ["7" . "7"];'),
}
cases = []  # (name, decl, clobber, trigger value, statement)
def add(name, decl, clob, tv, stmt): cases.append((name, decl, clob, tv, stmt))
strforms = {
 'cat_l': 'say(V . M);', 'cat_r': 'say(M . V);', 'cat3': 'say(V . "-" . M);', 'cat3b': 'say(M . "-" . V);',
 'interp': 'say("${v0}/${m}");' ,
 'eq_l': 'say(V eq M ? 1 : 0);', 'eq_r': 'say(M eq V ? 1 : 0);', 'ne': 'say(V ne M ? 1 : 0);',
 'lt': 'say(V lt M ? 1 : 0);', 'gt_r': 'say(M gt V ? 1 : 0);', 'cmp': 'say(V cmp M);', 'cmp_r': 'say(M cmp V);',
 'rep': 'say(V x M);', 'idx': 'say(index(V, M));', 'idx_r': 'say(index(M, V));', 'idx3': 'say(index(V, "b", M));',
 'ridx': 'say(rindex(V, M));', 'sub2': 'say(substr(V, M));', 'sub3': 'say(substr(V, M, 2));', 'sub3b': 'say(substr(V, 0, M));',
 'sub4': 'my str $t = V; say(substr(V, 1, 1, M));',
 'join_sep': 'say(join(M, V, "x"));', 'join_el': 'say(join(",", V, M));', 'join_el2': 'say(join(",", M, V));',
 'split': 'my array @p = split(M, V); say(scalar(@p));', 'split_r': 'my array @p = split(V, M); say(scalar(@p));',
 'spf': 'say(sprintf("%s-%s", V, M));', 'spf_r': 'say(sprintf("%s-%s", M, V));', 'spf_d': 'say(sprintf("%s-%d", V, M));',
 'spf_fmt': 'say(sprintf(M, V));',
 'lcuc': 'say(lc(V) . uc(M));', 'pack': 'say(core::pack("A3 A3", V, M));', 'pack_r': 'say(core::pack("A3 A3", M, V));',
 'rx': 'say(V =~ /b${m}/ ? 1 : 0);', 'split_rx': 'my array @p = split(/b${m}/, V); say(scalar(@p));', 'subst_tgt': 'my str $sc = V; say($sc =~ s/c/${m}/ ? V : "n");', 'rx_dyn': 'say(V =~ M ? 1 : 0);',
 'strrep': 'say(str::replace(V, M, "Z"));', 'strrep_r': 'say(str::replace(V, "b", M));',
 're_rep': 'say(re::replace(V, M, "Z"));', 're_match': 'say(re::match(V, M));',
 'call2': 'say(two(V, M));', 'call2s': 'say(two(V, "" . M));', 'call2r': 'say(two("" . M, V));',
 'meth2': 'my scalar $ko = K::new(); say($ko->m2(V, "" . M));', 'meth2i': 'my scalar $ko = K::new(); say($ko->m2(V, M));',
 'clos2': 'my scalar $cf = func($p, $q) { return "" . $p . "|" . $q; }; say($cf->(V, "" . M));',
 'say2': 'say(V, M);', 'print2': 'print(V, M, "\\n");', 'list': 'my array @l = (V, "" . M); say(join(",", @l));',
 'aref': 'my scalar $l = [V, "" . M]; say(scalar(@{$l}));', 'href': 'my scalar $l = {"a" => V, "b" => "" . M}; say($l->{"a"});',
 'hkey_v': 'my hash %hh = (); $hh{V} = "" . M; say(scalar(keys(%hh)));', 'hstore': 'my hash %hh = (); $hh{"" . M} = V; say(scalar(keys(%hh)));',
 'hstore2': 'my hash %hh = (); $hh{M} = V; say(scalar(keys(%hh)));',
 'astore': 'my array @aa = (); $aa[M] = V; say(scalar(@aa));', 'push': 'my array @aa = (); push(@aa, V, "" . M); say(scalar(@aa));',
 'tern': 'say(M ? V : "no");', 'tern2': 'say((V eq "zz") ? "a" : ("" . M) . V);',
 'and': 'say(V && M);', 'or': 'say(M || V);', 'dor': 'say(V // M);',
 'cond': 'if (V eq M) { say("y"); } else { say("n"); }', 'ret': 'say(func() { return V . M; }->());',
 'my2': 'my ($p1, $p2) = (V, "" . M); say($p1);', 'len': 'say(length(V) + length(M));',
 'sort': 'my array @so = sort(V, "" . M); say(scalar(@so));', 'rev': 'my str $rv = reverse(V, M); say($rv);',
 'ucfirst': 'say(ucfirst(V) . lcfirst(M));', 'chained': 'say(V . M . V . M);',
 'crc': 'say(core::crc32(V . M));', 'b64': 'say(core::base64_encode(V) . M);',
}
for vn, (decl, rd, clob) in SV.items():
    for fn, st in strforms.items():
        if 'v0' in st:
            if vn != 'cs': continue
            st = st.replace('${v0}', '${v}')
        if fn == 'sub4' and vn in ('og',): pass
        add('s_%s_%s' % (fn, vn), decl, clob, 'b', st.replace('V', rd).replace('M', '$m'))
numforms = {
 'add': 'say(V + M);', 'add_r': 'say(M + V);', 'sub': 'say(V - M);', 'mul': 'say(M * V);', 'div': 'say(V / M);', 'mod': 'say(V % M);',
 'pow': 'say(V ** M);', 'numeq': 'say(V == M ? 1 : 0);', 'numlt': 'say(M < V ? 1 : 0);', 'ncmp': 'say(V <=> M);', 'ncmp_r': 'say(M <=> V);',
 'band': 'say(V & M);', 'shl': 'say(V << M);', 'range': 'my array @rg = (M .. V); say(scalar(@rg));', 'neg': 'say(-V + -M);',
 'spfd': 'say(sprintf("%d %d", V, M));', 'chr': 'say(chr(V + 60) . chr(M + 60));', 'abs': 'say(abs(V) + abs(M));',
 'int': 'say(int(V) + int(M));', 'max': 'say(V > M ? V : M);', 'nsort': 'my array @ns = nsort((V, M)); say(scalar(@ns));',
}
for vn, (decl, rd, clob) in NV.items():
    for fn, st in numforms.items():
        add('n_%s_%s' % (fn, vn), decl, clob, '2', st.replace('V', rd).replace('M', '$m'))
# compound assignment: target is the victim
comp = {'cat': '.=', 'add': '+=', 'sub': '-=', 'mul': '*=', 'rep': 'x=', 'or': '||=', 'dor': '//=', 'and': '&&=', 'div': '/=', 'pow': '**=', 'mod': '%='}
ctargets = {
 'cs': ('my scalar $v = "1" . "0";', '$v', '$v = "9" . "9";', 'say($v);'),
 'ci': ('my str $v = "1" . "0";', '$v', '$v = "9" . "9";', 'say($v);'),
 'ae': ('my array @va = ("1" . "0", "2" . "0");', '$va[0]', '@va = ();', 'say(scalar(@va));'),
 'ae1':('my array @va = ("1" . "0", "2" . "0");', '$va[0]', '@va = ("5" . "5");', 'say(scalar(@va));'),
 'ar': ('my scalar $vr = ["1" . "0", "2" . "0"];', '$vr->[0]', '$vr = ["7" . "7"];', 'say(scalar(@{$vr}));'),
 'he': ('my hash %vh = ("k" => "1" . "0");', '$vh{"k"}', '%vh = ();', 'say(scalar(keys(%vh)));'),
 'he1':('my hash %vh = ("k" => "1" . "0");', '$vh{"k"}', '%vh = ("k" => "4" . "4", "j" => 1);', 'say(scalar(keys(%vh)));'),
 'hr': ('my scalar $vh = {"k" => "1" . "0"};', '$vh->{"k"}', '$vh = {"k" => "6" . "6"};', 'say(scalar(keys(%{$vh})));'),
 'og': ('$gv = "1" . "0";', '$gv', '$gv = "9" . "9";', 'say($gv);'),
}
for tn, (decl, tgt, clob, after) in ctargets.items():
    for cn, op in comp.items():
        add('c_%s_%s' % (cn, tn), decl, clob, '2', '%s %s $m; %s' % (tgt, op, after))
    add('c_asg_%s' % tn, decl, clob, '2', '%s = "" . $m; %s' % (tgt, after))
    add('c_asg2_%s' % tn, decl, clob, '2', '%s = %s . $m; %s' % (tgt, tgt, after))
    add('c_subst_%s' % tn, decl, clob, 'Z', '%s =~ s/0/$m/g; %s' % (tgt, after))
    add('c_lsub_%s' % tn, decl, clob, 'Z', 'substr(%s, 0, 1) = $m; %s' % (tgt, after))
    add('c_sub4_%s' % tn, decl, clob, 'Z', 'substr(%s, 0, 1, $m); %s' % (tgt, after))
    add('c_chomp_%s' % tn, decl, clob, 'Z', '%s = %s . "\\n"; chomp(%s); say("" . $m); %s' % (tgt, tgt, tgt, after))
# containers indexed / keyed by the trigger
ACONT = {
 'a':  ('my array @va = ("p" . "1", "p" . "2", "p" . "3");', '$va[', '@va', '@va = ();', 'say(scalar(@va));'),
 'a1': ('my array @va = ("p" . "1", "p" . "2", "p" . "3");', '$va[', '@va', '@va = ("z" . "1", "z" . "2", [1], "z" . "4");', 'say(scalar(@va));'),
 'r':  ('my scalar $vr = ["p" . "1", "p" . "2", "p" . "3"];', '$vr->[', '@{$vr}', '$vr = ["n" . "1", "n" . "2"];', 'say(scalar(@{$vr}));'),
 'rr': ('my scalar $vq = {"in" => ["p" . "1", "p" . "2", "p" . "3"]};', '$vq->{"in"}[', '@{$vq->{"in"}}', '$vq = {"in" => ["n" . "1"]};', 'say(scalar(@{$vq->{"in"}}));'),
 'aa': ('my array @vv = (["p" . "1", "p" . "2", "p" . "3"]);', '$vv[0][', '@{$vv[0]}', '@vv = ();', 'say(scalar(@vv));'),
}
aforms = {
 'get': 'say(defined(E]) ? "def" : "undef");', 'gets': 'say("" . E] . "!");', 'set': 'E] = "x" . "y";', 'cat': 'E] .= "x" . "y";',
 'inc': 'E]++;', 'pinc': '++E];', 'add': 'E] += 2;', 'dor': 'E] //= "d" . "d";', 'ref': 'my scalar $er = \\E]; say(defined($$er) ? 1 : 0);',
 'nest': 'E][0] = "n" . "n";', 'nesth': 'E]{"k"} = "n" . "n";', 'slice': 'my array @sl = W[0, $m]; say(scalar(@sl));',
 'slice_set': 'W[$m, 0] = ("s" . "1", "s" . "2");', 'splice': 'splice(W, $m, 1);', 'splice_ins': 'splice(W, 0, 0, "" . $m);',
 'push': 'push(W, "" . $m);', 'pushv': 'push(W, $m . "v");', 'unshift': 'unshift(W, "" . $m);', 'exists': 'say(exists(E]) ? 1 : 0);',
 'delete': 'delete(E]);', 'subst': 'E] =~ s/p/q/;', 'chomp': 'chomp(E]);', 'pushel': 'push(@{E]}, 1);', 'set_self': 'E] = E] . "x";',
 'join': 'say(join("" . $m, W));', 'joins': 'say(join($m, W));', 'map': 'my array @mp = map { $_ . $m } W; say(scalar(@mp));',
 'grep': 'my array @gp = grep { $_ ne $m } W; say(scalar(@gp));', 'sortb': 'my array @sb = sort { ($a . $m) cmp ($b . "") } W; say(scalar(@sb));',
 'fe': 'foreach my $fe (W) { my str $tt = $fe . $m; } say("fe");', 'fe_w': 'foreach my $fe (W) { $fe = $fe . $m; } say("fe");',
 'rev': 'my array @rv = reverse(W, "" . $m); say(scalar(@rv));', 'cnt': 'say(scalar(W) + $m);', 'copy': 'my array @cp = (W, "" . $m); say(scalar(@cp));',
 'last': 'say($#{[W]} + $m);', 'pop': 'my scalar $pp = pop(W); say($pp . $m);', 'shift': 'my scalar $pp = shift(W); say($pp . $m);',
 'spf': 'say(sprintf("%s %s %s", W, $m));', 'call': 'say(three(W));', 'fill': 'W = ("" . $m, "t" . "t");',
 'swap': '(E], $va0) = ("" . $m, "w" . "w");',
}
for cn, (decl, pre, whole, clob, after) in ACONT.items():
    for fn, st in aforms.items():
        if 'va0' in st: st = st.replace('$va0', pre + '0]')
        s = st.replace('E]', pre + '$m]').replace('W', whole)
        add('a_%s_%s' % (fn, cn), decl, clob, '1', s + ' ' + after)
HCONT = {
 'h':  ('my hash %vh = ("k" => "p" . "1", "b" => "p" . "2");', '$vh{', '%vh', '@vh', '%vh = ();', 'say(scalar(keys(%vh)));'),
 'h1': ('my hash %vh = ("k" => "p" . "1", "b" => "p" . "2");', '$vh{', '%vh', '@vh', '%vh = (); my int $zi = 0; while ($zi < 40) { $vh{"n" . $zi} = "f" . $zi; $zi++; }', 'say(scalar(keys(%vh)));'),
 'h2': ('my hash %vh = ("k" => "p" . "1", "b" => "p" . "2");', '$vh{', '%vh', '@vh', 'delete($vh{"k"}); delete($vh{"b"});', 'say(scalar(keys(%vh)));'),
 'r':  ('my scalar $vr = {"k" => "p" . "1", "b" => "p" . "2"};', '$vr->{', '%{$vr}', '@{$vr}', '$vr = {"z" => "n" . "1"};', 'say(scalar(keys(%{$vr})));'),
 'rr': ('my scalar $vq = [{"k" => "p" . "1", "b" => "p" . "2"}];', '$vq->[0]{', '%{$vq->[0]}', '@{$vq->[0]}', '$vq = [{"z" => "n" . "1"}];', 'say(scalar(keys(%{$vq->[0]})));'),
 'hh': ('my hash %vv = ("o" => {"k" => "p" . "1", "b" => "p" . "2"});', '$vv{"o"}{', '%{$vv{"o"}}', '@{$vv{"o"}}', '%vv = ();', 'say(scalar(keys(%vv)));'),
}
hforms = {
 'get': 'say(defined(E}) ? "def" : "undef");', 'gets': 'say("" . E} . "!");', 'set': 'E} = "x" . "y";', 'cat': 'E} .= "x" . "y";',
 'inc': 'E}++;', 'pinc': '++E};', 'dec': 'E}--;', 'add': 'E} += 2;', 'mul': 'E} *= 2;', 'dor': 'E} //= "d" . "d";', 'or': 'E} ||= "d" . "d";',
 'rep': 'E} x= 2;', 'ref': 'my scalar $er = \\E}; say(defined($$er) ? 1 : 0);', 'nest': 'E}{"x"} = "n" . "n";', 'nesta': 'E}[0] = "n" . "n";',
 'nest3': 'E}{"x"}{"y"} = 1;', 'slice': 'my array @sl = S{$m, "b"}; say(scalar(@sl));', 'slice2': 'my array @sl = S{"b", $m}; say(scalar(@sl));',
 'slice_set': 'S{$m, "b"} = ("s" . "1", "s" . "2");', 'slice_del': 'delete S{$m, "b"};', 'exists': 'say(exists(E}) ? 1 : 0);', 'delete': 'delete(E});',
 'delv': 'my scalar $dv = delete(E}); say(defined($dv) ? 1 : 0);', 'subst': 'E} =~ s/p/q/;', 'chomp': 'chomp(E});', 'pushel': 'push(@{E}}, 1);',
 'set_self': 'E} = E} . "x";', 'set_m': 'F"k"} = "" . $m;', 'set_m2': 'F"k"} = $m . "x";', 'cat_m': 'F"k"} .= $m;', 'add_m': 'F"k"} += $m;',
 'key_cat': 'F"k" . $m} = "v" . "v";', 'key_cat_get': 'say(defined(F$m . ""}) ? 1 : 0);', 'two': 'say(F"b"} . E});', 'two2': 'say(E} . F"b"});',
 'keys': 'my array @ks = (keys(W), "" . $m); say(scalar(@ks));', 'values': 'my array @vs = (values(W), "" . $m); say(scalar(@vs));',
 'each': 'while (my ($ek, $ev) = each(W)) { my str $tt = $ek . $m; } say("each");', 'fek': 'foreach my $fk (keys(W)) { my str $tt = F$fk} . $m; } say("fek");',
 'fev': 'foreach my $fv (values(W)) { my str $tt = $fv . $m; } say("fev");', 'copy': 'my hash %cp = (W, "" . $m, 1); say(scalar(keys(%cp)));',
 'lsub': 'substr(E}, 0, 1) = "Q";', 'weak': 'my scalar $wk = E}; say(defined($wk) ? 1 : 0);', 'local': 'say(defined(E}) && defined(E}) ? 1 : 0);',
 'tern': 'say(exists(E}) ? F"b"} : "none");', 'swap': '(E}, F"b"}) = ("w" . "1", "w" . "2");', 'my2': 'my ($q1, $q2) = (E}, F"b"}); say(defined($q2) ? 1 : 0);',
}
for cn, (decl, pre, whole, sl, clob, after) in HCONT.items():
    for fn, st in hforms.items():
        s = st.replace('E}', pre + '$m}').replace('F', pre).replace('S', sl).replace('W', whole)
        add('h_%s_%s' % (fn, cn), decl, clob, 'k', s + ' ' + after)
total = 0
for mode in ('ov', 'tie', 'call'):
    for (name, decl, clob, tv, stmt) in cases:
        if mode == 'call':
            if '${m}' in stmt or 'each(' in stmt: continue
            stmt = re.sub(r'\$m\b', '$m->()', stmt)
        src = (OV if mode == 'ov' else TIE) + HELP + 'func main() int {\n    ' + decl + '\n'
        if mode == 'call':
            src = HELP + 'func main() int {\n    ' + decl + '\n'
            src += '    my scalar $m = func() { %s return "%s"; };\n' % (clob, tv)
        elif mode == 'ov':
            src += '    my scalar $m = MutStr::new("%s", func() { %s });\n' % (tv, clob)
        else:
            src += '    my scalar $m;\n    tie($m, "TS", "%s", func() { %s });\n' % (tv, clob)
        body = '    try {\n    ' + stmt + '\n    } catch ($e) { say("caught: " . $e); }\n    say("done");\n    return 0;\n}\n'
        open(os.path.join(out, '%s_%s.strada' % (mode, name)), 'w').write(src + body)
        total += 1
        # the same program with the victim declared at file level (a C
        # global any function can assign) instead of in main()
        if decl.startswith('my '):
            marker = 'func main() int {\n    ' + decl + '\n'
            if marker in src:
                fsrc = src.replace(marker, decl + '\nfunc main() int {\n')
                open(os.path.join(out, 'fl%s_%s.strada' % (mode, name)), 'w').write(fsrc + body)
                total += 1
# inl_* / inln_*: the trigger is an expression in the statement itself,
# `(do { CLOBBER "value"; })`, and the victim is a plain local of main()
# that nothing captures: only the statement's own operands can reassign it.
# inl_ runs the statement inside `try`, inln_ in a program without any
# `try` (the code generator takes different paths for the two).
INL_SKIP = ('rx_dyn', 'spf_fmt')
for (name, decl, clob, tv, stmt) in cases:
    if '${m}' in stmt or 'each(' in stmt: continue
    if any(('_%s_' % k) in ('_' + name + '_') for k in INL_SKIP): continue
    inl = '(do { %s "%s"; })' % (clob, tv)
    st2 = re.sub(r'\$m\b', lambda mo: inl, stmt)
    head = HELP + 'func main() int {\n    ' + decl + '\n'
    open(os.path.join(out, 'inl_%s.strada' % name), 'w').write(
        head + '    try {\n    ' + st2 + '\n    } catch ($e) { say("caught: " . $e); }\n    say("done");\n    return 0;\n}\n')
    total += 1
    # 4-argument substr throws by design once the victim is replaced by a
    # shorter string: only in the `try` variant
    if name.startswith('s_sub4_'): continue
    open(os.path.join(out, 'inln_%s.strada' % name), 'w').write(
        head + '    ' + st2 + '\n    say("done");\n    return 0;\n}\n')
    total += 1
print(total)
