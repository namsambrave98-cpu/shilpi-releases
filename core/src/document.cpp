#include <akriti/steel/steel.hpp>
#include <akriti/annotation.hpp>
#include <akriti/document.hpp>
#include <akriti/mesh.hpp>
#include <akriti/flat.hpp>
#include <akriti/geometry.hpp>
#include <akriti/clipping.hpp>
#include <akriti/layouts.hpp>
#include <akriti/mapping.hpp>
#include <akriti/subd.hpp>

#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Iterator.hxx>

#include <algorithm>
#include <utility>
#include <atomic>
#include <cctype>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace ak {

const char* geomKindName(GeomKind k) {
  switch (k) {
    case GeomKind::Empty: return "empty";
    case GeomKind::Point: return "point";
    case GeomKind::Curve: return "curve";
    case GeomKind::Surface: return "surface";
    case GeomKind::PolySurface: return "polysurface";
    case GeomKind::Solid: return "solid";
    case GeomKind::Mesh: return "mesh";
    case GeomKind::Block: return "block instance";
    case GeomKind::Light: return "light";
  }
  return "?";
}

GeomKind classify(const Shape& s) { return s.flat() ? GeomKind::Solid : classify(s.get()); }
GeomKind classify(const TopoDS_Shape& s) {
  if (s.IsNull()) return GeomKind::Empty;
  if (mesh::isMesh(s)) return GeomKind::Mesh;
  if (TopExp_Explorer(s, TopAbs_SOLID).More()) return GeomKind::Solid;
  int faces = 0;
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) ++faces;
  if (faces == 1) return GeomKind::Surface;
  if (faces > 1) return GeomKind::PolySurface;
  if (TopExp_Explorer(s, TopAbs_EDGE).More()) return GeomKind::Curve;
  if (TopExp_Explorer(s, TopAbs_VERTEX).More()) return GeomKind::Point;
  return GeomKind::Empty;
}

Document::Document() {
  // Default layers, similar to a fresh fabrication template.
  Layer def{0, "Default", Color{0, 0, 0}, true, false};
  state_.layers.push_back(def);
  state_.currentLayer = 0;
}

ObjectPtr Document::get(ObjectId id) const {
  auto* o = state_.objects.get(id);
  return o ? *o : nullptr;
}

std::vector<ObjectId> Document::objectIds() const {
  std::vector<ObjectId> ids;
  ids.reserve(state_.objects.size());
  for (auto& [id, _] : state_.objects) ids.push_back(id);
  return ids;
}

const Layer* Document::layer(LayerId id) const {
  for (auto& l : state_.layers)
    if (l.id == id) return &l;
  return nullptr;
}

const Layer* Document::layerByName(const std::string& name) const {
  for (auto& l : state_.layers)
    if (l.name == name && l.parent == kNoLayer) return &l;
  for (auto& l : state_.layers)
    if (l.parent != kNoLayer && layerPath(l.id) == name) return &l;
  for (auto& l : state_.layers)
    if (l.name == name) return &l;
  return nullptr;
}

const Layer* Document::layerAt(const std::string& path) const {
  for (auto& l : state_.layers)
    if (l.name == path && l.parent == kNoLayer) return &l;
  for (auto& l : state_.layers)
    if (l.parent != kNoLayer && layerPath(l.id) == path) return &l;
  return nullptr;
}

std::string Document::layerPath(LayerId id) const {
  std::string path;
  int guard = 0;
  for (auto* l = layer(id); l && guard++ < 64; l = l->parent == kNoLayer ? nullptr : layer(l->parent))
    path = path.empty() ? l->name : l->name + "::" + path;
  return path;
}

std::vector<LayerId> Document::sublayers(LayerId id, bool all) const {
  std::vector<LayerId> out;
  for (auto& l : state_.layers)
    if (l.parent == id && l.id != id) {
      out.push_back(l.id);
      if (all && out.size() < 100000) {
        auto below = sublayers(l.id, true);
        out.insert(out.end(), below.begin(), below.end());
      }
    }
  return out;
}

LayerLook Document::layerLook(LayerId id, const ViewContext& view) const {
  LayerLook k;
  const Layer* l = layer(id);
  if (!l) return k;
  k.layer = l;
  k.color = l->color;
  k.printColor = l->printColor;
  k.printWidth = l->printWidth;
  const LayerOverrides* over = nullptr;
  if (view.detail) {
    if (auto it = state_.objects.find(view.detail); it != state_.objects.end() && it->second->detail)
      over = &it->second->detail->layers;
  } else if (view.layout) {
    if (auto* lay = layout(view.layout)) over = &lay->layers;
  }
  if (over)
    if (auto it = over->find(id); it != over->end()) {
      if (it->second.color) k.color = *it->second.color;
      if (it->second.printColor) k.printColor = *it->second.printColor;
      if (it->second.printWidth) k.printWidth = *it->second.printWidth;
    }
  // On only when every layer above is on as well.
  int guard = 0;
  for (auto* p = l; p && guard++ < 64; p = p->parent == kNoLayer ? nullptr : layer(p->parent)) {
    if (!p->visible) k.visible = false;
    if (p->locked) k.locked = true;
    if (!over && !view.layout && !p->modelOn) k.visible = false;
    if (over)
      if (auto it = over->find(p->id); it != over->end() && it->second.visible && !*it->second.visible) k.visible = false;
  }
  return k;
}

std::map<LayerId, LayerLook> Document::layerLooks(const ViewContext& view) const {
  std::map<LayerId, LayerLook> out;
  for (auto& l : state_.layers) out[l.id] = layerLook(l.id, view);
  return out;
}

bool Document::layerLocked(LayerId id) const { return layerLook(id, view_).locked; }

const Layout* Document::layout(LayoutId id) const {
  for (auto& l : state_.layouts)
    if (l.id == id) return &l;
  return nullptr;
}

const Linetype* Document::linetype(const std::string& name) const {
  auto same = [](const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
      if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i])) return false;
    return true;
  };
  for (auto& l : state_.linetypes)
    if (same(l.name, name)) return &l;
  for (auto& l : standardLinetypes())
    if (same(l.name, name)) return &l;
  return nullptr;
}

const HatchPattern* Document::hatch(const std::string& name) const {
  for (auto& h : state_.hatches)
    if (h.name == name) return &h;
  for (auto& h : standardHatches())
    if (h.name == name) return &h;
  return nullptr;
}

void Document::setView(const ViewContext& v) {
  if (v == view_) return;
  bool spaceChanged = v.space() != view_.space();
  view_ = v;
  // Objects of another space can't stay picked: nothing there could show or change them.
  if (spaceChanged && !selection_.empty()) {
    std::set<ObjectId> keep;
    for (auto id : selection_)
      if (auto o = get(id); o && o->space == v.space()) keep.insert(id);
    selection_ = keep;
  }
  ++changeCounter_;
}

Color Document::displayColor(const Object& o, const ViewContext& view) const {
  if (o.color) return *o.color;
  if (layer(o.layer)) return layerLook(o.layer, view).color;
  return {};
}

Color Document::printColor(const Object& o, const ViewContext& view) const {
  if (o.plot.printColorByDisplay) return displayColor(o, view);
  if (o.plot.printColor) return *o.plot.printColor;
  if (layer(o.layer)) return layerLook(o.layer, view).printColor;
  return Color{0, 0, 0};
}

double Document::printWidth(const Object& o, const ViewContext& view) const {
  double w = o.plot.printWidth ? *o.plot.printWidth : layerLook(o.layer, view).printWidth;
  if (w < 0) return kNoPrint;
  return w == 0 ? state_.defaultPrintWidth : w;
}

const Linetype& Document::linetypeOf(const Object& o) const {
  std::string name = o.plot.linetype;
  if (name.empty() && o.drafting && o.drafting->linetype != "ByLayer") name = o.drafting->linetype;
  if (name.empty())
    if (auto* l = layer(o.layer)) name = l->linetype;
  if (auto* lt = linetype(name)) return *lt;
  return standardLinetypes().front();
}

const SectionStyle* Document::sectionStyle(const Object& o, const Object* plane) const {
  if (o.plot.sectionByPlane) return plane && plane->plot.section ? &*plane->plot.section : nullptr;
  if (o.plot.section) return &*o.plot.section;
  if (auto* l = layer(o.layer); l && l->section) return &*l->section;
  return nullptr;
}

bool Document::isVisible(const Object& o, const ViewContext& view) const {
  if (o.space != view.space() || o.hidden) return false;
  if (view.detail) {
    auto d = get(view.detail);
    if (d && d->detail && d->detail->hidden.count(o.id)) return false;
  }
  return !layer(o.layer) || layerLook(o.layer, view).visible;
}

bool Document::isLocked(const Object& o) const {
  if (o.locked) return true;
  return layer(o.layer) && layerLook(o.layer, view_).locked;
}

// ---- measures kept with the objects ------------------------------------------------------------

struct Measured {
  Shape shape;  // what they belong to
  std::optional<BBox> box, exactBox;
  std::optional<double> volume, area, length;
  std::optional<std::string> words;
  std::optional<int> faces;
};
namespace measure {
namespace {
std::mutex& guard() {
  static std::mutex m;
  return m;
}
std::shared_ptr<const Measured> kept(const Object& o) {
  std::lock_guard g(guard());
  return o.measured && o.measured->shape.IsEqual(o.shape) ? o.measured : nullptr;
}
template <class T, class F>
T value(const Object& o, std::optional<T> Measured::*part, F&& work) {
  if (auto k = kept(o); k && (*k).*part) return *((*k).*part);
  T v = work();  // outside the lock: this can take long
  std::lock_guard g(guard());
  auto n = std::make_shared<Measured>(o.measured && o.measured->shape.IsEqual(o.shape) ? *o.measured : Measured{o.shape});
  (*n).*part = v;
  o.measured = n;
  return v;
}
}  // namespace
BBox box(const Object& o) { return value(o, &Measured::box, [&] { return geom::boundingBox(o.shape); }); }
BBox exactBox(const Object& o) { return value(o, &Measured::exactBox, [&] { return geom::boundingBox(o.shape, true); }); }
double volume(const Object& o) { return value(o, &Measured::volume, [&] { if (o.shape.flat()) return o.shape.flat()->volume() * (o.shape.Orientation() == TopAbs_REVERSED ? -1 : 1);
    return geom::volume(o.shape); }); }
double area(const Object& o) { return value(o, &Measured::area, [&] { return o.shape.flat() ? o.shape.flat()->area() : geom::area(o.shape); }); }
double length(const Object& o) { return value(o, &Measured::length, [&] { return geom::length(o.shape.fresh()); }); }
const std::string describe(const Object& o) { return value(o, &Measured::words, [&] { return geom::describe(o.shape.fresh()); }); }
int faces(const Object& o) {
  return value(o, &Measured::faces, [&] {
    if (auto m = mesh::of(o.shape)) return 0;  // a mesh is summed up at once
    if (o.shape.flat()) return int(o.shape.flat()->faceCount());
    int n = 0;
    for (TopExp_Explorer e(o.shape, TopAbs_FACE); e.More(); e.Next()) ++n;
    return n;
  });
}
bool known(const Object& o) {
  auto k = kept(o);
  return k && k->area && (k->volume || classify(o.shape) != GeomKind::Solid);
}
}  // namespace measure

std::uint64_t Document::freshCounter() {
  static std::atomic<std::uint64_t> documents{0};
  return (++documents) << 36;
}

std::shared_ptr<const std::vector<ObjectPtr>> Document::special() const {
  static std::mutex m;
  std::lock_guard g(m);
  if (special_ && specialOf_.sameAs(state_.objects)) return special_;
  auto out = std::make_shared<std::vector<ObjectPtr>>();
  for (auto& [id, o] : state_.objects)
    if (o->annotation || o->drafting || o->block || o->light || o->detail || o->clip || clip::isClippingPlane(*o)) out->push_back(o);
  specialOf_ = state_.objects, special_ = out;
  return special_;
}

BBox Document::boundingBox(bool visibleOnly) const {
  BBox b;
  for (auto& [id, o] : state_.objects) {
    if (visibleOnly ? !isVisible(*o) : o->space != view_.space()) continue;
    b.add(measure::box(*o));
  }
  return b;
}

// ---- editing ------------------------------------------------------------

struct Document::AutoTx {
  Document& d;
  bool own;
  AutoTx(Document& doc, const char* label) : d(doc), own(!doc.inTransaction()) {
    if (own) d.begin(label);
  }
  ~AutoTx() {
    if (own) d.commit();
  }
};

// Solids of flat faces are kept as numbers. Isocurves are read from the exact one, along with its own triangles.
static void keepLight(Object& o) {
  if (o.isocurves) o.shape.edit();
  else o.shape.settle();
}

ObjectId Document::add(Object obj) {
  AutoTx tx(*this, "Add");
  const ObjectId was = obj.id;
  if (obj.id == kNoObject || state_.objects.count(obj.id)) obj.id = nextId_++;
  else if (obj.id >= nextId_) nextId_ = obj.id + 1;
  if (!layer(obj.layer)) obj.layer = state_.currentLayer;
  // Copies of detail frames keep their own page; everything else lands where work is going on.
  if (obj.revision == 0 && obj.space == 0) obj.space = view_.space();
  subd::follow(obj);
  mapping::follow(obj);
  if (obj.revision > 1) copies_.push_back({obj.revision, obj.id, was});
  obj.revision = nextRevision();
  keepLight(obj);
  ObjectId id = obj.id;
  state_.objects.set(id, std::make_shared<const Object>(std::move(obj)));
  touch();
  return id;
}

ObjectId Document::addShape(const TopoDS_Shape& shape, const FaceNames& names) {
  Object o;
  o.shape = shape;
  o.names = names.empty() ? nameFresh(shape, nextTag("obj")) : names;
  o.layer = state_.currentLayer;
  return add(std::move(o));
}

void Document::replace(ObjectId id, Object obj) {
  if (!state_.objects.count(id)) throw std::out_of_range("no object " + std::to_string(id));
  AutoTx tx(*this, "Edit");
  obj.id = id;
  // What bends or cuts a shape cannot do that to a block, which stays what its definition says.
  if (const auto old = state_.objects.at(id); old->block && obj.block == old->block && !obj.shape.IsPartner(old->shape))
    throw GeometryError("a block cannot be changed that way; explode it first, or edit the block");
  if (const auto old = state_.objects.at(id); obj.detail && !obj.shape.IsEqual(old->shape) && !layouts::upright(obj) && layouts::upright(*old))
    throw GeometryError("a detail's frame stays upright on the page; turn the view inside it instead");
  subd::follow(obj);
  mapping::follow(obj);
  obj.revision = nextRevision();
  keepLight(obj);
  state_.objects.set(id, std::make_shared<const Object>(std::move(obj)));
  touch();
}

void Document::replaceShape(ObjectId id, const TopoDS_Shape& shape, const FaceNames& names) {
  auto cur = get(id);
  if (!cur) throw std::out_of_range("no object " + std::to_string(id));
  Object o = *cur;
  o.shape = shape;
  o.names = names;
  replace(id, std::move(o));
}

bool Document::remove(ObjectId id) {
  if (!state_.objects.count(id)) return false;
  AutoTx tx(*this, "Delete");
  state_.objects.erase(id);
  selection_.erase(id);
  touch();
  return true;
}

void Document::clear() {
  AutoTx tx(*this, "Clear");
  state_.objects.clear();
  state_.blocks.clear();
  state_.blockEdit.reset();
  selection_.clear();
  touch();
}

LayerId Document::addLayer(const std::string& name, Color color) {
  // Only the very place named: a sublayer "A::Walls" does not stand in the way of a top-level "Walls".
  if (auto* l = layerAt(name)) return l->id;
  AutoTx tx(*this, "Add layer");
  // "Parent::Child": find or make each layer on the way down.
  LayerId parent = kNoLayer;
  std::string rest = name;
  for (std::size_t at; (at = rest.find("::")) != std::string::npos; rest = rest.substr(at + 2)) {
    std::string part = rest.substr(0, at);
    if (part.empty()) continue;
    LayerId found = kNoLayer;
    for (auto& l : state_.layers)
      if (l.parent == parent && l.name == part) found = l.id;
    if (found == kNoLayer) {
      found = nextLayerId_++;
      Layer up;
      up.id = found, up.name = part, up.color = color, up.parent = parent;
      state_.layers.push_back(up);
    }
    parent = found;
  }
  LayerId id = nextLayerId_++;
  Layer l;
  l.id = id, l.name = rest, l.color = color, l.parent = parent;
  state_.layers.push_back(l);
  touch();
  return id;
}

void Document::setLayer(const Layer& layer) {
  AutoTx tx(*this, "Layer");
  for (auto& l : state_.layers)
    if (l.id == layer.id) {
      l = layer;
      touch();
      return;
    }
  state_.layers.push_back(layer);
  if (layer.id >= nextLayerId_) nextLayerId_ = layer.id + 1;
  touch();
}

void Document::setCurrentLayer(LayerId id) {
  if (!layer(id)) return;
  AutoTx tx(*this, "Current layer");
  state_.currentLayer = id;
  touch();
}

void Document::setUnits(LengthUnit u) {
  AutoTx tx(*this, "Units");
  state_.units = u;
  touch();
}

void Document::setNote(const std::string& key, const std::string& value) {
  AutoTx tx(*this, "Note");
  state_.notes[key] = value;
  touch();
}

void Document::setBimModel(std::string bytes) {
  if (bytes.empty() && !bim_) return;
  bim_ = bytes.empty() ? nullptr : std::make_shared<const std::string>(std::move(bytes));
  ++contentCounter_;
  notify();
}

void Document::keepBimModelInStep() {
  if (txDepth_ > 0 && !txBim_) txBim_ = bim_;
}

namespace {
bool sameBim(const std::shared_ptr<const std::string>& a, const std::shared_ptr<const std::string>& b) {
  return a == b || (a && b && *a == *b);
}
}  // namespace

void Document::swapBim(Step& taken, Step& other) {
  if (!taken.bim || !sameBim(bim_, taken.bim->from)) return;  // changed in BIM since: leave the model
  other.bim = BimSwap{taken.bim->from, taken.bim->to};
  bim_ = taken.bim->to;
}

void Document::removeNote(const std::string& key) {
  if (!state_.notes.count(key)) return;
  AutoTx tx(*this, "Note");
  state_.notes.erase(key);
  touch();
}

void Document::editMaterials(const std::string& label, const std::function<void(State&)>& f) {
  AutoTx tx(*this, label.c_str());
  f(state_);
  touch();
}

void Document::editState(const std::string& label, const std::function<void(State&)>& f) {
  AutoTx tx(*this, label.c_str());
  f(state_);
  if (state_.layers.empty()) state_.layers.push_back(Layer{0, "Default", Color{0, 0, 0}});
  for (auto& l : state_.layers) nextLayerId_ = std::max(nextLayerId_, l.id + 1);
  for (auto& [id, o] : state_.objects) nextId_ = std::max(nextId_, id + 1);  // a state copied in brings its numbers
  if (!layer(state_.currentLayer)) state_.currentLayer = state_.layers.front().id;
  for (auto it = selection_.begin(); it != selection_.end();)
    it = state_.objects.count(*it) ? std::next(it) : selection_.erase(it);
  touch();
}

void Document::stand(State whole) {
  const bool was = std::exchange(following_, true);
  editState("Copy", [&](State& s) { s = std::move(whole); });
  following_ = was;
  clearUndo();
}

// ---- transactions -------------------------------------------------------

void Document::begin(const std::string& label) {
  if (txDepth_++ == 0) {
    txStart_ = state_;
    txLabel_ = label;
    txDirty_ = false;
    txNested_.clear();
    copies_.clear();
    txBim_.reset();
  } else {
    // A transaction inside another (a command run by a script): remember where it began,
    // so a failure undoes only this command.
    txNested_.push_back({state_, txDirty_});
  }
}

std::set<ObjectId> Document::changedInTransaction() const {
  std::set<ObjectId> out;
  if (txDepth_ == 0) return out;
  const State& before = txNested_.empty() ? txStart_ : txNested_.back().first;
  state_.objects.differences(before.objects, [&](ObjectId id, const ObjectPtr*, const ObjectPtr*) { out.insert(id); });
  return out;
}

void Document::followUp() {
  if (following_ || !txDirty_) return;
  following_ = true;
  try {
    steel::follow(*this, txNested_.empty() ? txStart_ : txNested_.back().first);
  } catch (...) {
  }
  try {
    annotation::follow(*this, txNested_.empty() ? txStart_ : txNested_.back().first);
  } catch (...) {  // the change itself stands, whatever happens to a dimension of it
  }
  following_ = false;
}

void Document::commit() {
  if (txDepth_ == 0) return;
  followUp();
  if (--txDepth_ > 0) {
    if (!txNested_.empty()) txNested_.pop_back();
    return;
  }
  if (!txDirty_) return;
  undo_.push_back(Step{txLabel_, std::move(txStart_), {}, ++stamps_});
  if (txBim_ && !sameBim(*txBim_, bim_)) undo_.back().bim = BimSwap{*txBim_, bim_};
  txBim_.reset();
  if (undo_.size() > undoLimit_) undo_.erase(undo_.begin());
  redo_.clear();
  txStart_ = State{};
  notify();
}

void Document::commitQuiet() {
  if (txDepth_ != 1) return commit();  // inside another step it belongs to that step
  followUp();
  txDepth_ = 0;
  txNested_.clear();
  txStart_ = State{};
  if (txDirty_) notify();
}

void Document::rollback() {
  if (txDepth_ == 0) return;
  if (txDepth_ > 1 && !txNested_.empty()) {
    // Undo only the inner transaction; the outer one carries on.
    --txDepth_;
    state_ = std::move(txNested_.back().first);
    txDirty_ = txNested_.back().second;
    txNested_.pop_back();
    for (auto it = selection_.begin(); it != selection_.end();)
      it = state_.objects.count(*it) ? std::next(it) : selection_.erase(it);
    ++changeCounter_;
    ++contentCounter_;
    notify();
    return;
  }
  txDepth_ = 0;
  txNested_.clear();
  if (txBim_) bim_ = *txBim_, txBim_.reset();
  if (txDirty_) {
    state_ = std::move(txStart_);
    for (auto it = selection_.begin(); it != selection_.end();)
      it = state_.objects.count(*it) ? std::next(it) : selection_.erase(it);
    ++changeCounter_;
    ++contentCounter_;
    notify();
  }
  txStart_ = State{};
}

std::size_t Document::undoObjects(const std::set<ObjectId>& ids) {
  AutoTx tx(*this, "UndoSelected");
  std::size_t n = 0;
  for (auto id : ids) {
    auto now = state_.objects.find(id);
    if (now == state_.objects.end()) continue;
    for (auto s = undo_.rbegin(); s != undo_.rend(); ++s) {
      if (s->label == "UndoSelected") continue;   // so that doing it twice goes back two changes
      auto was = s->before.objects.find(id);
      if (was == s->before.objects.end()) break;  // it was made here
      if (was->second->revision >= now->second->revision) continue;
      state_.objects.set(id, was->second);
      touch(), ++n;
      break;
    }
  }
  return n;
}

bool Document::undo() {
  if (undo_.empty() || inTransaction()) return false;
  Step s = std::move(undo_.back());
  undo_.pop_back();
  redo_.push_back(Step{s.label, state_, {}, s.stamp});
  swapBim(s, redo_.back());
  state_ = std::move(s.before);
  for (auto it = selection_.begin(); it != selection_.end();)
    it = state_.objects.count(*it) ? std::next(it) : selection_.erase(it);
  ++changeCounter_;
  ++contentCounter_;
  ++restoreCounter_;
  notify();
  return true;
}

bool Document::redo() {
  if (redo_.empty() || inTransaction()) return false;
  Step s = std::move(redo_.back());
  redo_.pop_back();
  undo_.push_back(Step{s.label, state_, {}, s.stamp});
  swapBim(s, undo_.back());
  state_ = std::move(s.before);
  for (auto it = selection_.begin(); it != selection_.end();)
    it = state_.objects.count(*it) ? std::next(it) : selection_.erase(it);
  ++changeCounter_;
  ++contentCounter_;
  ++restoreCounter_;
  notify();
  return true;
}

// ---- selection ----------------------------------------------------------

void Document::select(ObjectId id, bool on) {
  if (on && !state_.objects.count(id)) return;
  bool changed = on ? selection_.insert(id).second : selection_.erase(id) > 0;
  if (changed && on) pickedWhen_[id] = ++pickStamp_;
  if (changed) ++changeCounter_;
}

void Document::selectOnly(const std::vector<ObjectId>& ids) {
  std::set<ObjectId> next;
  for (auto id : ids)
    if (state_.objects.count(id)) next.insert(id);
  if (!selection_.empty() && selection_ != next) prevSelection_ = selection_;
  selection_.clear();
  pickedWhen_.clear();
  for (auto id : ids)
    if (state_.objects.count(id) && selection_.insert(id).second) pickedWhen_[id] = ++pickStamp_;
  ++changeCounter_;
}

std::vector<ObjectId> Document::selectionInOrder() const {
  std::vector<ObjectId> out(selection_.begin(), selection_.end());
  auto when = [&](ObjectId id) {
    auto it = pickedWhen_.find(id);
    return it == pickedWhen_.end() ? 0 : it->second;
  };
  std::stable_sort(out.begin(), out.end(), [&](ObjectId a, ObjectId b) { return when(a) < when(b); });
  return out;
}

std::vector<ObjectId> Document::withGroups(const std::vector<ObjectId>& ids) const {
  std::vector<ObjectId> out;
  std::set<ObjectId> have;
  std::set<std::string> groups;
  for (auto id : ids) {
    if (have.insert(id).second) out.push_back(id);
    if (auto o = get(id); o && !o->groups.empty()) groups.insert(o->groups.back());  // the outermost
  }
  if (groups.empty()) return out;
  for (auto& [id, o] : state_.objects)
    if (!have.count(id) && isSelectable(*o) && std::any_of(o->groups.begin(), o->groups.end(), [&](auto& g) { return groups.count(g) > 0; })) out.push_back(id);
  return out;
}

void Document::rememberSelection() {
  if (!selection_.empty()) prevSelection_ = selection_;
}

void Document::clearSelection() {
  if (selection_.empty()) return;
  prevSelection_ = selection_;
  selection_.clear();
  pickedWhen_.clear();
  ++changeCounter_;
}

void Document::touch() {
  txDirty_ = true;
  ++changeCounter_;
  ++contentCounter_;
}

void Document::notify() {
  for (auto& cb : listeners_) cb();
}

std::string Document::summary() const {
  if (summary_.first == changeCounter_) return summary_.second;
  std::map<GeomKind, int> counts;
  int texts = 0, dims = 0, hatches = 0;
  for (auto& [id, o] : state_.objects)
    if (o->detail) continue;
    else if (o->drafting && o->drafting->fill) ++hatches;
    else if (!o->annotation) counts[o->kind()]++;
    else if (o->annotation->kind == "Text" || o->annotation->kind == "Table" || o->annotation->kind == "Dot" || o->annotation->kind == "Leader") ++texts;
    else ++dims;
  std::ostringstream os;
  bool first = true;
  for (auto& [k, n] : counts) {
    if (!first) os << ", ";
    first = false;
    os << n << ' ' << geomKindName(k) << (n == 1 ? "" : "s");
  }
  for (auto& [name, n] : {std::pair{"text", texts}, std::pair{"dimension", dims}, std::pair{"hatch", hatches}}) {
    if (!n) continue;
    os << (first ? "" : ", ") << n << ' ' << name << (n == 1 ? "" : n && name[0] == 'h' ? "es" : "s");
    first = false;
  }
  if (first) os << "empty";
  os << " on " << state_.layers.size() << " layer" << (state_.layers.size() == 1 ? "" : "s");
  summary_ = {changeCounter_, os.str()};
  return os.str();
}

Transaction::~Transaction() {
  if (cancelled_ || std::uncaught_exceptions() > uncaught_) doc_.rollback();
  else doc_.commit();
}

void Document::noteChanged(std::uint64_t mark) {
  std::vector<ObjectId> changed;
  for (ObjectId id : objectIds())
    if (const auto o = get(id); o && o->revision > mark) changed.push_back(id);
  if (!changed.empty()) lastChanged_ = std::move(changed);
}

}  // namespace ak
