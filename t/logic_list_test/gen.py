# Writes m.strada and m.pl (the same cases: && || // in list positions) into argv[1].
L=['$one','$zero','$und','$estr','idn($one)','idn($zero)','$o->val()','$o->nul()','$a[0]','$h{"zz"}','($one + 0)','"s"','@a','@e','two()']
R=['@a','@e','@{$r}','%h1','(7, 8, 9)','map { $_ + 1; } @a','grep { $_ > 1; } @a','sort(@a)','keys(%h1)','reverse(@a)','split(",", "x,y")','(1 .. 3)','@a[0, 1]','@h1{"k"}','two()','emp()','one1()','$o->lst()','$o->val()','$f->()','[1, 2]','"str"','$s','($one ? @a : @e)','($one && @a)','($zero || two())','(5) x 3','num1()','lc("AB")','()']
C=['my @t = (%s); sh(@t);','my @t = %s; sh(@t);','my @t; @t = %s; sh(@t);','my @t = (9, %s, 8); sh(@t);','sh(%s);','sh(1, %s, 2);','$o->mt(%s);','$f2->(3, %s);','push(@out, "p", %s);','push(@out, join("-", "j", %s));','foreach my $x (%s) { push(@out, "f" . dv($x)); }','push(@out, map { "m" . dv($_); } (%s));','my ($p, $q) = (%s); sh($p, $q);','my $ar = [%s]; sh(@{$ar});','push(@out, scalar(@{[%s]}));','sh(ret%d());','my $n = ret%d(); sh($n);','my @t = ret%d(); sh(@t);','if (%s) { sh("T"); } else { sh("F"); }','$g = sub { return (4, %s); }; sh($g->());']
import sys
n=0; cases=[]; rets=[]
for op in ['&&','||','//']:
  for li,l in enumerate(L):
    for ri,r in enumerate(R):
      # every op x left x right in 5 rotating positions
      for d in range(3):
        c=C[(li*7+ri*3+d*7+len(op+l)) % len(C)]
        if l in('@a','@e') and op=='//': continue
        if '%s' in c and r=='()' and 'if (' in c: continue
        e=f'{l} {op} {r}'; n+=1
        if r=='(1 .. 3)' and c.startswith('if ('): continue   # a range is a list: a compile error there
        if '%d' in c:
            rets.append((n,e)); c=c%n
        else: c=c%e
        cases.append((n,e,c))
pre='''our @out; our $o; our $r; our @a; our @e; our %h1; our $s; our $und; our $zero; our $one; our $estr; our %h; our $f; our $f2; our $g;
F dv($x) { return defined($x) ? (ref($x) ? "R" . ref($x) : "<" . $x . ">") : "U"; }
F sh(@l) { my $t = "" . scalar(@l) . ":"; foreach my $x (@l) { $t .= dv($x); } push(@out, $t); }
F two() { my @l = (1, 2); return @l; }
F emp() { return (); }
F one1() { my @l = (6); return @l; }
F idn($x) { return $x; }
F num1() INT { return 5; }
'''
main='''@a = (1, 2, 3); @e = (); $r = [4, 5]; %h1 = ("k" => 1); $s = "sv"; $zero = 0; $one = 1; $estr = ""; $f = SUB { return (11, 12); }; $f2 = SUB { my @l = @_; sh(@l); return 0; }; $o = K::mk();
'''
def out(lang):
    st=lang=='s'
    t=pre.replace('F ','func ' if st else 'sub ')
    t=t.replace('INT','int' if st else '')
    if not st:
        import re
        t=re.sub(r'sub (\w+)\(([$@]\w+)\) *\{',r'sub \1 { my (\2) = @_;',t); t=re.sub(r'sub (\w+)\(\)',r'sub \1',t)
    for i,e in rets: t+=(f'func ret{i}() {{ return {e}; }}\n' if st else f'sub ret{i} {{ return {e}; }}\n')
    chunks=[cases[i:i+60] for i in range(0,len(cases),60)]
    for ci,ch in enumerate(chunks):
        t+=(f'func c{ci}() void {{\n' if st else f'sub c{ci} {{\n')
        for i,e,c in ch:
            if st: c=c.replace('sub {','func () {')
            tag=(e+' | '+c).replace('\\','').replace('"',"'").replace('$','S').replace('@','A').replace('%','H').replace('{','(').replace('}',')')
            t+=f'{{ @out = (); {c} P("{i} {tag} => " . join(" ", map {{ defined($_) ? "$_"  : "U"; }} @out)); }}\n'.replace('"$_"  ','("" . $_)').replace('P(', 'say(' if st else 'print STDOUT (')
            if not st: t=t[:-4]+', "\\n"); }\n'.replace('"\\n"); }','"\\n"); }') if False else t
        t+='}\n'
    m=main.replace('SUB {','func () {' if st else 'sub {')
    if st: m=m.replace('my @l = @_; sh(@l)','sh(@_)').replace('$f2 = func () {','$f2 = func {')
    calls=''.join(f'c{i}(); ' for i in range(len(chunks)))
    k='''package K; F mk() { my $x = {}; return bless($x, "K"); } F lst(SELF) { my @l = (21, 22); return @l; } F val(SELF) { return "v"; } F nul(SELF) { return 0; } F mt(SELFX) { main::sh(@l); }
package main;
'''
    if st: k=k.replace('F ','func ').replace('SELFX','$self, @l').replace('SELF','$self')
    else: k=k.replace('F ','sub ').replace('(SELFX) {',' { my ($self, @l) = @_;').replace('(SELF)','').replace('mk()','mk')
    if st: return t+'func main() int {\n'+m+calls+'return 0; }\n'+k
    return '$\\ = "\\n"; no warnings;\n'+t+k+m+calls
J=sys.argv[1]+'/'
open(J+'m.pl','w').write(out('p')); open(J+'m.strada','w').write(out('s')); print(len(cases))
