// run_script: what a script finds in Akriti, and how its calls become commands.
#include "toolbox_impl.hpp"

#include <akriti/annotation.hpp>
#include <akriti/ai/js.hpp>
#include <akriti/bim_view.hpp>
#include <akriti/draft/files.hpp>
#include <akriti/geometry.hpp>
#include <akriti/history.hpp>
#include <akriti/io.hpp>

#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp_Face.hxx>
#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace ak::ai {

using namespace detail;
namespace fs = std::filesystem;

namespace {

// The part of the script language that is Akriti's. One native function; the rest is here, where names cost nothing.
constexpr const char* kPrelude = R"JS((() => {
const N = globalThis.__n;
delete globalThis.__n;
let sending = false;
const pack = v => { sending = true; try { return JSON.stringify(v) } finally { sending = false } };
const call = (f, ...a) => {
  const r = N(f, pack(a.map(x => x === undefined ? null : x)));
  return r === undefined ? undefined : JSON.parse(r);
};
const three = ['kind','name','layer','color','box','center','volume','area','length','normal','start','end','text','material','ifc','level','groups','closed','info'];
const two = ['kind','type','layer','color','linetype','lineweight','box','center','points','closed','radius','length','area','text','height','rotation','block','attributes','pattern','space','info'];
class Thing {
  #r;
  constructor(r) { this.#r = r }
  get id() { return this.#r }
  toJSON() { return sending ? {$o: this.#r} : this.#r }
  toString() { return this.#r }
  face(n) { return wrap(this.#r + '.f' + n) }
  edge(n) { return wrap(this.#r + '.e' + n) }
  get faces() { return call('parts', this.#r, 'f').map(wrap) }
  get edges() { return call('parts', this.#r, 'e').map(wrap) }
}
class Drawn extends Object {
  #r;
  constructor(r) { super(); this.#r = r }
  get id() { return this.#r }
  toJSON() { return sending ? {$o: this.#r} : this.#r }
  toString() { return this.#r }
  at(p) { return {$o: this.#r, at: p} }
}
const props = (C, names, get, set) => { for (const k of names) Object.defineProperty(C.prototype, k,
  {get() { return call(get, this.id, k) }, set(v) { call(set, this.id, k, v) }}) };
props(Thing, three, 'get', 'set');
props(Drawn, two, 'dget', 'dset');
const wrap = r => r[0] === 'd' ? new Drawn(r) : new Thing(r);
const result = r => {
  const l = (r.made.length ? r.made : r.changed || []).map(wrap);
  return l.length === 1 ? l[0] : l.length ? l : r.said;
};
const family = (f, own) => new Proxy(own, {get: (t, k) => k in t || typeof k !== 'string' ? t[k] : (...a) => result(call(f, k, a))});
const pick = (f, q) => typeof q === 'function' ? call(f, {}).map(wrap).filter(q) : call(f, q || {}).map(wrap);
const drawn = s => call('sketch', 'add', {list: [].concat(s)});
const shape = (type, o, more) => drawn({...more, type, ...o})[0];
const ids = l => [].concat(l).map(x => x && x.id || x);
const sketch = {
  info: () => call('sketch', 'info', {}),
  objects: q => typeof q === 'function' ? call('sketch', 'objects', {}).filter(q) : call('sketch', 'objects', q || {}),
  add: l => drawn(l),
  line: (a, b, o) => shape('line', {from: a, to: b}, o),
  rect: (at, w, h, o) => shape('rect', {at, w, h}, o),
  polyline: (points, o) => shape('polyline', {points}, o),
  freehand: (points, o) => shape('freehand', {points}, o),
  circle: (center, radius, o) => shape('circle', {center, radius}, o),
  ellipse: (center, rx, ry, o) => shape('ellipse', {center, rx, ry}, o),
  arc: (center, radius, start, end, o) => shape('arc', {center, radius, start, end}, o),
  text: (at, text, o) => shape('text', {at, text}, o),
  dimension: (a, b, o) => shape('dimension', {from: a, to: b}, o),
  fill: (points, o) => shape('fill', {points}, o),
  change: (l, what) => call('sketch', 'change', {ids: ids(l), what}),
  erase: l => call('sketch', 'erase', {ids: ids(l)}),
  layer: (name, what) => call('sketch', 'layer', {name, what: what || {}}),
  setup: o => call('sketch', 'setup', o || {}),
  new: name => call('sketch', 'new', {name}),
  open: name => call('sketch', 'open', {name}),
  over: (view, o) => call('sketchover', view || 'active', o || {}),
  toDraft: (q, o) => {
    const {layer = 'Sketch', tidy = true} = o || {}, made = [];
    draft.layer(layer, {});
    const put = r => { for (const x of [].concat(r)) if (x instanceof Drawn) x.layer = layer, made.push(x) };
    for (const s of call('sketch', 'objects', {...(q || {}), tidy})) {
      const p = s.points;
      if (s.type === 'line') put(draft.LINE(p[0], p[1]));
      else if (s.type === 'circle') put(draft.CIRCLE(s.center, s.radius));
      else if (s.type === 'ellipse') put(draft.ELLIPSE('C', s.center, [s.center[0] + s.rx, s.center[1]], s.ry));
      else if (s.type === 'arc') put(draft.ARC(p[0], p[1], p[2]));
      else if (s.type === 'text') put(draft.TEXT(s.at, s.height, s.angle, s.text));
      else if (s.type === 'dimension') put(draft.DIMALIGNED(p[0], p[1], p[0]));
      else if (p && p.length > 1) put(s.closed || s.type === 'fill' ? draft.PLINE(...p, 'C') : draft.PLINE(...p));
    }
    return made;
  },
};
// Structural steel: what changes the model is a Structural command; what reads it is asked natively.
const cmd = (name, ...a) => globalThis.cad[name](...a);
const named = {onPlane: 'OnPlane', onPlaneOffset: 'OnPlaneOffset', rotationOffset: 'RotationOffset', depthOffset: 'DepthOffset', startDx: 'StartDx', cutLength: 'CutLength', slotX: 'SlotX', slotY: 'SlotY', slotIn: 'SlotIn', labelsX: 'LabelsX', labelsY: 'LabelsY', labelsZ: 'LabelsZ'};
const opts = o => Object.fromEntries(Object.entries(o || {}).map(([k, v]) => [named[k] || k[0].toUpperCase() + k.slice(1), Array.isArray(v) ? v.join(' ') : typeof v === 'boolean' ? (v ? 'Yes' : 'No') : String(v)]));
const settings = o => ({Set: Object.entries(o || {}).map(([k, v]) => k + ':' + v).join(';')});
const q = (what, a) => call('steelquery', what, a || {});
const one = r => wrap(String([].concat(r)[0].id || [].concat(r)[0]));
const many = r => [].concat(r).map(x => wrap(String(x.id || x)));
const steel = {
  grid: (o = {}) => { const {at, ...rest} = o; return one(cmd('SteelGrid', at || [0, 0, 0], opts(rest))); },
  column: (at, o = {}) => one(cmd('SteelColumn', [at[0], at[1], at[2] || 0], null, opts(o))),
  beam: (a, b, o) => one(cmd('SteelBeam', a, b, opts(o))),
  brace: (a, b, o) => one(cmd('SteelBrace', a, b, opts(o))),
  polybeam: (points, o) => one(cmd('SteelPolyBeam', ...points, null, opts(o))),
  plate: (points, o) => one(cmd('SteelPlate', ...points, null, opts(o))),
  bolts: (main, others, at, dir, o) => one(cmd('SteelBolt', main, [].concat(others), at, dir, opts(o))),
  weld: (main, others, o) => one(cmd('SteelWeld', main, [].concat(others), opts(o))),
  connect: (number, main, others, o) => {
    const many2 = Array.isArray(others) && others.length > 1;   // a list ends itself
    const made = many(cmd('SteelConnect', number, main, many2 ? others : [].concat(others)[0], settings(o)));
    return q('get', {object: made[0].id});
  },
  autoConnect: objects => { cmd('SteelAutoConnect', objects ? [].concat(objects) : null); return q('joints'); },
  detail: (number, part, at, o) => q('get', {object: many(cmd('SteelDetail', number, part, at, settings(o)))[0].id}),
  set: (objects, values) => { for (const [k, v] of Object.entries(values)) cmd('SteelModify', [].concat(objects), k === 'klass' ? 'class' : k, String(v)); },
  setJoint: (joints, values) => { cmd('SteelJointSettings', [].concat(joints), typeof values === 'string' ? {Settings: values} : settings(values)); },
  savedSettings: number => q('savedSettings', {number}),
  saveSettings: (number, name, joint) => { if (q('get', {object: joint}).component !== number) throw Error('that is not a component ' + number); cmd('SteelSaveSettings', joint, name); },
  fit: (part, a, b) => cmd('SteelFit', part, a, b),
  lineCut: (part, a, b, side) => cmd('SteelLineCut', part, a, b, side),
  polygonCut: (part, points) => cmd('SteelPolygonCut', part, ...points, null),
  partCut: (part, cutter, o) => cmd('SteelPartCut', part, cutter, opts(o)),
  chamfer: (plate, corner, size) => cmd('SteelChamfer', plate, corner, size),
  removeCuts: parts => cmd('SteelRemoveCuts', [].concat(parts)),
  split: (part, at) => one(cmd('SteelSplit', part, at)),
  combine: (a, b) => { cmd('SteelCombine', [a, b]); return wrap(String(a.id || a)); },
  swapEnds: parts => cmd('SteelSwapEnds', [].concat(parts)),
  line: (a, b) => one(cmd('SteelLine', a, b)),
  assembly: (main, parts) => cmd('SteelMakeAssembly', main, [].concat(parts)),
  explode: joints => cmd('SteelExplode', [].concat(joints)),
  moveHandles: (part, names, by) => cmd('SteelMoveHandle', part, [].concat(names).join(','), [0, 0, 0], by),
  pick: o => { const ids = q('pick', o).map(wrap); globalThis.select(ids); return ids; },
  materials: () => q('materials'),
  boltStandards: () => q('boltStandards'),
  project: o => { if (o) cmd('SteelProject', null, {Project: String(o.name || ''), Client: String(o.client || ''), Job: String(o.number || o.job || '')}); return q('project'); },
  get: object => q('get', {object}),
  count: (filter, by) => q('count', {...(filter || {}), by: by || 'profile'}),
  handles: object => q('handles', {object}),
  moveEnd: (part, end, to) => {
    const h = q('handles', {object: part}).find(x => x.name === end);
    cmd('SteelMoveHandle', part, end, h ? h.at : to, to);
  },
  parts: f => q('parts', f),
  joints: () => q('joints'),
  assemblies: () => q('assemblies'),
  components: words => q('components', {words: words || ''}),
  component: number => q('component', {number}),
  profiles: text => q('profiles', {text: text || ''}),
  report: kind => q('report', {kind: kind || 'assembly'}),
  drawings: () => q('drawings'),
  check: () => q('check'),
  number: (o = {}) => o.preview ? cmd('NumberPreview') : o.only ? cmd('NumberSelected', [].concat(o.only)) : cmd('NumberModified'),
  changeNumber: (part, number, o) => cmd('ChangeNumber', part, number, {Assembly: (o || {}).assembly ? 'Yes' : 'No'}),
  clearNumbers: () => cmd('ClearNumbers'),
  numbering: o => {
    const known = {tolerance: 'tolerance', separator: 'separator', holes: 'holes', name: 'name', names: 'name', partName: 'name', welds: 'welds', bolts: 'bolts', reuseOld: 'reuseOld', beamOrientation: 'beamOrientation', columnOrientation: 'columnOrientation'};
    for (const [k, v] of Object.entries(o || {})) {
      if (!known[k]) throw Error("steel.numbering has no '" + k + "'. It has: " + Object.keys(known).join(', '));
      cmd('NumberingSettings', known[k], typeof v === 'boolean' ? (v ? 'yes' : 'no') : String(v));
    }
    return q('numbering');
  },
  draw: type => cmd('SteelCreateDrawings', type || 'All'),
  issue: (numbers, revision) => cmd('SteelIssueDrawings', numbers === undefined ? 'all' : [].concat(numbers).join(','), String(revision || 'A')),
  deleteDrawings: numbers => cmd('SteelDeleteDrawings', numbers === undefined ? 'all' : [].concat(numbers).join(',')),
  exportDrawings: (folder, how) => cmd('SteelExportDrawings', folder, {Format: 'pdf', ...(typeof how === 'string' ? {Format: how} : opts(how))}),
  exportNc: folder => cmd('ExportNC', folder),
  exportPlates: folder => cmd('ExportPlateDXF', folder),
};
const bimModule = m => new Proxy({}, {get: (_, n) => typeof n !== 'string' ? undefined : a => call('bimrun', m + '.' + n, a || {})});
Object.assign(globalThis, {
  bim: new Proxy({
    run: (n, a) => call('bimrun', n, a || {}),
    query: (n, a) => call('bimquery', n, a || {}),
    model: () => call('bimmodel'),
    objects: f => call('bimobjects', f || {}),
    quantities: id => call('bimquantities', String(id)),
  }, {get: (t, k) => k in t || typeof k !== 'string' ? t[k] : bimModule(k)}),
  cad: family('cad', {line: s => result(call('cadline', s))}),
  draft: family('draft', {
    objects: q => pick('dobjects', q),
    layer: (n, o) => call('dlayer', n, o || {}),
    space: n => call('dspace', n || ''),
    type: s => { const r = call('dtype', String(s)); return {made: r.made.map(wrap), said: r.said} },
    shapes: q => call('dshapes', Array.isArray(q) ? q : q instanceof Drawn ? [q] : pick('dobjects', q)),
    loops: (q, o) => call('dloops', Array.isArray(q) ? q : pick('dobjects', q), o || {}),
    unused: () => call('dunused'),
  }),
  sketch,
  steel,
  screen: n => call('screen', String(n)),
  objects: q => pick('objects', q),
  selected: () => call('selected').map(wrap),
  select: (l, zoom) => call('select', [].concat(l || []), !!zoom),
  object: r => wrap(String(r)),
  layer: (n, o) => call('layer', n, o || {}),
  plane: n => call('plane', n),
  model: () => call('model'),
  find: w => call('find', w || ''),
  nodes: w => call('nodes', w || ''),
  graph: Object.assign(() => call('graph'), {edit: ops => call('graphedit', ops)}),
  open: (p, o) => call('open', p, o || {}),
  save: p => call('save', p === undefined ? '' : p),
  exportTo: (p, o) => call('export', p, o || {}),
  readText: p => call('readtext', p),
  writeText: (p, s) => call('writetext', p, String(s)),
  picture: (p, o) => call('picture', p, o || {}),
  undo: () => call('undo'),
  print: (...a) => call('print', a.map(x => typeof x === 'string' ? x : JSON.stringify(x)).join(' ')),
});
Object.defineProperty(globalThis, 'args', {get: () => call('args'), configurable: true, set(v) { Object.defineProperty(globalThis, 'args', {value: v, writable: true}) }});
globalThis.console = {log: print, warn: print, error: print, info: print};
})())JS";

// Lengths and places as in the 2D drawing, so that a sketch and what is drawn from it lie on each other.
constexpr const char* kSketchHelp =
    "The Sketch screen: a page of its own beside the open files. Lengths in mm of the sketch's scale, y up. Objects are {id,type,layer,...} with points, center, radius, text.\n"
    "sketch.info()  // name, scale, layers, box, the other sketches\n"
    "sketch.objects({layer,type,in:[[x,y],[x,y]],selected,tidy})  // types line, polyline, freehand, circle, ellipse, arc, fill, text, dimension, picture; tidy:true makes exact shapes of hand-drawn ones\n"
    "sketch.line(a,b,o) sketch.rect(corner,w,h,o) sketch.circle(center,r,o) sketch.ellipse(center,rx,ry,o) sketch.arc(center,r,startDeg,endDeg,o) sketch.polyline(points,{closed}) "
    "sketch.freehand(points,o) sketch.text(at,'words',{height,angle}) sketch.dimension(a,b) sketch.fill(points,{color,opacity})  // each gives the new id; o: {layer,color:'#rrggbb',width (of the pen, 2.5),brush,opacity}\n"
    "sketch.add([{type:'line',from,to},{type:'rect',at,w,h},...])  // many at once\n"
    "sketch.change(ids,{color,width,opacity,text,layer,move:[dx,dy],turn:deg,scale,about}) sketch.erase(ids)\n"
    "sketch.layer(name,{on,locked,opacity,current,name,remove}) sketch.setup({name,scale:'1 ft'|'6 in'|'2 ft'|'100 mm'|'500 mm'|'1 m' for one square,paper})\n"
    "sketch.new(name) sketch.open(name)  // before any other change\n"
    "sketch.toDraft({layer,type,in},{layer:'Sketch',tidy:true})  // draws it as exact lines, arcs and circles in the open file, 2D and 3D\n"
    "sketch.over('top',{name})  // a picture of a view of the open file, locked under the sketch, to draw on; sketch.over('draft',{window:[[x,y],[x,y]]}) puts that part of the drawing in its own place\n"
    "see_view with view 'sketch' shows it; exportTo('sketch.png',{view:'sketch'}) saves the picture";

std::string num(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.15g", v);
  if (std::string(b).find('e') != std::string::npos) std::snprintf(b, sizeof b, "%.12f", v);
  return b;
}
bool isObject(const json& j) { return j.is_object() && j.contains("$o"); }
bool looksLikeRef(const std::string& s) { return s.size() > 1 && s[0] == '#' && std::isdigit((unsigned char)s[1]); }
bool looksDrawn(const std::string& s) { return s.size() > 1 && s[0] == 'd' && s.find_first_not_of("0123456789", 1) == std::string::npos; }
bool isRef(const json& j) { return isObject(j) || (j.is_string() && looksLikeRef(j.get<std::string>())); }
std::string refString(const json& j) { return isObject(j) ? j["$o"].get<std::string>() : j.get<std::string>(); }
bool isPoint(const json& j) { return j.is_array() && (j.size() == 2 || j.size() == 3) && std::all_of(j.begin(), j.end(), [](auto& x) { return x.is_number(); }); }
std::string pointText(const json& j) {
  std::string s;
  for (auto& x : j) s += (s.empty() ? "" : ",") + num(x.get<double>());
  return s;
}
std::string textOf(const json& a, std::size_t i, const char* what) {
  if (i >= a.size() || !a[i].is_string()) throw ToolError(std::string(what) + " must be text");
  return a[i].get<std::string>();
}

}  // namespace

// The newest step of the BIM screen's history, by its name and time; empty when there is none.
std::string newestIn(const json& history) {
  return history.contains("undo") && history["undo"].is_array() && !history["undo"].empty() ? history["undo"][0].dump() : std::string();
}

class Script {
 public:
  Script(ToolBox& b, const Caller& c, const std::vector<std::string>& approved, std::string label)
      : box_(b), h_(b.host_), caller_(c), approved_(approved), label_(std::move(label)) {}

  // Everything between begin and keep is one undo step, on both sides.
  void begin() {
    Document& d = h_.doc();
    before_ = d.state().objects;
    picked_.assign(d.selection().begin(), d.selection().end());
    graphBefore_ = h_.graph().toJson();
    noteBefore_ = note();
    content_ = d.contentCounter();
    viewBefore_ = d.view();
    unsaved_ = h_.unsaved();
    bimBefore_ = d.bimModel();
    bimTouched_ = bimDirty_ = false;
    bimSteps_ = -1;
    sketched_ = drew_ = false;
    d.begin(label_);
    d.clearSelection();
    model_ = true;
    seen_ = {d.contentCounter(), h_.drawing() ? h_.drawing()->change() : 0};
    if (auto* l = h_.links()) links_ = *l;
    if (auto* m = h_.drawing()) {
      draftChange_ = m->change();
      spaceBefore_ = m->space;
      revs_.clear();
      for (auto& sp : spaces(*m))
        for (auto id : m->orderOf(sp)) revs_[id] = m->rev(id);
      if (h_.drafting()->busy()) h_.drafting()->escape();
      m->begin(label_);
    }
    open_ = true;
  }

  bool changed() const {
    bool any = false;
    h_.doc().state().objects.differences(before_, [&](ObjectId, const ObjectPtr*, const ObjectPtr*) { any = true; });
    auto* m = h_.drawing();
    // The counter covers what is not an object: layers, materials, pages, and the steel's numbers and drawings.
    return any || h_.doc().contentCounter() != content_ || touched_ || bimTouched_ || sketched_ || (m && m->change() != draftChange_) || note() != noteBefore_;
  }

  void drop() {
    if (!open_) return;
    open_ = false;
    Document& d = h_.doc();
    dropBim();
    dropSketch();
    d.rollback();
    if (d.bimModel() != bimBefore_) d.setBimModel(bimBefore_ ? *bimBefore_ : std::string());
    d.setView(viewBefore_);
    if (h_.graph().toJson() != graphBefore_) {
      h_.graph().fromJson(graphBefore_);
      h_.graph().evaluate(nullptr);
    }
    d.selectOnly(picked_);
    if (auto* l = h_.links()) *l = links_;
    if (auto* m = h_.drawing()) {
      if (h_.drafting()->busy()) h_.drafting()->escape();
      m->rollback();
      m->space = spaceBefore_;
      h_.drafting()->requests.clear();
      h_.drafting()->selection.clear();
    }
    h_.takenBack(unsaved_);
  }

  void keep(json& out) {
    join();
    Document& d = h_.doc();
    std::vector<std::uint64_t> made, changed, removed, dmade, dchanged, dremoved;
    d.state().objects.differences(before_, [&](ObjectId id, const ObjectPtr* now, const ObjectPtr* was) {
      (now && was ? changed : now ? made : removed).push_back(id);
    });
    open_ = false;
    ToolBox::Step step{label_, d.contentCounter() != content_, h_.drawing() && h_.drawing()->change() != draftChange_, links_,
                       h_.fileKey(), caller_.session};
    if (d.bimModel() != bimBefore_) step.bim = true, step.bimBefore = bimBefore_, step.bimAfter = d.bimModel();
    if (step.bim && bimSteps_ >= 0)
      if (const auto screen = h_.bimScreen(); screen.sync) {
        const json now = bimCall(screen.sync->engine(), "doc.history", {{"max", 1}});
        step.bimCount = now.value("undoCount", 0) - bimSteps_, step.bimTop = newestIn(now);
        step.onlyBim = !drew_ && note() == noteBefore_;
        d.state().objects.differences(before_, [&](ObjectId, const ObjectPtr* is, const ObjectPtr* was) {
          if (!(is ? *is : *was)->userText.count(bim::kViewKey)) step.onlyBim = false;
        });
      }
    if (sketched_) {
      const std::string key = "ai" + std::to_string(++box_.sketchSteps_) + "-" + std::to_string(caller_.session);
      sketched_ = false;
      if (h_.sketch("commit", {{"key", key}}).value("changed", false)) step.sketch = key, out["sketch"] = "changed";
    }
    if (step.three || step.two || !step.sketch.empty()) {
      box_.steps_.push_back(step);
      if (box_.steps_.size() > 50) box_.steps_.erase(box_.steps_.begin());
    }
    d.commit();
    if (!selects_) {
      std::vector<ObjectId> still;
      for (auto id : picked_) if (d.get(refObject(id))) still.push_back(id);
      d.selectOnly(still);
    }
    if (note() != noteBefore_ && h_.graph().toJson() != graphBefore_) {
      h_.graphChanged();
      box_.graphUndo_[h_.fileKey()].note(label_, noteBefore_, graphBefore_, note());
    }
    if (auto* m = h_.drawing()) {
      m->commit();
      for (auto& sp : spaces(*m))
        for (auto id : m->orderOf(sp)) {
          auto i = revs_.find(id);
          if (i == revs_.end()) dmade.push_back(id);
          else {
            if (i->second != m->rev(id)) dchanged.push_back(id);
            revs_.erase(i);
          }
        }
      for (auto& [id, r] : revs_) dremoved.push_back(id);
      h_.drafting()->selection.clear();
    }
    if (step.three || step.two) h_.drawingChanged();
    auto tell = [&](const char* key, const std::vector<std::uint64_t>& a, const std::vector<std::uint64_t>& b) {
      std::string s = ranges(a, '#'), t = ranges(b, 'd');
      if (!s.empty() || !t.empty()) out[key] = s + (s.empty() || t.empty() ? "" : " ") + t;
    };
    tell("made", made, dmade);
    tell("changed", changed, dchanged);
    tell("removed", removed, dremoved);
    if (!(d.view() == viewBefore_))
      if (auto* on = d.layout(d.view().space())) out["on_page"] = plainText(on->name, 60);
    // A command can finish and still leave geometry that later steps choke on.
    std::vector<std::uint64_t> bad;
    for (std::size_t i = 0; i < made.size() && i < 60; ++i)
      if (auto o = d.get(made[i]); o && o->kind() != GeomKind::Empty && !o->block && !geom::isValid(o->shape)) bad.push_back(made[i]);
    if (!bad.empty()) out["not_valid"] = ranges(bad, '#');
  }

  // What the script did to the BIM model comes into the file: its bytes, and the solids and plans.
  void flushBim() {
    if (!bimDirty_) return;
    Document& d = h_.doc();
    on(true);
    const auto use = box_.bim();
    const bool onScreen = h_.bimScreen().sync == use.sync;   // asked before the file's model is another one
    if (bimTake(*use.sync, d)) {
      // So that the file's own history has a step for it, also when nothing shows.
      d.setNote("bim.model", std::to_string(std::hash<std::string>{}(*d.bimModel())));
      if (onScreen) h_.bimTaken();   // it holds this already: no need to load it again
      else box_.engineHas_ = d.bimModel();
    }
    bimDirty_ = false;
  }

  std::string native(const std::string& f, const std::string& argsText) {
    json a = json::parse(argsText);
    json r = run(f, a);
    return r.is_discarded() ? "" : r.dump(-1, ' ', false, json::error_handler_t::replace);
  }

  json printed = json::array();
  std::vector<FileUse> wanted;
  std::string saveTo;     // save() waits for the end, so that what is saved is what stays
  bool saves = false;

 private:
  static std::vector<std::string> spaces(const draft::MemDb& m) {
    std::vector<std::string> s{""};
    for (auto& l : m.tables().layouts) s.push_back(l.name);
    return s;
  }
  std::string note() const {
    auto& n = h_.doc().state().notes;
    auto i = n.find("akriti.graph");
    return i == n.end() ? std::string() : i->second;
  }

  // The model and the drawing are one file: what a script does on one side is there on the other when it goes over.
  void join() {
    auto *l = h_.links();
    auto* m = h_.drawing();
    if (!l || !m) return;
    const std::pair<std::uint64_t, std::uint64_t> now{h_.doc().contentCounter(), m->change()};
    if (now == seen_) return;
    const std::string sp = std::exchange(m->space, "");
    onefile::sync(*m, h_.doc(), *l, model_ ? onefile::Side::Model : onefile::Side::Drawing);
    m->space = sp;
    seen_ = {h_.doc().contentCounter(), m->change()};
  }
  void on(bool model) {
    drew_ |= !model;
    if (model != model_) join();
    model_ = model;
  }
  // "d5" where the model is asked: the curve it is there. And the other way.
  std::string inModel(const std::string& ref) {
    if (ref.empty() || ref[0] != 'd') return ref;
    on(false);
    on(true);
    if (auto* l = h_.links())
      for (auto& i : l->items)
        if ("d" + std::to_string(i.ent) == ref && i.obj) return refText(i.obj);
    throw ToolError("The 2D object " + plainText(ref, 30) + " has no counterpart in the model");
  }
  json inDrawing(const json& j) {
    if (j.is_array()) {
      json a = json::array();
      for (auto& x : j) a.push_back(inDrawing(x));
      return a;
    }
    if (!isRef(j) || refString(j)[0] != '#') return j;
    on(true);
    on(false);
    const std::string ref = refString(j);
    if (auto* l = h_.links())
      for (auto& i : l->items)
        if (refText(i.obj) == ref && i.ent) return {{"$o", "d" + std::to_string(i.ent)}};
    throw ToolError(plainText(ref, 30) + " has no counterpart in the 2D drawing: a drawing holds flat lines, not solids and surfaces");
  }

  // True: go on with the file. False: a file to write that needs a yes first; the script goes on without it,
  // so that one question can cover all of them, and is taken back at the end.
  // A yes to write into a folder is for the command that was named, not for whatever comes after.
  static std::string madeKey(const FileUse& u) { return u.folder ? u.path + "|" + u.line : u.path; }
  bool mayUse(const FileUse& u) {
    if (!mayChange && (u.write || u.replacesModel)) throw ToolError("The person allowed this app only to look. They can allow more in " AK_APP_NAME "'s AI tab");
    if (h_.trusted() || std::find(approved_.begin(), approved_.end(), u.key()) != approved_.end()) {
      if (u.write) written_.insert(madeKey(u));
      return true;
    }
    if (u.write && written_.count(madeKey(u))) return true;   // this script made it a moment ago
    wanted.push_back(u);
    if (!u.write) throw JsStop{};
    return false;
  }
  std::string trustedPath(const std::string& p) const {
    return fs::absolute(fs::path(std::u8string(p.begin(), p.end()))).string();
  }

  void say(const std::string& s) {
    if (s.empty()) return;
    h_.said(s);
    if (printedSize_ > 20000) return;
    printedSize_ += s.size();
    printed.push_back(s.size() > 6000 ? s.substr(0, 6000) + "..." : s);
  }

  // ---- the Sketch page
  json sketch(const std::string& op, const json& args) {
    static const std::set<std::string> looks{"info", "objects", "picture"};
    static const std::set<std::string> changes{"add", "change", "erase", "layer", "setup", "new", "open", "under"};
    const bool change = changes.count(op) > 0;
    if (!change && !looks.count(op)) throw ToolError("There is no sketch." + plainText(op, 30) + "()");
    if (change && !mayChange) throw ToolError("The person allowed this app only to look. They can allow more in " AK_APP_NAME "'s AI tab");
    const auto from = std::chrono::steady_clock::now();
    sketched_ |= change;   // before the call: one that fails half way is taken back too
    json r = h_.sketch(op, args);
    // The page has to start the first time, which is not the script's own time.
    if (!std::exchange(sketchUp_, true)) box_.waited_ += std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
    return r;
  }
  void dropSketch() {
    if (!std::exchange(sketched_, false)) return;
    try {
      h_.sketch("rollback", json::object());
    } catch (const std::exception& e) {
      if (sketchUp_) say(std::string("Sketch: could not take the change back there: ") + e.what());   // else it was never reached
    }
  }

  // ---- the BIM model (Lapin). Lengths are its own: metres.
  Host::BimScreen bimForChange() {
    if (!mayChange) throw ToolError("The person allowed this app only to look. They can allow more in " AK_APP_NAME "'s AI tab");
    const auto use = box_.bim();
    // The BIM screen has a history of its own: how long it is now says how much to take back.
    if (bimSteps_ < 0 && h_.bimScreen().sync == use.sync) bimSteps_ = bimCall(use.sync->engine(), "doc.history", {{"max", 0}}).value("undoCount", 0);
    return use;
  }
  void dropBim() {
    if (!bimTouched_) return;
    bimTouched_ = bimDirty_ = false;
    box_.engineLoaded_ = false;   // one without a window starts again from the file
    if (bimSteps_ < 0) return;
    try {
      if (const auto screen = h_.bimScreen(); screen.sync) {
        link::LapinEngine& e = screen.sync->engine();
        for (int n = bimCall(e, "doc.history", {{"max", 0}}).value("undoCount", 0) - bimSteps_; n > 0; --n) bimCall(e, "doc.undo");
      }
    } catch (const std::exception& e) {
      say(std::string("BIM: could not take the change back there: ") + e.what());
    }
  }
  json bimEngineCall(const std::string& method, const json& params, bool change) {
    if (!h_.trusted())
      if (const std::string why = bimRefused(method, params); !why.empty()) throw ToolError(why);
    const auto use = change ? bimForChange() : box_.bim();
    link::LapinEngine& e = use.sync->engine();
    try {
      json r = bimCall(e, method, params);
      if (change) bimTouched_ = bimDirty_ = true;
      return r;
    } catch (const std::exception& x) {
      std::string hint;
      try {
        if (params.contains("command")) hint = bimUsage(e, params["command"].get<std::string>());
        else if (params.contains("name")) hint = bimUsage(e, params["name"].get<std::string>());
      } catch (const std::exception&) {
      }
      throw ToolError(std::string(x.what()) + (hint.empty() ? ". find('bim ...') gives the commands" : ". Arguments: " + hint));
    }
  }
  // A command that changes BIM is one like the others, sent to the engine this script works with.
  struct SendHooks {
    std::pair<std::function<int()>, std::function<void()>> before;
    SendHooks(int port, bool& touched, bool& dirty)
        : before(link::swapLapinHooks([port] { return port; }, [&touched, &dirty] { touched = dirty = true; })) {}
    ~SendHooks() { link::swapLapinHooks(before.first, before.second); }
  };

  // One 3D command, answered value by value.
  json cad(const std::string& name, const json& args) {
    Document& d = h_.doc();
    const CommandDef* def = findCommand(name);
    if (!def) {
      std::string near = nearNames(name);
      std::string two = draft::Commands::instance().find(name) ? ". There is a 2D command: draft." + draft::Commands::instance().find(name)->name : "";
      throw ToolError("No 3D command is called " + plainText(name, 40) + two + (near.empty() ? "" : ". Near it: " + near));
    }
    const std::string full = "cad." + def->name;
    std::string why;
    const Kind kind = kindOf(*def, why);
    if (kind == Kind::Refused) throw ToolError(why);
    std::vector<std::string> texts;
    for (auto& x : args) if (x.is_string()) texts.push_back(x.get<std::string>());
    if (kind == Kind::File && !h_.trusted() && !mayUse(fileOfCommand(*def, texts))) return {{"made", json::array()}};
    if (kind == Kind::View) {
      std::string line = def->name;
      for (auto& x : args) line += " " + (isRef(x) ? refString(x) : isPoint(x) ? pointText(x) : x.is_string() ? "\"" + x.get<std::string>() + "\"" : x.is_number() ? num(x.get<double>()) : "");
      return {{"made", json::array()}, {"said", plainText(h_.viewCommand(line), 1000)}};
    }

    std::optional<SendHooks> send;
    if (def->changesBim) send.emplace(bimForChange().port, bimTouched_, bimDirty_);
    const ObjectMap was = d.state().objects;
    d.clearSelection();
    std::vector<std::string> said;
    std::string all;
    CommandSession s(d, [&](const std::string& m) {
      said.push_back(m);
      if (all.size() < 6000) all += (all.empty() ? "" : "\n") + m;
    });
    s.cplane = plane_;
    s.setScripted(true);
    // Once more with all the answers in hand: an option typed inside a text, or a folder left at its
    // default, has not been seen on the way.
    s.beforeRun = [&](const CommandDef& run, const std::vector<std::pair<std::string, std::string>>& words) {
      for (const auto& [name, value] : words)
        if (!value.empty() && (looksLikePath(value) || (namesFile(name) && writesFiles(run)))) guardText(run, name, value);
    };
    using Status = CommandSession::Status;
    // By value: `w` is often said.back(), and cancel() says more.
    auto fail = [&](std::string w) {
      if (s.status() == Status::Collecting) s.cancel();
      throw ToolError(full + ": " + plainText(w, 500) + ". Arguments: " + plainText(usage(*def, &d), 700));
    };
    json options = json::object();
    json list = args;
    if (!list.empty() && list.back().is_object() && !isObject(list.back())) options = list.back(), list.erase(list.size() - 1);
    std::set<std::string> used;
    // Options are taken as soon as a prompt offers them.
    auto offer = [&] {
      for (bool again = true; again && s.status() == Status::Collecting;) {
        again = false;
        for (auto& [k, v] : options.items()) {
          if (used.count(k)) continue;
          for (auto& o : s.options())
            if (lower(o.name) == lower(k)) {
              said.clear();
              used.insert(k);
              if (o.kind == OptionSpec::Action) {
                if (!v.is_boolean() || v.get<bool>()) s.pressOption(o.name);
              } else {
                std::string t = v.is_boolean() ? (v.get<bool>() ? "Yes" : "No") : v.is_number() ? num(v.get<double>()) : v.is_string() ? v.get<std::string>() : v.dump();
                if (o.kind == OptionSpec::Text) guardText(*def, o.name, t);
                s.setOption(o.name, t);
                if (!said.empty()) fail(said.back());
              }
              again = true;
              break;
            }
          if (again) break;
        }
      }
    };
    auto feed = [&](const std::string& tok, const json& shown) {
      if (s.status() != Status::Collecting) fail("it was complete before " + plainText(shown.dump(), 60));
      const std::string expected = s.prompt();
      said.clear();
      const std::size_t n = s.answered();
      s.feedText(tok);
      if (s.status() == Status::Collecting && !said.empty() && s.answered() == n)
        fail(plainText(shown.dump(), 80) + " was not accepted for \"" + expected + "\": " + said.back());
      if (s.status() == Status::Failed) fail(said.empty() ? "it failed" : said.back());
      offer();
    };
    auto still = [&](std::size_t n) { return s.status() == Status::Collecting && s.answered() == n; };
    std::function<void(const json&)> give = [&](const json& j) {
      const std::size_t n = s.answered();
      const InputSpec* in = s.status() == Status::Collecting ? s.currentInput() : nullptr;
      if (!in) fail("it was complete before " + plainText(j.dump(), 60));
      if (j.is_null()) return feed("enter", j);
      if (j.is_boolean()) return feed(j.get<bool>() ? "Yes" : "No", j);
      if (j.is_number()) {
        if (in->kind == InputKind::Objects) fail("objects are given as objects or \"#5\", not as the number " + j.dump());
        return feed(num(j.get<double>()), j);
      }
      if (isRef(j)) {
        if (in->kind != InputKind::Objects && in->kind != InputKind::Text) fail("it asks for \"" + s.prompt() + "\", not an object");
        feed(refText(refOf(d, inModel(refString(j)))), j);
        if (still(n) && in->kind == InputKind::Objects) feed("enter", nullptr);
        return;
      }
      if (j.is_string()) {
        std::string t = j.get<std::string>();
        if (in->kind == InputKind::Objects && looksDrawn(t)) return give({{"$o", t}});
        if (in->kind == InputKind::Text) {
          guardText(*def, in->prompt + " " + in->key, t);
          std::replace(t.begin(), t.end(), '"', '\'');
        }
        return feed("\"" + t + "\"", j);
      }
      if (isPoint(j) && in->kind != InputKind::Objects) return feed(pointText(j), j);
      if (j.is_array()) {
        if (in->kind == InputKind::Objects) {
          if (j.empty()) fail("a list of objects is empty");
          for (auto& x : j) {
            if (!isRef(x) && !(x.is_string() && looksDrawn(x.get<std::string>()))) fail(plainText(x.dump(), 60) + " is not an object");
            if (!still(n)) fail("it takes one object for \"" + in->prompt + "\"");
            feed(refText(refOf(d, inModel(refString(x)))), x);
          }
          if (still(n)) feed("enter", nullptr);
          return;
        }
        for (auto& x : j) give(x);
        if (still(n) && !j.empty()) feed("enter", nullptr);
        return;
      }
      fail(plainText(j.dump(), 60) + " is not an answer commands take");
    };
    std::string start = def->name;
    // Options stand on the line where the command starts, so that they count from the first prompt on.
    s.start(start);
    offer();
    for (auto& x : list) give(x);
    if (s.status() == Status::Collecting) {
      s.finishWithDefaults();
      if (s.status() == Status::Collecting) fail("it still needs \"" + s.prompt() + "\"");
    }
    if (s.status() != Status::Done) fail(all.empty() ? "it failed" : said.empty() ? all : said.back());
    for (auto& [k, v] : options.items())
      if (!used.count(k)) fail("it has no option " + plainText(k, 40));
    std::optional<Plane> np;
    if (s.takeCPlaneChange(np)) plane_ = np ? *np : Plane::worldXY();
    json made = json::array(), changed = json::array();
    d.state().objects.differences(was, [&](ObjectId id, const ObjectPtr* now, const ObjectPtr* old) {
      if (now) (old ? changed : made).push_back(refText(id));
    });
    // Commands that only pick objects answer with them.
    if (made.empty() && changed.empty())
      for (auto id : d.selection()) made.push_back(refText(id));
    json r{{"made", made}, {"changed", changed}};
    if (!all.empty()) r["said"] = all;
    return r;
  }

  static bool looksLikePath(const std::string& t) {
    return (t.size() > 2 && std::isalpha((unsigned char)t[0]) && t[1] == ':' && (t[2] == '\\' || t[2] == '/')) || t.rfind("\\\\", 0) == 0 || t.rfind("//", 0) == 0 ||
           (t.size() > 1 && t[0] == '/' && t.find('/', 1) != std::string::npos) || t.rfind("~/", 0) == 0;
  }

  // Words that name a file may only pass with a yes, whichever command asks for them.
  void guardText(const CommandDef& def, const std::string& prompt, const std::string& t) {
    if (h_.trusted()) return;
    const bool asks = namesFile(prompt);
    if (!asks && !looksLikePath(t)) return;
    FileUse u = fileOfCommand(def, {t});
    if (!mayUse(u)) throw JsStop{};
  }

  json get(const std::string& ref, const std::string& key) {
    const Document& d = h_.doc();
    const ObjectId id = refOf(d, ref);
    const auto o = d.get(refObject(id));
    const TopoDS_Shape shape = isSubRef(id) ? shapeOfRef(d, id) : o->shape.get();
    if (shape.IsNull() && isSubRef(id)) throw ToolError(ref + " does not exist");
    const GeomKind k = isSubRef(id) ? classify(shape) : o->kind();
    auto one = [&](const std::string& what) -> json {
      if (what == "kind") return isFaceRef(id) ? "face" : isEdgeRef(id) ? "edge" : lower(geomKindName(k)).c_str();
      if (what == "name") return plainText(o->name);
      if (what == "layer") return plainText(d.layerPath(o->layer));
      if (what == "color") return d.displayColor(*o).toHex();
      if (what == "box") return boxJson(geom::boundingBox(shape, true));
      if (what == "center") return k == GeomKind::Empty ? json(nullptr) : vec(geom::centroid(shape));
      if (what == "volume") return k == GeomKind::Solid ? json(tidy(geom::volume(shape))) : json(nullptr);
      if (what == "area") return k == GeomKind::Solid || k == GeomKind::Surface || k == GeomKind::PolySurface ? json(tidy(geom::area(shape))) : json(nullptr);
      if (what == "length") return k == GeomKind::Curve ? json(tidy(geom::length(shape))) : json(nullptr);
      if (what == "normal") {
        if (shape.ShapeType() != TopAbs_FACE) return nullptr;
        BRepGProp_Face f(TopoDS::Face(shape));
        double u0, u1, v0, v1;
        f.Bounds(u0, u1, v0, v1);
        gp_Pnt p;
        gp_Vec n;
        f.Normal((u0 + u1) / 2, (v0 + v1) / 2, p, n);
        if (n.Magnitude() < 1e-12) return nullptr;
        n.Normalize();
        return vec({n.X(), n.Y(), n.Z()});
      }
      if (what == "start" || what == "end") {
        if (k != GeomKind::Curve) return nullptr;
        TopoDS_Vertex a, b;
        if (shape.ShapeType() == TopAbs_EDGE) TopExp::Vertices(TopoDS::Edge(shape), a, b, true);
        else if (shape.ShapeType() == TopAbs_WIRE) TopExp::Vertices(TopoDS::Wire(shape), a, b);
        const TopoDS_Vertex& v = what == "start" ? a : b;
        if (v.IsNull()) return nullptr;
        gp_Pnt p = BRep_Tool::Pnt(v);
        return vec({p.X(), p.Y(), p.Z()});
      }
      if (what == "closed") return k == GeomKind::Curve ? json(BRep_Tool::IsClosed(shape)) : json(nullptr);
      if (what == "text") {
        json u = json::object();
        for (auto& [a, b] : o->userText) if (u.size() < 100) u[plainText(a, 80)] = plainText(b, 400);
        return o->annotation ? json(plainText(o->annotation->display, 400)) : u;
      }
      if (what == "material") return o->bim && !o->bim->material.empty() ? json(plainText(o->bim->material)) : json(plainText(o->material));
      if (what == "ifc") return o->bim ? json(plainText(o->bim->ifcClass)) : json(nullptr);
      if (what == "level") return o->bim ? json(plainText(o->bim->level)) : json(nullptr);
      if (what == "groups") {
        json g = json::array();
        for (auto& x : o->groups) g.push_back(plainText(x));
        return g;
      }
      return nullptr;
    };
    if (key != "info") return one(key);
    json j = json::object();
    for (const char* w : {"kind", "name", "layer", "color", "box", "volume", "area", "length", "closed", "text", "material", "ifc", "level", "groups"}) {
      if (isSubRef(id) && (std::string(w) == "name" || std::string(w) == "layer" || std::string(w) == "text" || std::string(w) == "material" || std::string(w) == "ifc" || std::string(w) == "level" || std::string(w) == "groups")) continue;
      json v = one(w);
      if (!v.is_null() && v != json("") && v != json::object() && v != json::array()) j[w] = v;
    }
    if (o->parametric) j["graph_node"] = o->parametric->nodeId;
    if (!isSubRef(id) && !d.isVisible(*o)) j["hidden"] = true;
    if (d.isLocked(*o)) j["locked"] = true;
    return j;
  }

  void set(const std::string& ref, const std::string& key, const json& v) {
    Document& d = h_.doc();
    const ObjectId id = refOf(d, ref);
    if (isSubRef(id)) throw ToolError("Set this on the object, not on one of its faces or edges");
    Object o = *d.get(id);
    auto text = [&] { if (!v.is_string()) throw ToolError(key + " must be text"); return v.get<std::string>(); };
    if (key == "name") o.name = text();
    else if (key == "layer") {
      auto* l = d.layerByName(text());
      o.layer = l ? l->id : d.addLayer(text());
    } else if (key == "color") {
      if (v.is_null()) o.color.reset();
      else o.color = Color::fromHex(text());
    } else if (key == "text") {
      if (!v.is_object()) throw ToolError("text takes {key: value}; a null value removes the key");
      for (auto& [k, x] : v.items()) {
        if (x.is_null()) o.userText.erase(k);
        else o.userText[k] = x.is_string() ? x.get<std::string>() : x.dump();
      }
    } else throw ToolError("\"" + plainText(key, 40) + "\" cannot be set here; use a command (find(\"...\") finds it)");
    d.replace(id, o);
  }

  void layer(const std::string& name, const json& o) {
    Document& d = h_.doc();
    if (name.empty()) throw ToolError("A layer needs a name");
    auto* have = d.layerByName(name);
    const LayerId id = have ? have->id : d.addLayer(name);
    Layer l = *d.layer(id);
    for (auto& [k, v] : o.items()) {
      if (k == "color") l.color = Color::fromHex(str(o, "color"));
      else if (k == "on") l.visible = flag(o, "on", true);
      else if (k == "locked") l.locked = flag(o, "locked");
      else if (k == "linetype") l.linetype = str(o, "linetype");
      else if (k == "width") l.printWidth = number(o, "width", 0, -1, 10);
      else if (k != "current") throw ToolError("A layer takes color, on, locked, linetype, width and current, not " + plainText(k, 40));
    }
    d.setLayer(l);
    if (flag(o, "current")) d.setCurrentLayer(id);
    touched_ = true;
  }

  json run(const std::string& f, const json& a) {
    const json nothing(json::value_t::discarded);
    Document& d = h_.doc();
    static const std::set<std::string> three{"cad", "cadline", "get", "set", "parts", "objects", "selected", "select", "layer", "graphedit", "graph", "model", "bimrun", "steelquery"};
    static const std::set<std::string> two{"draft", "dget", "dset", "dobjects", "dlayer", "dspace", "dtype", "dshapes", "dloops", "dunused"};
    if (three.count(f)) on(true);
    if (two.count(f)) on(false);
    if (f == "cad") return cad(a[0].get<std::string>(), a[1]);
    if (f == "steelquery") return steelQuery(d, textOf(a, 0, "what to read"), a[1]);
    if (f == "cadline") {
      auto w = splitArgs(textOf(a, 0, "a command line"));
      if (w.empty()) throw ToolError("An empty command line");
      json args = json::array();
      for (std::size_t i = 1; i < w.size(); ++i) {
        if (lower(w[i]) == "enter") args.push_back(nullptr);
        else args.push_back(w[i]);
      }
      return cadLine(w[0], args);
    }
    if (f == "draft") {
      auto r = draftCall(h_, a[0].get<std::string>(), inDrawing(a[1]));
      json made = json::array();
      for (auto id : r.made) made.push_back("d" + std::to_string(id));
      json j{{"made", made}};
      if (!r.said.empty()) j["said"] = r.said;
      return j;
    }
    if (f == "dtype") {
      auto r = draftType(h_, textOf(a, 0, "a command line"));
      json made = json::array();
      for (auto id : r.made) made.push_back("d" + std::to_string(id));
      return {{"made", made}, {"said", r.said}};
    }
    if (f == "dshapes") return draftShapes(h_, a[0]);
    if (f == "dloops") return draftLoops(h_, a[0], a[1]);
    if (f == "dunused") return draftUnused(h_);
    if (f == "get") return get(textOf(a, 0, "an object"), textOf(a, 1, "a property"));
    if (f == "set") return set(textOf(a, 0, "an object"), textOf(a, 1, "a property"), a[2]), nothing;
    if (f == "dget") return draftGet(h_, textOf(a, 0, "an object"), textOf(a, 1, "a property"));
    if (f == "dset") return draftSet(h_, textOf(a, 0, "an object"), textOf(a, 1, "a property"), a[2]), nothing;
    if (f == "parts") {
      const ObjectId id = refOf(d, textOf(a, 0, "an object"));
      if (isSubRef(id)) throw ToolError("A face or an edge has no parts of its own here");
      const bool faces = a[1] == "f";
      TopTools_IndexedMapOfShape m;
      TopExp::MapShapes(d.get(id)->shape, faces ? TopAbs_FACE : TopAbs_EDGE, m);
      if (m.Extent() > 5000) throw ToolError("It has " + std::to_string(m.Extent()) + " of them; name single ones with .face(n) or .edge(n)");
      json l = json::array();
      for (int i = 1; i <= m.Extent(); ++i) l.push_back(refText(faces ? faceRef(id, i) : edgeRef(id, i)));
      return l;
    }
    if (f == "objects") {
      const json& q = a[0];
      if (!q.is_object()) throw ToolError("objects() takes {layer, kind, name, ifc, visible} or a function");
      const std::string layer = str(q, "layer"), kind = lower(str(q, "kind")), name = lower(str(q, "name")), ifc = lower(str(q, "ifc"));
      const bool vis = flag(q, "visible");
      if (!layer.empty() && !d.layerByName(layer)) throw ToolError("There is no 3D layer called " + plainText(layer, 80));
      json l = json::array();
      for (auto& [id, o] : d.state().objects) {
        if (vis && !d.isVisible(*o)) continue;
        if (!kind.empty() && lower(geomKindName(o->kind())) != kind) continue;
        if (!name.empty() && lower(o->name).find(name) == std::string::npos) continue;
        if (!layer.empty() && o->layer != d.layerByName(layer)->id) continue;
        if (!ifc.empty() && (!o->bim || lower(o->bim->ifcClass) != ifc)) continue;
        l.push_back(refText(id));
      }
      return l;
    }
    if (f == "dobjects") {
      if (!a[0].is_object()) throw ToolError("draft.objects() takes {type, layer, text, block, in, crossing, all} or a function");
      return draftObjects(h_, a[0]);
    }
    if (f == "selected") {
      json l = json::array();
      for (auto id : picked_) if (d.get(refObject(id))) l.push_back(refText(id));
      return l;
    }
    if (f == "select") {
      std::vector<ObjectId> ids;
      for (auto& x : a[0]) if (isRef(x)) ids.push_back(refOf(d, refString(x)));
      d.selectOnly(ids);
      selects_ = touched_ = true;
      if (a[1] == true && !ids.empty()) h_.zoomTo(ids);
      return ids.size();
    }
    if (f == "layer") return layer(textOf(a, 0, "a layer name"), a[1]), nothing;
    if (f == "dlayer") return draftLayer(h_, textOf(a, 0, "a layer name"), a[1]), nothing;
    if (f == "dspace") return draftSpace(h_, textOf(a, 0, "a layout name")), nothing;
    if (f == "plane") {
      const std::string p = lower(textOf(a, 0, "a plane"));
      if (p != "top" && p != "front" && p != "right" && p != "active") throw ToolError("plane() takes top, front, right or active");
      plane_ = p == "front" ? Plane::worldXZ() : p == "right" ? Plane::worldYZ() : p == "active" ? h_.activePlane() : Plane::worldXY();
      return nothing;
    }
    if (f == "bimrun") {
      const std::string name = textOf(a, 0, "a BIM command");
      return bimEngineCall("doc.execute", {{"command", name}, {"args", a[1]}}, true);
    }
    if (f == "bimquery") return bimEngineCall("doc.query", {{"name", textOf(a, 0, "a BIM query")}, {"args", a[1]}}, false);
    if (f == "bimquantities") return bimEngineCall("quantities.of", {{"id", textOf(a, 0, "an element id")}}, false);
    if (f == "bimmodel") return bimSummary(box_.bim().sync->engine());
    if (f == "bimobjects") return bimObjects(box_.bim().sync->engine(), a[0]);
    if (f == "model") return box_.getModel();
    if (f == "find") {
      const std::string q = lower(textOf(a, 0, "what to find"));
      if (q == "graph" || q == "graph.edit" || q == "node graph")
        return "graph.edit([ops]) changes the node graph and computes it. Ops: {op:'add',type:'Box',ref:'b',inputs:{'x size':600},show:true} "
               "{op:'connect',from:'w',output:'value',to:'b',input:'x size'} {op:'set',node:'b',inputs:{..},show:false,label:'..'} "
               "{op:'disconnect',node:'b',input:'x size'} {op:'remove',node:'b'}. Values: number, text, [x,y,z], {list:[..]}. nodes('words') gives types and ports";
      if (q == "sketch" || q.rfind("sketch ", 0) == 0) return kSketchHelp;
      if (q == "steel" || q.rfind("steel ", 0) == 0 || q == "structural") return steelHelp(q.size() > 6 && q.rfind("steel ", 0) == 0 ? q.substr(6) : "");
      std::string found = findCommands(q, d);
      // Lapin's own commands too, when the file has a BIM model or the words ask for them.
      if (d.bimModel() || q.find("bim") != std::string::npos) {
        try {
          if (const std::string lines = bimFind(box_.bim().sync->engine(), q, h_.trusted()); !lines.empty())
            found += "\nBIM model (metres; give storeyId, from bim.model().storeys: without it a new model puts things on its lowest floor):\n" + lines.substr(0, lines.size() - 1);
        } catch (const std::exception& e) {
          found += "\n" + std::string(e.what());
        }
      }
      return found;
    }
    if (f == "nodes") return box_.findNodes(textOf(a, 0, "what to find"));
    if (f == "graph") return box_.getGraph();
    if (f == "graphedit") return box_.editGraph(a[0]);
    if (f == "print") return say(textOf(a, 0, "text")), nothing;
    if (f == "undo") {
      if (changed()) throw ToolError("undo() takes back your last script, so it has to stand alone");
      undone_ = true;
      throw JsStop{};
    }
    if (f == "open") return openFile(textOf(a, 0, "a path"), a.size() > 1 && a[1].is_object() && a[1].contains("import") && a[1]["import"] == true);
    if (f == "save") {
      std::string p = textOf(a, 0, "a path");
      if (p.empty()) p = h_.filePath().empty() ? h_.drawingPath() : h_.filePath();
      if (p.empty()) throw ToolError("This has never been saved: give the full path of a new .ish file");
      const std::string e = extensionOf(p);
      if (e != "ish" && e != "akr" && !h_.ownsModel(e) && !isDrawingFile(p)) throw ToolError("save() writes .ish (or .akr), and .dwg, .dxf or .akd for the 2D drawing; exportTo() writes other formats");
      saveTo = h_.trusted() ? trustedPath(p) : fileUse(true, p).path;
      if (!h_.trusted()) mayUse(fileUse(true, p));
      saves = true;
      return nothing;
    }
    if (f == "export") {
      std::string p = textOf(a, 0, "a path");
      const std::string e = extensionOf(p);
      if (e != "ifc" && e != "akd" && e != "dwg" && e != "png" && e != "pdf" && !has(io::exportExtensions(), e)) throw ToolError(AK_APP_NAME " does not write ." + plainText(e, 12) + " files");
      if (h_.trusted()) p = trustedPath(p);
      else {
        FileUse u = fileUse(true, p);
        p = u.path;
        if (!mayUse(u)) return nothing;
      }
      const bool two = a[1].value("from", "") == "draft" || e == "dwg" || e == "akd" ||
                       (e == "dxf" && draft::dwgReady() && h_.drawing() && !h_.drawing()->order().empty() && !a[1].contains("objects") && !flag(a[1], "selected") && a[1].value("from", "") != "model");
      flushBim();
      join();
      if (e == "png") {
        json q = a[1];
        q.erase("from");
        if (two && !q.contains("view")) q["view"] = "draft";
        auto png = box_.picture(q);
        std::ofstream o(fs::path(std::u8string(p.begin(), p.end())), std::ios::binary);
        o.write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
        if (!o) throw ToolError("Could not write " + plainText(p, 260));
      } else if (two) h_.exportDrawing(p);
      else if (e == "ifc" && a[1].value("from", "") == "bim") bimExportIfc(d, p);
      else {
        if (flag(a[1], "selected")) d.selectOnly(picked_);
        if (a[1].contains("objects")) {
          std::vector<ObjectId> ids;
          for (auto& x : a[1]["objects"]) if (isRef(x)) ids.push_back(refOf(d, refString(x)));
          d.selectOnly(ids);
        }
        h_.exportTo(p, flag(a[1], "selected") || a[1].contains("objects"));
        d.clearSelection();
      }
      return nothing;
    }
    if (f == "picture") {
      json q = a[1];
      return run("export", json::array({a[0], q}));
    }
    if (f == "sketch") return sketch(textOf(a, 0, "a sketch call"), a.size() > 1 && a[1].is_object() ? a[1] : json::object());
    if (f == "sketchover") {   // a view of the open file, locked under the sketch, to draw over
      json q = a[1];
      const std::string view = textOf(a, 0, "a view");
      const std::string name = plainText(str(q, "name", view + " view"), 60);
      json box = q.contains("box") ? q["box"] : json();
      q.erase("name"), q.erase("box");
      q["view"] = view;
      if (!q.contains("width")) q["width"] = 1600, q["height"] = 1100;
      if (view == "draft" && box.is_null() && q.contains("window") && q["window"].is_array() && q["window"].size() == 2) {   // a part of the drawing comes in its own place, at its own size
        const auto at = [&](int i, int k) { return q["window"][std::size_t(i)].is_array() && q["window"][std::size_t(i)].size() == 2 && q["window"][std::size_t(i)][std::size_t(k)].is_number() ? q["window"][std::size_t(i)][std::size_t(k)].get<double>() : 0; };
        const double w = std::abs(at(1, 0) - at(0, 0)), h = std::abs(at(1, 1) - at(0, 1));
        const double cx = (at(0, 0) + at(1, 0)) / 2, cy = (at(0, 1) + at(1, 1)) / 2, unit = h_.drawing() ? onefile::mmPerUnit(*h_.drawing()) : 1;
        const double rim = unit / 0.94;   // a picture of the drawing leaves this much round what was asked for
        if (w > 0 && h > 0)
          box = json::array({{cx * unit - w / 2 * rim, cy * unit - h / 2 * rim}, {cx * unit + w / 2 * rim, cy * unit + h / 2 * rim}}), q["width"] = w >= h ? 1600 : int(1600 * w / h), q["height"] = w >= h ? int(1600 * h / w) : 1600;
      }
      join();
      json args{{"name", name}, {"png", "data:image/png;base64," + base64Text(box_.picture(q))}};
      if (!box.is_null()) args["box"] = box;
      return sketch("under", args);
    }
    if (f == "screen") {
      static const std::map<std::string, std::string> all{{"2d", "2d"}, {"draft", "2d"}, {"draft 2d", "2d"}, {"3d", "3d"}, {"model", "3d"}, {"model 3d", "3d"}, {"bim", "bim"}, {"sketch", "sketch"}, {"structural", "structural"}, {"steel", "structural"}};
      const auto at = all.find(lower(textOf(a, 0, "a screen")));
      if (at == all.end()) throw ToolError("screen() takes 2d, 3d, structural, bim or sketch");
      return h_.showScreen(at->second), nothing;
    }
    if (f == "args") return h_.words();
    if (f == "readtext" || f == "writetext") {
      std::string p = textOf(a, 0, "a path");
      if (!h_.trusted()) {
        // Tables and notes, not programs: what is written here must never be something the computer runs.
        static const std::set<std::string> plain{"csv", "tsv", "txt", "json", "xml", "svg", "md"};
        if (!plain.count(extensionOf(p))) throw ToolError("readText() and writeText() work with csv, tsv, txt, json, xml, svg and md files");
        const FileUse u = fileUse(f == "writetext", p);
        p = u.path;
        if (!mayUse(u)) return nothing;
        if (f == "readtext") {
          std::error_code ec;
          if (fs::file_size(fs::path(std::u8string(p.begin(), p.end())), ec) > 16u * 1024 * 1024) throw ToolError("That file is over 16 MB");
        }
      }
      const fs::path q(std::u8string(p.begin(), p.end()));
      if (f == "writetext") {
        std::ofstream o(q, std::ios::binary);
        o << textOf(a, 1, "the text");
        if (!o) throw ToolError("Could not write " + p);
        return nothing;
      }
      std::ifstream i(q, std::ios::binary);
      if (!i) throw ToolError("Could not read " + p);
      std::stringstream ss;
      ss << i.rdbuf();
      return ss.str();
    }
    throw ToolError("There is no function " + plainText(f, 40));
  }

  // "Box 0,0,0 60,40 2": the words as the command line takes them.
  json cadLine(const std::string& name, const json& words) {
    json args = json::array();
    for (auto& w : words) {
      if (!w.is_string()) {
        args.push_back(w);
        continue;
      }
      const std::string t = w.get<std::string>();
      if (looksLikeRef(t) && !args.empty() && args.back().is_array()) args.back().push_back(t);
      else if (looksLikeRef(t)) args.push_back(json::array({t}));
      else args.push_back(t);
    }
    // The Enter after a list of objects is given by the list itself.
    json tidy = json::array();
    for (std::size_t i = 0; i < args.size(); ++i)
      if (!(args[i].is_null() && i > 0 && args[i - 1].is_array())) tidy.push_back(args[i]);
    return cad(name, tidy);
  }

  json openFile(std::string p, bool into) {
    const std::string e = extensionOf(p);
    if (e != "ish" && e != "akr" && !isDrawingFile(p) && !has(io::importExtensions(), e)) throw ToolError(AK_APP_NAME " does not read ." + plainText(e, 12) + " files");
    if (changed()) throw ToolError("open() has to come before any change");
    const bool model = !into && h_.ownsModel(e);
    if (into && (e == "ish" || e == "akr" || isDrawingFile(p))) throw ToolError("." + e + " files open as files of their own; {import:true} is for the others");
    if (h_.trusted()) p = trustedPath(p);
    else {
      FileUse u = fileUse(false, p);
      u.replacesModel = model || isDrawingFile(p);
      p = u.path;
      mayUse(u);
    }
    // What is opened is not part of this script's step.
    drop();
    if (isDrawingFile(p)) h_.openDrawing(p);
    else if (model) h_.open(p);
    else h_.import(p);
    h_.prepare();
    begin();
    return json(json::value_t::discarded);
  }

  ToolBox& box_;
  Host& h_;
  const Caller& caller_;
  const std::vector<std::string>& approved_;
  std::string label_;
  Plane plane_ = Plane::worldXY();
  // The switches for history are the person's: what a script does to them ends with it.
  struct Switches {
    bool recording = history::recording(), updating = history::updating(), tying = annotation::tying();
    ~Switches() { history::setRecording(recording), history::setUpdating(updating), annotation::setTying(tying); }
  } switches_;
  ObjectMap before_;
  ViewContext viewBefore_;
  std::vector<ObjectId> picked_;
  std::set<std::string> written_;
  std::string graphBefore_, noteBefore_, spaceBefore_;
  std::shared_ptr<const std::string> bimBefore_;
  bool bimTouched_ = false, bimDirty_ = false;
  bool drew_ = false;   // it worked in the 2D drawing
  bool sketched_ = false, sketchUp_ = false;   // the Sketch page holds changes of this script; it has answered once
  int bimSteps_ = -1;             // of the BIM screen's history, before the script
  std::uint64_t draftChange_ = 0, content_ = 0;
  std::pair<std::uint64_t, std::uint64_t> seen_;
  onefile::Links links_;
  bool model_ = true;             // the side the script is on
  std::map<draft::Id, std::uint64_t> revs_;
  std::size_t printedSize_ = 0;
  bool unsaved_ = false, open_ = false, touched_ = false, selects_ = false;

 public:
  bool undone_ = false;
  bool mayChange = true;
};

json ToolBox::runScript(const json& a, const Caller& c, const std::vector<std::string>& approved, bool mayChange) {
  const std::string code = str(a, "code");
  if (code.empty()) throw ToolError("\"code\" is empty");
  if (code.size() > 400000) throw ToolError("The script is too long");
  std::string first = code.substr(0, code.find('\n'));
  Script s(*this, c, approved, label(a, c, plainText(first, 40)));
  s.mayChange = mayChange;
  host_.bimRefresh();
  host_.prepare();
  s.begin();
  JsLimits limits;
  limits.seconds = host_.secondsAllowed();
  limits.waited = [this] { return waited_; };
  JsResult r;
  try {
    r = runJs(code, kPrelude, [&](const std::string& f, const std::string& args) { return s.native(f, args); }, limits);
  } catch (const JsStop&) {
    s.drop();
    if (s.undone_) {
      if (!mayChange) throw ToolError("The person allowed this app only to look");
      return undoChange(c);
    }
    throw NeedFiles{s.wanted};
  } catch (...) {
    s.drop();
    throw;
  }
  if (!r.ok && !s.wanted.empty()) {   // it may have failed for want of a file it was not given yet: once it is, it runs again
    s.drop();
    throw NeedFiles{s.wanted};
  }
  if (!r.ok) {
    s.drop();
    std::string said;
    for (auto& p : s.printed) said += (said.empty() ? "" : "\n") + p.get<std::string>();
    throw ToolError(r.error + ". Nothing was changed" + (said.empty() ? "" : "\nPrinted before that: " + said.substr(0, 1500)));
  }
  if (!s.wanted.empty()) {
    s.drop();
    throw NeedFiles{s.wanted};
  }
  if (!mayChange && s.changed()) {
    s.drop();
    throw ToolError("The person allowed this app only to look, so nothing was changed. They can allow more in " AK_APP_NAME "'s AI tab");
  }
  json out = json::object();
  try {
    s.flushBim();
  } catch (...) {
    s.drop();
    throw;
  }
  s.keep(out);
  if (s.saves) {
    host_.save(s.saveTo);
    out["saved"] = s.saveTo;
  }
  if (!r.value.empty()) {
    json v = json::parse(r.value, nullptr, false);
    // Long lists belong in the script that made them, not in the conversation.
    if (!host_.trusted() && r.value.size() > 24000) v = r.value.substr(0, 24000) + "... (cut: return less)";
    if (!v.is_null()) out["result"] = v;
  }
  if (!s.printed.empty()) out["printed"] = s.printed.size() == 1 ? s.printed[0] : s.printed;
  if (out.empty()) out["done"] = true;
  return out;
}

json ToolBox::undoChange(const Caller& c) {
  Document& d = host_.doc();
  auto* m = host_.drawing();
  auto ours = [](const std::string& l) { return l.rfind(kUndoMark, 0) == 0; };
  Step s;
  const auto at = std::find_if(steps_.rbegin(), steps_.rend(), [&](auto& x) { return x.file == host_.fileKey(); });
  if (at != steps_.rend()) s = *at;
  if (!s.sketch.empty() && s.session != c.session) throw ToolError("The last change here was made by another AI session, so it is not yours to undo");
  if (!s.sketch.empty() && !s.three && !s.two) {   // only the sketch changed
    host_.sketch("undo", {{"key", s.sketch}});
    steps_.erase(std::next(at).base());
    return {{"undone", plainText(s.label.substr(4)) + " (sketch)"}};
  }
  // On the BIM screen it goes by the screen's own history, so that its views stay as they are.
  const auto screen = s.bim ? host_.bimScreen() : Host::BimScreen{};
  const bool there = screen.sync && s.bimCount > 0 && !s.bimTop.empty() && newestIn(bimCall(screen.sync->engine(), "doc.history", {{"max", 1}})) == s.bimTop;
  if (there && s.onlyBim) {
    if (s.session != c.session) throw ToolError("The last change here was made by another AI session, so it is not yours to undo");
    for (int i = 0; i < s.bimCount; ++i) bimCall(screen.sync->engine(), "doc.undo");
    if (!s.sketch.empty()) host_.sketch("undo", {{"key", s.sketch}});
    bimTake(*screen.sync, d);   // what shows it in 3D and 2D follows
    host_.bimTaken();
    steps_.erase(std::next(at).base());
    host_.prepare();
    host_.drawingChanged();
    return {{"undone", plainText(s.label.substr(4))}};
  }
  // Matching the two sides, and the BIM screen saving its model again, leave steps of their own on top. They go with
  // this one, and are put back when something of the person's lies between.
  int threeOver = 0, twoOver = 0;
  if (s.bim) {
    static const std::set<std::string> own{"From drafting", "Match drafting", "From the model", "Match the model", "BIM view", "BIM plan", "BIM floors"};
    while (d.undoLabel() != s.label && own.count(d.undoLabel()) && d.undo()) ++threeOver;
    while (m && m->undoLabel() != s.label && own.count(m->undoLabel()) && m->undo()) ++twoOver;
    if ((s.three && d.undoLabel() != s.label) || (s.two && m && m->undoLabel() != s.label)) {
      for (; threeOver; --threeOver) d.redo();
      for (; twoOver; --twoOver) m->redo();
    }
  }
  auto refuse = [&](const char* why) {
    for (; threeOver; --threeOver) d.redo();
    for (; twoOver; --twoOver) m->redo();
    throw ToolError(why);
  };
  bool three = s.three && d.undoLabel() == s.label, two = s.two && m && m->undoLabel() == s.label;
  if ((three || two) && s.session != c.session) refuse("The last change here was made by another AI session, so it is not yours to undo");
  // The person may have undone or drawn since; then only what still lies on top can go.
  if (!three && !two) three = ours(d.undoLabel()), two = !three && m && ours(m->undoLabel());
  if (!three && !two) refuse("The last change was not made by an AI, so it is the person's to undo");
  const bool building = s.bim && (three || two) && (!s.three || three) && (!s.two || two);
  if (s.bim && !building) refuse("The model was changed since, so the BIM part cannot be taken back from here. Take it back on the BIM screen");
  auto same = [](auto& a, auto& b) { return a == b || (a && b && *a == *b); };
  if (building && !there && !same(d.bimModel(), s.bimAfter)) refuse("The BIM model was changed since, so take that back on the BIM screen");
  if (there)
    for (int i = 0; i < s.bimCount; ++i) bimCall(screen.sync->engine(), "doc.undo");
  if (!s.sketch.empty() && three == s.three && two == s.two) host_.sketch("undo", {{"key", s.sketch}});
  const std::string label = three ? d.undoLabel() : m->undoLabel();
  if (three) d.undo(), graphUndo_[host_.fileKey()].sync(d, host_.graph());
  if (there) {
    if (const auto now = screen.sync->pull()) d.setBimModel(*now);
    host_.bimTaken();
  } else if (building) d.setBimModel(s.bimBefore ? *s.bimBefore : std::string());
  if (two) m->undo();
  // Both sides are as they were, and so is what ties them.
  if (auto* l = host_.links(); l && three == s.three && two == s.two && (three || two)) *l = s.links;
  if (at != steps_.rend()) steps_.erase(std::next(at).base());
  host_.prepare();
  host_.drawingChanged();
  return {{"undone", plainText(label.substr(4))}};
}

std::string scriptGuide() {
  return findTool("run_script")->description +
         "\n\nOn the command line a script can also use readText(path), writeText(path, text) and exportTo('picture.png',{view:'perspective',width:800}),\n"
         "and its words after -- are in the list args. exportTo('sheet.pdf') prints the pages; exportTo('plan.pdf',{from:'draft'}) the 2D drawing.\n"
         "exportTo(path,{objects:[...]}) writes only those.\n"
         "In the 2D drawing: draft.type('line 0,0 100,0') takes command lines as they are typed and gives the questions and answers back;\n"
         "draft.objects({in:[[0,0],[500,300]],crossing:true}) what lies in a window; draft.shapes() area, length and faults of each outline;\n"
         "draft.loops() outlines made of loose lines, with gaps; draft.unused() layers, blocks and styles nothing uses.";
}

}  // namespace ak::ai
