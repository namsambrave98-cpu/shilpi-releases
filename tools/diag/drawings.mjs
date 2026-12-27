// Temporary: how a running Lapin engine takes back a step, and what its plan DXF holds.
import { readFileSync } from 'node:fs';
const ws = new WebSocket('ws://127.0.0.1:47810/ws');
ws.binaryType = 'arraybuffer';
let next = 0; const waiting = new Map(); let events = [];
ws.onmessage = (e) => {
  let text = e.data;
  if (typeof text !== 'string') { const b = Buffer.from(text); text = b.subarray(8, 8 + b.readUInt32LE(4)).toString(); }
  const m = JSON.parse(text);
  if (m.event) { events.push(m); return; }
  waiting.get(m.id)?.(m); waiting.delete(m.id);
};
const call = async (method, params = {}) => {
  const r = await new Promise((done) => { const id = ++next; waiting.set(id, done); ws.send(JSON.stringify({ id, method, params })); });
  if (r.error) console.log(method, params.command ?? params.name ?? '', 'ERROR', r.error);
  return r;
};
const run = async (command, args) => (await call('doc.execute', { command, args })).result ?? {};
const count = (nodes) => nodes.reduce((c, n) => ((c[n.type] = (c[n.type] ?? 0) + 1), c), {});
const look = async (title) => {
  events = [];
  const r = await call('doc.nodes');
  console.log(title, '\n  answer', JSON.stringify(count(r.result?.nodes ?? [])), '\n  events',
    JSON.stringify(events.map((e) => [e.event, count(e.data?.nodes ?? []), (e.data?.removed ?? []).length])), '\n  keys', Object.keys(r.result ?? {}).join(','), 'dirty', r.result?.state?.dirty);
  return [...(r.result?.nodes ?? []), ...events.flatMap((e) => e.data?.nodes ?? [])];
};
ws.onopen = async () => {
  await call('engine.hello');
  await call('project.new');
  const nodes = await look('new project');
  const floor = nodes.find((n) => n.type === 'IfcBuildingStorey');
  console.log('floor', floor?.id, floor?.name);
  const view = 'plan:' + floor.id;
  const make = async () => {
    const d = await run('drafting.draw', { viewId: view, layer: '0', shape: { type: 'polyline', pts: [[0, 0], [5, 0], [5, 4], [0, 4]], closed: true } });
    const args = { viewId: view, ids: [d.ids[0]], converter: 'walls', options: {} };
    console.log('preview', JSON.stringify((await call('doc.query', { name: 'drafting.convertPreview', args })).result));
    console.log('convert', JSON.stringify(await run('drafting.convert', { ...args, keep: false })));
  };
  console.log('begin', JSON.stringify((await call('doc.begin', { label: 'count' })).result));
  await make();
  events = [];
  const back = await call('doc.rollback');
  console.log('rollback', JSON.stringify(back.result), back.error ?? '', 'events before reply', events.map((e) => e.event).join(','));
  await look('after rollback');
  await look('after rollback, again');
  await call('doc.begin', { label: 'make' });
  await make();
  await call('doc.commit');
  await look('after commit');
  for (const profile of ['round-trip', 'classic']) {
    const path = `/tmp/plan-${profile}.dxf`;
    console.log('export', JSON.stringify((await call('export.dxf', { id: view, profile, path })).result));
    try {
      const lines = readFileSync(path, 'latin1').split(/\r?\n/);
      const kinds = {}; let section = '';
      for (let i = 0; i + 1 < lines.length; i += 2) {
        if (lines[i].trim() === '2' && lines[i - 1]?.trim() === 'SECTION') section = lines[i + 1];
        if (lines[i].trim() === '0') kinds[section + ':' + lines[i + 1]] = (kinds[section + ':' + lines[i + 1]] ?? 0) + 1;
      }
      console.log(profile, JSON.stringify(kinds));
      const at = lines.indexOf('ENTITIES');
      console.log(lines.slice(at, at + 120).join('|'));
    } catch (e) { console.log(String(e)); }
  }
  ws.close(); process.exit(0);
};
ws.onerror = (e) => { console.log('socket error', e.message ?? e); process.exit(1); };
setTimeout(() => { console.log('timeout'); process.exit(1); }, 120000);
