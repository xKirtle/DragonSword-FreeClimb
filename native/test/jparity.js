// The prototype's side of jparity_test.cpp. In the prototype page's console: fetch and eval this, then jcompare(text of the port's output)
globalThis.jcompare = (cpp) => {
  const runs = [['Othello', 0, 90, [0, 1]], ['Dana', 0, 125, [0, 1]], ['Tarte', 0, 90, [1, 0]], ['Dana', 2, 90, [1, 0]], ['Othello', 0, 110, [-0.7, 0.7]], ['Tarte', 0, 70, [0.7, 0.7]],
    ['Othello', 3, 90, [0, 1]], ['Tarte', 3, 90, [0, 1]], ['Dana', 3, 90, [0, 1]]];      // (scene 3: up to the top, from 160 and 40 frames before it would climb over)
  const want = cpp.trim().split('\n').map((l) => l.trim()), out = []; let k = 0;
  for (const [who, scene, slope, stick] of runs) for (const before of scene === 3 ? [160, 40] : [160]) {
    const c = new Climb.Climber(RIGS[who], { ...Climb.defaults(), course: scene, slope }); let climb = 150;
    if (scene === 3) { const t = new Climb.Climber(RIGS[who], { ...Climb.defaults(), course: scene, slope }); for (climb = 0; !t.top; climb++) t.update(1 / 60, [0, 1]); climb -= before; }
    for (let i = 0; i < climb; i++) c.update(1 / 60, [0, 1]);
    for (let i = 0; i < 30; i++) c.update(1 / 60, [0, 0]);
    const J = Jump.start(c, stick); let worst = 0, first = null, clock = 0;
    for (let i = 0; i <= 20; i++) {
      const o = J.leap.at(i / 20), p = [o.pelvis, o.chest, ...o.limbs.flatMap((l) => [l.mid, l.end])].flat(), q = want[k++].split(' ').slice(3).map(Number);
      const d = Math.max(...p.map((v, j) => Math.abs(v - q[j]))); worst = Math.max(worst, d); if (d > 0.01 && first === null) first = [i, d.toFixed(3)];
      clock = Math.max(clock, Math.abs(Jump.hung(i * 0.09, J.leap.over) - q[q.length - 1]));
    }
    out.push(`${who} scene ${scene} slope ${slope}${J.next.top ? ' (lands going over the top)' : ''}: worst difference ${worst.toFixed(4)} cm${first ? ', first at step ' + first : ''}; clock ${clock.toFixed(5)}`);
  }
  return out.join('\n');
};
