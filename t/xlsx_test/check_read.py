# the output of read.strada (standard input) against the list in argument 1
import sys
got={}
for l in sys.stdin.read().split("\n")[1:]:
    if l: k,_,v=l.partition(" "); got[k]=v
from string import ascii_uppercase as U
bad=n=0
for i,l in enumerate(open(sys.argv[1]).read().split("\n")[:-1]):
    for j,c in enumerate(l.split("\x1e") if l else []):
        t,x=c.split("\t",1); g=got.pop(f"{U[j]}{i+1}",None); n+=1
        e={"u":None,"i":"number "+("%.15g"%int(x) if t=="i" else ""),"f":"number "+("%.15g"%float(x) if t=="f" else ""),"s":"text "+x,"b":"bool "+x,"d":("datetime " if ":" in x else "date ")+x,"t":"time "+x,"=":"empty  ="+x.encode().hex()}[t]
        if e!=g: bad+=1; print(i+1,j,repr(e),repr(g))
print(n,bad,len(got))
sys.exit(bad != 0 or len(got) != 0)
