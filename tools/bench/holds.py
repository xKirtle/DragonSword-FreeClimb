"""Scores a test-bench run of the hold-based climbing: python holds.py run.csv
Are the hands and feet of the skeleton in the game where the solver put them, and do planted ones stay still?"""
import csv, sys
import numpy as np
rows = [r for r in csv.DictReader(l for l in open(sys.argv[1]) if not l.startswith('#'))]
col = lambda n: np.array([float(r[n]) for r in rows])
t, seg = col('t'), [r['seg'] for r in rows]
state = col('state')
bone = lambda b: np.stack([col(b + a) for a in ('_x', '_y', '_z')], 1)
loc = np.stack([col('lx'), col('ly'), col('lz')], 1)
print('%d frames, %.1f s, states %s, %.0f fps' % (len(t), t[-1], sorted(set(state)), len(t) / max(t[-1] - t[0], .01)))
on = state == 3
for l, b in enumerate(('hand_l', 'hand_r', 'foot_l', 'foot_r')):
    P, T, sw = bone(b), np.stack([col(k + str(l)) for k in ('tx', 'ty', 'tz')], 1), col('sw%d' % l)
    # (the bones recorded in a frame are the ones drawn before it: they go with the target of the frame before)
    ok = on[1:] & on[:-1] & (t[1:] > 0.6)
    planted = ok & (sw[1:] < 0) & (sw[:-1] < 0)
    err = np.linalg.norm(P[1:] - T[:-1], axis=1)
    run, slide = None, []
    for i in range(1, len(t)):                      # how far the bone wanders while one hold lasts
        if on[i] and t[i] > 0.6 and sw[i] < 0 and sw[i - 1] < 0 and np.linalg.norm(T[i] - T[i - 1]) < 0.5: run = run or i
        else:
            if run and i - run > 5: slide.append(np.linalg.norm(P[run + 1:i] - np.median(P[run + 1:i], axis=0), axis=1).max())
            run = None
    if not planted.any(): print(b, 'never planted'); continue
    print('%-7s planted: off its place mean %.2f worst %.2f cm; wanders during a hold mean %.2f worst %.2f cm (%d holds); moving: off mean %.2f worst %.2f' % (
        b, err[planted].mean(), err[planted].max(), np.mean(slide), np.max(slide), len(slide), err[ok & ~planted].mean() if (ok & ~planted).any() else 0, err[ok & ~planted].max() if (ok & ~planted).any() else 0))
hips = bone('pelvis')
for s in dict.fromkeys(seg):
    m = np.array([x == s for x in seg]) & on
    if m.sum() < 5: continue
    i = np.flatnonzero(m); d = hips[i[-1]] - hips[i[0]]
    path = np.linalg.norm(np.diff(hips[i], axis=0), axis=1)
    print('%-12s hips moved %4.0f cm (up %4.0f) at %3.0f cm/s; rock %.0f..%.0f cm from the capsule centre' % (s, np.linalg.norm(d), d[2], path.sum() / max(t[i[-1]] - t[i[0]], .01), col('rock')[m].min(), col('rock')[m].max()))
