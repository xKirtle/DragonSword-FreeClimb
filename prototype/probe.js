// Run in the page's console: numbers for every character, and how the body takes a change of direction
globalThis.probe = (P0 = {}) => {
  const CL = globalThis.Climb, V = CL.vec, out = [], R2 = Math.SQRT1_2;
  for (const holds of [0, 1]) {
    const all = CL.test(RIGS, { ...CL.defaults(), ...P0, holds }, 30);
    out.push('holds' + holds + ' (min/median/max) ' + Object.keys(all.Dana).map((k) => { const v = Object.values(all).map((r) => r[k]).sort((a, b) => a - b); return `${k} ${v[0].toFixed(3)}/${v[20].toFixed(3)}/${v.at(-1).toFixed(3)}`; }).join(' | '));
  }
  const D = { up: [0, 1], right: [1, 0], left: [-1, 0], down: [0, -1], upleft: [-R2, R2], still: [0, 0] };
  for (const name of ['Othello', 'Dana']) {
    const worst = [];
    for (const a in D) for (const b in D) if (a !== b) for (let off = 0; off < 48; off += 6) {
      const c = new CL.Climber(RIGS[name], { ...CL.defaults(), ...P0 }); for (let i = 0; i < 180 + off; i++) c.update(1 / 60, D[a]);
      let pv = c.pose.pelvis, lv = null, hv = 0, av = 0;
      for (let i = 0; i < 90; i++) { c.update(1 / 60, D[b]); const v = V.mul(V.sub(c.pose.pelvis, pv), 60); hv = Math.max(hv, V.len(v)); if (lv) av = Math.max(av, V.len(V.sub(v, lv)) * 60 / 981); lv = v; pv = c.pose.pelvis; }
      worst.push([av, hv, a + '>' + b]);
    }
    worst.sort((x, y) => y[0] - x[0]);
    out.push(`${name} changes of direction, hips: median ${worst[worst.length >> 1][0].toFixed(1)} g, worst ${worst.slice(0, 5).map((w) => `${w[2]} ${w[0].toFixed(1)} g ${w[1].toFixed(0)} cm/s`).join(', ')}`);
  }
  return out.join('\n');
};

// Contact sheet of a climb: rows of { who, seg: [[seconds, x, y], ...], t0 }, n frames dtF apart, from a [yaw, pitch]
globalThis.sheet = (rows, n, dtF, from, set = {}, w = innerWidth, h = innerHeight) => {
  paused = true; Object.assign(P, globalThis.Climb.defaults(), set);
  let s = document.getElementById('sheet');
  if (!s) { s = document.createElement('canvas'); s.id = 'sheet'; s.style.cssText = 'position:fixed;inset:0;z-index:9;background:#000'; document.body.append(s); }
  s.width = w * 2; s.height = h * 2; s.style.width = w + 'px'; s.style.height = h + 'px';
  const x = s.getContext('2d'), cw = s.width / n, ch = s.height / rows.length;
  [yaw, pitch] = from; zoom = 0.75;
  rows.forEach((r, j) => {
    who = r.who; C = new globalThis.Climb.Climber(RIGS[who], P); trail.length = 0;
    const inp = (t) => { for (const q of r.seg) { if (t < q[0]) return [q[1], q[2]]; t -= q[0]; } return [0, 0]; };
    let t = 0; const go = (d) => { for (let e = 0; e < d - 1e-6; e += 1 / 60) { C.update(1 / 60, inp(t)); t += 1 / 60; } };
    go(r.t0);
    for (let i = 0; i < n; i++) {
      cam.at = null; cam.snap = true; draw(); cam.snap = false;
      const v = document.getElementById('view'), sw = Math.min(v.width, (v.height * cw) / ch), sh = (sw * ch) / cw;
      x.drawImage(v, (v.width - sw) / 2, (v.height - sh) / 2, sw, sh, i * cw, j * ch, cw - 3, ch - 3);
      x.fillStyle = '#fff'; x.font = '20px sans-serif'; x.fillText(`${r.who} ${inp(t).map((q) => +q.toFixed(1))} +${(t - r.t0).toFixed(2)}`, i * cw + 8, j * ch + 22);
      go(dtF);
    }
  });
};

// How spider-like: how far knees and elbows stick out sideways from the line hip-foot / shoulder-hand, as a share of the
// limb (0 = straight ahead of it), how far the knees point at the wall, and how straight the limbs get
globalThis.splay = (set = {}, names = ['Othello', 'Dana']) => names.map((name) => {
  const CL = globalThis.Climb, R = Math.SQRT1_2, o = { knee: 0, kneeTop: 0, kneeIn: 0, elbow: 0, elbowTop: 0, arm: 0, leg: 0 }; let n = 0, v = '';
  for (const d of [[0, 1], [1, 0], [0, -1], [R, R]]) {
    const c = new CL.Climber(RIGS[name], { ...CL.defaults(), ...set }); for (let i = 0; i < 120; i++) c.update(1 / 60, d);
    const a = c.moved.slice();
    for (let i = 0; i < 480; i++) {
      c.update(1 / 60, d);
      c.pose.limbs.forEach((b, l) => {
        const s = l % 2 ? 1 : -1, full = l < 2 ? c.A : c.G, ax = CL.vec.norm(CL.vec.sub(b.end, b.root)), m = CL.vec.sub(b.mid, b.root), off = CL.vec.sub(m, CL.vec.mul(ax, CL.vec.dot(m, ax)));
        const x = (s * off[0]) / full, k = l < 2 ? 'elbow' : 'knee';
        o[k] += x / 2; o[k + 'Top'] = Math.max(o[k + 'Top'], x); if (l > 1) o.kneeIn -= off[2] / full / 2;
        o[l < 2 ? 'arm' : 'leg'] += CL.vec.len(CL.vec.sub(b.end, b.root)) / full / 2;
      }); n++;
    }
    v += ' ' + (((c.moved[0] - a[0]) * d[0] + (c.moved[1] - a[1]) * d[1]) / 8 / c.speedNow()).toFixed(2);
  }
  return `${name}: knee out ${(o.knee / n).toFixed(2)} (max ${o.kneeTop.toFixed(2)}), knee toward wall ${(o.kneeIn / n).toFixed(2)}, elbow out ${(o.elbow / n).toFixed(2)} (max ${o.elbowTop.toFixed(2)}), arm used ${(o.arm / n).toFixed(2)}, leg used ${(o.leg / n).toFixed(2)}, speed up/right/down/diag${v}`;
}).join('\n');

// Holds, reach and smoothness on each slope and on the changing wall, for the given characters
globalThis.slopes = (names = ['Othello', 'Dana'], seconds = 40, set = {}) => {
  const CL = globalThis.Climb, out = [];
  for (const slope of [40, 50, 60, 75, 90, 105, 120, 128, 'course']) {
    const P1 = { ...CL.defaults(), ...set, ...(slope === 'course' ? { course: 1 } : { slope }) };
    const r = CL.test(Object.fromEntries(names.map((n) => [n, RIGS[n]])), P1, seconds);
    for (const n of names) out.push(`${slope} ${n}: ` + Object.entries(r[n]).map(([k, v]) => `${k} ${v.toFixed(3)}`).join(', '));
  }
  return out.join('\n');
};

// Several sheets stacked, each row with its own settings (set), view (from) and label (lab)
globalThis.stack = (rows, n, dtF, from) => {
  const W = innerWidth, H = innerHeight, keep = document.createElement('canvas'), rh = H / rows.length; keep.width = W * 2; keep.height = H * 2;
  const kx = keep.getContext('2d');
  rows.forEach((r, j) => {
    sheet([r], n, dtF, r.from || from, r.set, W, rh); kx.drawImage(document.getElementById('sheet'), 0, j * rh * 2);
    kx.fillStyle = '#cfe36a'; kx.font = '22px sans-serif'; kx.fillText(`${r.lab || ''} slope ${C.slopeNow().toFixed(0)}`, 8, j * rh * 2 + 46);
  });
  const s = document.getElementById('sheet'); s.width = W * 2; s.height = H * 2; s.style.height = H + 'px'; s.getContext('2d').drawImage(keep, 0, 0);
};

// Straight up (or down) the changing wall, two loops: how the climb goes by slope
globalThis.climbCourse = (name, d = [0, 1], secs = 110) => {
  const CL = globalThis.Climb, V = CL.vec, c = new CL.Climber(RIGS[name], { ...CL.defaults(), course: 1 }), bins = {}; let prev = null, lo = 999, hi = 0;
  for (let i = 0; i < secs * 60; i++) {
    const s0 = c.moved[1]; c.update(1 / 60, d); const a = c.slopeNow(), J = c.pose, b = (bins[Math.round(a / 15) * 15] ||= { n: 0, v: 0, g: 0, slip: 0, jump: 0, off: 9 }); lo = Math.min(lo, a); hi = Math.max(hi, a);
    const now = { p: c.toWorld(J.pelvis), L: J.limbs.map((q, l) => ({ e: c.toWorld(q.end), m: c.toWorld(q.mid), on: q.planted, h: c.limbs[l].hold })) };
    b.n++; b.v += (c.moved[1] - s0) * 60; b.off = Math.min(b.off, c.clear(J.pelvis) / c.G, c.clear(J.chest) / c.A);
    if (prev) {
      now.v = V.mul(V.sub(now.p, prev.p), 60); if (prev.v) b.g = Math.max(b.g, (V.len(V.sub(now.v, prev.v)) * 60) / 981);
      now.L.forEach((q, l) => { if (q.on && prev.L[l].on && q.h === prev.L[l].h) b.slip = Math.max(b.slip, V.len(V.sub(q.e, prev.L[l].e))); b.jump = Math.max(b.jump, (V.len(V.sub(q.m, prev.L[l].m)) * 60) / c.A); });
    }
    prev = now;
  }
  return `${name} ${d} slopes ${lo.toFixed(0)}-${hi.toFixed(0)}, climbed ${(c.moved[1] / 100).toFixed(0)} m\n` + Object.entries(bins).map(([k, b]) => `  ~${k}: ${(b.n / 60).toFixed(0)} s, ${(b.v / b.n).toFixed(0)} cm/s, hips ${b.g.toFixed(1)} g, slip ${b.slip.toFixed(3)}, joint ${b.jump.toFixed(0)}, body clearance ${b.off.toFixed(2)}`).join('\n');
};

// Through a scene along a route, start to end: what happens to holds, body and progress. route: [[seconds, x, y], ...]
globalThis.through = (name, course, route, set = {}) => {
  const CL = globalThis.Climb, V = CL.vec, c = new CL.Climber(RIGS[name], { ...CL.defaults(), course, ...set }), r = { slip: 0, miss: 0, air: 0, g: 0, joint: 0, jointIn: 0, bodyMin: 9, stuck: 0, wait: 0 };
  let prev = null, t = 0, still = 0, when = {}; const track = [];
  for (const [secs, x, y] of route) for (let i = 0; i < secs * 60 && c.done < 1; i++) {
    const a = c.F.o; c.update(1 / 60, [x, y]); t += 1 / 60; const J = c.pose, now = { p: c.toWorld(J.pelvis), L: J.limbs.map((q, l) => ({ e: c.toWorld(q.end), m: c.toWorld(q.mid), on: q.planted, h: c.limbs[l].hold })) };
    const top = (k, v) => { if (v > r[k]) { r[k] = v; when[k] = t; } };
    if (!c.done) { J.limbs.forEach((b) => { if (b.planted) top('miss', b.miss); }); r.jointIn += J.limbs.filter((b) => c.clear(b.mid) < 0).length; const m = Math.min(c.clear(J.pelvis) / c.G, c.clear(J.chest) / c.A); if (m < r.bodyMin) { r.bodyMin = m; when.bodyMin = t; } if ((c.limbs[0].swing && c.limbs[1].swing) || (c.limbs[2].swing && c.limbs[3].swing)) r.air++; }
    if (c.top && !r.topAt) { r.topAt = t; r.gClimb = r.g; r.jointClimb = r.joint; r.g = 0; r.joint = 0; }
    if (prev) { now.v = V.mul(V.sub(now.p, prev.p), 60); if (prev.v && !c.done) top('g', (V.len(V.sub(now.v, prev.v)) * 60) / 981); now.L.forEach((q, l) => { if (q.on && prev.L[l].on && q.h === prev.L[l].h) top('slip', V.len(V.sub(q.e, prev.L[l].e))); if (!c.done) top('joint', (V.len(V.sub(q.m, prev.L[l].m)) * 60) / c.A); }); }
    if (x || y) { still = V.len(V.sub(c.F.o, a)) * 60 < 4 ? still + 1 / 60 : 0; top('stuck', still); }
    const hi = c.F.o[1]; r.low = Math.min(r.low ?? hi, hi); if (hi > (r.high ?? -1e9) + 1) { r.high = hi; r.since = t; } if (c.pose.limbs[1].end[0] < c.pose.limbs[0].end[0] || c.pose.limbs[3].end[0] < c.pose.limbs[2].end[0]) r.cross = (r.cross || 0) + 1;
    prev = now; if (Math.round(t * 60) % 60 === 0) track.push(c.F.o.map((q) => Math.round(q)).join(','));
  }
  return `${name} scene ${course}: ${t.toFixed(0)} s, ended at ${c.F.o.map((q) => q.toFixed(0))} facing ${c.F.n.map((q) => q.toFixed(2))}${c.done ? ', ON TOP' : ''} | ` + Object.entries(r).map(([k, v]) => `${k} ${(+v).toFixed(3)}${when[k] && v ? ' @' + when[k].toFixed(1) : ''}`).join(', ') + (set.track ? '\n  ' + track.join(' ') : '');
};

// Cross-sections: the rock's outline and the bones, seen from the side (from above on corners), n frames every dtF from t0
globalThis.section = (rows, n, dtF, set = {}, w = innerWidth, h = innerHeight) => {
  let s = document.getElementById('sheet');
  if (!s) { s = document.createElement('canvas'); s.id = 'sheet'; s.style.cssText = 'position:fixed;inset:0;z-index:9'; document.body.append(s); }
  s.width = w * 2; s.height = h * 2; s.style.width = w + 'px'; s.style.height = h + 'px';
  const x = s.getContext('2d'), cw = s.width / n, ch = s.height / rows.length; x.fillStyle = '#fff'; x.fillRect(0, 0, s.width, s.height);
  rows.forEach((r, j) => {
    const c = new globalThis.Climb.Climber(RIGS[r.who], { ...globalThis.Climb.defaults(), ...set, course: r.course ?? 3 }), above = c.wall.above, size = (c.G + c.rig.torso) * 1.25, k = Math.min(cw, ch) / (2 * size);
    const d = r.dir || [0, 1]; for (let i = 0; i < r.t0 * 60; i++) c.update(1 / 60, d);
    for (let i = 0; i < n; i++) {
      const m = globalThis.Climb.vec.mul(globalThis.Climb.vec.add(c.toWorld(c.pose.pelvis), c.toWorld(c.pose.chest)), 0.5);
      const X = (q) => above ? [(i + 0.5) * cw + (q[0] - m[0]) * k, (j + 0.5) * ch + (q[2] - m[2]) * k] : [(i + 0.5) * cw + (q[2] - m[2]) * k, (j + 0.5) * ch - (q[1] - m[1]) * k];
      x.save(); x.beginPath(); x.rect(i * cw, j * ch, cw - 4, ch - 4); x.clip();
      const a = c.wall.at(m).s; x.beginPath(); for (let t = a - 3 * size; t <= a + 3 * size; t += 4) { const q = X(c.wall.surf(t, above ? m[1] : m[0])); x.lineTo(q[0], q[1]); } x.strokeStyle = '#555'; x.lineWidth = 5; x.stroke();
      const line = (ps, col, wd) => { x.beginPath(); ps.forEach((p) => { const q = X(c.toWorld(p)); x.lineTo(q[0], q[1]); }); x.strokeStyle = col; x.lineWidth = wd; x.stroke(); };
      line([c.pose.pelvis, c.pose.chest, c.pose.head], '#222', 9);
      c.pose.limbs.forEach((b, l) => { line([b.root, b.mid, b.end, b.tip], l % 2 ? '#d9822b' : '#2b8bd9', l < 2 ? 4 : 6); const q = X((c.limbs[l].swing ? c.limbs[l].swing.goal : c.limbs[l].hold).w); x.beginPath(); x.arc(q[0], q[1], 7, 0, 7); x.strokeStyle = l % 2 ? '#d9822b' : '#2b8bd9'; x.lineWidth = 3; x.stroke(); if (!c.limbs[l].swing) { x.fillStyle = x.strokeStyle; x.fill(); } });
      const q = X(c.toWorld(c.pose.head)); x.beginPath(); x.arc(q[0], q[1], 11 * k, 0, 7); x.strokeStyle = '#222'; x.lineWidth = 3; x.stroke();
      x.fillStyle = '#000'; x.font = '20px sans-serif'; x.fillText(`${r.who} ${(r.t0 + i * dtF).toFixed(2)} s  lead ${Math.hypot(...c.lead).toFixed(0)}`, i * cw + 8, (j + 1) * ch - 14);
      x.restore(); for (let q = 0; q < Math.round(dtF * 60); q++) c.update(1 / 60, d);
    }
  });
};

// Every step taken on the ledges, with how far the limb went (share of the arm): are there more than needed?
// Returns, per 100 cm band of height: steps, and how many were small (under 0.35 arm lengths)
globalThis.steps = (name, list = false, set = {}, secs = 70, y0 = 180, y1 = 760) => {
  const CL = globalThis.Climb, V = CL.vec, c = new CL.Climber(RIGS[name], { ...CL.defaults(), course: 3, ...set }), was = c.limbs.map((m) => m.hold), log = []; let t = 0;
  while (!c.top && t < secs) {
    c.update(1 / 60, [0, 1]); t += 1 / 60;
    c.limbs.forEach((m, l) => { if (m.hold !== was[l]) { const a = was[l], b = m.hold; log.push({ t, l: ['LH', 'RH', 'LF', 'RF'][l], d: V.len(V.sub(b.w, a.w)) / c.A, up: b.w[1] - a.w[1], y: b.w[1], body: c.F.o[1], lead: Math.hypot(...c.lead) }); was[l] = b; } });
  }
  const bands = {}; for (const q of log) { const k = Math.floor(q.body / 100) * 100, b = (bands[k] = bands[k] || [0, 0]); b[0]++; if (q.d < 0.35) b[1]++; }
  return `${name} top at ${t.toFixed(1)} s, ${log.length} steps, ${log.filter((q) => q.d < 0.35).length} small | ` + Object.entries(bands).map(([k, b]) => `${k}: ${b[0]}/${b[1]}`).join('  ')
    + (list ? '\n' + log.filter((q) => q.body > y0 && q.body < y1).map((q) => `${q.t.toFixed(2)} ${q.l} ${q.d.toFixed(2)} up${q.up.toFixed(0)} at${q.y.toFixed(0)} body${q.body.toFixed(0)}${q.lead > 2 ? ' lead' + q.lead.toFixed(0) : ''}`).join(' | ') : '');
};

// Moments of a sharp hip jolt (over gl, in g) or a fast elbow / knee (over jl, arm lengths a second)
globalThis.spikes = (n, course, dir, secs, gl = 5, jl = 24, set = {}) => {
  const V = globalThis.Climb.vec, c = new globalThis.Climb.Climber(RIGS[n], { ...globalThis.Climb.defaults(), course, ...set }), o = []; let p = null, last = -9;
  for (let i = 0; i < secs * 60 && c.done < 1; i++) {
    c.update(1 / 60, dir); const J = c.pose, now = { p: c.toWorld(J.pelvis), m: J.limbs.map((b) => c.toWorld(b.mid)) };
    if (p) {
      now.v = V.mul(V.sub(now.p, p.p), 60); const g = p.v ? (V.len(V.sub(now.v, p.v)) * 60) / 981 : 0, j = now.m.map((q, l) => (V.len(V.sub(q, p.m[l])) * 60) / c.A), k = j.indexOf(Math.max(...j));
      if ((g > gl || j[k] > jl) && i - last > 6) { last = i; o.push(`${(i / 60).toFixed(2)}s g${g.toFixed(0)} ${['LH', 'RH', 'LF', 'RF'][k]} joint ${j[k].toFixed(0)} y${c.F.o[1].toFixed(0)} lens ${J.limbs.map((b, l) => (c.limbs[l].swing ? '~' : '') + (V.len(V.sub(b.end, b.root)) / (l < 2 ? c.A : c.G)).toFixed(2)).join(' ')} lead ${Math.hypot(...c.lead).toFixed(0)}${c.top ? ' TOP' + c.top.t.toFixed(2) : ''}`); }
    }
    p = now;
  }
  return n + ' scene' + course + ' ' + dir + ': ' + o.join(' | ');
};

// All characters round the corners both ways and up the ledges to the top. Slow: await it, then sum() the result
globalThis.all40 = async (set = {}) => {
  const res = [];
  for (const n of Object.keys(RIGS)) for (const [c, d, s, tag] of [[2, [1, 0], 45, 'right'], [2, [-1, 0], 45, 'left'], [3, [0, 1], 80, 'ledges']]) {
    const l = through(n, c, [[s, ...d]], set), g = (k) => { const m = l.match(new RegExp('[ ,]' + k + ' (-?[\\d.]+)')); return m ? +m[1] : 0; };
    res.push({ n, tag, t: +l.match(/: (\d+) s/)[1], top: /ON TOP/.test(l), slip: g('slip'), miss: g('miss'), air: g('air'), g: tag === 'ledges' ? g('gClimb') || g('g') : g('g'), gTop: g('topAt') ? g('g') : 0, joint: Math.max(g('joint'), g('jointClimb')), inRock: g('jointIn'), body: g('bodyMin'), stuck: g('stuck'), low: g('low'), x: Math.abs(+l.match(/ended at (-?\d+)/)[1]), cross: g('cross') });
    await new Promise((r) => { const q = new MessageChannel(); q.port1.onmessage = r; q.port2.postMessage(0); });
  }
  return res;
};
globalThis.sum = (R) => ['right', 'left', 'ledges'].map((tag) => {
  const r = R.filter((q) => q.tag === tag), m = (k, f = Math.max) => { const b = r.reduce((a, q) => (f(a[k], q[k]) === a[k] ? a : q)); return `${k} ${b[k]} (${b.n})`; };
  return tag + ': ' + [m('t'), m('slip'), m('miss'), m('g'), 'over 15 g: ' + (r.filter((q) => q.g > 15).map((q) => q.n + ' ' + q.g.toFixed(0)) + '' || 'none'), m('gTop'), m('joint'), m('inRock'), m('body', Math.min), m('stuck'), m('low', Math.min), m('cross'), tag === 'ledges' ? 'not on top: ' + (r.filter((q) => !q.top).map((q) => q.n) + '' || 'none') : m('x', Math.min)].join(', ');
}).join('\n');
