# sweep.py <tag> <groups> [last]: compare the variants of a sweep.sh. Groups: bone names without their numbers, e.g.
# "bone_st_cape_ul bone_st_skirt_f upperarm_l". For each: median degrees off its hang / worst-tenth swing (degrees a second) /
# mean shake (degrees a frame), over the runs. last: only the last so many frames on the wall (hanging still: 100).
# upperarm_l should be 70-90 / 300 while climbing: anything else isn't the climbing pose, or not the same climb.
import sys,re,os,glob,collections
import numpy as np
from move import load
tag=sys.argv[1]; G=sys.argv[2].split(); last=int(sys.argv[3]) if len(sys.argv)>3 else 0
os.chdir(os.environ.get('CLOTH_OUT') or os.environ.get('TEMP') or '/tmp')
def key(b): return re.sub(r'_\d+.*$','',b)
ang=lambda x,y: np.degrees(np.arccos(np.clip((np.einsum('nij,nij->n',x,y)-1)/2,-1,1)))
res=collections.defaultdict(list)
for f in sorted(glob.glob('move_%s.*.txt'%tag)):
    rows=load(f)[1]; st=[r for r in rows if r[1]=='1'][:60]; w=[r for r in rows if r[1]=='0'][15:]
    if last: w=w[-last:]
    if not st or len(w)<60: print('bad',f,len(st),len(w)); continue
    ts=np.maximum(np.diff([r[0] for r in w]),1e-3); d=collections.defaultdict(list)
    for k in w[0][2]:
        if key(k) not in G: continue
        M=np.array([r[2][k] for r in w]); a=np.mean([r[2][k]@np.array([0,0,-1.]) for r in st],0); a/=np.linalg.norm(a)
        v=np.einsum('i,nij->nj',a,M); off=np.degrees(np.arccos(np.clip(-v[:,2],-1,1)))
        sp=np.degrees(np.arccos(np.clip((v[1:]*v[:-1]).sum(1),-1,1)))/ts
        d1=ang(M[:-1],M[1:]); d2=ang(M[:-2],M[2:]); sh=np.maximum(0,d1[:-1]+d1[1:]-d2).mean()
        d[key(k)].append((np.median(off),np.percentile(sp,90),sh))
    res[f.split('.')[1]].append({k:np.mean(v,0) for k,v in d.items()})
print('%-10s'%'variant',*['%-18s'%g for g in G])
for v,r in res.items(): print('%-8s x%d'%(v,len(r)),*['%-18s'%('%.0f/%.0f/%.2f'%tuple(np.mean([x[g] for x in r],0))) if g in r[0] else '-' for g in G])
