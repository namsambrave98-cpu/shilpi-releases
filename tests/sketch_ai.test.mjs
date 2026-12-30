// The AI side of the Sketch page (app/sketch/js/ai.js). Run: node --test tests/sketch_ai.test.mjs
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { createInterface } from 'node:readline';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';

const here = dirname(fileURLToPath(import.meta.url));
function open(t) {
  const p = spawn(process.execPath, [join(here, 'sketch_page.mjs'), join(here, '../app/sketch')], { stdio: ['pipe', 'pipe', 'inherit'] });
  t.after(() => p.kill());
  const waiting = [];
  createInterface({ input: p.stdout }).on('line', l => waiting.shift()(JSON.parse(l)));
  const send = m => new Promise(r => { waiting.push(r); p.stdin.write(JSON.stringify(m) + '\n') });
  let id = 0;
  return {
    async ask(op, args = {}) { const r = await send({ type: 'ai', id: ++id, op, args }); assert.equal(r.id, id); if (!r.ok) throw new Error(r.error); return r.result },
    async person(code) { const r = await send({ test: code }); if (!r.ok) throw new Error(r.error); return r.result },
    end: () => p.stdin.end(),
  };
}
const near = (a, b, by = 0.6) => a.forEach((v, i) => Array.isArray(v) ? near(v, b[i], by) : assert.ok(Math.abs(v - b[i]) <= by, `${JSON.stringify(a)} is not ${JSON.stringify(b)}`));

test('what is drawn comes back with the same numbers', async t => {
  const s = open(t);
  const made = await s.ask('add', { list: [
    { type: 'line', from: [0, 0], to: [3000, 0], layer: 'Walls', color: '#ff0000' }, { type: 'rect', at: [100, 100], w: 900, h: 600 },
    { type: 'circle', center: [2000, 1000], radius: 450 }, { type: 'ellipse', center: [0, 2000], rx: 800, ry: 300 }, { type: 'arc', center: [0, 0], radius: 900, start: 0, end: 90 },
    { type: 'polyline', points: [[0, 0], [1000, 0], [1000, 1000]] }, { type: 'polyline', points: [[0, 0], [1000, 0], [500, 800]], closed: true },
    { type: 'text', at: [500, 400], text: 'Kitchen', height: 200 }, { type: 'dimension', from: [0, 0], to: [3000, 0] }, { type: 'fill', points: [[0, 0], [1000, 0], [1000, 1000]] }] });
  assert.equal(made.length, 10);
  assert.deepEqual(await s.ask('commit', { key: 'a' }), { changed: true });
  const o = Object.fromEntries((await s.ask('objects')).map(x => [x.id, x])), at = i => o[made[i]];
  assert.equal(at(0).type, 'line'), near(at(0).points, [[0, 0], [3000, 0]]), assert.equal(at(0).color, '#ff0000'), assert.equal(at(0).layer, 'Walls');
  assert.equal(at(1).type, 'polyline'), assert.equal(at(1).closed, true), near(at(1).points, [[100, 100], [1000, 100], [1000, 700], [100, 700]]);
  assert.equal(at(2).type, 'circle'), near([...at(2).center, at(2).radius], [2000, 1000, 450], .01);   // exact: it may go to a laser
  assert.equal(at(3).type, 'ellipse'), near([at(3).rx, at(3).ry], [800, 300], .01);
  assert.equal(at(4).type, 'arc'), near([at(4).points[0], at(4).points[2]], [[900, 0], [0, 900]]), near([Math.hypot(...at(4).points[1])], [900]);
  assert.equal(at(5).closed, false), near(at(5).points, [[0, 0], [1000, 0], [1000, 1000]]);
  assert.equal(at(6).closed, true), assert.equal(at(6).points.length, 3);
  assert.equal(at(7).text, 'Kitchen'), near([...at(7).at, at(7).height], [500, 400, 200]);
  near([at(8).length], [3000]);
  assert.equal(at(9).type, 'fill');
  const i = await s.ask('info');
  assert.equal(i.layers.Walls, '1');
  s.end();
});

test('one script is one undo, a failed one leaves nothing, and the person\'s strokes stay', async t => {
  const s = open(t);
  await s.person(`addItems([{id:nid(),t:'s',b:'dynamic',o:{},c:null,size:3,op:1,pts:sample({x:0,y:0},{x:200,y:90})}]);0`);
  const count = async () => (await s.ask('objects')).length;
  assert.equal(await count(), 1);
  await s.ask('add', { list: [{ type: 'line', from: [0, 0], to: [1000, 0] }] });
  await s.ask('add', { list: [{ type: 'line', from: [0, 500], to: [1000, 500], layer: 'New' }] });
  await s.ask('commit', { key: 'ai1' });
  assert.equal(await count(), 3);
  assert.equal(await s.person('undoStack.length'), 2);   // the person's stroke and the script
  await s.ask('add', { list: [{ type: 'circle', center: [0, 0], radius: 100 }] });
  await assert.rejects(s.ask('add', { list: [{ type: 'cube' }] }), /type is line/);
  await s.ask('rollback');
  assert.equal(await count(), 3);
  assert.equal(await s.person('undoStack.length'), 2);
  await assert.rejects(s.ask('undo', { key: 'other' }), /not yours/);
  await s.ask('undo', { key: 'ai1' });
  assert.equal(await count(), 1);
  assert.equal((await s.ask('info')).layers.New, undefined);
  await assert.rejects(s.ask('undo', { key: 'ai1' }), /not yours/);
  await s.person('doRedo();0');
  assert.equal(await count(), 3);
  s.end();
});

test('changing, erasing, layers and locks', async t => {
  const s = open(t);
  const [a, b] = await s.ask('add', { list: [{ type: 'line', from: [0, 0], to: [1000, 0] }, { type: 'text', at: [0, 0], text: 'one', height: 100 }] });
  await s.ask('change', { ids: [a], what: { move: [0, 500], color: '#00aa00', layer: 'Moved' } });
  await s.ask('change', { ids: [a], what: { turn: 90, about: [0, 500] } });
  await s.ask('change', { ids: [b], what: { text: 'two' } });
  let o = await s.ask('objects');
  near(o.find(x => x.id === a).points, [[0, 500], [0, 1500]]);
  assert.equal(o.find(x => x.id === a).layer, 'Moved'), assert.equal(o.find(x => x.id === b).text, 'two');
  await s.ask('layer', { name: 'Moved', what: { locked: true } });
  await assert.rejects(s.ask('erase', { ids: [a] }), /locked/);
  await s.ask('layer', { name: 'Moved', what: { locked: false } });
  await s.ask('erase', { ids: [a] });
  await s.ask('commit', { key: 'k' });
  assert.equal((await s.ask('objects')).length, 1);
  await assert.rejects(s.ask('erase', { ids: ['s9999'] }), /not in this sketch/);
  s.end();
});

test('sketches of their own, and a taken-back new one goes', async t => {
  const s = open(t);
  const first = (await s.ask('info')).name;
  await s.ask('new', { name: 'Plan B' });
  await s.ask('add', { list: [{ type: 'rect', at: [0, 0], w: 500, h: 500 }] });
  await s.ask('commit', { key: 'k' });
  assert.equal((await s.ask('info')).name, 'Plan B');
  await s.ask('open', { name: first });
  await s.ask('commit', { key: 'k2' });
  assert.equal((await s.ask('objects')).length, 0);
  await s.ask('new', { name: 'Gone' });
  await s.ask('rollback');
  const i = await s.ask('info');
  assert.equal(i.name, first), assert.deepEqual([...i.sketches].sort(), [first, 'Plan B'].sort());
  s.end();
});

test('a hand-drawn shape is made exact when asked, and the scale counts', async t => {
  const s = open(t);
  await s.ask('setup', { scale: '1 m' });
  await s.ask('commit', { key: 'k' });
  // 4 by 3 squares, by an unsteady hand
  await s.person(`doc.snap=false;(()=>{const c=[[0,0],[160,2],[158,120],[1,121],[0,1]],p=[];for(let i=0;i<4;i++)for(let j=0;j<30;j++){const t=j/30;p.push({x:c[i][0]+(c[i+1][0]-c[i][0])*t+Math.sin(j)*.8,y:c[i][1]+(c[i+1][1]-c[i][1])*t+Math.cos(j)*.8,p:.5,t:0})}addItems([{id:nid(),t:'s',b:'dynamic',o:{},c:null,size:3,op:1,pts:p}])})();0`);
  const [raw] = await s.ask('objects'), [tidy] = await s.ask('objects', { tidy: true });
  assert.equal(raw.type, 'freehand');
  assert.equal(tidy.type, 'polyline'), assert.equal(tidy.closed, true), assert.equal(tidy.points.length, 4);
  const xs = tidy.points.map(p => p[0]), ys = tidy.points.map(p => p[1]);
  near([Math.max(...xs) - Math.min(...xs), Math.max(...ys) - Math.min(...ys)], [4000, 3000], 90);
  s.end();
});
