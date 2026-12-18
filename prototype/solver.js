// Hold-based climbing: the logic only, no drawing, so it can be ported to native/dllmain.cpp almost line for line.
//
// The rule everything follows from: a planted hand or foot does not move. Input never moves the limbs or the body
// directly. It only decides where the next free limb goes; the body's pose is then worked out from the holds.
//
// Space: centimetres. World points are [x, height, toward the viewer]. The body has its own frame on the wall: side (the
// climber's right), u (up the wall), n (out of it), and the pose is worked out in it. The frame turns with the rock, so
// everything that belongs to the rock (holds) is kept in world space and brought into the frame every step.
// The only question asked of the rock is wall.at(p): how far is p from it, and which way is out. In the mod that is a
// short sphere sweep.
// Slope is in degrees from level ground: 50 = about the steepest the game lets you walk, 90 = vertical, more = overhang.
(function () {
  'use strict';

  // ---------------------------------------------------------------- settings. Lengths are shares of a limb, never cm.
  const SETTINGS = [
    // key, label, default, min, max, group, what it does
    ['slope', 'Slope', 90, 35, 155, 'Slope', 'Degrees. 50 = about the steepest walkable ground, 90 = vertical, more = overhang'],
    ['course', 'Scene', 0, 0, 5, 'Slope', '0 = one slope, 1 = changing slopes, 2 = corners, 3 = ledges and the top, 4 and 5 = stonework recorded in the game: its top, and two courses jutting out'],
    ['adapt', 'Posture follows slope', 1, 0, 1.5, 'Slope', '0 = the same posture on every slope'],
    ['steepest', 'Steepest climbable', 140, 95, 155, 'Slope', 'Degrees. Beyond this the climber can hold on and climb down, but not go further'],
    ['speed', 'Speed', 1, 0.3, 2, 'Rhythm', 'Leg lengths climbed per second'],
    ['stride', 'Stride', 2, 0.5, 2.4, 'Rhythm', 'How far each limb moves per step, in arm lengths. Longer = fewer, bigger moves. Edges and corners keep it to 1.4'],
    ['handDelay', 'Hand follows foot', 0.1, 0, 0.6, 'Rhythm', 'How long after the foot lifts the hand goes. 0 = together'],
    ['airTime', 'Reach duration', 0.68, 0.35, 0.95, 'Rhythm', 'Share of a step the limb is in the air. Lower = snappier, with a pause on the hold'],
    ['surge', 'Surge', 1, 0, 1, 'Body', '0 = glides at constant speed, 1 = only rises when a limb pushes or pulls'],
    ['weight', 'Weight shift', 0.55, 0, 1.2, 'Body', 'Hips move over the foot that carries the weight'],
    ['lean', 'Lean', 0.8, 0, 1.3, 'Body', 'Torso lines up from the feet to the hands'],
    ['twist', 'Chest turn', 0.8, 0, 1.4, 'Body', 'Shoulder rises and turns in with the reaching hand'],
    ['hipTurn', 'Hip turn', 0.6, 0, 1.4, 'Body', 'Hips tilt and open with the higher foot'],
    ['follow', 'Firmness', 10, 4, 22, 'Body', 'How tightly the body follows. Low = heavy and loose, high = stiff'],
    ['hipsOut', 'Hips from wall', 0.55, 0.16, 0.75, 'Posture', 'In leg lengths'],
    ['chestOut', 'Chest from wall', 0.78, 0.2, 0.9, 'Posture', 'In arm lengths'],
    ['handHeight', 'Hand height', 0.5, 0.1, 0.85, 'Posture', 'Resting height of the hands above the shoulders, in arm lengths'],
    ['footDrop', 'Leg length used', 0.64, 0.4, 0.85, 'Posture', 'Resting depth of the feet below the hips, in leg lengths'],
    ['footWidth', 'Feet apart', 1.4, 0.8, 3.2, 'Posture', 'In hip widths'],
    ['kneeSplay', 'Knees out', 12, 0, 85, 'Posture', 'Degrees. They open further by themselves when the rock is in the way'],
    ['elbowOut', 'Elbows out', 20, 0, 85, 'Posture', 'Degrees. 0 = elbows hang straight down'],
    ['minStep', 'Smallest step', 0.45, 0, 0.8, 'Limbs', 'In arm lengths. A limb waits for the body to pull up rather than take a smaller step than this'],
    ['lift', 'Lift off rock', 0.15, 0.02, 0.35, 'Limbs', 'How far a moving hand or foot comes away from the rock'],
    ['armStretch', 'Arm stretch', 0.35, 0, 0.45, 'Limbs', 'How much further the hands reach when climbing up, in arm lengths. 0 = the arms stay well bent'],
    ['legStretch', 'Leg stretch', 0.93, 0.8, 0.96, 'Limbs', 'How straight a leg gets at the end of its push when climbing up, 1 = straight'],
    ['holds', 'Grip points', 0, 0, 1, 'Wall', '0 = grab anywhere, 1 = only generated grip points'],
    ['spacing', 'Grip spacing', 24, 12, 45, 'Wall', 'cm between generated grip points'],
    ['bumps', 'Bumpiness', 7, 0, 18, 'Wall', 'cm'],
  ];
  const defaults = () => Object.fromEntries(SETTINGS.map((s) => [s[0], s[2]]));

  // ---------------------------------------------------------------- math
  const add = (a, b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2]];
  const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
  const mul = (a, s) => [a[0] * s, a[1] * s, a[2] * s];
  const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
  const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
  const len = (a) => Math.sqrt(dot(a, a));
  const norm = (a) => { const l = len(a); return l > 1e-6 ? mul(a, 1 / l) : [0, 0, 0]; };
  const clamp = (x, a, b) => Math.min(b, Math.max(a, x));
  const mix = (a, b, t) => a + (b - a) * t;
  const ease = (t) => { t = clamp(t, 0, 1); return t * t * t * (10 + t * (6 * t - 15)); };   // minimum jerk
  const ramp = (a, b, x) => { const t = clamp((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); };
  const decay = (rate, dt) => 1 - Math.exp(-rate * dt);

  // A value that chases a target with a little weight to it
  class Spring {
    constructor(x = 0) { this.x = x; this.v = 0; }
    to(target, w, dt, z = 0.85) {
      this.v += (w * w * (target - this.x) - 2 * z * w * this.v) * dt;
      this.x += this.v * dt;
      return this.x;
    }
  }

  // ---------------------------------------------------------------- the wall
  // A line in two dimensions, stretched along the third: seen from the side (height, toward viewer) for slopes, ledges
  // and the top, seen from above (x, toward viewer) for corners. Rock is behind it, edges are slightly rounded, and
  // there are bumps on top.
  const RAD = Math.PI / 180, UP = [0, 1, 0], EDGE = 5;
  const COURSE = [[350, 90], [300, 70], [350, 55], [350, 45], [300, 75], [300, 95], [350, 110], [400, 125], [200, 100]];   // cm, degrees
  const LOOP = COURSE.reduce((a, c) => a + c[0], 0), BEND = 130;
  const courseAngle = (s) => {
    s = ((s % LOOP) + LOOP) % LOOP;
    for (let i = 0; i < COURSE.length; i++) {
      if (s < COURSE[i][0]) { const next = COURSE[(i + 1) % COURSE.length][1], left = COURSE[i][0] - s; return mix(COURSE[i][1], next, ramp(BEND, 0, left)); }
      s -= COURSE[i][0];
    }
    return COURSE[0][1];
  };
  // turtle line: [length, direction in degrees] from a start; direction 0 = along the first axis, + = toward the viewer
  const turtle = (from, legs) => { const out = [from]; for (const [l, a] of legs) { const p = out[out.length - 1]; out.push([p[0] + l * Math.cos(a * RAD), p[1] + l * Math.sin(a * RAD)]); } return out; };
  const FAR = 6000;
  const keyOf = (P) => { const scene = Math.round(P.course); return scene ? scene : 'slope ' + P.slope; };
  const LINES = {
    0: (P) => { const t = P.slope * RAD, u = [Math.sin(t), -Math.cos(t)]; return [[-FAR * u[0], -FAR * u[1]], [FAR * u[0], FAR * u[1]]]; },
    1: () => {
      const legs = []; let back = [0, 0];
      for (let s = -2 * LOOP; s < 4 * LOOP; s += 10) { const a = courseAngle(s + 5), prev = legs[legs.length - 1]; if (prev && Math.abs(prev[1] - (a - 90)) < 1e-9) prev[0] += 10; else legs.push([10, a - 90]); if (s < 0) back = [back[0] + 10 * Math.sin(a * RAD), back[1] - 10 * Math.cos(a * RAD)]; }
      return turtle([-back[0], -back[1]], legs);
    },
    // from above, going right: an outside corner, inside, a shallow inside, a sharp outside. Left: shallow outside, inside, outside
    2: () => {
      const right = turtle([0, 0], [[230, 0], [260, -90], [260, 0], [240, 50], [260, -60], [260, 10], [FAR, 0]]);
      const left = turtle([0, 0], [[230, 180], [240, 180 + 55], [220, 180 - 35], [260, 180 + 60], [FAR, 180]]);
      return left.slice(1).reverse().concat(right);
    },
    // from the side, going up: a jutting ledge, a step back, a narrow ledge, a ramp, then over the top onto level ground
    3: () => turtle([-FAR, 0], [[FAR + 330, 0], [30, 90], [28, 0], [48, -90], [300, 0], [40, -90], [260, 0], [16, 90], [14, 0], [16, -90], [220, -15], [160, 8], [FAR, -90]]),
    // recorded in the game (rock_profile.txt), a tower's stonework. Its top: a 60 degree slope, an upright coping with a groove, a level top with a step
    4: () => { const a = -30, u = [Math.cos(a * RAD), Math.sin(a * RAD)]; return turtle([-FAR * u[0], -FAR * u[1]], [[FAR + 300, a], [45, 0], [13, -90], [20, 0], [16, 90], [30, -3], [8, -45], [80, -90], [22, 0], [55, -90], [FAR, -90]]); },
    // and its foot: an upright wall, a course jutting 47 cm out, a groove, a second course, a ledge 95 deep, then the 60 degree slope
    5: () => turtle([-FAR, 0], [[FAR + 300, 0], [47, 90], [43, 0], [30, -90], [34, 0], [30, 90], [50, 0], [95, -90], [500, -30], [FAR, -90]]),
  };
  const curves = {};
  function makeCurve(key, pts) {
    if (curves[key]) return curves[key];
    const seg = [], arc = [0];
    for (let i = 0; i + 1 < pts.length; i++) {
      const d = [pts[i + 1][0] - pts[i][0], pts[i + 1][1] - pts[i][1]], l = Math.hypot(d[0], d[1]);
      seg.push({ a: pts[i], d: [d[0] / l, d[1] / l], n: [-d[1] / l, d[0] / l], l }); arc.push(arc[i] + l);
    }
    const distTo = (g, x, y) => { const t = clamp((x - g.a[0]) * g.d[0] + (y - g.a[1]) * g.d[1], 0, g.l); return Math.hypot(x - g.a[0] - t * g.d[0], y - g.a[1] - t * g.d[1]); };
    const CELL = 60, cells = new Map();
    const near = (x, y) => {                                                           // the segments that can be nearest anywhere in this cell
      if (seg.length === 1) return [0];
      const i = Math.floor(x / CELL), j = Math.floor(y / CELL), k = i * 100003 + j;
      let c = cells.get(k);
      if (!c) { const m = [(i + 0.5) * CELL, (j + 0.5) * CELL], D = seg.map((g) => distTo(g, m[0], m[1])), lim = Math.min(...D) + CELL * 1.42; c = []; D.forEach((d, n) => d <= lim && c.push(n)); cells.set(k, c); }
      return c;
    };
    // signed distance, the way out, and the place along the line
    const at = (x, y) => {
      let best = 1e9, bi = 0, bt = 0;
      for (const i of near(x, y)) { const g = seg[i], t = clamp((x - g.a[0]) * g.d[0] + (y - g.a[1]) * g.d[1], 0, g.l), d = Math.hypot(x - g.a[0] - t * g.d[0], y - g.a[1] - t * g.d[1]); if (d < best - 1e-9) { best = d; bi = i; bt = t; } }
      const g = seg[bi], e = [x - g.a[0] - bt * g.d[0], y - g.a[1] - bt * g.d[1]];
      let n = g.n;
      if (bt <= 0 && bi > 0) n = [n[0] + seg[bi - 1].n[0], n[1] + seg[bi - 1].n[1]];
      else if (bt >= g.l && bi + 1 < seg.length) n = [n[0] + seg[bi + 1].n[0], n[1] + seg[bi + 1].n[1]];
      const sign = e[0] * n[0] + e[1] * n[1] >= 0 ? 1 : -1;
      return { d: best * sign, n: best > 1e-4 ? [(e[0] / best) * sign, (e[1] / best) * sign] : g.n, s: arc[bi] + bt };
    };
    const point = (s) => { let i = 0; while (i + 1 < seg.length && s > arc[i + 1]) i++; const t = s - arc[i]; return [seg[i].a[0] + t * seg[i].d[0], seg[i].a[1] + t * seg[i].d[1]]; };
    return (curves[key] = { at, point, arc });
  }
  function makeWall(P) {
    const scene = Math.round(P.course), key = keyOf(P), above = scene === 2;
    if (!scene) delete curves[key];
    const line = makeCurve(key, LINES[scene](P));
    const bump = (p) => P.bumps * (0.5 * Math.sin(p[0] * 0.021 + 1.3 * Math.sin(p[1] * 0.011) + p[2] * 0.017) + 0.35 * Math.sin(p[1] * 0.033 + p[0] * 0.014 + p[2] * 0.023 + 2)
      + 0.2 * Math.sin(p[0] * 0.071 - p[1] * 0.047 + p[2] * 0.06) + 0.12 * Math.sin(p[1] * 0.11 + 1.7 * Math.sin(p[0] * 0.06) + p[2] * 0.09));
    // how far p is from the rock, and the way out
    const at = (p) => { const c = line.at(above ? p[0] : p[1], p[2]); return { d: c.d - EDGE - bump(p), n: above ? [c.n[0], 0, c.n[1]] : [0, c.n[0], c.n[1]], s: c.s }; };
    const dist = (p) => line.at(above ? p[0] : p[1], p[2]).d - EDGE - bump(p);
    const onto = (p) => { for (let i = 0; i < 4; i++) { const c = at(p); p = sub(p, mul(c.n, c.d)); if (Math.abs(c.d) < 0.01) break; } return p; };
    // Walk along the rock from p (on it) in direction t, around whatever edges are there. Returns a point every few cm.
    const STEP = 4;
    const walk = (p, t, length) => {
      let n = at(p).n; t = norm(sub(t, mul(n, dot(t, n))));
      const path = [{ p, n }];
      for (let gone = 0; gone < length - 0.01;) {
        const h = Math.min(STEP, length - gone); gone += h;
        const q = onto(add(p, mul(t, h)));
        if (len(sub(q, p)) < 0.35 * h) {
          let into = onto(add(p, add(mul(n, 1.5 * h), mul(t, 0.6 * h)))), b = at(into).n, way = 1;
          if (dot(b, t) > -0.1) {   // no wall in the way: it's a sharp edge the rock turns away at (the lip of a ledge). On around it, not back
            const over = onto(add(p, sub(mul(t, 1.5 * h), mul(n, 0.6 * h)))), c = at(over).n;
            if (len(sub(over, p)) > 0.35 * h && dot(c, t) > 0.1) { into = over; b = c; way = -1; }
          }
          p = into; t = norm(mul(sub(n, mul(b, dot(n, b))), way)); n = b; path.push({ p, n }); continue;
        }   // the angle where a floor meets a wall: on up the wall
        p = q;
        const m = at(p).n, ax = cross(n, m), k = len(ax), c = dot(n, m);
        if (k > 1e-6) { const a = mul(ax, 1 / k); t = add(add(mul(t, c), mul(cross(a, t), k)), mul(a, dot(a, t) * (1 - c))); }   // turn with the rock
        n = m; t = norm(sub(t, mul(n, dot(t, n))));
        path.push({ p, n });
      }
      return path;
    };
    const hash = (i, j, k, l) => { const s = Math.sin(i * 127.1 + j * 311.7 + k * 74.7 + l * 19.3) * 43758.5453; return s - Math.floor(s); };
    // Grip points are made from the position alone: the same wall always has the same points, nothing is stored.
    const gripsNear = (w, r) => {
      const c = P.spacing, out = [], lo = w.map((v) => Math.floor((v - r) / c)), hi = w.map((v) => Math.floor((v + r) / c));
      for (let i = lo[0]; i <= hi[0]; i++) for (let j = lo[1]; j <= hi[1]; j++) for (let k = lo[2]; k <= hi[2]; k++) {
        const mid = [(i + 0.5) * c, (j + 0.5) * c, (k + 0.5) * c];
        if (Math.abs(dist(mid)) > c) continue;
        const q = onto([(i + 0.1 + 0.8 * hash(i, j, k, 1)) * c, (j + 0.1 + 0.8 * hash(i, j, k, 2)) * c, (k + 0.1 + 0.8 * hash(i, j, k, 3)) * c]);
        if (Math.floor(q[0] / c) === i && Math.floor(q[1] / c) === j && Math.floor(q[2] / c) === k && len(sub(q, w)) <= r) out.push(q);
      }
      return out;
    };
    // for drawing: the rock at s along the line, v across it
    const surf = (s, v) => { const a = line.point(s); return onto(above ? [a[0], v, a[1]] : [v, a[0], a[1]]); };
    return { key, scene, above, at, dist, onto, walk, gripsNear, surf, start: onto([0, 0, 0]) };
  }

  // Two bones from a to b (lengths la, lb), bending toward pole. Returns the middle joint and the reached end.
  function twoBone(a, b, la, lb, pole) {
    let d = sub(b, a), D = len(d);
    const dir = D > 1e-5 ? mul(d, 1 / D) : [0, -1, 0];
    D = clamp(D, Math.abs(la - lb) + 0.1, la + lb - 0.01);
    const x = (la * la - lb * lb + D * D) / (2 * D), h = Math.sqrt(Math.max(0, la * la - x * x));
    let p = sub(pole, mul(dir, dot(pole, dir)));
    p = len(p) > 1e-4 ? norm(p) : [0, 0, 1];
    return { mid: add(a, add(mul(dir, x), mul(p, h))), end: add(a, mul(dir, D)) };
  }

  const HL = 0, HR = 1, FL = 2, FR = 3;
  const isHand = (l) => l < 2, sideOf = (l) => (l % 2 ? 1 : -1);

  class Climber {
    constructor(rig, P) { this.P = P; this.wall = makeWall(P); this.setRig(rig); }

    dirW(v) { const F = this.F; return [0, 1, 2].map((i) => v[0] * F.side[i] + v[1] * F.u[i] + v[2] * F.n[i]); }
    dirL(v) { const F = this.F; return [dot(v, F.side), dot(v, F.u), dot(v, F.n)]; }
    toWorld(p) { return add(this.F.o, this.dirW(p)); }
    toLocal(w) { return this.dirL(sub(w, this.F.o)); }
    clear(p) { return this.wall.dist(this.toWorld(p)); }                               // how far a point of the body is from the rock
    slopeNow() { return Math.acos(clamp(this.F.n[1], -1, 1)) / RAD; }

    setRig(r) {
      this.rig = r;
      this.A = r.upper + r.fore; this.G = r.thigh + r.shin;
      this.reset(this.F && !this.done ? this.F.o : this.wall.start);
    }

    reset(o) {
      o = this.wall.onto(o);
      const n = this.wall.at(o).n, u = norm(sub(UP, mul(n, n[1])));
      this.ride = 0.5 * this.G;
      this.F = { o, n, u, side: cross(u, n) };
      this.B = this.posture(); this.pace = this.B.speed;
      this.Q = [0, 0];              // where the body belongs (the hips' place), from the frame's origin; the mod's capsule
      this.moved = [0, 0]; this.done = 0; this.top = null;
      this.gain = [0, 0, 0, 0]; this.short = [0, 0, 0, 0]; this.rest = 0; this.still = 0; this.ahead = [false, false, false, false];
      this.pull = 0; this.leadDir = [0, 1];
      this.lead = [0, 0];           // how far the body has pulled past its usual place, to get at the next hold
      this.vel = [0, 0];
      this.limbs = [0, 1, 2, 3].map((l) => {
        const h = this.home(l), hold = this.holdAt(l, this.path([h[0], h[1] + this.restOffset(l)]).pop());
        return { id: l, hold, pos: hold, off: hold.off, tip: hold.tip, eff: hold.slice(), effW: hold.w, swing: null, load: 1, pole: null, out: 0, splay: 0.6 };
      });
      this.pair = null; this.clock = 0; this.last = [-1, -1]; this.idle = 0; this.time = 0; this.Qh = null;
      this.s = {};
      for (const k of ['px', 'cx', 'lean', 'chestRoll', 'chestYaw', 'hipRoll', 'hipYaw', 'pz', 'cz', 'lookX', 'lookY']) this.s[k] = new Spring();
      this.s.pz.x = this.B.hipsOut * this.G; this.s.cz.x = this.B.chestOut * this.A;
      this.fix = [0, 0, 0]; this.strain = 0;
      this.pose = this.solvePose(1 / 120);
    }

    // ---- how the slope changes the posture.
    // Ramps: hands lower and lighter, body over its feet, quicker. Overhangs: hips hang out, arms pull the chest in,
    // feet high and wide, slower, and one limb at a time so that three always hold.
    posture() {
      const P = this.P, t = this.slopeNow(), low = P.adapt * ramp(78, 48, t), over = P.adapt * ramp(95, 130, t);
      return {
        low, over,
        hipsOut: P.hipsOut + 0.07 * over - 0.07 * low, chestOut: P.chestOut - 0.14 * over + 0.11 * low,
        handHeight: P.handHeight + 0.1 * over - 0.3 * low, footDrop: P.footDrop - 0.05 * over - 0.07 * low,
        footWidth: P.footWidth * (1 + 0.25 * over), sag: 0.08 * over,
        speed: 1 - 0.4 * Math.min(1, over) + 0.25 * low,
        airTime: mix(P.airTime, Math.min(P.airTime, 0.48), Math.min(1, over)), handDelay: mix(P.handDelay, 0.5, Math.min(1, over)),
        grip: 1 - ramp(P.steepest, P.steepest + 1, t),      // (not a long fade: that was a crawl at an eighth of the speed, at the full cost in stamina)
      };
    }

    // ---- move the frame with the body, turn it with the rock, and bring the holds into it
    follow(dt) {
      const A = this.A, G = this.G, T = this.rig.torso, F = this.F, S = this.s, L = this.limbs;
      if (this.wall.key !== keyOf(this.P)) {
        const was = this.wall; this.wall = makeWall(this.P);
        if (was.scene || this.wall.scene) return this.reset(this.wall.start);
        const by = parseFloat(this.wall.key.slice(6)) - parseFloat(was.key.slice(6));
        if (Math.abs(by) > 12) return this.reset(this.wall.onto(this.tilted(this.F.o, by * RAD)));      // a slope button: a new start, where it was (tipped that far at once, the body would be inside the rock)
        this.tiltWorld(by * RAD);       // the slope was dragged: tip everything over with it
      }
      // the frame is carried by a point at hip distance from the rock (the mod's capsule), so it glides past ledges and
      // corners instead of catching in them; the frame's origin is straight in from it
      if (this.top) {
        const k = decay(7, dt), n = norm(add(mul(F.n, 1 - k), mul(this.top.fwd, -k))), u = norm(sub(add(mul(F.u, 1 - k), mul(UP, k)), mul(n, dot(add(mul(F.u, 1 - k), mul(UP, k)), n))));
        this.F = { o: sub(this.top.pelvis || this.top.from, mul(n, this.ride)), n, u, side: cross(u, n) };
        const on = (h) => { const p = this.toLocal(h.w); h[0] = p[0]; h[1] = p[1]; h[2] = p[2]; };
        for (const m of L) { on(m.hold); if (m.swing) on(m.swing.goal); }
        this.Q = [0, 0]; return;
      }
      const R = this.ride; let mid = this.toWorld([this.Q[0], this.Q[1], R]);
      this.moved = add([...this.moved, 0], [this.Q[0], this.Q[1], 0]).slice(0, 2); this.Q = [0, 0];
      const c = this.wall.at(mid), back = mul(c.n, (R - c.d) * decay(12, dt)), out = dot(back, F.n);
      mid = add(mid, back); S.pz.x -= out; S.cz.x -= out;
      // which way is out, averaged over the length and width of the body. A floor or a roof hardly counts as long as
      // there is wall: on a ledge the climber stands up and faces the rock instead of lying down on it
      let n = [0, 0, 0];
      for (const y of [-0.5 * G, -0.1 * G, 0.6 * T, T + 0.25 * A]) for (const x of [-0.35 * G, 0.35 * G]) { const q = this.wall.at(this.toWorld([x, y, 0.5 * G])).n; n = add(n, mul(q, 1 - 0.88 * ramp(0.72, 0.9, q[1]) - 0.6 * ramp(0.75, 0.95, -q[1]))); }
      n = norm(add(mul(F.n, 1 - decay(5, dt)), mul(norm(n), decay(5, dt))));
      let u = norm(sub(F.u, mul(n, dot(F.u, n))));
      const level = sub(UP, mul(n, n[1])), k = decay(6, dt) * dot(level, level);        // keep the head up, unless the ground is level
      u = norm(add(mul(u, 1 - k), mul(norm(level), k))); u = norm(sub(u, mul(n, dot(u, n))));
      this.F = { o: sub(mid, mul(n, R)), n, u, side: cross(u, n) };
      const onto = (h) => { const p = this.toLocal(h.w); h[0] = p[0]; h[1] = p[1]; h[2] = p[2]; };
      for (const m of L) { onto(m.hold); if (m.swing) onto(m.swing.goal); m.eff = this.toLocal(m.effW); }
      this.Qh = this.drawn();
    }
    tilted(v, a) { const c = Math.cos(a), k = Math.sin(a); return [v[0], v[1] * c + v[2] * k, v[2] * c - v[1] * k]; }
    tiltWorld(a) {
      const c = Math.cos(a), k = Math.sin(a), r = (v) => [v[0], v[1] * c + v[2] * k, v[2] * c - v[1] * k], F = this.F;
      this.F = { o: r(F.o), n: r(F.n), u: r(F.u), side: r(F.side) };
      const h = (q) => { q.w = this.wall.onto(r(q.w)); q.n = r(q.n); q.off = r(q.off); q.tip = r(q.tip); };
      for (const m of this.limbs) { h(m.hold); m.effW = r(m.effW); if (m.swing) { h(m.swing.from); h(m.swing.goal); m.swing.to = r(m.swing.to); } }
    }
    // where the limbs draw the body to
    drawn() { const q = [0, 0]; for (const m of this.limbs) { const h = this.home(m.id); q[0] += (m.eff[0] - h[0]) / 4; q[1] += (m.eff[1] - h[1] - (isHand(m.id) ? this.high || 0 : 0)) / 4; } return q; }

    // ---- where things belong, relative to the body
    home(l) {
      const r = this.rig, P = this.B, s = sideOf(l);
      return isHand(l) ? [s * r.shoulder * 1.15, r.torso + P.handHeight * this.A] : [s * r.hip * P.footWidth, -(P.footDrop + (this.push || 0)) * this.G];
    }
    // hanging still isn't symmetric: one hand and the other foot sit a little higher
    restOffset(l) { return (l === HL || l === FR ? 0.1 : -0.1) * this.A; }
    // the way along the rock from the body to p = [right, up]
    path(p) { return this.wall.walk(this.foot(), this.dirW([p[0], p[1], 0]), Math.hypot(p[0], p[1])); }
    foot() { return this.wall.onto(this.toWorld([0, 0, this.ride])); }                 // the rock nearest to the body
    // A hold for limb l at a place on the rock. It keeps how the hand or foot sits there, so a planted limb's wrist or
    // ankle is as still as its hold, whatever the body's frame does.
    holdAt(l, { p, n }) {
      const r = this.rig, F = this.F, s = sideOf(l), h = this.toLocal(p);
      const along = norm(sub(sub(F.u, mul(F.n, 0.5)), mul(n, dot(sub(F.u, mul(F.n, 0.5)), n))));               // fingers point up the wall, or forward on top of a ledge
      h.w = p; h.n = n;
      if (isHand(l)) { h.off = add(mul(along, -0.5 * r.hand), mul(n, 0.06 * this.A + 1)); h.tip = add(mul(along, 0.62 * r.hand), mul(n, -0.03 * this.A)); }
      else {
        // the heel stays level behind the toes whatever the slope (half as much under an overhang; flatter on level rock)
        const back = norm([n[0] + 0.5 * F.n[0], 0, n[2] + 0.5 * F.n[2]]), a = Math.min(0, Math.asin(clamp(n[1], -1, 1))) / 2, c = Math.cos(a), k = Math.sin(a), flat = ramp(0.75, 1, n[1]);
        const up = mix(0.3, 0.5, flat), out = mix(0.85, 0.65, flat), x = cross(UP, back);
        h.off = mul(add(add(mul(UP, up * c + out * k), mul(back, out * c - up * k)), mul(x, -s * 0.12)), r.foot); h.tip = mul(h.off, -1);
      }
      return h;
    }
    speedNow() { return this.P.speed * this.G * this.pace; }
    // long reaches on open rock, careful ones at an edge or a corner
    careful(v, edge) { return mix(v, Math.min(v, edge), this.tight || 0); }
    stretch(up) { return this.P.armStretch * Math.max(0, up) * (1 - (this.tight || 0)); }
    strideNow() { return this.careful(this.P.stride, 1.4) * this.A; }
    stepTime() { return this.strideNow() / (2 * this.speedNow()); }     // a hand and a foot per step, two steps a cycle

    // ---- choosing the next hold for limb l, climbing in direction dir (or settling: dir null)
    pickHold(l, dir, landIn) {
      const P = this.P, r = this.rig, h = this.home(l), s = sideOf(l);
      // where the body will be when the limb lands, then ahead by half of what the body travels while it's planted
      const v = dir ? this.speedNow() * this.throttle : 0, ahead = dir ? this.strideNow() * (1 - this.B.airTime / 2) * 0.5 : 0;
      const body = dir ? [dir[0] * v * landIn, dir[1] * v * landIn] : [0, 0];
      let p = [body[0] + h[0], body[1] + h[1]];
      if (dir) p = [p[0] + dir[0] * ahead, p[1] + dir[1] * ahead];
      else p[1] += this.restOffset(l);
      // the other hand / foot: never crossed, never on top of each other
      const other = this.limbs[l ^ 1], o = other.swing ? other.swing.goal : other.hold;
      const gap = isHand(l) ? r.shoulder * 0.8 : r.hip * 1.1;
      // (arms are measured to the wrist, half a hand below the hold)
      const root = isHand(l) ? [body[0] + s * r.shoulder, body[1] + r.torso + 0.5 * r.hand] : [body[0] + s * r.hip, body[1]];
      const full = isHand(l) ? this.A : this.G, out = isHand(l) ? this.B.chestOut * this.A * 0.8 : this.B.hipsOut * this.G * 0.8;
      // Reaching up, the shoulder rises and slides toward the hold: it can be that much further away
      const most = full * (1 + (isHand(l) && dir ? this.stretch(dir[1]) : 0)), rMax = Math.sqrt(Math.max(1, (0.93 * most) ** 2 - out * out));
      const legal = (q) => {
        q = q.slice();
        for (let i = 0; i < 2; i++) {
          if (s * (q[0] - o[0]) < gap) q[0] = o[0] + s * gap;
          let d = [q[0] - root[0], q[1] - root[1]], D = Math.hypot(d[0], d[1]);
          if (D > rMax) q = [root[0] + (d[0] * rMax) / D, root[1] + (d[1] * rMax) / D];
          if (isHand(l)) q[1] = Math.max(q[1], body[1] + r.torso - 0.15 * this.A);
          else q[1] = Math.min(q[1], root[1] - 0.3 * this.G, this.edge ? -0.3 * this.G : 1e9);      // at an edge also below where the hips are now: the body slows there and doesn't get where it was going, and the foot ended up at hip height
        }
        return q;
      };
      p = legal(p);
      // Along the rock to that place: first across the way it's going, then along it, so a shorter reach is shorter in
      // the direction of travel and nothing else. In the way of a roof, the place just past it, if that's in reach;
      // too far, the furthest that can be reached.
      const g = dir && Math.abs(dir[0]) > Math.abs(dir[1]) ? 0 : 1, sgn = dir ? Math.sign(dir[g]) : Math.sign(p[g]) || 1, axis = (i, v, from) => {   // (up from the top of a ledge is in, to the wall behind it, and from under one it's out, whichever way the body leans)
        const t = this.dirW(i ? [0, v, 0] : [v, 0, 0]), into = [-this.F.n[0], 0, -this.F.n[2]];
        return i && len(into) > 0.3 ? add(t, mul(norm(into), 2 * v * dot(this.wall.at(from).n, this.dirW([0, 1, 0])))) : t;
      };
      const start = this.foot(), q0 = this.toLocal(start), e = [p[0] - q0[0], p[1] - q0[1]];
      const row = this.wall.walk(start, axis(1 - g, Math.sign(e[1 - g]) || 1, start), Math.abs(e[1 - g])).pop(), i0 = Math.round((e[g] * sgn) / 4), more = Math.round(this.A / 4);
      const ahead2 = this.wall.walk(row.p, axis(g, sgn, row.p), Math.max(0, i0 + more) * 4); let behind = null;
      const place = (i) => { if (i >= 0) return ahead2[Math.min(i, ahead2.length - 1)]; behind = behind || this.wall.walk(row.p, axis(g, -sgn, row.p), (Math.max(0, -i0) + more) * 4); return behind[Math.min(-i, behind.length - 1)]; };
      const limit = Math.cos((P.steepest + 12) * RAD);
      const J = this.pose, at = J && (isHand(l) ? J.chest : J.pelvis);                                 // from where the shoulder or hip really is
      const joint = this.toWorld([body[0] + s * (isHand(l) ? r.shoulder : r.hip), body[1] + (at ? at[1] : isHand(l) ? r.torso : 0), at ? at[2] : out / 0.8]);
      const reach = (h) => len(sub(add(h.w, h.off), joint));
      const fresh = (h) => isHand(l) || h === this.limbs[l].hold || reach(h) > 0.45 * full;   // a new place for a foot: not with the leg folded up
      const ok = (h) => fresh(h) && h.n[1] > limit && reach(h) < 0.95 * most && reach(h) > (isHand(l) ? mix(0.3, 0.1, ramp(0.2, 0.5, this.pull / this.A)) : 0.3) * full && s * (h[0] - o[0]) > 0;
      const clash = (w) => this.limbs.some((m) => m.id !== l && len(sub((m.swing ? m.swing.goal : m.hold).w, w)) < 6);
      let hold = this.holdAt(l, place(i0));
      if (!ok(hold)) {
        const look = (step) => { for (let k = 1; k <= more; k++) { const h = this.holdAt(l, place(i0 + step * k)); if (ok(h)) return h; } return null; };
        const roof = hold.n[1] <= limit, found = look(roof ? 1 : -1) || look(roof ? -1 : 1);
        if (found) hold = found;
        else {                                                                         // nothing in reach: the least far
          let least = reach(hold);
          for (let k = 1; k <= more; k++) { const h = this.holdAt(l, place(i0 - k)), d = reach(h); if (d < least) { least = d; hold = h; } }
        }
      }
      // just below a lip, a hand goes over it and holds on top
      if (isHand(l) && dir && g && sgn > 0 && hold.n[1] < 0.85) {
        let i = 0, best = 1e9; for (let k = -more; k <= more; k++) { const d = len(sub(place(i0 + k).p, hold.w)); if (d < best) { best = d; i = k; } }
        for (let k = 1; k * 4 <= 0.45 * this.A; k++) if (place(i0 + i + k).n[1] > 0.9) { const h = this.holdAt(l, place(i0 + i + k + 1)); if (ok(h)) hold = h; break; }
      }
      // a foot keeps clear of the hands (at a ledge they'd share the edge): further out to its own side, or else lower
      const crowded = (w) => [HL, HR].some((h) => { const m = this.limbs[h]; return len(sub((m.swing ? m.swing.goal : m.hold).w, w)) < 0.5 * this.G; });
      if (!isHand(l) && P.holds < 0.5 && crowded(hold.w)) {
        let found = null;
        for (const way of [[0, -1, 0], [s, 0, 0]]) {   // lower first: out to the side first, the feet ended up a leg and a half apart
          for (const q of this.wall.walk(hold.w, this.dirW(way), 0.7 * this.G)) { const h = this.holdAt(l, q); if (!crowded(q.p) && ok(h)) { found = h; break; } }
          if (found) break;
        }
        if (found) hold = found;
      }
      // ground once gained isn't given up: if the limb is already further along than that, it stays
      const cur = this.limbs[l].hold;
      const along = (w) => { let best = 1e9, at = 0; for (let k = -more; k <= more; k++) { const d = len(sub(place(i0 + k).p, w)); if (d < best) { best = d; at = k; } } return at; };
      const had = dir ? along(cur.w) : 0; let got = dir ? along(hold.w) : 0;
      // (a hand also when the body has come up close to it: it goes on up from there, not down again)
      const holds = (h) => ok(h) || (isHand(l) && h.n[1] > limit && reach(h) < 0.95 * full * (1 + P.armStretch) && reach(h) > 0.05 * full && s * (h[0] - o[0]) > 0);
      const back = isHand(l) && dir && dir[1] > 0.3 && hold.w[1] < cur.w[1] - 3 && dot(sub(cur.w, hold.w), this.F.n) < 0.15 * this.A;     // lower, and not further in on a ledge either
      if (dir && ((ok(cur) && got <= had) || (back && holds(cur)))) { hold = cur; got = had; }
      if (!dir && !isHand(l) && ok(cur) && hold.w[1] < cur.w[1]) hold = cur;           // nor does a foot step back down: tapping the stick, it went up and down on the spot
      if (!dir && isHand(l) && holds(cur) && hold.w[1] < cur.w[1]) hold = cur;         // and standing still, a hand that reached high just hangs on
      if (P.holds >= 0.5 && hold !== cur) {
        let best = null, bestCost = 1e9;
        for (const w of this.wall.gripsNear(hold.w, P.spacing * 2)) {
          const g = this.holdAt(l, { p: w, n: this.wall.at(w).n }), q = legal(g);
          if (Math.hypot(q[0] - g[0], q[1] - g[1]) > 0.5 || !ok(g) || clash(w)) continue;                        // out of reach, or crossing over
          const gain = dir ? (g[0] - hold[0]) * dir[0] + (g[1] - hold[1]) * dir[1] : 0;
          const cost = len(sub(w, hold.w)) - 0.5 * gain;                                // rather a bit too far than short
          if (cost < bestCost) { bestCost = cost; best = g; }
        }
        if (best) hold = best; else if (ok(cur)) hold = cur;
      }
      // how much further this gets the limb, and how far short it falls of where it would like to be
      const side = dir ? Math.abs((hold[0] - cur[0]) * -dir[1] + (hold[1] - cur[1]) * dir[0]) : 0;
      if (dir) this.ahead[l] = dot(place(i0).n, this.F.n) < 0.85;                      // an edge where it's heading
      // (at a lip the way along the rock can stall and count the same place many times over: never more than it really moves)
      this.gain[l] = hold === cur ? 0 : Math.max(Math.min((got - had) * 4, 1.2 * len(sub(hold.w, cur.w))), side); this.short[l] = Math.max(0, -got * 4);
      return hold;
    }

    need(l, dir) {
      const q = this.pickHold(l, dir, this.stepTime()), h = this.limbs[l].hold, e = [q[0] - h[0], q[1] - h[1]];
      const along = dir ? e[0] * dir[0] + e[1] * dir[1] : 0, across = dir ? Math.abs(e[0] * -dir[1] + e[1] * dir[0]) : Math.hypot(e[0], e[1]);
      return along + 0.6 * across;
    }

    // Next hand and foot: whichever is furthest behind where it's wanted. Current holds carry over whatever the
    // direction does, so going from up to sideways is just a different next hold.
    nextPair(dir) {
      const S = this.strideNow(), score = (l) => this.need(l, dir) - (this.last[isHand(l) ? 0 : 1] === l ? 0.45 * S : 0) + 0.12 * S * sideOf(l) * dir[0];
      const hand = score(HL) >= score(HR) ? HL : HR;
      // Up and down, the opposite foot goes with the hand; sideways, the foot on the same side.
      const pairUp = (f) => 0.3 * S * (sideOf(f) === sideOf(hand) ? Math.abs(dir[0]) - Math.abs(dir[1]) : Math.abs(dir[1]) - Math.abs(dir[0]));
      const foot = score(FL) + pairUp(FL) >= score(FR) + pairUp(FR) ? FL : FR;
      this.last = [hand, foot];
      return { hand, foot, handGone: false, footGone: false };
    }

    startSwing(l, dir, dur) {
      const m = this.limbs[l], goal = this.pickHold(l, dir, dur);
      if (goal === m.hold) return;                                                     // nowhere better to go
      if (!isHand(l) && dir && dir[1] > 0.7 && m.went && m.went[1] > 0.7 && (this.tight || 0) < 0.1) {
        // the end of this leg's push (not its first, from rest): was it as straight as it should get? That differs with the build and the slope
        const out = len(sub(this.pose.limbs[l].end, this.pose.limbs[l].root)) / this.G;
        this.pushes = clamp((this.pushes || 0) + 0.6 * (this.P.legStretch - out), -0.1, 0.2);
      }
      m.went = dir ? dir.slice() : null;
      m.swing = { from: m.hold, to: goal.w, goal, t: 0, dur, dir: dir ? dir.slice() : null };
    }

    // ---- one step of time. input: [right, up], each -1..1
    update(dt, input) {
      const n = Math.max(1, Math.ceil(dt / (1 / 120) - 1e-6));
      for (let i = 0; i < n; i++) this.step(dt / n, input);
    }

    step(dt, input) {
      const P = this.P, mag = Math.min(1, Math.hypot(input[0], input[1])), going = mag > 0.15;
      const dir = going ? [input[0] / Math.hypot(...input), input[1] / Math.hypot(...input)] : null;
      this.time += dt;
      this.follow(dt);
      if (this.top) return this.stepTop(dt);
      const B = (this.B = this.posture());
      // past the steepest climbable slope: no further up or sideways, only back down
      const hold = dir && dir[1] > -0.3 ? B.grip : 1;
      this.stuck = hold < 0.03;                               // held there: it costs what hanging does
      if (this.stuck) return this.step2(dt, null, 0);
      this.pace = B.speed * Math.max(0.12, hold);
      this.step2(dt, dir, mag);
    }

    step2(dt, dir, mag) {
      const P = this.P, B = this.B, going = !!dir;
      // the body can't outrun its holds: near the end of a limb's reach it waits for the limb to step
      this.throttle = mag * (1 - ramp(0.02, 0.12, this.strain));

      // ---- steps
      const T = this.stepTime() / Math.max(mag, 0.4);
      const uneven = this.ahead[HL] || this.ahead[HR] || this.limbs.some((m) => dot(m.hold.n, this.F.n) < 0.85); this.edge = this.pull > 0.08 * this.A || uneven;
      this.high = (this.high || 0) + ((dir ? 1.25 * this.A * this.stretch(dir[1]) : 0) - (this.high || 0)) * decay(4, dt);     // the body stays over its feet all the same
      this.push = (this.push || 0) + ((dir ? (this.pushes || 0) * Math.max(0, dir[1]) * (1 - (this.tight || 0)) : 0) - (this.push || 0)) * decay(4, dt);     // the feet further below, as far as it takes
      this.tight = (this.tight || 0) + ((uneven ? 1 : 0) - (this.tight || 0)) * decay(uneven ? 8 : 2, dt);
      if (going) {
        this.idle = 0;
        if (!this.pair) { this.pair = this.nextPair(dir); this.clock = 0; }
        this.clock += dt / T;
        const q = this.pair, air = B.airTime * T;
        const free = (l) => !this.limbs[l].swing && !this.limbs[l ^ 1].swing;          // never both hands, or both feet, off
        // a step that gains next to nothing isn't worth taking: the body pulls up first (below), then the limb goes once
        this.rest = this.limbs.some((m) => m.swing) ? 0 : this.rest + dt;
        const under = () => Math.min(...[HL, HR].map((h) => (this.limbs[h].swing ? this.limbs[h].swing.goal : this.limbs[h].hold).w[1]));   // the lower hand
        const worth = (l) => {
          if (this.rest > 0.5 || P.holds >= 0.5) return true;
          const to = this.pickHold(l, dir, air);
          // up past a ledge: one big step with a foot, not a few small ones, and never higher than a hand
          if (!isHand(l) && this.edge && dir[1] > 0.3 && (len(sub(to.w, this.limbs[l].hold.w)) < 0.4 * this.G || to.w[1] > under())) return false;
          return this.gain[l] > P.minStep * this.A * ramp(0.2, 0.7, Math.abs(dir[1]));
        };
        // near a ledge: rather than bring a foot up close under the hands, a hand that can goes up first
        let after = false;
        if (this.edge && dir[1] > 0.3 && P.holds < 0.5 && !q.footGone && free(q.foot) && under() - this.pickHold(q.foot, dir, air).w[1] < 0.6 * this.G && !q.handGone && free(HL)) {
          const low = this.limbs[HL].hold.w[1] < this.limbs[HR].hold.w[1] ? HL : HR;
          for (const h of [low, low ^ 1]) {
            this.pickHold(h, dir, air);
            if (this.gain[h] < P.minStep * this.A) continue;
            q.hand = h; this.last[0] = h; after = true;
            this.startSwing(h, dir, air); q.handGone = true;
            break;
          }
        }
        if (!after && !q.footGone && free(q.foot) && worth(q.foot)) { this.startSwing(q.foot, dir, air); q.footGone = true; }
        if (!q.handGone && this.clock >= B.handDelay && free(q.hand) && worth(q.hand)) { this.startSwing(q.hand, dir, air); q.handGone = true; }
        if (this.clock >= 1 && !this.limbs[q.hand].swing && !this.limbs[q.foot].swing) {
          this.clock = Math.min(this.clock - 1, 0.2);
          this.pair = this.nextPair(dir);
        }
      } else {
        this.pair = null; if (!this.edge) this.rest = 0;
        this.idle += dt;
        // still: one limb at a time, only if it's badly placed, gets a better hold
        // (halfway over an edge there's no tidy resting pose: just hold on, so that letting go never undoes the way up)
        if (this.idle > 0.12 && !this.edge && !this.limbs.some((m) => m.swing)) {
          let worst = -1, most = 0.34 * this.A;
          for (let l = 0; l < 4; l++) { const e = this.need(l, null); if (e > most) { most = e; worst = l; } }
          if (worst >= 0) this.startSwing(worst, null, 0.34);
        }
      }

      this.moveLimbs(dt, dir);

      // ---- how much weight each limb carries: it comes off just before the limb lifts and back after it lands
      for (const m of this.limbs) {
        const q = this.pair, soon = q && ((m.id === q.hand && !q.handGone) || (m.id === q.foot && !q.footGone));
        m.load += ((m.swing || soon ? 0 : 1) - m.load) * decay(m.swing || soon ? 14 : 9, dt);
      }

      // ---- the body's place: pulled along by its holds. A hand draws it as it reaches; a foot only once it has
      // landed and can push.
      const tau = [0.1 * T, 0.3 * T];
      for (const m of this.limbs) {
        const k = decay(1 / Math.max(0.02, tau[isHand(m.id) ? 0 : 1]), dt);
        m.eff = [mix(m.eff[0], m.pos[0], k), mix(m.eff[1], m.pos[1], k), mix(m.eff[2], m.pos[2], k)];
        m.effW = this.toWorld(m.eff);
      }
      const Qh = this.drawn();
      const v = this.speedNow() * this.throttle, late = (tau[0] + tau[1]) / 2;
      // Stuck under a ledge or at a corner: the body pulls itself on past where the holds would have it, the feet
      // follow, and the next hold comes within reach
      const full = this.speedNow() * mag, going2 = dir ? this.vel[0] * dir[0] + this.vel[1] * dir[1] : 0;
      const far = P.holds >= 0.5 ? 0 : Math.max(this.short[HL], this.short[HR]);
      const rate = !dir ? 0 : (uneven && far > 0.3 * this.A && far - this.pull > 0.15 * this.A) || this.rest > 0.06 ? 1.3 : going2 < 0.35 * full ? 0.6 : far < 0.3 * this.A || going2 > 0.6 * full ? -0.8 : 0;
      // (no faster than the legs can follow: as one runs out of length, the pull waits for it to step)
      let taut = 0; for (const m of this.limbs) { const h = m.swing ? m.swing.goal : m.hold; taut = Math.max(taut, len(sub(add(h, this.dirL(h.off)), this.pose.limbs[m.id].root)) / (isHand(m.id) ? this.A * 1.06 : this.G)); }
      this.still = dir ? (going2 < 0.2 * full ? this.still + dt : 0) : this.edge ? this.still : 0;                  // and never stuck for good
      const give = Math.max(ramp(0.5, 1, this.still), (1 - ramp(0.76, 0.91, taut)) * (dir ? mix(0.06, 1, ramp(0.2, 0.7, Math.abs(dir[1]))) : 1));   // sideways, round a corner, it's hardly needed
      this.pull = clamp(this.pull + dt * this.A * (rate > 0 ? rate * give : rate), 0, 0.9 * this.A);
      this.lead = [0, 1].map((i) => mix(this.lead[i], (dir || this.leadDir)[i] * this.pull, decay(10, dt)));
      if (dir) this.leadDir = dir;
      const before = this.Q.slice();
      for (let i = 0; i < 2; i++) {
        const want = dir ? dir[i] * v : 0, push = this.Qh ? (Qh[i] - this.Qh[i]) / dt : 0;
        this.Q[i] += dt * (mix(want, push, dir ? this.careful(P.surge, 0.6) : 1) + (Qh[i] + this.lead[i] + want * late - this.Q[i]) * 3.5);
      }
      if (dir && dir[1] > 0.3) this.startTop();
      this.pose = this.solvePose(dt);
      const hw = this.toWorld(this.pose.pelvis); if (this.hipW) this.hipV = [0, 1, 2].map((i) => mix(this.hipV ? this.hipV[i] : 0, (hw[i] - this.hipW[i]) / dt, decay(25, dt))); this.hipW = hw;
      for (let i = 0; i < 2; i++) this.vel[i] = mix(this.vel[i], (this.Q[i] - before[i]) / dt, decay(6, dt));
    }

    // ---- limbs: planted ones stay exactly where they are
    moveLimbs(dt, dir) {
      const P = this.P;
      for (const m of this.limbs) {
        const w = m.swing;
        if (!w) { m.pos = m.hold; m.off = this.dirL(m.hold.off); m.tip = this.dirL(m.hold.tip); continue; }
        // at full stretch the last of the reach slows down, so that the body gets there with it
        // (a hand's only when it is almost there: slowed half way, it hung in the air, then darted on to its hold. This way the
        // arm goes out long towards the hold and the body brings it there)
        const left = w.fixed ? 0 : len(sub(this.toLocal(add(w.goal.w, w.goal.off)), this.pose.limbs[m.id].root)) / (isHand(m.id) ? this.A * 1.08 : this.G);
        const hand = isHand(m.id);
        w.t += (dt / w.dur) * (1 - 0.75 * ramp(hand ? 0.82 : 0.5, hand ? 0.93 : 0.65, w.t) * ramp(0.92, 1, left));
        // early in a reach it can still change its mind about where to go
        if (w.t < 0.5 && !w.fixed && (dir || !this.edge)) {
          const turned = !!dir !== !!w.dir || (dir && w.dir && dir[0] * w.dir[0] + dir[1] * w.dir[1] < 0.9);
          if (P.holds < 0.5 ? true : turned) { w.goal = this.pickHold(m.id, dir, w.dur * (1 - w.t)); w.dir = dir ? dir.slice() : null; }
        }
        const lerp = (a, b, t) => add(mul(a, 1 - t), mul(b, t));
        w.to = lerp(w.to, w.goal.w, decay(14, dt));
        let e = ease(w.t);
        const to = lerp(w.to, w.goal.w, e);
        let p = lerp(w.from.w, to, e);
        // a ledge or a corner in between: swing out around it, in one arc
        let over = 0;
        for (const q of [0.2, 0.35, 0.5, 0.65, 0.8]) over = Math.max(over, (2 - this.wall.dist(lerp(w.from.w, to, q))) / Math.sin(Math.PI * q) - P.bumps * 0.5);
        w.over = w.over === undefined ? clamp(over, 0, this.A) : mix(w.over, clamp(over, 0, this.A), decay(12, dt));
        p = add(p, mul(this.F.n, w.over * Math.sin(Math.PI * e)));
        if (w.fixed) p = this.stepUp(m.id);
        const far = Math.min(1, len(sub(to, w.from.w)) / this.strideNow()), here = this.toLocal(p);
        const off = Math.sin(Math.PI * Math.pow(clamp(w.t, 0, 1), 0.8)) * P.lift * (isHand(m.id) ? this.A : this.G * 0.75) * (0.35 + 0.65 * far);
        // passing the shoulder, a hand stays close to the rock: lifted there, the arm would fold flat
        const sh = this.pose.limbs[m.id].root, near = isHand(m.id) ? mix(0.3, 1, ramp(0.2, 0.7, Math.hypot(here[0] - sh[0], here[1] - sh[1]) / this.A)) : 1;
        const raw = p;
        for (let i = 0; i < 3; i++) { const c = this.wall.at(p); if (c.d < off * near) p = add(p, mul(c.n, off * near - c.d)); }   // at least that far off the rock
        // (round a sharp corner the nearest rock changes from one face to the other between two frames, and the hand or foot jumped a third of a limb: eased)
        w.push = w.push ? lerp(w.push, sub(p, raw), decay(20, dt)) : sub(p, raw); p = add(raw, w.push);
        m.pos = this.toLocal(p);
        m.off = this.dirL(lerp(w.from.off, w.goal.off, e)); m.tip = this.dirL(lerp(w.from.tip, w.goal.tip, e));
        if (w.t >= 1) { m.hold = w.goal; m.pos = m.hold; m.off = this.dirL(m.hold.off); m.tip = this.dirL(m.hold.tip); m.swing = null; }
      }
    }

    // an elbow or knee swings round its limb at a limited rate, so it never flips from one side to the other at an edge
    settle(m, root, end, la, lb, b, dt) {
      const axis = norm(sub(end, root)), flat = (v) => norm(sub(v, mul(axis, dot(v, axis)))), q = flat(sub(b.mid, root)), was = m.bend ? flat(this.dirL(m.bend)) : q;
      const most = (this.top && !isHand(m.id) ? 5 : 13) * dt, a = Math.acos(clamp(dot(was, q), -1, 1));
      let to = q;
      if (a > most && len(was) > 0.5) { let side = sub(q, mul(was, dot(q, was))); side = len(side) > 0.02 ? norm(side) : cross(axis, was); to = norm(add(mul(was, Math.cos(most)), mul(side, Math.sin(most)))); b = twoBone(root, end, la, lb, to); }
      m.bend = this.dirW(to);
      return b;
    }

    // ---- over the top: both hands lie on level rock and there's room to stand behind them. From here it's one move: the
    // hands stay where they are while the body presses up, one foot steps onto the edge, then the other, and only then
    // do the hands let go. (The mod's mantle, with its own test for a place to stand.)
    startTop() {
      const G = this.G, r = this.rig, L = this.limbs, W = this.wall;
      if (L[HL].swing || L[HR].swing || Math.max(L[HL].hold.n[1], L[HR].hold.n[1]) < 0.3) return;
      const N = this.F.n, U = this.F.u, fwd = norm([U[0] * N[1] - N[0], 0, U[2] * N[1] - N[2]]), side = cross(UP, mul(fwd, -1));
      let edge = mul(add(L[HL].hold.w, L[HR].hold.w), 0.5), stand;
      const ground = (f, x) => { const p = W.onto(add(add(edge, mul(fwd, f)), add(mul(side, x), [0, 3, 0]))); return { p, n: W.at(p).n }; };
      // the hands may still be on the bend of a rounded edge: the ground to stand on begins a little further on
      const fits = () => {
        stand = ground(0.22 * G, 0);
        // (level where the body comes up; further in and to the sides a block to step on or over is ground too: a top of
        // laid stone has steps in it, and their upright faces)
        const step = Math.max(25, 0.35 * G);
        for (const [f, x] of [[0.22, 0], [0.05, 0], [0.5, 0], [0.22, 0.3], [0.22, -0.3]]) { const q = ground(f * G, x * G), near = f < 0.3 && !x; if ((near && q.n[1] < 0.63) || Math.abs(q.p[1] - stand.p[1]) > (near ? 25 : step)) return false; }
        return true;
      };
      let found = fits();
      // or the hands are already well in on level ground, with a step right behind them: then she stands where they are
      if (!found && Math.min(L[HL].hold.n[1], L[HR].hold.n[1]) > 0.9) { const was = edge; edge = add(ground(-0.22 * G, 0).p, [0, 2, 0]); found = fits(); if (!found) edge = was; }
      for (let i = 0; i < 4 && !found; i++) { edge = add(ground(0.1 * G, 0).p, [0, 2, 0]); found = fits(); }
      if (!found || (stand.n[1] < N[1] + 0.1 && N[1] < 0.85)) return;       // a ledge is flatter than the rock below it: not just further up an even slope
      const body = this.toWorld(this.pose.pelvis);
      for (const l of [HL, HR]) if (stand.p[1] - L[l].hold.w[1] > 0.7 * this.A) return;   // one hand may still hold the edge itself, but not the wall below
      if (stand.p[1] - body[1] > 0.55 * G || len(sub(stand.p, body)) > G) return;   // close enough to step up to
      for (const f of [0.22, 0.55]) for (const h of [0.5, 1, 1.5]) if ((f < 0.3 || h > 0.6) && W.dist(add(ground(f * G, 0).p, [0, h * G, 0])) < 0.35 * G) return;   // headroom, and room to walk off: a narrow ledge is climbed past (a low step further in is no wall)
      // the higher foot pushes, the lower one comes up first
      const foothold = (l) => (L[l].swing ? L[l].swing.goal : L[l].hold).w[1], first = foothold(FL) < foothold(FR) ? FL : FR, hips = this.toWorld(this.pose.pelvis), back = sub(this.toWorld(this.pose.chest), hips);
      // the first foot comes down outside the hand on its side, with room for the knee beside the arm; the other foot closes up to it
      const near = first === FL ? HL : HR, outward = (p) => sideOf(first) * dot(sub(p, edge), side);
      const apart = Math.max(r.hip * 2.3, r.shoulder * 1.6, 0.44 * G), usual = Math.max(r.hip * 1.15, r.shoulder * 0.9), spots = {}, gone = {};
      // the hands go further in, to lean on: the weight can't come forward over hands that stay on the edge
      for (const l of [HL, HR]) spots[l] = ground(0.28 * G, sideOf(l) * r.shoulder * (l === near ? 0.85 : 1.15));
      let x = Math.max(usual, outward(spots[near].p) + 0.26 * G);
      const level = (q) => q.n[1] > 0.63 && Math.abs(q.p[1] - stand.p[1]) < 0.25 * G;
      while (x > usual && !level(ground(0.06 * G, sideOf(first) * x))) x = Math.max(usual, x - 0.05 * G);   // as far as the ledge goes
      spots[first] = ground(0.06 * G, sideOf(first) * x);
      spots[first ^ 1] = ground(0.32 * G, sideOf(first) * (x - apart));
      this.top = { t: 0, T: 1.8, fwd, stand: stand.p, first, spots, gone, mid: mul(add(spots[FL].p, spots[FR].p), 0.5), from: hips, pelvis: hips, chest: add(hips, back),
        hips: [0, 1, 2].map((i) => new Spring(hips[i])), lean: new Spring(Math.atan2(dot(back, fwd), back[1])), off: 0,
        aside: new Spring(0), tilt: new Spring(0), turn: new Spring(0), curl: new Spring(0), lookX: new Spring(this.pose.look[0]), lookY: new Spring(this.pose.look[1]) };   // the body working along with the legs
      if (this.hipV) this.top.hips.forEach((q, i) => (q.v = this.hipV[i]));
      this.pair = null; this.lead = [0, 0]; this.pull = 0; this.fix = [0, 0, 0];
    }
    // A foot's way onto the ledge: up in front of the rock first, then in over the edge and down onto it
    stepUp(l) {
      const G = this.G, w = this.limbs[l].swing, a = w.from.w, b = w.goal.w, f = this.top.fwd;
      // (the second foot hangs behind for longer, then goes well around the edge: cutting across it, it would jump)
      const second = !isHand(l) && l !== this.top.first, from = second ? 0.45 : 0.3;
      const t = clamp(w.t, 0, 1), rise = ease(t / 0.75), into = ease((t - from) / (1 - from)), here = dot(sub(a, b), f);
      const out = Math.min(0, -(second ? 0.6 : 0.36) * G - here) * Math.sin(Math.PI * Math.min(1, t / 0.9));   // under an overhang: out around the edge
      const p = add(add(a, mul(sub([b[0], a[1], b[2]], a), into)), mul(f, out));
      p[1] = mix(a[1], b[1], rise) + (second ? 0.2 : 0.05) * G * Math.sin(Math.PI * ramp(0.35, 1, t));
      // and wide, so that the leg has room under the hips
      const wide = isHand(l) ? 0 : l === this.top.first ? 0.36 : 0.1;
      const q = add(p, mul(cross(f, UP), sideOf(l) * wide * G * Math.sin(Math.PI * ramp(0.1, 1, t))));
      if (isHand(l)) return q;
      // the body goes up meanwhile: the foot comes along, no further behind than the leg is long
      const leg = sub(add(q, add(mul(w.from.off, 1 - ease(w.t)), mul(w.goal.off, ease(w.t)))), this.toWorld(this.pose.limbs[l].root)), D = len(leg), most = 0.9 * G;
      return D > most ? add(q, mul(leg, most / D - 1)) : q;
    }
    stepTop(dt) {
      const G = this.G, K = this.top, t = (K.t += dt / K.T), L = this.limbs, level = K.stand[1];
      // the body's way: up beside the edge, over it in a crouch, then up to standing
      const key = (ks) => { let i = 0; while (i + 2 < ks.length && t > ks[i + 1][0]) i++; const [a, b] = [ks[i], ks[i + 1]], k = clamp((t - a[0]) / (b[0] - a[0]), 0, 1); return mix(a[1], b[1], k); };
      const along = key([[0, 0], [0.3, 0.36], [0.6, 0.85], [0.9, 1]]), high = key([[0, K.from[1]], [0.24, level + 0.36 * G], [0.66, level + 0.8 * G], [1, level + 0.93 * G]]);
      const feet = K.mid;
      // It works along with the legs: the weight goes over the foot that stands, the hip of the one that steps comes up and
      // forward, the chest tips and turns the other way, and the eyes go over the edge, to the foothold, then ahead
      const lifted = (l) => (L[l].swing ? Math.sin(Math.PI * clamp(L[l].swing.t, 0, 1)) : 0);
      const stepping = sideOf(K.first) * (lifted(K.first) - lifted(K.first ^ 1)), busy = 1 - ramp(0.75, 1.05, t), aside = K.aside.to(-0.13 * G * stepping, 9, dt, 1);
      K.tilt.to(stepping * busy, 11, dt, 1); K.turn.to(stepping * busy, 9, dt, 1);
      K.curl.to(key([[0, 0], [0.3, 0.6], [0.6, 0.8], [1, 0]]), 10, dt, 1);
      K.lookX.to(0.5 * stepping, 9, dt, 1); K.lookY.to(key([[0, 0.5], [0.2, 0.3], [0.42, -0.9], [0.62, -0.7], [0.95, 0.15]]), 9, dt, 1);
      const right = cross(K.fwd, UP), want = add([mix(K.from[0], feet[0], along), high, mix(K.from[2], feet[2], along)], mul(right, aside));
      // no further than the legs that still stand and the arms that still hold can follow
      for (let it = 0; it < 4; it++) for (const l of [HL, HR, FL, FR]) {
        if (L[l].swing || (isHand(l) && K.let)) continue;
        const root = isHand(l) ? this.dirW(sub(this.pose.limbs[l].root, this.pose.pelvis)) : [0, 0, 0];
        const d = sub(add(want, root), add(L[l].hold.w, L[l].hold.off)), D = len(d), most = isHand(l) ? 0.97 * this.A : 0.96 * G;
        if (D > most) for (let i = 0; i < 3; i++) want[i] += d[i] * (most / D - 1);
      }
      const hips = [0, 1, 2].map((i) => K.hips[i].to(want[i], 13, dt, 0.95)), bow = -0.16 * K.tilt.x;   // and the chest leans over the foot that stands
      // the chest and the head keep off the ground: coming up a slope the hips are low over it, and the same lean put the face on it
      const T = this.rig.torso, room = (a) => { const d = add(mul(UP, Math.cos(a)), mul(K.fwd, Math.sin(a))); return Math.min(this.wall.dist(add(hips, mul(d, T))) - 0.35 * T, this.wall.dist(add(hips, mul(d, 1.35 * T))) - 0.3 * T); };
      let most = key([[0, K.lean.x], [0.22, 1.05], [0.4, 1.2], [0.6, 1.1], [0.75, 0.85], [1, 0.04]]);
      for (let i = 0; i < 15 && most > 0 && room(most) < 0; i++) most = Math.max(0, most - 0.08);
      const lean = K.lean.to(most, 11, dt, 1);
      K.pelvis = hips; K.chest = add(hips, mul(add(add(mul(UP, Math.cos(lean)), mul(K.fwd, Math.sin(lean))), mul(right, bow)), this.rig.torso / Math.hypot(1, bow)));
      const step = (l, at, dur) => {
        const m = L[l];
        if (K.gone[l] || t < at || m.swing) return;
        K.gone[l] = true;
        const goal = this.holdAt(l, K.spots[l]); m.swing = { from: m.hold, to: goal.w, goal, t: 0, dur: dur * K.T, dir: null, fixed: true };
      };
      // the hands first, the lower one leading: from down on the wall it can't press the body up
      const low = L[HL].hold.w[1] < L[HR].hold.w[1] ? HL : HR;
      if (!K.gone[HL] && !K.gone[HR]) step(low, 0, 0.15);
      for (const l of [HL, HR]) if (!L[l ^ 1].swing) step(l, 0, 0.15);
      const last = K.first ^ 1, b = this.pose.limbs[last], taut = len(sub(b.end, b.root)) > 0.9 * G && L[K.first].swing && L[K.first].swing.t > 0.7;
      step(K.first, hips[1] > level - 0.04 * G ? 0.27 : 0.34, 0.28);   // not before the hips are up there: the leg would fold flat
      if (!L[K.first].swing || taut) step(last, taut ? 0 : 0.4, 0.45);
      const arm = Math.max(...[HL, HR].map((l) => len(sub(this.pose.limbs[l].end, this.pose.limbs[l].root)))) / this.A;
      const passing = L[last].swing && K.gone[last] && L[last].swing.t > 0.3;         // and before the other foot comes by
      if (!K.let && (t > 0.7 || passing || (t > 0.35 && K.gone[K.first] && (!L[K.first].swing || L[K.first].swing.t > 0.6) && arm > 0.93))) K.let = t;                 // the hands come off, as soon as the arms are straight
      K.off = K.let ? ramp(K.let, K.let + 0.34, t) : 0;
      this.moveLimbs(dt, null);
      for (const m of L) m.load = m.swing ? 0 : 1;
      this.pose = this.solvePose(dt);
      if (t > 1.15) this.done = 1;
    }

    // ---- the body, from the holds
    solvePose(dt) {
      const P = this.P, r = this.rig, A = this.A, G = this.G, L = this.limbs, S = this.s, w = P.follow, B = this.B;
      const [hl, hr, fl, fr] = L.map((m) => m.pos), Q = this.Q;
      const carried = (a, b) => (a.pos[0] * (a.load + 0.06) + b.pos[0] * (b.load + 0.06)) / (a.load + b.load + 0.12);

      // hips over the foot that carries, chest a little toward the hand that holds
      const px = S.px.to(clamp(P.weight * (carried(L[FL], L[FR]) - Q[0]), -0.28 * G, 0.28 * G), w, dt);
      const cx = S.cx.to(clamp(P.weight * 0.35 * (carried(L[HL], L[HR]) - Q[0]), -0.2 * A, 0.2 * A), w * 1.1, dt);
      // torso in line from the feet to the hands
      const hm = [(hl[0] + hr[0]) / 2, (hl[1] + hr[1]) / 2], fm = [(fl[0] + fr[0]) / 2, (fl[1] + fr[1]) / 2];
      const lean = S.lean.to(clamp(P.lean * Math.atan2(hm[0] - fm[0], Math.max(0.5 * A, hm[1] - fm[1])), -0.5, 0.5), w * 0.8, dt);
      // reach: the shoulder goes up and in with the higher / reaching hand, the hips answer the feet
      const bell = (m) => (m.swing ? Math.sin(Math.PI * clamp(m.swing.t, 0, 1)) : 0);
      const chestRoll = S.chestRoll.to(clamp(P.twist * Math.atan((hr[1] - hl[1]) / (1.6 * A)), -0.55, 0.55), w * 1.2, dt);
      const chestYaw = S.chestYaw.to(clamp(P.twist * (0.45 * (hr[1] - hl[1]) / A + 0.35 * (bell(L[HR]) - bell(L[HL]))), -0.7, 0.7), w, dt);
      const hipRoll = S.hipRoll.to(clamp(P.hipTurn * 0.7 * Math.atan((fr[1] - fl[1]) / (1.3 * G)), -0.4, 0.4), w, dt);
      const hipYaw = S.hipYaw.to(clamp(P.hipTurn * (-0.5 * (fr[1] - fl[1]) / G) - 0.3 * chestYaw, -0.6, 0.6), w * 0.9, dt);

      // distance from the rock, over the width of the body, and further out when the feet are high. (A spring chasing
      // "here, plus what is missing": the same on a flat wall, in a corner and over an edge.)
      const room = (x, y, z, d) => (this.clear([x, y, z]) + this.clear([x - d, y, z]) + this.clear([x + d, y, z]) + this.clear([x, y - d, z]) + this.clear([x, y + d, z])) / 5;
      const tucked = 1 - ramp(0.25, 0.6, (Q[1] - fm[1]) / G);
      const miss = (want, have) => clamp(want - have, -0.4 * G, 0.4 * G);
      let pz = S.pz.to(S.pz.x + miss(G * (B.hipsOut + 0.14 * tucked - 0.1 * (this.tight || 0) + B.sag * (2 - L[FL].load - L[FR].load)), room(Q[0] + px, Q[1], S.pz.x, 0.25 * G)), w * 0.8, dt);
      const cz = S.cz.to(S.cz.x + miss(A * B.chestOut, room(Q[0] + cx, Q[1] + r.torso, S.cz.x, 0.3 * A)), w * 0.8, dt);

      // past a ledge the wall is further back: rather than the chest bowing in to it alone, the hips come along, as far as there's room
      pz -= 0.7 * Math.max(0, pz - cz - 0.3 * r.torso) * ramp(0.1 * G, 0.35 * G, this.clear([Q[0] + px, Q[1], pz]));
      let pelvis = [Q[0] + px, Q[1], pz];
      const dzT = clamp(cz - pz, -0.85 * r.torso, 0.85 * r.torso), up = Math.sqrt(Math.max(1, r.torso * r.torso - dzT * dzT));
      let chest = [pelvis[0] + (cx - px) * 0.5 + Math.sin(lean) * up, pelvis[1] + Math.cos(lean) * up, pz + dzT];

      // shoulders and hips on their turned girdles (roll: right side up; yaw: right side toward the wall)
      const girdle = (c, half, roll, yaw, s) => [c[0] + s * half * Math.cos(roll) * Math.cos(yaw), c[1] + s * half * Math.sin(roll), c[2] - s * half * Math.sin(yaw)];
      const K = this.top, calm = K ? 1 - ramp(0, 0.4, K.t) : 1;
      let rollC = (chestRoll - lean * 0.7) * calm, rollP = (hipRoll - lean * 0.35) * calm, yawC = chestYaw * calm, yawP = hipYaw * calm;
      if (K) { rollP += 0.24 * K.tilt.x; rollC -= 0.2 * K.tilt.x; yawP += 0.26 * K.turn.x; yawC -= 0.3 * K.turn.x; }
      const ends = L.map((m) => add(m.pos, m.off));
      if (K) {
        pelvis = this.toLocal(K.pelvis); chest = this.toLocal(K.chest);
        const up = this.dirL(UP);
        for (const l of [HL, HR]) ends[l] = add(mul(ends[l], 1 - K.off), mul(add(chest, add([sideOf(l) * (r.shoulder + 0.2 * A), 0, 0], mul(up, -0.9 * A))), K.off));
      }
      const rootsAt = () => [girdle(chest, r.shoulder, rollC, yawC, -1), girdle(chest, r.shoulder, rollC, yawC, 1),
        girdle(pelvis, r.hip, rollP, yawP, -1), girdle(pelvis, r.hip, rollP, yawP, 1)];
      // the shoulder itself slides toward a high reach
      const shrug = (root, end) => { const d = sub(end, root), D = len(d); return add(root, mul(norm(d), 0.13 * A * ramp(0.72, 1.1, D / A))); };

      // ---- never out of reach of a hold: move the whole body instead of letting the limb come off.
      // First the comfortable range, eased so the body is drawn over rather than yanked; then, only if a planted limb
      // would still come off, the hard limit.
      let worst = 0;
      const p0 = pelvis, c0 = chest, shift = (v) => { pelvis = add(pelvis, v); chest = add(chest, v); };
      const within = (most, loHand, loFoot, plantedOnly) => {
        for (let it = 0, moved = true; moved && it < (plantedOnly ? 60 : 14); it++) {
          moved = false;
          const R = rootsAt();
          for (const m of L) {
            const l = m.id, full = isHand(l) ? A : G, lo = isHand(l) ? loHand : loFoot, hi = isHand(l) || plantedOnly ? most : most + 0.04;
            const on = m.swing ? ramp(plantedOnly && !K ? 0.7 : 0.45, plantedOnly && !K ? 1 : 0.95, m.swing.t) : 1;
            if (on <= 0 || (K && K.let && isHand(l))) continue;
            const root = isHand(l) ? shrug(R[l], ends[l]) : R[l], d = sub(ends[l], root), D = len(d);
            const over = D > hi * full ? D - hi * full : D < lo * full ? D - lo * full : 0;
            if (!over) continue;
            moved = true;
            if (it === 0 && over > 0 && !m.swing) worst = Math.max(worst, over / full);
            shift(mul(d, (over / D) * on * 0.7));
          }
        }
      };
      if (!K) within(0.93, 0.42, 0.3, false);
      const need = sub(pelvis, p0), k = decay(12 + 45 * ramp(0.015, 0.05, worst), dt);    // firmer as a limb nears its full length
      this.fix = [0, 1, 2].map((n) => mix(this.fix[n], need[n], k));
      pelvis = add(p0, this.fix); chest = add(c0, this.fix);
      const p1 = pelvis;
      within(0.985, 0.2, 0.15, true);
      if (K) {   // held back by its arms and legs, the body doesn't gather speed either: let go, it would shoot up
        const d = this.dirW(sub(pelvis, p1)), l = len(d), v = l > 1e-6 ? Math.min(0, (K.hips[0].v * d[0] + K.hips[1].v * d[1] + K.hips[2].v * d[2]) / l) : 0;
        for (let i = 0; i < 3; i++) { K.hips[i].x += d[i]; K.hips[i].v -= l > 1e-6 ? (v * d[i]) / l : 0; }
      }
      this.strain = mix(this.strain || 0, worst, decay(20, dt));
      const take = K ? 0 : decay(5, dt);                                   // the body's place takes the correction over
      for (let n = 0; n < 2; n++) { this.Q[n] += this.fix[n] * take; this.fix[n] -= this.fix[n] * take; }

      // ---- arms and legs
      const R = rootsAt(), J = { limbs: [] };
      for (const m of L) {
        const l = m.id, s = sideOf(l), end = ends[l], root = isHand(l) ? shrug(R[l], end) : R[l];
        if (isHand(l)) {
          // elbows hang down (by gravity, so away from the rock under an overhang) and out to their own side, and turn away from the rock when it's in the way. Both the
          // turn and the final direction are eased, so an elbow never flicks from one side of the arm to the other.
          const axis = norm(sub(end, root)), flat = (v) => sub(v, mul(axis, dot(v, axis)));
          const eo = (P.elbowOut * Math.PI) / 180, bent = (o) => norm(flat(norm([s * 1.06 * Math.sin(eo), -1.06 * Math.cos(eo), 0.45 + o + 0.6 * Math.max(0, -this.F.n[1])])));
          const clear = (q) => { const c = twoBone(root, end, r.upper, r.fore, q).mid; return this.clear(c) > 0.09 * A; };
          let o = 0;
          while (o < 2.5 && !clear(bent(o))) o += 0.05;
          m.out += (o - m.out) * decay(o > m.out ? 22 : 6, dt);
          const want = bent(m.out), k = decay(16, dt);
          let q = m.pole ? norm(flat(m.pole)) : want;
          const c = clamp(dot(q, want), -1, 1);
          if (c < -0.95) q = norm(add(q, [0, 0, 0.5]));                                // half a turn: go round the outside
          m.pole = norm(flat([0, 1, 2].map((n) => mix(q[n], want[n], k))));
          const b = this.settle(m, root, end, r.upper, r.fore, twoBone(root, end, r.upper, r.fore, m.pole), dt);
          J.limbs[l] = { root, mid: b.mid, end: b.end, miss: len(sub(b.end, end)), tip: add(b.end, m.tip) };
        } else {
          // knees point into the wall and open outward until they clear it
          // (over the top: by the ledge, not by the rock's slope, which tips over on the way)
          const second = K && l !== K.first, across = K ? this.dirL(cross(K.fwd, UP)) : [1, 0, 0]; let ahead = K ? this.dirL(add(mul(K.fwd, 0.8), mul(UP, 0.55))) : [0, 0.55, -0.8];
          if (second) {
            // the way a knee bends: forward under the hips, down when the foot is behind, up when it's in front
            const leg = norm(this.dirW(sub(end, root)));
            ahead = this.dirL(add(mul(K.fwd, -leg[1]), mul(UP, dot(leg, K.fwd))));
          }
          const knee = (a) => twoBone(root, end, r.thigh, r.shin, add(mul(across, s * Math.sin(a)), mul(ahead, Math.cos(a))));
          // and a thigh comes no nearer the chest than a hip folds (60 degrees): with the foot up in front of the hip the knee went straight up
          const tUp = norm(sub(chest, pelvis)), clear = (b) => this.clear(b.mid) > 0.09 * G && dot(norm(sub(b.mid, root)), tUp) < 0.5;
          let a = (P.kneeSplay * Math.PI) / 180;
          if (K) a = mix(a, Math.max(a, second ? 0.2 : 0.8), 1 - ramp(0.35, 0.6, len(sub(end, root)) / G));   // folded on the edge, the knee opens to the side, not up to the shoulder
          const most = second ? 1 : 1.75;
          while (a < most && !clear(knee(a))) a += 0.03;
          m.splay += (a - m.splay) * decay(a > m.splay ? 22 : 8, dt);
          let use = m.splay;
          while (use < most && this.clear(knee(use).mid) < 0.05 * G) use += 0.02;
          const b = this.settle(m, root, end, r.thigh, r.shin, knee(use), dt);
          J.limbs[l] = { root, mid: b.mid, end: b.end, miss: len(sub(b.end, end)), tip: add(b.end, m.tip) };
        }
        J.limbs[l].planted = !m.swing && !(K && K.let && isHand(l));
      }
      // the head looks toward the next hold
      const reach = L.find((m) => m.swing && isHand(m.id)), look = reach ? [reach.swing.goal[0] - chest[0], reach.swing.goal[1] - chest[1]] : [this.vel[0] * 0.5, 0.35 * A + this.vel[1] * 0.4];
      const lx = S.lookX.to(clamp(look[0] / A, -1, 1), w * 0.8, dt), ly = S.lookY.to(clamp(look[1] / A, -1, 1), w * 0.8, dt);
      const upDir = norm(sub(chest, pelvis));
      J.pelvis = pelvis; J.chest = chest; J.curl = K ? K.curl.x : 0; J.look = [lx, ly];
      J.head = add(chest, add(mul(upDir, r.neck * 1.05), [lx * 0.14 * A, ly * 0.05 * A, 0.04 * A]));
      J.hips = [R[2], R[3]]; J.shoulders = [J.limbs[0].root, J.limbs[1].root];
      return J;
    }

  }

  // ---------------------------------------------------------------- test: climbs every rig through every direction
  function test(rigs, P, seconds = 60) {
    const out = {};
    for (const [name, rig] of Object.entries(rigs)) {
      const c = new Climber(rig, { ...P });
      let seed = 7, dir = [0, 1], next = 0;
      const rnd = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
      const res = { slip: 0, miss: 0, cross: 0, kneeIn: 0, elbowIn: 0, jump: 0, air2: 0, armShort: 9, up: 0 };
      let prev = null;
      const dt = 1 / 60, N = seconds * 60;
      for (let i = 0; i < N; i++) {
        const t = i * dt;
        if (t >= next) { const a = Math.floor(rnd() * 9); dir = a === 8 ? [0, 0] : [Math.cos((a * Math.PI) / 4), Math.sin((a * Math.PI) / 4)]; next = t + 0.3 + rnd() * 2.2; }
        c.update(dt, dir);
        const J = c.pose, snap = J.limbs.map((b, l) => ({ end: c.toWorld(b.end), mid: c.toWorld(b.mid), planted: b.planted, hold: c.limbs[l].hold }));
        if (prev) snap.forEach((b, l) => {
          if (b.planted && prev[l].planted && b.hold === prev[l].hold) res.slip = Math.max(res.slip, len(sub(b.end, prev[l].end)));
          res.jump = Math.max(res.jump, len(sub(b.mid, prev[l].mid)) / dt / c.A);
        });
        J.limbs.forEach((b) => { if (b.planted) res.miss = Math.max(res.miss, b.miss); });
        if (c.limbs[1].pos[0] < c.limbs[0].pos[0] || c.limbs[3].pos[0] < c.limbs[2].pos[0]) res.cross++;
        [0, 1].forEach((l) => { const m = J.limbs[l].mid; if (c.clear(m) < 0) res.elbowIn++; });
        [0, 1].forEach((l) => (res.armShort = Math.min(res.armShort, len(sub(J.limbs[l].end, J.limbs[l].root)) / c.A)));
        [2, 3].forEach((l) => { const m = J.limbs[l].mid; if (c.clear(m) < 0) res.kneeIn++; });
        if (c.limbs[0].swing && c.limbs[1].swing) res.air2++;
        prev = snap;
      }
      // real speed going straight up, against the speed asked for
      const u = new Climber(rig, { ...P }); for (let i = 0; i < 120; i++) u.update(dt, [0, 1]);
      const y0 = u.moved[1]; for (let i = 0; i < 300; i++) u.update(dt, [0, 1]);
      res.up = (u.moved[1] - y0) / 5 / u.speedNow();
      res.elbowIn /= 2 * N; res.kneeIn /= 2 * N;
      out[name] = res;
    }
    return out;
  }

  globalThis.Climb = { Climber, SETTINGS, defaults, test, twoBone, ease, vec: { add, sub, mul, dot, len, norm, clamp, mix, ramp, cross } };
})();
