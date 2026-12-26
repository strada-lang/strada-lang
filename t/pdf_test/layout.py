# standard input: pdftotext -layout of the file of layout.strada; argument 1:
# the rows of the long table.
import sys,re
n=int(sys.argv[1]); pages=sys.stdin.read().split("\f")[:-1]; bad=[]
def ok(c,m):
    print(("ok" if c else "not ok"),"-",m); bad.append(not c)
for i,p in enumerate(pages):
    if not re.search(r"^\s*Header %d$"%(i+1),p,re.M) or not re.search(r"Page %d of %d$"%(i+1,len(pages)),p,re.M): ok(False,"header and footer of page %d"%(i+1))
t="\n".join(pages)
ok([int(x) for x in re.findall(r"\brow(\d+)\b",t)]==list(range(1,n+1)),"every row once, in order")
ok([int(x) for x in re.findall(r"\bw(\d+)\b",t)]==list(range(1,901)),"a row higher than a page: every word once, in order")
ok(all(re.search(r"Name\s+Text\s+Number",p) for p in pages if re.search(r"\b(row|w)\d+",p)),"the head of the table on every page of it")
ok(all(len(re.findall(r"Name\s+Text\s+Number",p))<2 for p in pages),"and once")
ok([int(x) for x in re.findall(r"End (\d)\.",t)]==[1,2,3,4,5,6] and "The end." in pages[-1],"paragraphs")
nums=[int(x) for x in re.findall(r"^ *row\d+ .* (\d+)$",t,re.M)]; ok(nums==[3*i for i in range(1,n+1)],"numbers of the rows")
sys.exit(any(bad))
