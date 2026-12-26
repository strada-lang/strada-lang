# argument 1: the output of widths.strada; standard input: pdftotext -bbox.
# The width of every line and its text must be those that pdftotext finds
# (it has the metrics of the standard fonts for itself).
import re,sys,html,unicodedata
# U+00AD is left out (a hyphen in WinAnsiEncoding, so it is copied as one), and
# U+00B1 of Courier (pdftotext takes one more unit than 600).
# Symbol has one sign for U+2206 and U+0394.
skip=lambda f,u: (f,u)==("Symbol","8710") or u=="173" or (f,u)==("Courier","177")
want=[l.split() for l in open(sys.argv[1])]
pages=[]
for l in sys.stdin.read().split("\n"):
    if "<page" in l: pages.append([])
    m=re.search(r'<word xMin="([\d.]+)" yMin="(-?[\d.]+)" xMax="([\d.]+)" yMax="[\d.]+">(.*?)</word>',l)
    if m: pages[-1].append((float(m[2]),float(m[1]),float(m[3]),html.unescape(m[4])))
i=0; bad=0; other=0; last=None; pg=-1; k=0
for f,u,w in want:
    if f!=last: k=0; last=f
    if k%9==0: pg+=1; lines=sorted(pages[pg])
    n=min(9,len([1 for x in want if x[0]==f])-(k//9)*9)
    ws=lines if len(lines)==n else None
    if ws is None: bad+=1; print("page",pg,f,"has",len(lines),"words, not",n) if k%9==0 else 0
    else:
        y,x0,x1,t=ws[k%9]
        if skip(f,u): k+=1; continue
        if abs((x1-x0)-float(w))>0.05: bad+=1; print("width",f,hex(int(u)),x1-x0,w)
        c=chr(int(u))
        if unicodedata.normalize("NFKC",t)!=unicodedata.normalize("NFKC",c*10): other+=1; print("text",f,hex(int(u)),t)
    k+=1
print(len(want),"characters,",bad,"wrong widths,",other,"wrong texts")
sys.exit(1 if bad or other else 0)
