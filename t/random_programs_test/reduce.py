#!/usr/bin/env python3
"""reduce.py SEED FUNC NFUNCS MODE: smallest program that still differs (T=toolchain).
Cuts balanced pieces out of the Strada and the Perl text together, statement by statement."""
import sys, os, subprocess, re, time
T=os.environ['T']; D=os.path.dirname(os.path.abspath(__file__)); W=os.environ.get('W') or __import__('tempfile').mkdtemp(prefix='strada-reduce.')
seed,fn,N,mode=sys.argv[1],int(sys.argv[2]),sys.argv[3],sys.argv[4]; end=time.time()+float(os.environ.get('SECS','50'))
only=','.join('%d.%d'%(fn,m) for m in range(6))
subprocess.run([sys.executable,D+'/gen.py',seed,N,W+'/r',only,mode],check=True)
S=open(W+'/r.strada').read(); P=open(W+'/r.pl').read()
def cut(t,k): a=t.index(k+' c%d'%fn); b=t.index('\n}\n',a); return t[:a],t[a:b],t[b:]
sh,sb,st=cut(S,'func'); ph,pb,pt=cut(P,'sub')
def sh1(c):
    try: p=subprocess.run(c,capture_output=True,timeout=5,cwd=W); return p.returncode,re.sub(r'0x[0-9a-f]+','0x',p.stdout.decode('utf8','replace'))
    except subprocess.TimeoutExpired: return -99,''
def run(s,p,want=None):
    open(W+'/r.strada','w').write(sh+s+st); open(W+'/r.pl','w').write(ph+p+pt)
    pl=sh1(['perl',W+'/r.pl'])
    if pl[0]!=0: return None
    vm=sh1([T+'/interpreter/strada-interp',W+'/r.strada'])
    if vm[0]!=0: return None
    if want=='VM' and vm==pl: return None
    if want=='COMP' and vm!=pl: return None
    c=subprocess.run([T+'/strada','-O0','--tcc',W+'/r.strada','-o',W+'/r.x'],capture_output=True)
    if c.returncode: return None
    co=sh1([W+'/r.x']); k='same' if co==vm==pl else 'PERL' if co==vm else 'VM' if co==pl else 'COMP' if vm==pl else 'ALL'
    return k
kind=run(sb,pb); print('kind',kind)
if kind in (None,'same'): sys.exit('no difference')
def pieces(t):
    "balanced spans, largest first: (..), [..], {..}, and statements"
    out=[]; stk=[]; last=[0]
    q=None; i=0
    while i<len(t):
        ch=t[i]
        if q:
            if ch=='\\': i+=1
            elif ch==q: q=None
        elif ch=='"': q=ch
        elif ch in '([{': stk.append(i); last.append(i+1)
        elif ch in ')]}' and stk:
            a=stk.pop(); last.pop(); out.append((a,i+1))
            if ch=='}': last[-1]=i+1 if last else 0
        elif ch in ';' : out.append((last[-1],i+1)); last[-1]=i+1
        elif ch==',' : out.append((last[-1],i+1)); last[-1]=i+1
        i+=1
    return sorted(set(x for x in out if x[1]-x[0]>2),key=lambda x:x[0]-x[1])
prog=True
while prog and time.time()<end:
    prog=False
    for a,b in pieces(sb):
        if time.time()>end: break
        x=sb[a:b]
        if x not in pb or x.count('say("%d.'%fn) and 'die' not in x: continue
        reps=['']
        if x[0]=='(': reps=['(1)','("b")','(@a)']
        if x[0]=='[': reps=['[1]','[0]']
        if x[0]=='{': reps=['{ }']+[x[1:-1]]
        for r in reps:
            if len(r)>=len(x): continue
            ns=sb[:a]+r+sb[b:]; j=pb.index(x); np=pb[:j]+r+pb[j+len(x):]
            if run(ns,np,kind)==kind: sb,pb=ns,np; prog=True; break
        if prog: break
run(sb,pb); print('\n'.join(l for l in sb.split('\n') if l.strip()))
