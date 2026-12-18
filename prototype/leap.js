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
  // the crouch: the hips go down by up to COIL of a leg and off the rock by SIT of that; the legs fold to FOLD of their length,
  // the feet no closer under the hips than UNDER. SWING: how far the hips swing out, caught on an overhang
  const COIL = 0.7, FOLD = 0.4, SIT = 0.3, UNDER = 0.14, SWING = 0.28;
  const risen = (t) => ease((t - CATCH + 0.04) / (1.04 - CATCH)), air = (t) => clamp((t - PUSH) / (CATCH - PUSH), 0, 1), turnedT = (t) => ramp(PUSH, 0.8, t);
  // From one way to bend to another, round the limb
  function turnedV(limb, from, to, k) {
    const x = norm(sub(from, mul(limb, dot(from, limb)))), y = norm(sub(to, mul(limb, dot(to, limb)))), z = cross(limb, x);
    let by = Math.atan2(dot(y, z), dot(y, x));
    if (Math.abs(by) > 2 && z[1] * by > 0) by -= Math.sign(by) * 2 * PI;      // about opposite: by way of below, every time
    by *= k;
    return add(mul(x, Math.cos(by)), mul(z, Math.sin(by)));
  }

  // The same, but always by way of fore, never round the back: for a knee, which only bends before the body
  // (one that would bend behind it is taken as bending before it, as far to that side; and where the limb points about
  // the way `from` does, `from` says nothing about which way to bend, and would spin: there it is all `to`)
  function turnedBy(limb, from, to, k, fore) {
    const x = norm(sub(fore, mul(limb, dot(fore, limb)))), z = cross(limb, x);
    k = Math.max(k, 1 - ramp(0.2, 0.5, len(cross(limb, norm(from)))));
    const by = mix(Math.atan2(dot(from, z), Math.abs(dot(from, x))), Math.atan2(dot(to, z), Math.abs(dot(to, x))), k);
    return add(mul(x, Math.cos(by)), mul(z, Math.sin(by)));
  }
  // A jump that would go on over the top of the rock lands where the move over the top begins, the hands on the edge: the
  // climber gets there as it would climbing, from CLIMB_IN leg lengths below (put down any nearer, its hands would be laid well
  // in on the level rock and the body pulled flat against the wall). One step of that. 1: on its way; 0: there, and going over;
  // -1: it doesn't go over there (too narrow to stand on, say). rim: where the level rock begins
  const CLIMB_IN = 1.3;
  function climbIn(c, st, rim) {
    if (c.top) return 0;
    if (st.step >= 90 || c.toWorld([c.Q[0], c.Q[1], c.ride])[1] > rim[1] - 0.2 * c.G) return -1;
    c.update(1 / 30, [0, 1]); st.step++;
    return c.top ? 0 : 1;
  }

  // A climbing jump from one body to another, further along the rock: it crouches (the hips down until the arms are straight,
  // the feet stepping up under them), pushes off with the feet while the hands let go and reach, flies, catches on short of the
  // place with the arms long, and pulls itself up to it while the feet go on. Caught on an overhang, it swings out under its
  // hands first and the feet come on as it swings back in. t: 0..1 of it.
  class Leap {
    // to: a body (all of it; call more() until it's false), or null: only the crouch, which needs no more than the way it will go
    constructor(from, to, along, rig, wall) {
      this.a = from; this.b = to || from; this.r = rig; this.rock = wall; this.A = rig.upper + rig.fore; this.G = rig.thigh + rig.shin; this.way = norm(along);
      this.off = [1, 1, 1, 1]; this.on = [1, 1, 1, 1]; this.hang = [0, 0, 0]; this.lean = [0, 0, 0]; this.dip = COIL * this.G;
      this.need = [new Array(STEPS + 1).fill(0), new Array(STEPS + 1).fill(0)]; this.open = [new Array(STEPS + 1).fill(0), new Array(STEPS + 1).fill(0)];
      this.looked = to ? 0 : STEPS; this.kept = new Map();
      this.over = 0; this.coil();
      if (!to) return;
      this.over = ramp(95, 115, Math.acos(clamp(to.n[1], -1, 1)) / RAD);      // how much of an overhang it lands on: there it hangs and swings
      const { a, b, A, G, way, rock } = this;
      // Where it hangs when it catches on, from the place it ends at: as far short as both arms reach. On a wall the hips hang
      // in a little closer to the rock, under the hands, and the chest leans in only a little: leaning in far, the body turned in
      // the air and the seat stuck out (with none of it, it looked stiff). On an overhang the chest is closer to the rock and the
      // hips a little further off it, so that the knees have room and needn't open.
      const leans = mix(0.3, 1, this.over) * 1.4, hips = mix(0.25, -0.3, this.over);
      const dir = norm(add(mul(way, 0.7), mul(UP, 0.8))), into = mul(b.n, -Math.min(0.25 * A, Math.max(0, rock.dist(b.pelvis) - 0.4 * G)));
      for (let s = 0; s < 0.5 * G; s += 0.01 * G) {
        const at = sub(mul(into, hips), mul(dir, s)), up = sub(b.chest, b.pelvis), chest = add(at, sub(mul(norm(add(up, mul(into, leans))), len(up)), up));
        let most = 0;
        for (let l = 0; l < 2; l++) most = Math.max(most, len(sub(sub(b.limbs[l].end, b.limbs[l].root), chest)));
        if (s > 0 && most > 0.93 * A) break;
        this.hang = at; this.lean = mul(into, leans);
      }
      // Each limb lets go once the body has gone as far as it can follow, and is put down where it reaches its hold
      for (let l = 0; l < 4; l++) {
        const x = a.limbs[l], y = b.limbs[l], hand = isHand(l), last = hand ? 0.42 : 0.48, full = hand ? A : G;
        let t = PUSH;
        for (; t < last; t += 0.002) {
          const d = sub(hand ? this.hands[l] : this.feet[l], this.root(l, t));
          if (len(d) > 0.94 * full || (hand && dot(d, way) < -0.2 * A)) break;
        }
        this.off[l] = t;
        // (the feet when the body is nearly up: with the hips still low, the knees would be squeezed out to the sides)
        for (t = hand ? 0.56 : 0.74; t < (hand ? 0.8 : 0.9); t += 0.01)
          if (hand ? len(sub(y.end, this.root(l, t))) < 0.93 * full : len(sub(y.root, this.root(l, t))) < 0.07 * G) break;
        this.on[l] = t;
      }
      this.off[HL] = Math.min(this.off[HL], PUSH + 0.01); this.off[HR] = Math.min(this.off[HR], PUSH + 0.04);      // the hands let go as the legs start to push, and reach: long by the time the feet leave
      for (const l of [FL, FR]) this.on[l] = Math.max(this.on[l], CATCH + 0.22 * this.over);      // (on an overhang) the feet step on as it swings back in
      // not both at once
      const on = this.on;
      if (Math.abs(on[HL] - on[HR]) < 0.04) on[on[HL] > on[HR] ? HL : HR] += 0.04;
      if (Math.abs(on[FL] - on[FR]) < 0.08) on[on[FL] > on[FR] ? FL : FR] += 0.08;
    }
    ready() { return this.looked >= STEPS; }
    // The crouch: how far the hips go down and in, and where the feet step up to. The hands stay where they are.
    coil() {
      const { a, G, rock } = this;
      this.hands = [a.limbs[HL].end, a.limbs[HR].end]; this.feet = [null, null, a.limbs[FL].end, a.limbs[FR].end]; this.steps = [false, false, false, false];
      this.crouches();
      // the arms as they will really be at the bottom of it, the turn of the back and all: never past straight, or the hands would leave their holds
      for (let tries = 0; tries < 30; tries++) {
        const o = this.at(PUSH); let past = 0;
        for (const l of [HL, HR]) past = Math.max(past, len(sub(this.hands[l], o.limbs[l].root)) - Math.max(Math.min(len(sub(this.hands[l], a.limbs[l].root)), this.A), 0.995 * this.A));
        if (past <= 0 || (this.dip <= 0 && this.tuck <= 0)) break;
        this.dip = Math.max(0, this.dip - Math.max(past, 0.01 * G)); this.tuck = this.tuck > 0.01 * G ? this.tuck * 0.85 : 0; this.kept.clear();
      }
      // the feet step up, one after the other, until the legs are folded to FOLD of their length; never closer under the hips
      // than UNDER (higher, the knees could only go out to the sides). That is counted up along the rock: under an overhang the
      // feet are about level with the hips to begin with, and the rock is nearest above them.
      const along = norm(sub(UP, mul(a.n, dot(UP, a.n))));
      for (const l of [FL, FR]) {
        const fold = mix(FOLD, 0.34, this.oa) * G, x = a.limbs[l], hip = add(x.root, this.sunk(this.dip)), at = (lift) => rock.onto(add(x.end, mul(UP, lift)));
        if (len(sub(x.end, hip)) <= fold) continue;
        let lo = 0, hi = 0.9 * G;
        for (let k = 0; k < 12; k++) { const m = (lo + hi) / 2, p = at(m); if (len(sub(p, hip)) > fold && dot(sub(hip, p), along) > UNDER * G) lo = m; else hi = m; }
        this.feet[l] = at(lo); this.steps[l] = true;
      }
      this.kept.clear();
    }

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
        const st = this.stepped(l, t);
        let end = t <= off[l] ? st.p : t >= on[l] ? y.end : add(q.root, this.carried(l, t));
        o.planted[l] = (t <= off[l] && st.on) || t >= on[l];
        if (!o.planted[l]) {
          const gone = Math.sin((PI * (t - off[l])) / (on[l] - off[l])), keep = 0.12 * full * gone;
          end = this.clear(end, n, keep);
        }
        // never quite straight: the last of the stretch is taken up slowly
        const d = sub(end, q.root), D = len(d), soft = 0.9 * full;
        if (D > soft && !o.planted[l]) end = add(q.root, mul(d, (soft + 0.08 * full * Math.tanh((D - soft) / (0.08 * full))) / D));
        const loose = ramp(off[l], off[l] + 0.12, t), set = ramp(on[l] - 0.16, on[l], t);
        let bent = lerp(sub(x.mid, x.root), sub(y.mid, y.root), k);
        if (hand) {   // elbows at the rock, under the hands: as the hand passes the shoulder, the way they were bent on the rock would flip over
          const side = norm(sub(x.root, a.limbs[l ^ 1].root)), away = ramp(0, 0.2, t) * (1 - ramp(CATCH, 1, t));
          bent = turnedV(norm(sub(end, q.root)), bent, add(add(mul(side, 0.3), mul(UP, -0.5)), mul(n, -0.8)), away);
        }
        if (!hand) {
          // (round the leg: straight from one to the other, a knee could go through the leg's own line and flip over)
          // (and on into the flight, the legs long by then: it takes its time. Not on its holds, at either end: there the
          // knee is where it is)
          const knee = turnedBy(norm(sub(end, q.root)), bent, this.kneeUp(l), ramp(0, PUSH, t) * (1 - ramp(0, 0.6, air(t))), mul(n, -1));
          bent = lerp(norm(bent), knee, ramp(0, 0.5 * PUSH, t) * (1 - set));
          bent = lerp(norm(bent), this.outward(l, n), this.opened(l, t));
        }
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

    // Down for the push, as far as the hands that hold on can follow
    down() { return norm(add(mul(this.way, -0.6), mul(UP, -1))); }
    // crouched, the hips are also a little further off the rock (it sits back on long arms, and the knees have room); on an
    // overhang closer to it instead
    sunk(dip) { return add(mul(this.down(), dip), mul(this.a.n, SIT * dip * (1 - this.oa) - this.tuck)); }
    coiled(t) { return ramp(0, PUSH, t) * (1 - ramp(0, 0.35, air(t))); }      // how far it is crouched for the push
    crouches() {
      // from an overhang it pulls the hips in to the rock: hanging that far off it, no foot could come up under them
      this.oa = ramp(95, 115, Math.acos(clamp(this.a.n[1], -1, 1)) / RAD);
      this.tuck = this.oa * clamp(this.rock.dist(this.a.pelvis) - 0.4 * this.G, 0, 0.4 * this.G);
      for (let l = 0; l < 2; l++) {
        const d = sub(this.hands[l], this.a.limbs[l].root), most = Math.max(Math.min(len(d), this.A), 0.995 * this.A);
        while (this.dip > 0 && len(sub(d, this.sunk(this.dip))) > most) this.dip = Math.max(0, this.dip - 0.005 * this.G);
      }
      // nor further than the legs fold
      for (let l = 2; l < 4; l++) {
        const d = sub(this.a.limbs[l].end, this.a.limbs[l].root), least = Math.min(len(d), 0.36 * this.G);
        while (this.dip > 0.1 * this.G && len(sub(d, this.sunk(this.dip))) < least) this.dip = Math.max(0, this.dip - 0.005 * this.G);
      }
    }
    // where a hand or foot is before it lets go: a foot on its way up to where it pushes off from, during the crouch
    stepped(l, t) {
      const from = this.a.limbs[l].end;
      if (isHand(l)) return { p: this.hands[l], on: true };
      const s = clamp((t / PUSH - (l === FL ? 0.04 : 0.5)) / 0.46, 0, 1);
      if (!this.steps[l] || s <= 0) return { p: from, on: true };
      if (s >= 1) return { p: this.feet[l], on: true };
      return { p: add(lerp(from, this.feet[l], ease(s)), mul(this.a.limbs[l].n, 0.12 * this.G * Math.sin(PI * s))), on: false };
    }
    // crouched, the knees are before the body, up between the arms: not out to the sides
    kneeUp(l) { return add(add(mul(this.a.n, -1), mul(UP, 0.7)), mul(norm(sub(this.a.limbs[l].root, this.a.limbs[l ^ 1].root)), 0.3)); }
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
    // That place, moved `out` until it is `keep` from the rock. Out the way the body faces, not the nearest way: deep inside
    // a corner that sticks out, the nearest way would jump from one face to the other.
    clear(p, out, keep) {
      const { G, rock } = this;
      if (rock.dist(p) >= keep) return p;
      let lo = 0, hi = 0.15 * G;
      for (; hi < 4 * G && rock.dist(add(p, mul(out, hi))) < keep; hi += 0.15 * G) lo = hi;
      for (let k = 0; k < 10; k++) { const m = (lo + hi) / 2; if (rock.dist(add(p, mul(out, m))) < keep) lo = m; else hi = m; }
      return add(p, mul(out, hi));
    }
    fly(t) {
      const { a, b, G, rock } = this;
      // off quickly, slower towards the catch
      const u = air(t), go = ease(1 - Math.pow(1 - u, 1.15));
      let p = lerp(a.pelvis, add(b.pelvis, mul(this.hang, 1 - risen(t))), go);
      const crouch = this.coiled(t), sag = Math.sin(PI * clamp((t - CATCH + 0.06) / 0.2, 0, 1));
      p = add(p, mul(this.sunk(this.dip), crouch));
      p = add(p, mul(UP, -mix(0.025, 0.06, this.over) * G * sag * sag));
      p = add(p, this.swung(t));
      // round a corner that sticks out, the straight way goes through the rock
      return this.clear(p, norm(lerp(a.n, b.n, go)), Math.min(0.35 * G, 0.9 * Math.min(rock.dist(a.pelvis), rock.dist(add(b.pelvis, this.hang)))));
    }
    // Caught on an overhang, what is left of the jump swings the body out from the rock under the hands, and back in:
    // the feet come on as it swings in
    swung(t) {
      if (!(this.over > 0)) return [0, 0, 0];
      const c0 = CATCH - 0.03, x = clamp((t - c0) / (1 - c0), 0, 1), n = this.b.n;
      const f = Math.sin(2 * PI * x) * Math.sin(PI * x) * (1 - 0.45 * x);
      return mul(norm([n[0], 0.25, n[2]]), SWING * this.G * this.over * f);
    }
    chest(t) {
      const { a, b, way } = this, x = sub(a.chest, a.pelvis), y = sub(b.chest, b.pelvis);
      const k = turnedT(t), u = air(t), l = mix(len(x), len(y), k);
      return add(this.pelvis(t), mul(norm(add(add(lerp(x, y, k), mul(this.lean, ramp(0.3, 1, u) * (1 - risen(t)))), add(mul(way, 0.25 * l * Math.sin(PI * u)), add(mul(this.swung(t), -1), mul(a.n, this.tuck * this.coiled(t)))))), l));      // the chest leads; crouched on an overhang the hips come in under it, and it stays
    }
    root(l, t) {
      const { a, b } = this, x = a.limbs[l], y = b.limbs[l], k = turnedT(t);
      return isHand(l) ? add(this.chest(t), lerp(sub(x.root, a.chest), sub(y.root, b.chest), k)) : add(this.pelvis(t), lerp(sub(x.root, a.pelvis), sub(y.root, b.pelvis), k));
    }
    // a hand or foot between its holds, from its shoulder or hip: one arc, leaving and arriving at the speed the rock goes by
    carried(l, t) {
      const { a, b, A, G, way } = this, t0 = this.off[l], t1 = this.on[l], T = t1 - t0, w = (t - t0) / T, e = 0.005;
      const p0 = sub(isHand(l) ? this.hands[l] : this.feet[l], this.root(l, t0)), p3 = sub(b.limbs[l].end, this.root(l, t1));
      const v0 = mul(sub(this.root(l, t0 - e), this.root(l, t0 + e)), 0.5 / e), v1 = mul(sub(this.root(l, t1 - e), this.root(l, t1 + e)), 0.5 / e), n = norm(add(a.n, b.n));
      const side = norm(sub(a.limbs[l].root, a.limbs[l ^ 1].root));
      let c, d, wc, wd;
      if (isHand(l)) {      // reaching
        c = add(mul(norm(add(UP, way)), 0.5 * A), add(mul(n, -0.35 * A), mul(side, 0.12 * A))); wc = 0.16;      // up past the face, and long as the feet leave
        d = mul(norm(add(add(UP, mul(way, 0.6)), add(mul(n, -0.15), mul(side, 0.15)))), 0.92 * A); wd = clamp((Math.max(this.off[FL], this.off[FR]) + 0.02 - t0) / T, 0.26, 0.6);
      } else {              // trailing behind, long, then drawn up
        c = mul(norm(add(add(mul(way, -0.6), mul(UP, -0.7)), mul(side, 0.08))), 0.88 * G); wc = 0.34;
        d = add(sub(b.limbs[l].end, b.limbs[l].root), add(mul(n, 0.1 * G), mul(UP, -0.05 * G))); wd = 0.72;     // as it will stand, off the rock
      }
      if (!isHand(l) && this.over > 0) {      // landing on an overhang, the legs swing on out under the hands, long; then they step on
        const swung = mul(norm(add(add(mul(UP, -1), mul(way, 0.1)), add(mul(n, 0.55), mul(side, 0.05)))), 0.92 * G);      // the legs swing further than the hips
        // (until the hands are on, they trail in the line of the jump: it doesn't turn before there is something to turn about)
        const caught = Math.min(this.on[HL], this.on[HR]), trail = mul(norm(add(mul(way, -1), mul(UP, -0.25))), 0.9 * G);
        c = lerp(c, trail, this.over); wc = mix(wc, clamp((caught - t0) / T, 0.3, 0.6), this.over);
        d = lerp(d, swung, this.over); wd = mix(wd, clamp((CATCH + 0.14 - t0) / T, wc + 0.15, 0.88), this.over);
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
  // LeapHeight 2.6 leg lengths straight up, both times LeapFar 1.3; LeapTime 0.9 s (times the root of LeapFar, like a real
  // jump's), LeapCoil 0.2 s more for the crouch, LeapHang 0.6 s more hanging and swinging on an overhang
  const JUMP = { side: 5.2 * 0.35, up: 2.6, far: 1.3, time: 0.9, coilTime: 0.2, hang: 0.6 };
  // Leap::clock: the jump's own t (0..1), s seconds after it began. time: all of it without the two below; coil: more for the
  // crouch (on an overhang more still, for the feet to step up in; the hips stand still at the bottom of it, so no jump in
  // speed); hang: more from the catch to the end, landing on an overhang (time slows down over a tenth of a second, and stays slow)
  function clock(s, time, coil, hang, over) {
    const push = PUSH * time; coil *= 1 + 0.75 * over; hang *= over;
    if (s < push + coil) return (s * push) / (push + coil) / time;
    s -= coil;
    const a = 0.61 * time, R = time - a, x = s - a, v = R / (R + hang), b = 0.1;
    if (hang <= 0 || x <= 0) return Math.min(1, s / time);
    return Math.min(1, (a + (x < b ? x - ((1 - v) * x * x) / (2 * b) : b - ((1 - v) * b) / 2 + v * (x - b))) / time);
  }
  const hung = (s, over = 1) => clock(s, JUMP.time * Math.sqrt(JUMP.far), JUMP.coilTime, JUMP.hang, over);
  // A jump for climber c with the stick at [right, fwd] (hold_leap), worked out whole. null: nowhere to go.
  // Returns { next: the climber where it lands, leap, t: 0 }; show leap.at(hung(s, leap.over)), s seconds after it began, until that is 1; then go on with next.
  function start(c, stick) {
    if (c.top || c.done) return null;
    const up = Math.max(stick[1], 0.6), size = Math.hypot(up, stick[0]);
    const far = leapFar(stick[0], up, JUMP.side * JUMP.far * c.G, JUMP.up * JUMP.far * c.G), from = bodyOf(c);
    const path = c.wall.walk(c.wall.onto(from.carrier), c.dirW([stick[0] / size, up / size, 0]), far);
    let good = 0, tops = false;
    for (let i = 1; i < path.length; i++) {
      const q = path[i], slope = Math.acos(clamp(q.n[1], -1, 1)) / RAD;
      if (q.n[1] > 0.7 || slope > c.P.steepest - 4) { tops = q.n[1] > 0.7; break; }      // ground to walk on, or too steep to hold
      good = i;
    }
    if (good * 4 < 0.35 * c.A) return null;
    const next = new Climber(c.rig, c.P), way = sub(path[good].p, path[0].p), st = { step: 0 };
    if (tops) {
      // (from below where it is now, if it is nearer the top than that)
      const back = Math.round((CLIMB_IN * c.G) / 4) - good;
      let low = path[Math.max(0, -back)].p;
      if (back > 0) for (const q of c.wall.walk(path[0].p, c.dirW([0, -1, 0]), back * 4).slice(1)) { if (q.n[1] > 0.7) break; low = q.p; }
      next.reset(low);
      let going;
      while ((going = climbIn(next, st, path[good + 1].p)) > 0);
      tops = going === 0;
    }
    if (!tops) {
      next.reset(path[good].p); st.step = 0;
      while (settleIn(next, st));
    }
    const leap = new Leap(from, bodyOf(next), way, c.rig, c.wall);
    while (leap.more());
    return { next, leap, t: 0, s: 0, wall: c.wall.key, steps: st.step };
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
  globalThis.Jump = { start, poseOf, bodyOf, Leap, leapFar, settleIn, climbIn, JUMP, hung, clock };
})();
