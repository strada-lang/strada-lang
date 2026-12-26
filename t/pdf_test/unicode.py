# argument 1: the texts written, one a line; standard input: pdftotext -raw.
# The same characters must come out in the same order (spaces apart, and
# ligature letters taken apart, which pdftotext does).
import sys,unicodedata
a=open(sys.argv[1],encoding="utf-8").read(); b=sys.stdin.read()
def n(s): return [x for x in (unicodedata.normalize("NFKC","".join(l.split())) for l in s.replace("\f","\n").split("\n")) if x]
a,b=n(a),n(b); bad=0
for i in range(max(len(a),len(b))):
    x=a[i] if i<len(a) else None; y=b[i] if i<len(b) else None
    if x!=y:
        bad+=1
        if bad<8: print("want",x,"\ngot ",y)
print(len(a),"lines,",bad,"differ"); sys.exit(bad!=0)
