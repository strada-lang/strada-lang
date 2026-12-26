# random cells for write.strada; argument 1: seed, 2: first year
import random,sys,datetime
random.seed(int(sys.argv[1]))
chars=["a","B"," ","é","日","😀","&","<",">","\"","'","_x0041_","_x","\n","\t","\r","\x01","\x1f","=","0","]]>","\u00a0"]
def cell():
    r=random.random()
    if r<.1: return "u\t"
    if r<.25: return "i\t%d"%random.choice([0,-1,random.randint(-10**6,10**6),10**15-1,random.randint(0,10**14)])
    if r<.4: return "f\t%r"%random.choice([0.1,1/3,1e300,-2.5e-10,random.random()*1000,random.uniform(-1e9,1e9)])
    if r<.7:
        s="".join(random.choice(chars) for _ in range(random.randint(1,8)))
        return "s\t"+s.encode().hex()
    if r<.75: return "b\t%d"%random.randint(0,1)
    if r<.9:
        d=datetime.datetime(int(sys.argv[2]),3,1)+datetime.timedelta(days=random.randint(0,60000),seconds=random.randint(0,86399))
        return "d\t"+(d.strftime("%Y-%m-%d") if random.random()<.5 else d.strftime("%Y-%m-%d %H:%M:%S"))
    if r<.93: return "t\t%02d:%02d:%02d"%(random.randint(0,23),random.randint(0,59),random.randint(1,59))
    return "=\tSUM(A%d,\"x&<\")"%random.randint(1,99)
for _ in range(400): print("\x1e".join(cell() for _ in range(random.randint(0,12))))
