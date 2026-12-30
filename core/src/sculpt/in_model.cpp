#include <akriti/sculpt/in_model.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace ak::sculpt {

namespace {
constexpr std::uint64_t kNever = ~std::uint64_t(0);
bool sameForm(const Mesh& a, const Mesh& b) { return a.f == b.f && a.v == b.v; }

// The document knows nothing of the mask and the polygroups: a new mesh gets them from the old one where
// the two lie near each other.
void carryOver(TriMesh& to, const TriMesh& from) {
  const bool groups = std::any_of(from.group.begin(), from.group.end(), [](auto g) { return g != 0; });
  const bool mask = std::any_of(from.mask.begin(), from.mask.end(), [](float m) { return m != 0; });
  if (!groups && !mask) return;
  const Surface surface(from);
  const float reach = bounds(from).diagonal() * 0.05f, far = reach * reach;
  if (groups) {
    to.group.assign(to.t.size(), 0);
    parallelFor(to.t.size(), 1000, [&](std::size_t a, std::size_t b) {
      for (std::size_t i = a; i < b; ++i) {
        const Tri& t = to.t[i];
        const V3 &p = to.v[std::size_t(t[0])], &q = to.v[std::size_t(t[1])], &r = to.v[std::size_t(t[2])];
        const V3 n = (q - p).cross(r - p);
        const auto at = surface.nearestFacing((p + q + r) / 3.0f, n.length2() > 0 ? n.normalized() : V3{0, 0, 1}, 0, far);
        if (at.tri >= 0) to.group[i] = from.groupAt(std::size_t(at.tri));
      }
    });
  }
  if (mask) {
    to.mask.assign(to.v.size(), 0);
    parallelFor(to.v.size(), 1000, [&](std::size_t a, std::size_t b) {
      for (std::size_t i = a; i < b; ++i)
        if (const auto at = surface.nearest(to.v[i], far); at.tri >= 0) {
          const Tri& t = from.t[std::size_t(at.tri)];
          to.mask[i] = from.maskAt(std::size_t(t[0])) * at.u + from.maskAt(std::size_t(t[1])) * at.v + from.maskAt(std::size_t(t[2])) * at.w;
        }
    });
  }
}
// Where `at` goes when the points went from `a` to `b` by a move, turn, stretch or shear; false: by no such thing.
bool goesAlong(const std::vector<V3>& a, const std::vector<V3>& b, V3& at) {
  if (a.size() < 4) return false;
  auto furthest = [&](auto&& how) {
    std::size_t best = 0;
    float most = -1;
    for (std::size_t i = 0; i < a.size(); ++i)
      if (const float d = how(a[i] - a[0]); d > most) most = d, best = i;
    return best;
  };
  const std::size_t i = furthest([](const V3& d) { return d.length2(); });
  const V3 x = a[i] - a[0];
  const std::size_t j = furthest([&](const V3& d) { return x.cross(d).length2(); });
  const V3 y = a[j] - a[0], n = x.cross(y);
  const std::size_t k = furthest([&](const V3& d) { return std::abs(n.dot(d)); });
  const V3 z = a[k] - a[0];
  const float size = x.length(), whole = n.dot(z);
  const bool flat = std::abs(whole) < 1e-6f * size * size * size;
  const V3 u = b[i] - b[0], v = b[j] - b[0], w = b[k] - b[0];
  auto map = [&](const V3& p) {
    const V3 d = p - a[0];
    if (flat) return b[0] + d;  // a flat sheet: only moves are told
    return b[0] + u * (y.cross(z).dot(d) / whole) + v * (z.cross(x).dot(d) / whole) + w * (n.dot(d) / whole);
  };
  const float near = size * 1e-3f;
  for (std::size_t p = 0; p < a.size(); ++p)
    if (!((map(a[p]) - b[p]).length2() < near * near)) return false;
  at = map(at);
  return true;
}

}  // namespace

InModel::InModel(const Document& doc, std::vector<ObjectId> ids) : ids_(std::move(ids)) {
  std::vector<MeshPtr> meshes;
  BBox box;
  for (auto id : ids_) {
    auto o = doc.get(id);
    auto m = o ? mesh::of(o->shape) : nullptr;
    if (!m) throw std::runtime_error("it is not a mesh");
    for (auto& p : m->v) box.add(p);
    meshes.push_back(std::move(m));
  }
  if (meshes.empty()) throw std::runtime_error("there is no mesh");
  origin_ = box.center();
  if (meshes.size() == 1) {
    original_ = meshes.front();
    before_ = fromMesh(*original_, origin_, &pointOf_);
    session_ = std::make_unique<Session>(before_);
  } else {
    std::vector<TriMesh> parts;
    for (auto& m : meshes) parts.push_back(fromMesh(*m, origin_));
    std::vector<const TriMesh*> ptr;
    for (auto& p : parts) ptr.push_back(&p);
    session_ = std::make_unique<Session>(join(ptr));
  }
  agree(doc);
  enter(doc);
}

Mesh InModel::written() const {
  if (original_ && session_->sameTopology()) return moved(*original_, before_, session_->positions(), pointOf_, origin_);
  return toMesh(session_->finest(), origin_);
}

void InModel::agree(const Document& doc, bool alike) {
  revisions_.clear();
  for (auto id : ids_)
    if (auto o = doc.get(id)) revisions_.push_back(o->revision);
    else revisions_.push_back(0);
  if (auto o = doc.get(id())) keptShape_ = o->shape, keptMesh_ = mesh::of(o->shape);
  keptEdits_ = alike ? session_->edits() : kNever;
  content_ = doc.contentCounter(), top_ = doc.undoStamp();
}

bool InModel::keep(Document& doc) {
  if (session_->stroking() || doc.inTransaction()) return false;
  if (follow(doc) == Followed::Gone) return false;
  if (!behind()) return true;
  Mesh out = written();
  if (ids_.size() == 1 && keptMesh_ && sameForm(out, *keptMesh_)) {  // only the mask, the groups or the level
    keptEdits_ = session_->edits();
    return true;
  }
  const TopoDS_Shape shape = mesh::toShape(std::move(out));
  // More sculpting on top of the last goes into that step.
  const bool on = top_ > visit_ && own_.count(top_) && !doc.canRedo();
  doc.begin("Sculpt");
  try {
    doc.replaceShape(id(), shape, doc.get(id())->names);
    for (std::size_t i = 1; i < ids_.size(); ++i) doc.remove(ids_[i]);
  } catch (...) {
    doc.rollback();
    agree(doc, false);
    throw;
  }
  if (on) doc.commitQuiet();
  else doc.commit(), own_.insert(doc.undoStamp());
  ids_.resize(1);
  agree(doc);
  return true;
}

// Do the two hang together the same way, point for point?
bool InModel::onlyMoved(const MeshPtr& now, std::vector<V3>* to) const {
  if (!keptMesh_ || now->v.size() != keptMesh_->v.size() || now->f != keptMesh_->f) return false;
  std::vector<int> wasAt, isAt;
  const TriMesh was = fromMesh(*keptMesh_, origin_, &wasAt), is = fromMesh(*now, origin_, &isAt);
  if (wasAt != isAt) return false;
  const TriMesh mine = session_->finest();
  if (mine.v.size() != was.v.size()) return false;
  if (!behind()) {
    const float near = std::max(bounds(mine).diagonal(), 1e-6f) * 1e-4f;
    for (std::size_t i = 0; i < mine.v.size(); ++i)
      if ((mine.v[i] - was.v[i]).length2() > near * near) return false;
  }
  if (!to) return true;
  *to = mine.v;
  for (std::size_t i = 0; i < now->v.size(); ++i) {
    const std::size_t p = std::size_t(isAt[i]);
    if (now->v[i] == keptMesh_->v[i]) continue;  // keeps the exact numbers
    (*to)[p] = behind() ? mine.v[p] + (is.v[p] - was.v[p]) : is.v[p];
  }
  return true;
}

void InModel::rebase(const MeshPtr& now) {
  if (!original_ || !now || original_ == now || original_->f != now->f || original_->v.size() != now->v.size()) return;
  std::vector<int> at;
  TriMesh m = fromMesh(*now, origin_, &at);
  if (at != pointOf_) return;
  original_ = now, before_ = std::move(m);
}

void InModel::shift(const std::vector<V3>& to) {
  V3 at = middle();
  const bool along = goesAlong(session_->finest().v, to, at);
  session_->movePoints(to);
  if (along) middles_.emplace_back(session_->steps(), at);
}

V3 InModel::middle() {
  while (!middles_.empty() && middles_.back().first > session_->steps()) middles_.pop_back();
  return middles_.empty() ? V3{} : middles_.back().second;
}

void InModel::take(const MeshPtr& now) {
  std::vector<V3> to;
  if (onlyMoved(now, &to)) return shift(to), rebase(now);
  TriMesh m = fromMesh(*now, origin_);
  carryOver(m, session_->mesh());
  session_->replace(m);
}

InModel::Followed InModel::follow(const Document& doc) {
  if (doc.contentCounter() == content_) return Followed::Same;
  for (std::size_t i = 1; i < ids_.size(); ++i) {  // one of several that have not become one yet
    auto o = doc.get(ids_[i]);
    if (!o || o->revision != revisions_[i]) return Followed::Gone;
  }
  auto o = doc.get(id());
  const MeshPtr now = o ? mesh::of(o->shape) : nullptr;
  if (!now) return Followed::Gone;
  Followed out = Followed::Same;
  Mark m{top_, doc.undoStamp(), session_->steps(), 0, !behind()};
  if (o->revision != revisions_.front() && !o->shape.IsEqual(keptShape_)) {
    session_->endStroke();
    m.clean = !behind();
    const bool form = !keptMesh_ || !sameForm(*now, *keptMesh_);
    if (form) take(now), out = Followed::Taken;
    else rebase(now);
    // Sculpting the document had not seen yet is in the sculpt still, unless their mesh took its place.
    agree(doc, m.clean);
  } else {
    revisions_.front() = o->revision;
    content_ = doc.contentCounter(), top_ = doc.undoStamp();
  }
  m.after = session_->steps();
  if (m.to > m.from) marks_.push_back(m), undone_.clear();
  else if (m.to < m.from) std::erase_if(marks_, [&](const Mark& x) { return x.to > m.to; });
  return out;
}

bool InModel::undo(Document& doc, std::string* said) {
  session_->endStroke();
  if (follow(doc) == Followed::Gone || marks_.empty() || session_->steps() > marks_.back().after || doc.inTransaction()) return session_->undo();
  Mark m = marks_.back();
  marks_.pop_back();
  // Sculpting kept since then lies on top in the document; its strokes are undone already.
  while (doc.undoStamp() > m.to && own_.count(doc.undoStamp())) doc.undo();
  const bool there = doc.undoStamp() == m.to;
  if (there) {
    if (said) *said = doc.undoLabel();
    while (doc.undoStamp() > m.from && doc.undo()) {}
  }
  while (session_->steps() > m.before && session_->undo()) {}
  if (auto o = doc.get(id()); o && mesh::of(o->shape)) agree(doc, there && m.clean), rebase(keptMesh_);
  m.made = session_->made();
  if (there) undone_.push_back(m);
  return true;
}

bool InModel::redo(Document& doc, std::string* said) {
  session_->endStroke();
  if (follow(doc) == Followed::Gone) return session_->redo();
  if (!undone_.empty() && undone_.back().made != session_->made()) undone_.clear();  // sculpted on from there
  if (undone_.empty() || session_->steps() != undone_.back().before || doc.redoStamp() <= undone_.back().from ||
      doc.redoStamp() > undone_.back().to || doc.inTransaction())
    return session_->redo();
  const Mark m = undone_.back();
  undone_.pop_back();
  while (doc.redoStamp() > m.from && doc.redoStamp() <= m.to && doc.redo())
    if (said) *said = doc.undoLabel();
  while (session_->steps() < m.after && session_->redo()) {}
  if (auto o = doc.get(id()); o && mesh::of(o->shape)) agree(doc, m.clean), rebase(keptMesh_);
  marks_.push_back(m);
  return true;
}

bool InModel::enter(const Document& doc) {
  std::vector<ObjectPtr> here;
  for (auto id : ids_) {
    here.push_back(doc.get(id));
    if (!here.back() || !mesh::isMesh(here.back()->shape)) return false;
  }
  const bool same = here.front()->revision == revisions_.front();
  for (std::size_t i = 1; i < here.size(); ++i)
    if (here[i]->revision != revisions_[i]) return false;
  if (discarded_ && !same) return false;
  if (!same && !here.front()->shape.IsEqual(keptShape_)) {
    const MeshPtr now = mesh::of(here.front()->shape);
    std::vector<V3> to;
    if (!onlyMoved(now, &to)) return false;
    if (!sameForm(*now, *keptMesh_)) shift(to);
    rebase(now);
  }
  const bool alike = !behind() || !same;
  agree(doc, alike);
  marks_.clear(), undone_.clear();
  visit_ = doc.undoStamp();
  entry_ = std::move(here);
  discarded_ = false;
  return true;
}

bool InModel::discard(Document& doc) {
  session_->endStroke();
  if (!keep(doc)) return false;
  auto o = doc.get(id());
  if (ids_.size() == entry_.size() && o->shape.IsEqual(entry_.front()->shape)) return false;
  Transaction t(doc, "Discard sculpt");
  doc.replaceShape(id(), entry_.front()->shape, entry_.front()->names);
  if (entry_.size() > ids_.size())  // meshes that had become one with it
    doc.editState("Discard sculpt", [&](Document::State& s) {
      for (std::size_t i = 1; i < entry_.size(); ++i) s.objects.set(entry_[i]->id, entry_[i]);
    });
  discarded_ = true;
  return true;
}

}  // namespace ak::sculpt
