#!/usr/bin/env node
// The Sketch page without a browser, for tests: its real scripts with a stand-in for the page around them.
//   node tests/sketch_page.mjs <folder of index.html>
// Takes the calls Design Studio sends (app/sketch/js/ai.js) a line each and answers a line each. With the
// npm package @napi-rs/canvas to be found, pictures are real ones; without it they are one white dot.
import { createInterface } from 'node:readline';
import { readFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { join } from 'node:path';
import vm from 'node:vm';

const folder = process.argv[2];
let canvas = null;
try {
  canvas = createRequire(process.env.SKETCH_CANVAS ? join(process.env.SKETCH_CANVAS, 'x.js') : import.meta.url)('@napi-rs/canvas');
} catch { /* without pictures */ }

const noop = () => {};
const dot = 'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8/5+hHgAHggJ/PchI7wAAAABJRU5ErkJggg==';
function drawingContext() {
  return new Proxy({}, {
    get: (t, k) => k === 'measureText' ? s => ({ width: String(s).length * 7 }) : k === 'getImageData' ? (x, y, w, h) => ({ data: new Uint8ClampedArray(w * h * 4) })
      : k === 'createImageData' ? (w, h) => ({ data: new Uint8ClampedArray(w * h * 4) }) : k in t ? t[k] : noop,
    set: (t, k, v) => (t[k] = v, true),
  });
}
class Element {
  constructor(tag) {
    this.tagName = tag.toUpperCase();
    this.style = { setProperty: noop };
    this.dataset = {}, this.children = [], this.hidden = false, this.value = '';
    this.classList = { set: new Set(), add(...c) { c.forEach(x => this.set.add(x)) }, remove(...c) { c.forEach(x => this.set.delete(x)) }, toggle(c, on) { (on ?? !this.set.has(c)) ? this.set.add(c) : this.set.delete(c) }, contains(c) { return this.set.has(c) } };
  }
  append(...k) { this.children.push(...k) }
  appendChild(k) { this.children.push(k); return k }
  insertBefore(k) { this.children.push(k); return k }
  prepend(...k) { this.children.unshift(...k) }
  replaceChildren(...k) { this.children = k }
  setAttribute(k, v) { this[k] = v }
  getAttribute(k) { return this[k] ?? null }
  removeAttribute(k) { delete this[k] }
  toggleAttribute() {}
  addEventListener() {}
  removeEventListener() {}
  querySelector() { return null }
  querySelectorAll() { return [] }
  closest() { return null }
  contains() { return false }
  remove() {}
  focus() {}
  blur() {}
  click() {}
  animate() {}
  setPointerCapture() {}
  scrollIntoView() {}
  getBoundingClientRect() { return { left: 0, top: 0, width: 300, height: 300, right: 300, bottom: 300 } }
  getContext() { return this.context ??= drawingContext() }
  toDataURL() { return dot }
}
const make = tag => tag === 'canvas' && canvas ? Object.assign(canvas.createCanvas(1, 1), { style: {}, addEventListener: noop }) : new Element(tag);
const byId = new Map();
const documentStandIn = Object.assign(new Element('document'), {
  getElementById: id => byId.get(id) ?? (byId.set(id, make(id === 'screen' || id === 'over' ? 'canvas' : 'div')), byId.get(id)),
  createElement: make, createElementNS: (_, t) => make(t), createTextNode: t => t, body: new Element('body'), head: new Element('head'), documentElement: new Element('html'), activeElement: null, hidden: false,
});

// Enough of IndexedDB for the shelf of sketches.
const shelves = { docs: new Map(), meta: new Map() };
const later = f => setTimeout(f, 0);
const store = name => {
  const s = shelves[name], ask = v => ({ result: v });
  return { put: (v, k) => (s.set(k ?? v.id, structuredClone(v)), ask()), get: k => ask(structuredClone(s.get(k))), getAll: () => ask([...s.values()].map(v => structuredClone(v))), delete: k => (s.delete(k), ask()) };
};
const indexedDB = { open: () => { const r = { result: { transaction: n => { const t = { objectStore: store }; later(() => t.oncomplete?.()); return t } } }; later(() => r.onsuccess?.()); return r } };

const page = { document: documentStandIn, indexedDB, console, setTimeout, clearTimeout, setInterval, clearInterval, structuredClone, performance, URL, Blob, TextEncoder, TextDecoder, Path2D: canvas?.Path2D ?? class { moveTo() {} lineTo() {} quadraticCurveTo() {} closePath() {} arc() {} rect() {} ellipse() {} addPath() {} },
  innerWidth: 1600, innerHeight: 1000, devicePixelRatio: 1, screen: { width: 1600, height: 1000 }, navigator: {}, localStorage: { getItem: () => null, setItem: noop }, requestAnimationFrame: f => setTimeout(() => f(performance.now()), 0), cancelAnimationFrame: clearTimeout,
  matchMedia: () => ({ matches: false, addEventListener: noop }), addEventListener: noop, removeEventListener: noop, getComputedStyle: () => ({ getPropertyValue: () => '' }),
  // decode() never ends, as in a real page that is not on the screen
  Image: canvas ? class extends canvas.Image { decode() { return new Promise(() => {}) } get naturalWidth() { return this.width } get naturalHeight() { return this.height } }
    : class { naturalWidth = 100; naturalHeight = 80; decode() { return new Promise(() => {}) } set src(v) { later(() => this.onload?.()) } } };
page.window = page.self = page.globalThis = page;
vm.createContext(page);
for (const [, name] of readFileSync(join(folder, 'index.html'), 'utf8').matchAll(/<script src="([^"]+)"/g))
  vm.runInContext(readFileSync(join(folder, name), 'utf8'), page, { filename: name });

const say = s => process.stdout.write(s + '\n');
const ready = new Promise((res, rej) => { let n = 0; const look = () => documentStandIn.body.classList.contains('ready') ? res() : ++n > 200 ? rej(new Error('the page did not start')) : setTimeout(look, 25); look() });
await ready;
page.fromProgram = m => vm.runInContext('aiAsked', page)(m, say);
// {"test":"code"} runs in the page: a person's own drawing, for the tests.
for await (const line of createInterface({ input: process.stdin })) {
  const m = JSON.parse(line);
  if (m.test) { let r; try { r = { ok: true, result: await vm.runInContext(m.test, page) ?? null } } catch (e) { r = { ok: false, error: String(e) } } say(JSON.stringify(r)) }
  else page.fromProgram(m);
}
process.exit(0);
