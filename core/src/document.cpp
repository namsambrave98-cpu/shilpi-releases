#include <akriti/document.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mapping.hpp>

#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Iterator.hxx>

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
  }
  return "?";
}

GeomKind classify(const TopoDS_Shape& s) {
  if (s.IsNull()) return GeomKind::Empty;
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
  auto it = state_.objects.find(id);
  return it == state_.objects.end() ? nullptr : it->second;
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
    if (l.name == name) return &l;
  return nullptr;
}

Color Document::displayColor(const Object& o) const {
  if (o.color) return *o.color;
  if (auto* l = layer(o.layer)) return l->color;
  return {};
}

bool Document::isVisible(const Object& o) const {
  if (o.hidden) return false;
  auto* l = layer(o.layer);
  return !l || l->visible;
}

bool Document::isLocked(const Object& o) const {
  if (o.locked) return true;
  auto* l = layer(o.layer);
  return l && l->locked;
}

BBox Document::boundingBox(bool visibleOnly) const {
  BBox b;
  for (auto& [id, o] : state_.objects) {
    if (visibleOnly && !isVisible(*o)) continue;
    b.add(geom::boundingBox(o->shape));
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

ObjectId Document::add(Object obj) {
  AutoTx tx(*this, "Add");
  if (obj.id == kNoObject || state_.objects.count(obj.id)) obj.id = nextId_++;
  else if (obj.id >= nextId_) nextId_ = obj.id + 1;
  if (!layer(obj.layer)) obj.layer = state_.currentLayer;
  mapping::follow(obj);
  obj.revision = nextRevision();
  ObjectId id = obj.id;
  state_.objects[id] = std::make_shared<const Object>(std::move(obj));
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
  mapping::follow(obj);
  obj.revision = nextRevision();
  state_.objects[id] = std::make_shared<const Object>(std::move(obj));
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
  selection_.clear();
  touch();
}

LayerId Document::addLayer(const std::string& name, Color color) {
  if (auto* l = layerByName(name)) return l->id;
  AutoTx tx(*this, "Add layer");
  LayerId id = nextLayerId_++;
  state_.layers.push_back(Layer{id, name, color, true, false, {}});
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

// ---- transactions -------------------------------------------------------

void Document::begin(const std::string& label) {
  if (txDepth_++ == 0) {
    txStart_ = state_;
    txLabel_ = label;
    txDirty_ = false;
    txNested_.clear();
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
  for (auto& [id, o] : state_.objects) {
    auto it = before.objects.find(id);
    if (it == before.objects.end() || it->second != o) out.insert(id);
  }
  for (auto& [id, o] : before.objects)
    if (!state_.objects.count(id)) out.insert(id);
  return out;
}

void Document::commit() {
  if (txDepth_ == 0) return;
  if (--txDepth_ > 0) {
    if (!txNested_.empty()) txNested_.pop_back();
    return;
  }
  if (!txDirty_) return;
  undo_.push_back(Step{txLabel_, std::move(txStart_)});
  if (undo_.size() > undoLimit_) undo_.erase(undo_.begin());
  redo_.clear();
  txStart_ = State{};
  notify();
}

void Document::commitQuiet() {
  if (txDepth_ != 1) return commit();  // inside another step it belongs to that step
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
    notify();
    return;
  }
  txDepth_ = 0;
  txNested_.clear();
  if (txDirty_) {
    state_ = std::move(txStart_);
    for (auto it = selection_.begin(); it != selection_.end();)
      it = state_.objects.count(*it) ? std::next(it) : selection_.erase(it);
    ++changeCounter_;
    notify();
  }
  txStart_ = State{};
}

bool Document::undo() {
  if (undo_.empty() || inTransaction()) return false;
  Step s = std::move(undo_.back());
  undo_.pop_back();
  redo_.push_back(Step{s.label, state_});
  state_ = std::move(s.before);
  for (auto it = selection_.begin(); it != selection_.end();)
    it = state_.objects.count(*it) ? std::next(it) : selection_.erase(it);
  ++changeCounter_;
  ++restoreCounter_;
  notify();
  return true;
}

bool Document::redo() {
  if (redo_.empty() || inTransaction()) return false;
  Step s = std::move(redo_.back());
  redo_.pop_back();
  undo_.push_back(Step{s.label, state_});
  state_ = std::move(s.before);
  for (auto it = selection_.begin(); it != selection_.end();)
    it = state_.objects.count(*it) ? std::next(it) : selection_.erase(it);
  ++changeCounter_;
  ++restoreCounter_;
  notify();
  return true;
}

// ---- selection ----------------------------------------------------------

void Document::select(ObjectId id, bool on) {
  if (on && !state_.objects.count(id)) return;
  bool changed = on ? selection_.insert(id).second : selection_.erase(id) > 0;
  if (changed) ++changeCounter_;
}

void Document::selectOnly(const std::vector<ObjectId>& ids) {
  std::set<ObjectId> next;
  for (auto id : ids)
    if (state_.objects.count(id)) next.insert(id);
  if (!selection_.empty() && selection_ != next) prevSelection_ = selection_;
  selection_.clear();
  for (auto id : ids)
    if (state_.objects.count(id)) selection_.insert(id);
  ++changeCounter_;
}

void Document::clearSelection() {
  if (selection_.empty()) return;
  prevSelection_ = selection_;
  selection_.clear();
  ++changeCounter_;
}

void Document::touch() {
  txDirty_ = true;
  ++changeCounter_;
}

void Document::notify() {
  for (auto& cb : listeners_) cb();
}

std::string Document::summary() const {
  std::map<GeomKind, int> counts;
  for (auto& [id, o] : state_.objects) counts[o->kind()]++;
  std::ostringstream os;
  bool first = true;
  for (auto& [k, n] : counts) {
    if (!first) os << ", ";
    first = false;
    os << n << ' ' << geomKindName(k) << (n == 1 ? "" : "s");
  }
  if (first) os << "empty";
  os << " on " << state_.layers.size() << " layer" << (state_.layers.size() == 1 ? "" : "s");
  return os.str();
}

Transaction::~Transaction() {
  if (cancelled_ || std::uncaught_exceptions() > uncaught_) doc_.rollback();
  else doc_.commit();
}

}  // namespace ak
