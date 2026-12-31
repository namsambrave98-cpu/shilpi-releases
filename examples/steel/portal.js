// A five bay portal frame shed in structural steel: grid, columns, rafters, ties, connections,
// numbering, drawings and cutting files in one script.
//   design-studio-cli script examples/steel/portal.js -o portal.akr -o portal.ifc
const bays = 5, bay = 6000, span = 12000, eaves = 6000, rise = 1000;

steel.grid({x: `0 ${bays}*${bay}`, y: `0 ${span / 2} ${span / 2}`, z: `0 ${eaves} ${eaves + rise}`, labelsY: 'A B C'});

const frames = [];
for (let i = 0; i <= bays; i++) {
  const x = i * bay;
  const left = steel.column([x, 0], {profile: 'ISMB400', top: eaves, bottom: 0, rotation: 'Top'});
  const right = steel.column([x, span], {profile: 'ISMB400', top: eaves, bottom: 0, rotation: 'Top'});
  const r1 = steel.beam([x, 0, eaves], [x, span / 2, eaves + rise], {profile: 'ISMB300', depth: 'Behind'});
  const r2 = steel.beam([x, span, eaves], [x, span / 2, eaves + rise], {profile: 'ISMB300', depth: 'Behind'});
  steel.connect(40, left, r1);   // haunched knee
  steel.connect(40, right, r2);
  steel.connect(106, r1, r2);    // haunched apex
  steel.detail(1004, left, [x, 0, 0]);
  steel.detail(1004, right, [x, span, 0]);
  frames.push({left, right, r1, r2});
}
// Eaves ties between the columns, down from the rafters.
for (let i = 0; i < bays; i++) {
  for (const y of [0, span]) {
    const tie = steel.beam([i * bay, y, eaves - 600], [(i + 1) * bay, y, eaves - 600], {profile: 'ISMB200', name: 'TIE'});
    const a = y === 0 ? frames[i].left : frames[i].right;
    const b = y === 0 ? frames[i + 1].left : frames[i + 1].right;
    steel.connect(146, a, tie);
    steel.connect(146, b, tie);
  }
}
steel.number();
steel.draw('All');
const problems = steel.check();
print(steel.report('material').rows.map(r => r.join('  ')).join('\n'));
print(problems.length ? JSON.stringify(problems.slice(0, 6)) : 'No problems');
({parts: steel.parts().length, components: steel.joints().length, drawings: steel.drawings().length, problems: problems.length})
