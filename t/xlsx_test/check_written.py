# what openpyxl reads from argument 2 against the list in argument 1
import openpyxl,sys,datetime,re
b=openpyxl.load_workbook(sys.argv[2]); s=b.worksheets[0]; assert s.title=="Résumé & 'co' x",s.title
n=bad=0
for i,l in enumerate(open(sys.argv[1]).read().split("\n")[:-1]):
    for j,c in enumerate(l.split("\x1e") if l else []):
        t,x=c.split("\t",1); g=s.cell(i+1,j+1); v=g.value; n+=1
        if t=="u": ok=v is None
        elif t=="i": ok=v==int(x) and g.data_type=="n"
        elif t=="f": ok=v==float(x)
        elif t=="s": e=bytes.fromhex(x).decode(); e=re.sub("[\x00-\x08\x0b-\x1f]",lambda m:"_x%04X_"%ord(m[0]),e); ok=g.data_type=="s" and v==e
        elif t=="b": ok=v is (x=="1")
        elif t=="d": ok=abs(v-datetime.datetime.fromisoformat(x))<datetime.timedelta(milliseconds=1) if v else False
        elif t=="t": ok=str(v)[:8]==x
        elif t=="=": ok=v=="="+x and g.data_type=="f"
        if i%5==0 and t!="u" and not g.font.b: ok=False
        if not ok: bad+=1; print(g.coordinate,t,repr(x),repr(v),g.data_type) if bad<10 else 0
print(n,"cells",bad,"bad")
sys.exit(bad != 0)
