# openpyxl's reading of argument 1, in the form of read.strada
import openpyxl,sys,datetime as D
b=openpyxl.load_workbook(sys.argv[1],data_only=True); f=openpyxl.load_workbook(sys.argv[1])
def iso(x):
    r=x+D.timedelta(microseconds=500); r=r.replace(microsecond=r.microsecond//1000*1000)
    return r
for s in b.worksheets:
    print("==",s.title,int(s.sheet_state!="visible"),",".join(sorted(map(str,s.merged_cells.ranges))))
    for (r,c),x in sorted(s._cells.items()):
        v=x.value; g=f[s.title].cell(r,c); fo=g.value if g.data_type=="f" else None
        if fo is not None and not isinstance(fo,str): fo=fo.text
        if v is None and fo is None: continue
        if isinstance(v,bool): t="bool %d"%v
        elif isinstance(v,(int,float)): t="number %.15g"%v
        elif isinstance(v,D.datetime): v=iso(v); t="D "+v.strftime("%Y-%m-%d %H:%M:%S")+(".%03d"%(v.microsecond//1000) if v.microsecond else "")
        elif isinstance(v,D.time): t="T "+v.strftime("%H:%M:%S")
        elif isinstance(v,D.timedelta): t="duration %s"%round(v.total_seconds(),3)
        elif v is None: t="empty "
        elif x.data_type=="e": t="error "+v
        else: t="text "+v.encode().hex()
        print(x.coordinate,t+(" ="+fo[1:].encode().hex() if fo else ""))
