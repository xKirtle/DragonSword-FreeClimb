"""Score a FreeClimb test-bench recording and draw stick figures.

    python analyse.py <run.csv> [out_dir]

Writes <out_dir>/<run>_report.txt (the scores, per segment) and <run>_side.png / <run>_front.png (stick-figure
contact sheets: side-on to the wall and facing it). Everything is measured in the wall's frame, from the character
(n = out of the wall, up = up the wall, side = along it).
"""
import csv, math, os, sys
import numpy as np

BONES = ['pelvis', 'spine_01', 'spine_03', 'neck_01', 'head', 'clavicle_l', 'upperarm_l', 'lowerarm_l', 'hand_l',
         'clavicle_r', 'upperarm_r', 'lowerarm_r', 'hand_r', 'thigh_l', 'calf_l', 'foot_l', 'ball_l', 'thigh_r',
         'calf_r', 'foot_r', 'ball_r']
LINKS = [('pelvis', 'spine_01'), ('spine_01', 'spine_03'), ('spine_03', 'neck_01'), ('neck_01', 'head'),
         ('spine_03', 'clavicle_l'), ('clavicle_l', 'upperarm_l'), ('upperarm_l', 'lowerarm_l'), ('lowerarm_l', 'hand_l'),
         ('spine_03', 'clavicle_r'), ('clavicle_r', 'upperarm_r'), ('upperarm_r', 'lowerarm_r'), ('lowerarm_r', 'hand_r'),
         ('pelvis', 'thigh_l'), ('thigh_l', 'calf_l'), ('calf_l', 'foot_l'), ('foot_l', 'ball_l'),
         ('pelvis', 'thigh_r'), ('thigh_r', 'calf_r'), ('calf_r', 'foot_r'), ('foot_r', 'ball_r')]
LEFT = {'clavicle_l', 'upperarm_l', 'lowerarm_l', 'hand_l', 'thigh_l', 'calf_l', 'foot_l', 'ball_l'}
LIMB_END = ['hand_l', 'hand_r', 'foot_l', 'foot_r']


def load(path):
    with open(path) as f:
        header = f.readline().strip()
        rows = list(csv.DictReader(f))
    rows = [r for r in rows if r['state'] == '1']          # climbing only
    return header, rows


def frame_axes(r):
    n = np.array([float(r['nx']), float(r['ny']), float(r['nz'])])
    n /= np.linalg.norm(n) or 1
    up = np.array([0, 0, 1.0]) - n * n[2]
    up /= np.linalg.norm(up) or 1
    side = np.cross(n, up)        # the character's right (facing the wall)
    return n, up, side


def local_pose(r):
    """Bone positions in the wall frame around the character: x = side, y = up, z = out of the wall."""
    n, up, side = frame_axes(r)
    loc = np.array([float(r['lx']), float(r['ly']), float(r['lz'])])
    out = {}
    for b in BONES:
        p = np.array([float(r[b + '_x']), float(r[b + '_y']), float(r[b + '_z'])]) - loc
        out[b] = np.array([p @ side, p @ up, p @ n])
    return out


def rock_of(r):
    """Distance from the capsule centre to the rock (recorded from 0.49; before that, the capsule's radius)."""
    v = float(r.get('rock', -1) or -1)
    return v if v > 0 else float(r['radius'])


def world(r, b):
    return np.array([float(r[b + '_x']), float(r[b + '_y']), float(r[b + '_z'])])


def angle(a, b, c):
    u, v = a - b, c - b
    cs = (u @ v) / ((np.linalg.norm(u) * np.linalg.norm(v)) or 1)
    return math.degrees(math.acos(max(-1, min(1, cs))))


def stats(xs):
    if not xs: return 'n/a'
    a = np.array(xs)
    return 'mean %6.1f  p95 %6.1f  max %6.1f' % (a.mean(), np.percentile(a, 95), a.max())


def analyse(path, out_dir):
    header, rows = load(path)
    name = os.path.splitext(os.path.basename(path))[0]
    lines = [header, 'frames climbing: %d' % len(rows), '']
    if len(rows) < 10:
        lines.append('not enough climbing frames')
        open(os.path.join(out_dir, name + '_report.txt'), 'w').write('\n'.join(lines))
        print('\n'.join(lines))
        return
    segs = []
    for r in rows:
        if not segs or segs[-1][0] != r['seg']: segs.append((r['seg'], []))
        segs[-1][1].append(r)

    # Limb lengths from the first frame
    p0 = {b: world(rows[0], b) for b in BONES}
    leg_len = {s: np.linalg.norm(p0['thigh_' + s] - p0['calf_' + s]) + np.linalg.norm(p0['calf_' + s] - p0['foot_' + s]) for s in 'lr'}
    arm_len = {s: np.linalg.norm(p0['upperarm_' + s] - p0['lowerarm_' + s]) + np.linalg.norm(p0['lowerarm_' + s] - p0['hand_' + s]) for s in 'lr'}

    total = {}
    def add(k, v): total.setdefault(k, []).append(v)

    for seg, rs in segs:
        if len(rs) < 6: continue
        t = np.array([float(r['t']) for r in rs])
        dt = np.diff(t); dt[dt <= 0] = 1e-3
        L = [local_pose(r) for r in rs]
        # body: pelvis motion relative to the capsule (sway side-to-side, bob, in/out), and its speed
        pel = np.array([l['pelvis'] for l in L])
        chest = np.array([l['spine_03'] for l in L])
        sway = pel[:, 0].max() - pel[:, 0].min()
        bob = pel[:, 1].max() - pel[:, 1].min()
        inout = pel[:, 2].max() - pel[:, 2].min()
        pel_v = np.linalg.norm(np.diff(pel, axis=0), axis=1) / dt
        chest_roll = np.degrees(np.unwrap([math.atan2(l['clavicle_r'][1] - l['clavicle_l'][1], l['clavicle_r'][0] - l['clavicle_l'][0]) for l in L]))
        roll = chest_roll.max() - chest_roll.min()
        # body tilt: pelvis->neck against the wall's up, + toward the character's right
        tilt = float(np.median([math.degrees(math.atan2(l['neck_01'][0] - l['pelvis'][0], l['neck_01'][1] - l['pelvis'][1])) for l in L]))
        # limbs: speed of hand/foot while planted (should be ~0), jerk (springiness), stretch, joint angles
        slide, jerk, stretch_leg, stretch_arm, knee, elbow, knee_rev, elbow_back, inside, cross = [], [], [], [], [], [], 0, 0, 0, 0
        knee_in, splay = [], []
        W = {b: np.array([world(r, b) for r in rs]) for b in BONES}
        for li, b in enumerate(LIMB_END):
            sw = np.array([float(r['sw%d' % li]) for r in rs])
            v = np.linalg.norm(np.diff(W[b], axis=0), axis=1) / dt
            # drift: how far a planted limb wanders from where it was 0.15 s into the plant (the bone may still be
            # settling just after landing), measured per plant
            start = None
            for i in range(len(sw)):
                if sw[i] < 0:
                    if start is None: start = i
                    if t[i] - t[start] >= 0.15:
                        k0 = next(k for k in range(start, i + 1) if t[k] - t[start] >= 0.15)
                        slide.append(np.linalg.norm(W[b][i] - W[b][k0]))
                else:
                    start = None
            if len(t) > 4:
                vel = np.diff(W[b], axis=0) / dt[:, None]
                acc = np.diff(vel, axis=0) / dt[1:, None]
                j = np.linalg.norm(np.diff(acc, axis=0), axis=1) / dt[2:]
                jerk += list(j / 1000.0)                  # m/s^3 (cm -> /100, scaled)
        for i, r in enumerate(rs):
            n, up, side = frame_axes(r)
            P = {b: W[b][i] for b in BONES}
            for s in 'lr':
                stretch_leg.append(np.linalg.norm(P['thigh_' + s] - P['foot_' + s]) / leg_len[s])
                stretch_arm.append(np.linalg.norm(P['upperarm_' + s] - P['hand_' + s]) / arm_len[s])
                k = angle(P['thigh_' + s], P['calf_' + s], P['foot_' + s]); knee.append(k)
                e = angle(P['upperarm_' + s], P['lowerarm_' + s], P['hand_' + s]); elbow.append(e)
                # knee should point at the wall (-n) and upward-ish; reversed if it points away from the wall
                mid = (P['thigh_' + s] + P['foot_' + s]) / 2
                kd = P['calf_' + s] - mid
                if k < 170 and kd @ n > 3: knee_rev += 1
                # elbow should hang down/out, not point away from the wall
                midh = (P['upperarm_' + s] + P['hand_' + s]) / 2
                ed = P['lowerarm_' + s] - midh
                if e < 170 and ed @ n > 6: elbow_back += 1
            # rock: approximate the wall as the plane at the capsule's surface
            loc = np.array([float(r['lx']), float(r['ly']), float(r['lz'])])
            surf = loc - n * rock_of(r)
            for b in ('calf_l', 'calf_r', 'foot_l', 'foot_r', 'ball_l', 'ball_r', 'hand_l', 'hand_r', 'head'):
                if (P[b] - surf) @ n < -6: inside += 1
            for s_ in 'lr':
                knee_in.append(max(0.0, -((P['calf_' + s_] - surf) @ n)))
                # thigh splay: the thigh's direction across the wall (into it vs out to its own side), ignoring up/down;
                # 0 = knee straight at the wall, 90 = knee straight out sideways
                th = P['calf_' + s_] - P['thigh_' + s_]
                into, out = -(th @ n), (th @ side) * (1 if s_ == 'r' else -1)
                splay.append(math.degrees(math.atan2(out, into)))
            # legs crossed: left foot to the right of the right foot (facing the wall) by more than 5 cm
            if (P['foot_l'] - P['foot_r']) @ side > 5: cross += 1
        nf = len(rs)
        lines.append('== %s (%d frames, %.1f s)' % (seg, nf, t[-1] - t[0]))
        rad = np.array([rock_of(r) for r in rs])
        lines.append('  hips off the rock %5.1f cm  chest off the rock %5.1f cm' % ((pel[:, 2] + rad).mean(), (chest[:, 2] + rad).mean()))
        lines.append('  body tilt (median, + = up toward the right) %5.1f deg' % tilt)
        lines.append('  body  sway %5.1f cm  bob %5.1f cm  in/out %5.1f cm  shoulder roll %5.1f deg  pelvis speed rel. capsule %s cm/s'
                     % (sway, bob, inout, roll, stats(list(pel_v))))
        lines.append('  planted limb drift cm     %s' % stats(slide))
        lines.append('  limb jerk (x1000 cm/s^3)  %s' % stats(jerk))
        lines.append('  leg stretch (of length)   %s' % stats([x * 100 for x in stretch_leg]).replace('mean', 'mean%'))
        lines.append('  arm stretch (of length)   %s' % stats([x * 100 for x in stretch_arm]).replace('mean', 'mean%'))
        lines.append('  knee angle deg            %s' % stats(knee))
        lines.append('  knees into the rock cm    %s' % stats(knee_in))
        sp = np.array(splay)
        lines.append('  thigh splay deg (0 = at the wall, 90 = sideways)  median %5.1f  p10 %5.1f  p90 %5.1f  in 30-60: %4.1f%%'
                     % (np.median(sp), np.percentile(sp, 10), np.percentile(sp, 90), ((sp >= 30) & (sp <= 60)).mean() * 100))
        lines.append('  elbow angle deg           %s' % stats(elbow))
        lines.append('  reversed knees %4.1f%%  elbows away from wall %4.1f%%  points inside rock %.2f/frame  feet crossed %4.1f%%'
                     % (knee_rev * 50.0 / nf, elbow_back * 50.0 / nf, inside / nf, cross * 100.0 / nf))
        for k, v in (('sway', sway), ('bob', bob), ('slide_p95', np.percentile(slide, 95) if slide else 0),
                     ('jerk_p95', np.percentile(jerk, 95) if jerk else 0), ('leg_max', max(stretch_leg)),
                     ('knee_rev', knee_rev * 50.0 / nf), ('elbow_back', elbow_back * 50.0 / nf), ('inside', inside / nf),
                     ('cross', cross * 100.0 / nf), ('chest_off', (chest[:, 2] + rad).mean()), ('knee_in_p95', np.percentile(knee_in, 95)), ('splay_med', float(np.median(splay))),
                     ('splay_ok%', float(((np.array(splay) >= 30) & (np.array(splay) <= 60)).mean() * 100)),
                     ('arm_p95', np.percentile(stretch_arm, 95))):
            add(k, v)
    lines.append('')
    lines.append('SUMMARY  ' + '  '.join('%s %.2f' % (k, np.mean(v)) for k, v in total.items()))
    report = '\n'.join(lines)
    open(os.path.join(out_dir, name + '_report.txt'), 'w').write(report)
    print(report)
    draw(rows, segs, out_dir, name)


def draw(rows, segs, out_dir, name):
    import matplotlib
    matplotlib.use('Agg')
    import matplotlib.pyplot as plt
    picks = []
    for seg, rs in segs:
        if len(rs) < 6: continue
        for f in (0.2, 0.45, 0.7, 0.95):
            picks.append((seg, rs[int(f * (len(rs) - 1))]))
    cols = 8
    nrow = (len(picks) + cols - 1) // cols
    for view, (ax_h, ax_v), title in (('side', (2, 1), 'side view: right = out of the wall'),
                                       ('front', (0, 1), 'seen from behind, facing the wall')):
        fig, axes = plt.subplots(nrow, cols, figsize=(cols * 2.0, nrow * 2.6))
        axes = np.atleast_2d(axes)
        for i, ax in enumerate(axes.flat):
            ax.set_xticks([]); ax.set_yticks([])
            if i >= len(picks): ax.axis('off'); continue
            seg, r = picks[i]
            P = local_pose(r)
            if view == 'side':
                ax.axvline(-rock_of(r), color='#999', lw=3)          # the wall
            for a, b in LINKS:
                c = '#d33' if (a in LEFT or b in LEFT) else '#36c'
                if a in ('pelvis', 'spine_01', 'spine_03', 'neck_01', 'head') and b in ('spine_01', 'spine_03', 'neck_01', 'head'): c = '#222'
                ax.plot([P[a][ax_h], P[b][ax_h]], [P[a][ax_v], P[b][ax_v]], color=c, lw=2)
            for li, b in enumerate(LIMB_END):
                planted = float(r['sw%d' % li]) < 0
                ax.plot(P[b][ax_h], P[b][ax_v], 'o', color='#2a2' if planted else '#fa0', ms=4)
            ax.set_xlim(-80, 80) if view == 'front' else ax.set_xlim(-60, 60)
            ax.set_ylim(-120, 110)
            ax.set_aspect('equal')
            ax.set_title('%s %.1fs' % (seg, float(r['t'])), fontsize=7)
        fig.suptitle(name + ' - ' + title + ' (red = left, blue = right; green dot = planted, orange = moving)', fontsize=9)
        fig.tight_layout()
        fig.savefig(os.path.join(out_dir, '%s_%s.png' % (name, view)), dpi=80)
        plt.close(fig)


if __name__ == '__main__':
    path = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.dirname(os.path.abspath(path))
    os.makedirs(out, exist_ok=True)
    analyse(path, out)
