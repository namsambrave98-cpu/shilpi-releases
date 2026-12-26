// Temporary: what a running Lapin engine makes of one wall sent the ways Shilpi could send it.
const ws = new WebSocket('ws://127.0.0.1:47810/ws');
ws.binaryType = 'arraybuffer';
let next = 0; const waiting = new Map();
ws.onmessage = (e) => {
  let text = e.data;
  if (typeof text !== 'string') { const b = Buffer.from(text); text = b.subarray(8, 8 + b.readUInt32LE(4)).toString(); }
  const m = JSON.parse(text);
  if (m.event) return;
  waiting.get(m.id)?.(m); waiting.delete(m.id);
};
const call = (method, params = {}) => new Promise((done) => { const id = ++next; waiting.set(id, done); ws.send(JSON.stringify({ id, method, params })); });
const run = async (command, args) => { const r = await call('doc.execute', { command, args }); if (r.error) console.log(command, 'ERROR', r.error); return r.result ?? {}; };

const V = []; for (const z of [0, 3000]) for (const [x, y] of [[0, -115], [4000, -115], [4000, 115], [0, 115]]) V.push([x, y, z]);
const Q = [[0, 3, 2, 1], [4, 5, 6, 7], [0, 1, 5, 4], [1, 2, 6, 5], [2, 3, 7, 6], [3, 0, 4, 7]];
const step = (loops) => {
  let s = "ISO-10303-21;\nHEADER;\nFILE_DESCRIPTION((''),'2;1');\nFILE_NAME('','',(''),(''),'','','');\nFILE_SCHEMA(('AUTOMOTIVE_DESIGN'));\nENDSEC;\nDATA;\n#1=(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.));\n";
  let n = 2; const first = n;
  for (const p of V) s += `#${n++}=CARTESIAN_POINT('',(${p.map((c) => c.toFixed(6)).join(',')}));\n`;
  const faces = [];
  for (const l of loops) { s += `#${n}=POLY_LOOP('',(${l.map((i) => '#' + (first + i)).join(',')}));\n#${n + 1}=FACE_OUTER_BOUND('',#${n},.T.);\n#${n + 2}=FACE('',(#${n + 1}));\n`; faces.push('#' + (n + 2)); n += 3; }
  s += `#${n}=CLOSED_SHELL('',(${faces.join(',')}));\n#${n + 1}=FACETED_BREP('',#${n});\nENDSEC;\nEND-ISO-10303-21;\n`;
  return Buffer.from(s).toString('base64');
};
const triangles = Q.flatMap(([a, b, c, d]) => [[a, b, c], [a, c, d]]);

async function tryIt(title, make) {
  console.log('\n=== ' + title);
  await call('project.new');
  const ids = await make();
  const c = await call('doc.query', { name: 'studio.classify', args: { ids } });
  console.log('classify', JSON.stringify(c.result ?? c.error));
  const r = await run('studio.bimify', { items: ids.map((id) => ({ id, class: 'IfcWall', native: true })) });
  console.log('bimify', JSON.stringify(r));
}
const imported = (loops, asReferences) => async () => {
  const r = await run('studio.importStep', { data: step(loops), name: 'Shilpi.step', asReferences });
  console.log('import', JSON.stringify({ made: r.made, references: r.references, kept: r.kept, triangles: r.triangles, faces: r.faces, units: r.units }));
  await run('group.remove', { ids: r.ids });
  return r.ids;
};
ws.onopen = async () => {
  console.log(JSON.stringify((await call('engine.hello')).result));
  await tryIt('triangles, reference', imported(triangles, true));
  await tryIt('six faces, reference', imported(Q, true));
  await tryIt('triangles, studio solid', imported(triangles, false));
  await tryIt('control: a box drawn in Lapin', async () => [(await run('studio.primitive', { shape: 'box', at: [0, 0, 0], width: 4, length: 0.23, height: 3 })).id]);
  ws.close(); process.exit(0);
};
ws.onerror = (e) => { console.log('socket error', e.message ?? e); process.exit(1); };
setTimeout(() => { console.log('timeout'); process.exit(1); }, 120000);
