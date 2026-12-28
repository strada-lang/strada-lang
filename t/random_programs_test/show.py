import sys,re
"show.py FILE [KIND,KIND]: compact view: statement, state before, and only the fields that differ"
t=open(sys.argv[1]).read().split('\n## '); kinds=sys.argv[2].split(',') if len(sys.argv)>2 else None
N=['i','j','s','t','x','y','@a','@b','%h','r','q','g','@ga','%gh','o']
def f(l):
    out=[];d=0;c=''
    q=0
    for ch in l:
        if ch in '[{' : d+=1
        if ch in ']}' : d-=1
        if ch==' ' and d==0: out.append(c);c=''
        else: c+=ch
    return out+[c]
for b in t:
    L=b.lstrip('# ').split('\n'); k=L[0].split()
    if not k: continue
    if kinds and k[0] not in kinds: continue
    if len(L)<6: print('##',b[:900]);continue
    print('##',L[0]); print(re.sub(r' \} catch.*','',L[1][6:])[:700])
    v=[f(x[7:])[1:] for x in L[3:6]]; bf=f(L[2][9:])[1:]
    if len({len(x) for x in v})>1: print('  c',L[3][:300],'\n  p',L[5][:300]);continue
    for i in range(len(v[0])):
        if len({x[i] for x in v})>1:
            n=N[i] if i<len(N) else i; print('   %s: c=%s  vm=%s  perl=%s'%(n,v[0][i][:200],v[1][i][:200],v[2][i][:200]))
    if len(bf)==len(N): print('   before: '+' '.join('%s=%s'%(a,b[:70]) for a,b in zip(N,bf) if ('$'+a in L[1] or a in L[1]) and a not in 'ijst'))
