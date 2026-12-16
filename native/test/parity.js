// The prototype's side of parity.cpp. In the prototype page's console: fetch and eval this, then compare(await (await fetch('_cpp.txt')).text())
globalThis.compare = (cpp) => {
  const runs = [['Othello', 0, 90, 12, [[0, 1], [1, 0], [-0.7071, -0.7071], [0, 0]]], ['Dana', 0, 120, 12, [[0, 1], [1, 0], [-0.7071, -0.7071], [0, 0]]],
    ['Dana', 2, 90, 16, [[1, 0], [1, 0], [1, 0], [1, 0]]], ['Othello', 3, 90, 28, [[0, 1], [0, 1], [0, 1], [0, 1]]], ['Tarte', 3, 90, 20, [[0, 1], [0, 1], [0.7071, 0.7071], [0, 1]]]];
  const want = cpp.trim().split('\n').map((l) => l.trim()), out = []; let k = 0;
  for (const [who, scene, slope, secs, dirs] of runs) {
    const c = new Climb.Climber(RIGS[who], { ...Climb.defaults(), course: scene, slope }), N = secs * 60; let worst = 0, first = null;
    for (let i = 0; i < N; i++) {
      c.update(1 / 60, dirs[Math.floor((i * 4) / N)]);
      if ((i + 1) % Math.floor(N / 8) === 0) {
        const p = [c.toWorld(c.pose.pelvis), c.toWorld(c.pose.limbs[0].mid), c.toWorld(c.pose.limbs[3].end)].flat(), q = want[k++].split(/[ |]+/).slice(3).map(Number);
        const d = Math.max(...p.map((v, j) => Math.abs(v - q[j]))); worst = Math.max(worst, d); if (d > 0.01 && first === null) first = [i + 1, d.toFixed(3)];
      }
    }
    out.push(`${who} scene ${scene}: worst difference ${worst.toFixed(4)} cm${first ? ', first at frame ' + first : ''}`);
  }
  return out.join('\n');
};
