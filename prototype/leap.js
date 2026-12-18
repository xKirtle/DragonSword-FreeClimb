// The climbing jump, as in the mod (native/climb_pose.h: Body, bodyOf, leapFar, settleIn, Leap; native/hold_mode.h: hold_leap).
// Kept line by line with it: a change there belongs here too.
(() => {
  'use strict';
  const { Climber, twoBone, ease, vec: { add, sub, mul, dot, len, norm, clamp, mix, ramp, cross } } = Climb;
  const UP = [0, 1, 0], PI = Math.PI, RAD = PI / 180;
  const lerp = (a, b, t) => add(mul(a, 1 - t), mul(b, t)), isHand = (l) => l < 2, sideOf = (l) => (l % 2 ? 1 : -1);
  const HL = 0, HR = 1, FL = 2, FR = 3;

  // The solver's pose in the world
  function bodyOf(c) {
    const p = c.pose, w = (v) => c.toWorld(v), b = { limbs: [], planted: [], hips: [w(p.hips[0]), w(p.hips[1])] };
    b.pelvis = w(p.pelvis); b.chest = w(p.chest);
    for (let l = 0; l < 4; l++) {
      const m = c.limbs[l], q = p.limbs[l];
      const n = m.swing ? norm(lerp(m.swing.from.n, m.swing.goal.n, ease(m.swing.t))) : m.hold.n;
      b.limbs[l] = { root: w(q.root), mid: w(q.mid), end: w(q.end), tip: w(q.tip), n };
      b.planted[l] = q.planted;
    }
    b.curl = p.curl || 0;
    b.look = norm(c.dirW([0.75 * p.look[0], 0.55 * p.look[1] - 0.1, -1]));
    b.n = c.F.n; b.carrier = c.top ? c.top.pelvis : c.toWorld([c.Q[0], c.Q[1], c.ride]);
    return b;
  }
  // How far a jump goes that way, if it goes so far to the side and so far up
  const leapFar = (right, up, sideMost, upMost) => Math.hypot(right, up) / Math.hypot(right / sideMost, up / upMost);
  // Where a jump lands: hanging there for a moment already (one step of it; false when it's done)
  function settleIn(c, st) {
    const busy = () => c.limbs.some((m) => m.swing);
    if (st.step < 24 && (st.step < 8 || busy())) { c.update(1 / 30, [0, 0]); st.step++; return true; }
    if (st.step < 24) st.step = 24;
    if (st.step >= 32) return false;
    c.update(1 / 12, [0, 0]); st.step++;       // the last of it is slow
    return true;
  }

  const CROUCHED = 0.15, PUSH = CROUCHED, CATCH = 0.64, STEPS = 24, WIDE = 2;
  const risen = (t) => ease((t - CATCH + 0.04) / (1.04 - CATCH)), air = (t) => clamp((t - PUSH) / (CATCH - PUSH), 0, 1), turnedT = (t) => ramp(PUSH, 0.8, t);
  // From one way to bend to another, round the limb
  function turnedV(limb, from, to, k) {
    const x = norm(sub(from, mul(limb, dot(from, limb)))), y = norm(sub(to, mul(limb, dot(to, limb)))), z = cross(limb, x);
    let by = Math.atan2(dot(y, z), dot(y, x));
    if (Math.abs(by) > 2 && z[1] * by > 0) by -= Math.sign(by) * 2 * PI;      // about opposite: by way of below, every time
    by *= k;
    return add(mul(x, Math.cos(by)), mul(z, Math.sin(by)));
  }

  // A climbing jump from one body to another, further along the rock: it crouches, pushes off with the feet, flies with the
  // knees drawn up and the arms reaching, catches on short of the place with the arms long, and pulls itself up to it while the
  // feet go on. t: 0..1 of it.
  class Leap {
    // to: a body (all of it; call more() until it's false), or null: only the crouch, which needs no more than the way it will go
    constructor(from, to, along, rig, wall) {
      this.a = from; this.b = to || from; this.r = rig; this.rock = wall; this.A = rig.upper + rig.fore; this.G = rig.thigh + rig.shin; this.way = norm(along);
      this.off = [1, 1, 1, 1]; this.on = [1, 1, 1, 1]; this.hang = [0, 0, 0]; this.lean = [0, 0, 0]; this.dip = 0.1 * this.G;
      this.need = [new Array(STEPS + 1).fill(0), new Array(STEPS + 1).fill(0)]; this.open = [new Array(STEPS + 1).fill(0), new Array(STEPS + 1).fill(0)];
      this.looked = to ? 0 : STEPS; this.kept = new Map();
      this.crouches();
      if (!to) return;
      const { a, b, A, G, way, rock } = this;
      // Where it hangs when it catches on, from the place it ends at: as far short as both arms reach, the chest closer to
      // the rock and the hips a little further off it, so that the knees have room and needn't open.
      const dir = norm(add(mul(way, 0.7), mul(UP, 0.8))), into = mul(b.n, -Math.min(0.25 * A, Math.max(0, rock.dist(b.pelvis) - 0.4 * G)));
      for (let s = 0; s < 0.5 * G; s += 0.01 * G) {
        const at = sub(mul(into, -0.3), mul(dir, s)), up = sub(b.chest, b.pelvis), chest = add(at, sub(mul(norm(add(up, mul(into, 1.4))), len(up)), up));
        let most = 0;
        for (let l = 0; l < 2; l++) most = Math.max(most, len(sub(sub(b.limbs[l].end, b.limbs[l].root), chest)));
        if (s > 0 && most > 0.93 * A) break;
        this.hang = at; this.lean = mul(into, 1.4);
      }
      // Each limb lets go once the body has gone as far as it can follow, and is put down where it reaches its hold
      for (let l = 0; l < 4; l++) {
        const x = a.limbs[l], y = b.limbs[l], hand = isHand(l), last = hand ? 0.42 : 0.48, full = hand ? A : G;
        let t = PUSH;
        for (; t < last; t += 0.002) {
          const d = sub(x.end, this.root(l, t));
          if (len(d) > 0.94 * full || (hand && dot(d, way) < -0.2 * A)) break;
        }
        this.off[l] = t;
        // (the feet when the body is nearly up: with the hips still low, the knees would be squeezed out to the sides)
        for (t = hand ? 0.56 : 0.74; t < (hand ? 0.8 : 0.9); t += 0.01)
          if (hand ? len(sub(y.end, this.root(l, t))) < 0.93 * full : len(sub(y.root, this.root(l, t))) < 0.07 * G) break;
        this.on[l] = t;
      }
      // not both at once
      const on = this.on;
      if (Math.abs(on[HL] - on[HR]) < 0.04) on[on[HL] > on[HR] ? HL : HR] += 0.04;
      if (Math.abs(on[FL] - on[FR]) < 0.08) on[on[FL] > on[FR] ? FL : FR] += 0.08;
    }
    ready() { return this.looked >= STEPS; }

    // Hanging close, a drawn-up knee would go into the rock: it opens to its side, as far as it has to, in good time.
    // Looks at one moment of the jump; false when all are done.
    more() {
      if (this.ready()) return false;
      const { a, b, G, r, rock, need, open } = this, i = this.looked++;
      if (i > 0) {
        const o = this.at(i / STEPS);
        for (let l = 2; l < 4; l++) {
          const q = o.limbs[l], room = Math.min(0.1 * G, 0.95 * Math.min(rock.dist(a.limbs[l].mid), rock.dist(b.limbs[l].mid)));
          if (rock.dist(q.mid) >= room) continue;
          const bent = norm(sub(q.mid, q.root)), out = this.outward(l, o.n);
          let lo = 0, hi = 1;
          for (let k = 0; k < 5; k++) {
            const w = (lo + hi) / 2;
            if (rock.dist(twoBone(q.root, q.end, r.thigh, r.shin, lerp(bent, out, w)).mid) < room) lo = w; else hi = w;
          }
          need[l % 2][i] = hi;
        }
      }
      if (!this.ready()) return true;
      for (let l = 0; l < 2; l++)
        for (let i2 = 0; i2 <= STEPS; i2++)
          for (let k = -WIDE; k <= WIDE; k++) {
            let most = 0;        // the most that's needed near there, then evened out: never less than needed
            for (let m = -WIDE; m <= WIDE; m++) most = Math.max(most, need[l][clamp(i2 + k + m, 0, STEPS)]);
            open[l][i2] += most / (2 * WIDE + 1);
          }
      for (let l = 0; l < 2; l++)
        for (let i2 = 0; i2 <= STEPS; i2++) open[l][i2] *= Math.min(1, Math.min(i2, STEPS - i2) / 3);
      return false;
    }

    at(t) {
      t = clamp(t, 0, 1);
      const { a, b, A, G, r, rock, way, off, on } = this;
      const k = turnedT(t), fly = Math.sin(PI * air(t)), n = norm(lerp(a.n, b.n, k));
      const o = { limbs: [], planted: [], curl: mix(a.curl, b.curl, k) };
      o.pelvis = this.pelvis(t); o.chest = this.chest(t);
      o.hips = [0, 1].map((i) => add(o.pelvis, lerp(sub(a.hips[i], a.pelvis), sub(b.hips[i], b.pelvis), k)));
      for (let l = 0; l < 4; l++) {
        const x = a.limbs[l], y = b.limbs[l], hand = isHand(l), full = hand ? A : G, q = {};
        q.root = this.root(l, t);
        let end = t <= off[l] ? x.end : t >= on[l] ? y.end : add(q.root, this.carried(l, t));
        o.planted[l] = t <= off[l] || t >= on[l];
        if (!o.planted[l]) {
          const gone = Math.sin((PI * (t - off[l])) / (on[l] - off[l])), keep = 0.12 * full * gone, c = rock.at(end);
          if (c.d < keep) end = add(end, mul(c.n, keep - c.d));
        }
        // never quite straight: the last of the stretch is taken up slowly
        const d = sub(end, q.root), D = len(d), soft = 0.9 * full;
        if (D > soft && !o.planted[l]) end = add(q.root, mul(d, (soft + 0.08 * full * Math.tanh((D - soft) / (0.08 * full))) / D));
        const loose = ramp(off[l], off[l] + 0.12, t), set = ramp(on[l] - 0.16, on[l], t);
        let bent = lerp(sub(x.mid, x.root), sub(y.mid, y.root), k);
        if (hand) {   // elbows down and out: as the hand passes the shoulder, the way they were bent on the rock would flip over
          const side = norm(sub(x.root, a.limbs[l ^ 1].root)), away = ramp(0, 0.2, t) * (1 - ramp(CATCH, 1, t));
          bent = turnedV(norm(sub(end, q.root)), bent, add(add(mul(side, 0.9), mul(UP, -0.35)), mul(n, 0.3)), away);
        }
        if (!hand) bent = lerp(norm(bent), this.outward(l, n), this.opened(l, t));
        const j = twoBone(q.root, end, hand ? r.upper : r.thigh, hand ? r.fore : r.shin, bent);
        q.mid = j.mid; q.end = j.end;
        q.n = norm(lerp(x.n, y.n, set));
        const t0 = sub(x.tip, x.end), t1 = sub(y.tip, y.end), hang = hand ? lerp(t0, t1, k) : mul(norm(add(mul(n, -1), mul(UP, -0.7))), r.foot);   // in the air the toes hang, pointing at the rock
        const tip = lerp(lerp(t0, hang, loose), t1, set);
        q.tip = add(q.end, mul(norm(tip), mix(len(t0), len(t1), set)));
        o.limbs[l] = q;
      }
      o.look = norm(add(lerp(a.look, b.look, k), mul(way, 0.5 * fly)));   // where it's going
      o.n = n; o.carrier = add(o.pelvis, lerp(sub(a.carrier, a.pelvis), sub(b.carrier, b.pelvis), k));
      return o;
    }

    // Down for the push, but no further than the hands that hold on can follow: an arm that's reaching has little left
    down() { return norm(add(mul(this.way, -0.6), mul(UP, -1))); }
    crouches() {
      for (let l = 0; l < 2; l++) {
        const d = sub(this.a.limbs[l].end, this.a.limbs[l].root), most = Math.max(len(d), 0.94 * this.A);
        while (this.dip > 0 && len(sub(d, mul(this.down(), this.dip))) > most) this.dip = Math.max(0, this.dip - 0.005 * this.G);
      }
    }
    opened(l, t) {
      const i = clamp(t, 0, 1) * STEPS, k = Math.min(STEPS - 1, Math.floor(i));
      return mix(this.open[l % 2][k], this.open[l % 2][k + 1], i - k);
    }
    outward(l, n) { return norm(add(norm(sub(this.a.limbs[l].root, this.a.limbs[l ^ 1].root)), mul(n, 0.5))); }
    pelvis(t) {
      let p = this.kept.get(t);
      if (!p) { p = this.fly(t); if (this.kept.size > 400) this.kept.clear(); this.kept.set(t, p); }
      return p;
    }
    fly(t) {
      const { a, b, G, rock } = this;
      // off quickly, slower towards the catch
      const u = air(t), go = ease(1 - Math.pow(1 - u, 1.15));
      let p = lerp(a.pelvis, add(b.pelvis, mul(this.hang, 1 - risen(t))), go);
      const crouch = ramp(0, PUSH, t) * (1 - ramp(0, 0.35, u)), sag = Math.sin(PI * clamp((t - CATCH + 0.06) / 0.2, 0, 1));
      p = add(p, mul(this.down(), this.dip * crouch));
      p = add(p, mul(UP, -0.025 * G * sag * sag));
      p = add(p, mul(norm(add(a.n, b.n)), 0.16 * G * Math.sin(PI * u) * Math.sin(PI * u)));
      const c = rock.at(p), keep = Math.min(0.35 * G, 0.9 * Math.min(rock.dist(a.pelvis), rock.dist(add(b.pelvis, this.hang))));      // round a corner
      return c.d < keep ? add(p, mul(c.n, keep - c.d)) : p;
    }
    chest(t) {
      const { a, b, way } = this, x = sub(a.chest, a.pelvis), y = sub(b.chest, b.pelvis);
      const k = turnedT(t), l = mix(len(x), len(y), k), u = air(t);
      return add(this.pelvis(t), mul(norm(add(add(lerp(x, y, k), mul(this.lean, ramp(0.3, 1, u) * (1 - risen(t)))), mul(way, 0.25 * l * Math.sin(PI * u)))), l));          // the chest leads
    }
    root(l, t) {
      const { a, b } = this, x = a.limbs[l], y = b.limbs[l], k = turnedT(t);
      return isHand(l) ? add(this.chest(t), lerp(sub(x.root, a.chest), sub(y.root, b.chest), k)) : add(this.pelvis(t), lerp(sub(x.root, a.pelvis), sub(y.root, b.pelvis), k));
    }
    // a hand or foot between its holds, from its shoulder or hip: one arc, leaving and arriving at the speed the rock goes by
    carried(l, t) {
      const { a, b, A, G, way } = this, t0 = this.off[l], t1 = this.on[l], T = t1 - t0, w = (t - t0) / T, e = 0.005;
      const p0 = sub(a.limbs[l].end, this.root(l, t0)), p3 = sub(b.limbs[l].end, this.root(l, t1));
      const v0 = mul(sub(this.root(l, t0 - e), this.root(l, t0 + e)), 0.5 / e), v1 = mul(sub(this.root(l, t1 - e), this.root(l, t1 + e)), 0.5 / e), n = norm(add(a.n, b.n));
      const side = norm(sub(a.limbs[l].root, a.limbs[l ^ 1].root));
      let c, d, wc, wd;
      if (isHand(l)) {      // past the chest, then reaching
        c = add(mul(way, 0.25 * A), add(mul(n, -0.35 * A), mul(side, 0.3 * A))); wc = 0.4;
        d = mul(norm(add(add(UP, mul(way, 0.6)), add(mul(n, -0.15), mul(side, 0.15)))), 0.92 * A); wd = 0.78;
      } else {              // trailing behind, long, then drawn up
        c = mul(norm(add(add(mul(way, -0.6), mul(UP, -0.7)), mul(side, 0.08))), 0.88 * G); wc = 0.34;
        d = add(sub(b.limbs[l].end, b.limbs[l].root), add(mul(n, 0.1 * G), mul(UP, -0.05 * G))); wd = 0.72;     // as it will stand, off the rock
      }
      // through them, at an even speed there
      const dc = mul(sub(d, p0), 1 / wd), dd = mul(sub(p3, c), 1 / (1 - wc)), d0 = mul(v0, 0.5 * T), d3 = mul(v1, 0.5 * T);
      const part = (x, dx, y, dy, from, to) => {
        const h = to - from, s = (w - from) / h, s2 = s * s, s3 = s2 * s;
        return add(add(mul(x, 2 * s3 - 3 * s2 + 1), mul(dx, h * (s3 - 2 * s2 + s))), add(mul(y, 3 * s2 - 2 * s3), mul(dy, h * (s3 - s2))));
      };
      return w < wc ? part(p0, d0, c, dc, 0, wc) : w < wd ? part(c, dc, d, dd, wc, wd) : part(d, dd, p3, d3, wd, 1);
    }
  }

  // The mod's settings for it (dllmain.cpp): ClimbJumpSpeed 520 cm/s for ClimbJumpTime 0.35 s to the side (for a leg of 100 cm),
  // LeapHeight 2.6 leg lengths straight up, LeapTime 0.9 s
  const JUMP = { side: 5.2 * 0.35, up: 2.6, time: 0.9 };
  // A jump for climber c with the stick at [right, fwd] (hold_leap), worked out whole. null: nowhere to go.
  // Returns { next: the climber where it lands, leap, t: 0 }; show leap.at(t) while t goes to 1 over JUMP.time, then go on with next.
  function start(c, stick) {
    if (c.top || c.done) return null;
    const up = Math.max(stick[1], 0.6), size = Math.hypot(up, stick[0]);
    const far = leapFar(stick[0], up, JUMP.side * c.G, JUMP.up * c.G), from = bodyOf(c);
    const path = c.wall.walk(c.wall.onto(from.carrier), c.dirW([stick[0] / size, up / size, 0]), far);
    let good = 0;
    for (let i = 1; i < path.length; i++) {
      const q = path[i], slope = Math.acos(clamp(q.n[1], -1, 1)) / RAD;
      if (q.n[1] > 0.7 || slope > c.P.steepest - 4) break;      // ground to walk on, or too steep to hold
      good = i;
    }
    if (good * 4 < 0.35 * c.A) return null;
    const next = new Climber(c.rig, c.P);
    next.reset(path[good].p);
    const way = sub(path[good].p, path[0].p), st = { step: 0 };
    while (settleIn(next, st));
    const leap = new Leap(from, bodyOf(next), way, c.rig, c.wall);
    while (leap.more());
    return { next, leap, t: 0 };
  }
  // That body, as the climber's own pose is (in c's frame), to draw it
  function poseOf(c, o) {
    const L = (v) => c.toLocal(v), J = { pelvis: L(o.pelvis), chest: L(o.chest), hips: o.hips.map(L), curl: o.curl };
    J.limbs = o.limbs.map((q, l) => ({ root: L(q.root), mid: L(q.mid), end: L(q.end), tip: L(q.tip), planted: o.planted[l] }));
    J.shoulders = [J.limbs[0].root, J.limbs[1].root];
    const look = c.dirL(o.look);
    J.look = [look[0], look[1]];
    J.head = add(J.chest, mul(norm(sub(J.chest, J.pelvis)), c.rig.neck * 1.05));
    return J;
  }
  globalThis.Jump = { start, poseOf, bodyOf, Leap, leapFar, settleIn, JUMP };
})();
