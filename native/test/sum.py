import re,glob,sys,collections
R=collections.OrderedDict()
for k in range(8):
    for l in open(sys.argv[1]+f'/r_{k}.txt'):
        n=l[:15].strip(); R.setdefault(n,[]).append(l[15:])
for n,ls in R.items():
    g=lambda p:[ (float(m.group(1)),m.group(2) if m.lastindex>1 else '') for l in ls for m in [re.search(p,l)] if m]
    tops=[re.search(r'on top (\d+) of (\d+)(.*)',l) for l in ls]
    print(f"{n:15} time {sum(x[0] for x in g(r'mean time +([\d.]+)'))/8:.1f} wait {max(g(r'wait ([\d.]+) s \((.*?)\)'))} jolt {max(g(r'jolt (\d+) g \((.*?),'))} over15 {sum(int(x[0]) for x in g(r'(\d+) over'))} slip {max(g(r'slip ([\d.]+)'))[0]} miss {max(g(r'miss ([\d.]+)'))[0]} hold off {max(g(r'off the rock ([\d.]+)'))[0]} in rock {max(g(r'in rock ([\d.]+) \((.*?)\)'))} least {min(g(r'least +(\d+) cm \((.*?)\)'))}", ('tops %d not:%s'%(sum(int(t.group(1)) for t in tops),' '.join(t.group(3) for t in tops)) if tops[0] else ''))
