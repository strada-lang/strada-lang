# argument 1: openpyxl's reading (expect.py), 2: ours (read.strada). Dates are
# brought to one form first. Two differences are expected and left out:
# openpyxl gives a day before 1900 for a negative number, where XLSX keeps the
# number (column I), and a time of day for day 0 of the 1904 system, where XLSX
# gives 1904-01-01, as Excel shows it. xlsxwriter escapes _x0041_ twice in rich
# text (cell B2 of the second sheet).
import sys,re
a,b=(open(f).read().split("\n") for f in sys.argv[1:3])
def m(l):
    x=re.match(r"(\w+) (date|datetime|time|duration) (.*)",l)
    if not x: return l
    r,t,v=x.groups()
    if t=="date": return f"{r} D {v} 00:00:00"
    if t=="datetime": return f"{r} D {v}"
    if t=="time": return f"{r} T {v[:8]}"
    n=v[0]=="-"; h,mi,s=v.lstrip("-").split(":"); q=round(int(h)*3600+int(mi)*60+float(s),3); return f"{r} duration {-q if n else q}"
b=[m(l) for l in b]
skip=lambda l: re.match(r"I\d+ (D|number)|B2 text 706c",l) or (len(sys.argv)>3 and re.match(r"[BC]\d+ (T|D 1904-01-01)",l))
a=[l for l in a if l and not skip(l)]; b=[l for l in b if l and not skip(l)]
d=sorted(set(a)^set(b))
print(len(b),"cells compared,",len(d),"differ"); print("\n".join(d[:20]))
sys.exit(1 if d or len(b)<5 else 0)
