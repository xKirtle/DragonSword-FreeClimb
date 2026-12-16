"""Per-limb diagnosis of a bench run: python diag.py run.csv [segment]"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import analyse as A, numpy as np
h, rows = A.load(sys.argv[1])
segs = sys.argv[2:] or sorted(set(r['seg'] for r in rows), key=[r['seg'] for r in rows].index)
for seg in segs:
    rs = [r for r in rows if r['seg'] == seg]
    if len(rs) < 10: continue
    t = np.array([float(r['t']) for r in rs]); dt = np.diff(t); dt[dt <= 0] = 1e-3
    out = []
    for li, b in enumerate(A.LIMB_END):
        W = np.array([A.world(r, b) for r in rs])
        T = np.array([[float(r['tx%d' % li]), float(r['ty%d' % li]), float(r['tz%d' % li])] for r in rs])
        sw = np.array([float(r['sw%d' % li]) for r in rs])
        v = np.linalg.norm(np.diff(W, axis=0), axis=1) / dt; pl = (sw[1:] < 0) & (sw[:-1] < 0)
        tv = np.linalg.norm(np.diff(T, axis=0), axis=1) / dt
        miss = np.linalg.norm(W - T, axis=1)
        out.append('%s slide%4.0f tgtmove%4.0f miss%4.0f steps%2d' % (b[-6:], np.percentile(v[pl], 95) if pl.any() else 0,
                   np.percentile(tv[pl], 95) if pl.any() else 0, np.percentile(miss, 95), int(((sw[1:] >= 0) & (sw[:-1] < 0)).sum())))
    print('%-10s' % seg, ' | '.join(out))
