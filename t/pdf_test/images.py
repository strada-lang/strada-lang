# images.py make DIR: PNG files of every colour type, depth and row filter, with
# and without transparency, and DIR/list with what each looks like on white.
# images.py check DIR: compares the pages DIR/page-NN.ppm (one picture each,
# 6 dots for a pixel) with that.
import sys,struct,zlib,random,os,glob
mode,d=sys.argv[1:3]; random.seed(7)
W,H=37,23
def png(ct,bits,filt,trns,seed):
    ch={0:1,2:3,3:1,4:2,6:4}[ct]; mx=(1<<bits)-1; r=random.Random(seed)
    np=min(1<<bits,200); pal=[tuple(r.randrange(256) for _ in range(3)) for _ in range(np)]
    base=[r.randrange(mx+1) for _ in range(ch)]
    def px(x,y):
        if ct==3: return [ (x//3+y//2)%np if r.random()<.8 else r.randrange(np)]
        return [ (base[c]+ (x*(c+1)+y*3)*max(1,mx//64))&mx if r.random()<.8 else r.randrange(mx+1) for c in range(ch)]
    img=[[px(x,y) for x in range(W)] for y in range(H)]
    key=None; pa=None; tr=b""
    if trns and ct in(0,2):
        key=img[5][5]; tr=b"".join(struct.pack(">H",v) for v in key)
        for y in range(8,14):
            for x in range(4,20): img[y][x]=list(key)
    if trns and ct==3: pa=[r.randrange(256) for _ in range(max(1,np*2//3))]; tr=bytes(pa)
    rows=[]
    for row in img:
        v=0;n=0
        for p in row:
            for c in p: v=(v<<bits)|c; n+=bits
        pad=-n%8; rows.append((v<<pad).to_bytes((n+pad)//8,"big"))
    bpp=max(1,ch*bits//8); raw=b""; prev=bytes(len(rows[0]))
    for cur in rows:
        f=filt if filt<5 else r.randrange(5); o=bytearray()
        for i,b in enumerate(cur):
            a=cur[i-bpp] if i>=bpp else 0; u=prev[i]; c=prev[i-bpp] if i>=bpp else 0
            q=a+u-c; pq=min((abs(q-a),0,a),(abs(q-u),1,u),(abs(q-c),2,c))[2]
            o.append((b-[0,a,u,(a+u)//2,pq][f])&255)
        raw+=bytes([f])+o; prev=cur
    def ck(k,b): return struct.pack(">I",len(b))+k+b+struct.pack(">I",zlib.crc32(k+b))
    z=zlib.compress(raw); cut=len(z)//2
    f=b"\x89PNG\r\n\x1a\n"+ck(b"IHDR",struct.pack(">IIBBBBB",W,H,bits,ct,0,0,0))+ck(b"gAMA",struct.pack(">I",45455))
    if ct==3: f+=ck(b"PLTE",bytes(sum(pal,())))
    if tr: f+=ck(b"tRNS",tr)
    f+=ck(b"IDAT",z[:cut])+ck(b"IDAT",z[cut:])+ck(b"IEND",b"")
    out=[]
    for row in img:
        for p in row:
            s=[v*255/mx for v in p]; al=1.0
            if ct==3: s=list(pal[p[0]]); al=(pa[p[0]]/255 if pa and p[0]<len(pa) else 1.0)
            elif ct in(4,6): al=s[-1]/255; s=s[:-1]
            elif key is not None and p==list(key): al=0
            if len(s)==1: s=s*3
            out.append([v*al+255*(1-al) for v in s])
    return f,out
kinds=[(ct,b,f,t) for ct,bs in((0,(1,2,4,8,16)),(2,(8,16)),(3,(1,2,4,8)),(4,(8,16)),(6,(8,16))) for b in bs for t in((0,1) if ct<4 else (0,)) for f in(0,1,2,3,4,5)]
if mode=="make":
    for i,k in enumerate(kinds): open(f"{d}/p{i+1:03d}.png","wb").write(png(*k,i)[0])
    print(len(kinds),"pictures"); sys.exit()
bad=0; files=sorted(glob.glob(d+"/page-*.ppm"))
assert len(files)==len(kinds),len(files)
for i,k in enumerate(kinds):
    b=open(files[i],"rb").read().split(b"\n",3); assert b[0]==b"P6" and b[1]==b"%d %d"%(6*W,6*H),b[:2]
    want=png(*k,i)[1]; got=b[3]; worst=max(abs(got[3*(6*W*(6*(j//W)+3)+6*(j%W)+3)+c]-want[j][c]) for j in range(W*H) for c in range(3))
    if worst>3: bad+=1; print("type %d, %d bits, filter %d, transparency %d: off by %.0f"%(*k,worst))
print(len(kinds),"pictures,",bad,"differ"); sys.exit(bad!=0)
