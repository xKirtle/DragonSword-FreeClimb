# how cloth hangs on the wall against how it hung standing: each bone's own "down" (from standing) against the real one
import sys,re,os
# REF=<file>: take the standing pose from there; LAST=<n>: only the last n frames on the wall
def load(path):
    rows=[];who='?'
    for l in open(path):
        if l[0]=='#': who=l[2:].strip(); continue
        p=l.strip().split(' | ')
        if len(p)<4: continue
        rows.append((float(p[0]),p[1],{x.split()[0]:mat(*map(float,x.split()[1:])) for x in p[2:]}))
    return who,rows
import numpy as np
def mat(p,y,r):
    p,y,r=np.radians([p,y,r]); cp,sp,cy,sy,cr,sr=np.cos(p),np.sin(p),np.cos(y),np.sin(y),np.cos(r),np.sin(r)
    return np.array([[cp*cy,cp*sy,sp],[sr*sp*cy-cr*sy,sr*sp*sy+cr*cy,-sr*cp],[-(cr*sp*cy+sr*sy),cy*sr-cr*sp*sy,cr*cp]])  # rows: the bone's axes in the world
for path in sys.argv[1:] if __name__=='__main__' else []:
    who,rows=load(path)
    stand=[r for r in rows if r[1]=='1'][:60]; wall=[r for r in rows if r[1]=='0'][15:]
    if os.environ.get('REF'): stand=[r for r in load(os.environ['REF'])[1] if r[1]=='1'][:60]
    if os.environ.get('LAST'): wall=wall[-int(os.environ['LAST']):]
    if not stand or len(wall)<10: print(path,who,'standing',len(stand),'wall',len(wall)); continue
    D=np.array([0,0,-1.]); g={}
    for k in rows[0][2]:
        a=np.mean([r[2][k]@D for r in stand],axis=0); a/=np.linalg.norm(a)
        w=np.array([a@r[2][k] for r in wall]); off=np.degrees(np.arccos(np.clip(-w[:,2],-1,1)))
        ts=np.diff([r[0] for r in wall]); sp=np.degrees(np.arccos(np.clip((w[1:]*w[:-1]).sum(1),-1,1)))/np.maximum(ts,1e-3)
        acc=np.abs(np.diff(sp))
        key=re.sub(r'[_]?\d+(_\d+)*$','',k)
        g.setdefault(key,[]).append((np.median(off),np.percentile(off,90),np.median(sp),np.percentile(sp,90),np.percentile(acc,90)))
    print(path.split('move_')[-1],who[:24],'wall frames',len(wall))
    for k,v in g.items(): m=np.mean(v,0); print('  %-26s x%-2d off its hang: median %3.0f worst tenth %3.0f deg | turning: median %4.0f worst tenth %4.0f deg/s, jerk %4.0f'%((k,len(v))+tuple(m)))

    # TREMBLE: the bones that shake most, over the same frames (degrees from one frame to the next, beyond the smooth part)
    out=[]
    for k in rows[0][2]:
        M=[r[2][k] for r in wall]
        d=[np.degrees(np.arccos(np.clip((np.trace(a@c.T)-1)/2,-1,1))) for a,c in zip(M,M[1:])]
        e=[np.degrees(np.arccos(np.clip((np.trace(a@c.T)-1)/2,-1,1))) for a,c in zip(M,M[2:])]
        out.append((np.mean([max(0,x+y-z) for x,y,z in zip(d,d[1:],e)]),k))
    print('  shaking most:',', '.join('%s %.1f'%(k,v) for v,k in sorted(out,reverse=True)[:6]))
