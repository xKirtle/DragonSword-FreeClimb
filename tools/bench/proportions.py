"""Which character each bench recording shows, from bone lengths measured in the running game, and how those compare
with the skeleton files.
    python proportions.py <bench dir> <prototype/rigs.js>"""
import sys, glob, os, csv, json
import numpy as np
R = json.loads(open(sys.argv[2]).read().split('RIGS = ')[1].rstrip().rstrip(';'))
PAIRS = dict(upper=('upperarm_l', 'lowerarm_l'), fore=('lowerarm_l', 'hand_l'), thigh=('thigh_l', 'calf_l'), shin=('calf_l', 'foot_l'), foot=('foot_l', 'ball_l'), hip=('thigh_l', 'thigh_r'))
half = {'hip'}
for p in sorted(glob.glob(os.path.join(sys.argv[1], 'run_*.csv')), key=os.path.getmtime):
    with open(p) as f:
        f.readline(); rows = [r for r in csv.DictReader(f) if None not in r.values()]
    rows = rows[::max(1, len(rows) // 40)]
    if not rows: continue
    g = lambda r, b: np.array([float(r[b + '_' + a]) for a in 'xyz'])
    v = np.array([np.median([np.linalg.norm(g(r, a) - g(r, b)) for r in rows]) / (2 if k in half else 1) for k, (a, b) in PAIRS.items()])
    fit = sorted((float(np.std(np.log(v / [q[k] for k in PAIRS]))), n, float(np.exp(np.mean(np.log(v / [q[k] for k in PAIRS]))))) for n, q in R.items())[0]
    print(os.path.basename(p), {k: round(float(x), 1) for k, x in zip(PAIRS, v)}, f'-> {fit[1]} x{fit[2]:.3f} (shape error {fit[0]*100:.1f}%)')
