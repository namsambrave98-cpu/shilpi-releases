// The steel objects in a document: adding and changing them, and bringing what depends on
// them up to date inside the same undo step.
#include <akriti/steel/assembly.hpp>
#include <akriti/steel/component.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/steel.hpp>

#include <akriti/parts/light.hpp>
#include <akriti/units.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <set>

namespace ak::steel {

namespace {
Vec3 unit(const Vec3& v) { return v.length() > 1e-12 ? v.normalized() : v; }

LayerId steelLayer(Document& doc) {
  if (const Layer* l = doc.layerByName(kLayerName)) return l->id;
  return doc.addLayer(kLayerName, Color{90, 110, 140});
}

std::optional<Color> colourFor(const Entity& e) {
  if (const PartData* p = e.as<PartData>()) return classColor(p->klass);
  if (e.as<BoltData>()) return Color{92, 96, 104};
  if (e.as<WeldData>()) return Color{214, 170, 62};
  if (const JointData* j = e.as<JointData>())
    return j->state == JointData::Ok ? Color{70, 160, 80} : j->state == JointData::Problem ? Color{220, 180, 40} : Color{204, 66, 56};
  if (e.as<GridData>()) return Color{100, 104, 112};
  return {};
}

std::string objectName(const Entity& e) {
  if (const PartData* p = e.as<PartData>()) return p->name;
  if (e.as<BoltData>()) return "BOLT";
  if (e.as<WeldData>()) return "WELD";
  if (const JointData* j = e.as<JointData>()) return j->name.empty() ? "JOINT " + std::to_string(j->number) : j->name;
  if (e.as<GridData>()) return "GRID";
  return "LINE";
}

std::vector<ObjectId> listed(const BoltData& b) {
  std::vector<ObjectId> v{b.boltTo};
  v.insert(v.end(), b.others.begin(), b.others.end());
  v.erase(std::remove(v.begin(), v.end(), kNoObject), v.end());
  return v;
}

// The numbers that decide a part's shape and fit: not its marks, nor cuts a joint made.
PartData shapeOnly(const PartData& p, ObjectId joint) {
  PartData q = p;
  q.partMark = {}, q.assemblyMark = {};
  std::erase_if(q.cuts, [&](const Cut& c) { return c.owner == joint; });
  return q;
}

// The stretch along the line p + n*w where it runs through a part's material, near w = 0.
bool throughPart(const std::vector<Placed>& placed, const Vec3& p, const Vec3& n, double reach, double& lo, double& hi) {
  bool found = false;
  for (auto& one : placed) {
    const Vec3 lp = one.frame.localPoint(p), ln = one.frame.localDirection(n);
    for (const parts::Slab& sl : parts::slabs(one.part)) {
      const double nn = ln.dot(sl.n);
      if (std::fabs(nn) < 0.25) continue;
      const double w = (sl.origin + sl.n * (sl.thick / 2) - lp).dot(sl.n) / nn;
      if (std::fabs(w) > reach + sl.thick) continue;
      const Vec3 at = lp + ln * w - sl.origin;
      const parts::P2 q{at.dot(sl.s), at.dot(sl.q)};
      bool in = false;
      for (auto& piece : sl.pieces) {
        if (!parts::inside(piece.outer, q)) continue;
        in = true;
        for (std::size_t h = 0; h < piece.holes.size(); ++h)
          if (!(h < piece.round.size() && piece.round[h]) && parts::inside(piece.holes[h], q)) in = false;
      }
      if (!in) continue;
      const double half = sl.thick / 2 / std::fabs(nn);
      lo = std::min(lo, w - half), hi = std::max(hi, w + half);
      found = true;
    }
  }
  return found;
}

// Where each bolt of a group sits, how thick a pack it clamps, and its length.
void solveBolts(const Document& doc, Entity& e) {
  const BoltData& b = *e.as<BoltData>();
  const Vec3 n = unit(b.normal);
  const std::vector<Vec3> at = boltPositions(b);
  std::vector<std::vector<Placed>> placed;
  for (ObjectId id : listed(b))
    if (const Entity* p = entityOf(doc, id)) {
      Entity plain = *p;
      plain.holes.clear();
      placed.push_back(placedParts(plain));
    }
  double grip = 0, gripMid = 0;
  int counted = 0;
  for (const Vec3& p : at) {
    double lo = 1e9, hi = -1e9;
    bool any = false;
    for (auto& pl : placed) any = throughPart(pl, p, n, b.cutLength / 2, lo, hi) || any;
    if (!any) continue;
    grip = std::max(grip, hi - lo);
    gripMid += (lo + hi) / 2;
    ++counted;
  }
  gripMid = counted ? gripMid / counted : 0;
  if (!counted) grip = 20;
  const BoltSize z = boltSize(b.size);
  const double washers = (b.washer1 + b.washer2 + b.washer3) * z.washerT;
  double length = stockLength(grip + washers + (b.nut1 + b.nut2) * z.nut + 2 * z.pitch + b.extraLength);
  if (b.standard.rfind("ANCHOR", 0) == 0) length = std::max(450.0, stockLength(grip + 300));
  e.grip = std::round(grip * 100) / 100;
  e.boltLength = length;
  e.boltAt.clear();
  for (const Vec3& p : at) e.boltAt.push_back(p + n * gripMid);
}

// The holes all bolt groups drill into one part.
std::vector<parts::Hole> holesFor(const Document& doc, ObjectId part, const std::vector<ObjectId>& groups) {
  std::vector<parts::Hole> out;
  for (ObjectId gid : groups) {
    const Entity* g = entityOf(doc, gid);
    const BoltData* b = g ? g->as<BoltData>() : nullptr;
    if (!b) continue;
    const std::vector<ObjectId> ids = listed(*b);
    const auto it = std::find(ids.begin(), ids.end(), part);
    if (it == ids.end()) continue;
    const bool slotted = (b->slotX > 0 || b->slotY > 0) && (b->slotIn >> (it - ids.begin()) & 1);
    const Vec3 n = unit(b->normal);
    const Vec3 x = unit(b->xDir - n * b->xDir.dot(n)), y = n.cross(x);
    for (const Vec3& p : boltPositions(*b)) {
      parts::Hole h;
      h.at = p, h.dir = n;
      h.diameter = b->size + b->tolerance;
      h.from = -b->cutLength / 2, h.to = b->cutLength / 2;
      if (slotted) {
        h.slotLength = std::max(b->slotX, b->slotY);
        h.slotDir = b->slotX >= b->slotY ? x : y;
      }
      out.push_back(h);
    }
  }
  return out;
}

bool sameHoles(const std::vector<parts::Hole>& a, const std::vector<parts::Hole>& b) { return a == b; }

void removeJointCuts(Document& doc, ObjectId part, ObjectId joint) {
  const Entity* e = entityOf(doc, part);
  if (!e || !e->as<PartData>()) return;
  Entity n = *e;
  const std::size_t was = n.as<PartData>()->cuts.size();
  std::erase_if(n.as<PartData>()->cuts, [&](const Cut& c) { return c.owner == joint; });
  if (n.as<PartData>()->cuts.size() != was) update(doc, part, n);
}

// A copy of a steel object keeps the original's identity, which is how it is known for one.
// Its references are turned to the copies made with it, and a component copied without all its
// members does not come along.
void rejoinCopies(Document& doc, const Document::State& before, std::set<ObjectId>& changed) {
  // Most changes copy nothing: see that first, the map of the whole model is dear.
  if (std::none_of(changed.begin(), changed.end(), [&](ObjectId id) {
        if (before.objects.count(id)) return false;
        const Entity* e = entityOf(doc, id);
        return e && e->guid.rfind(kCopyMark, 0) == 0;
      }))
    return;
  std::map<std::string, ObjectId> original;
  for (auto& [id, o] : before.objects)
    if (o->steel) original[o->steel->guid] = id;
  std::map<ObjectId, std::vector<ObjectId>> copies;  // original -> its copies, in the order made
  std::vector<ObjectId> loose;                       // copies whose original is not there
  for (ObjectId id : changed) {
    if (before.objects.count(id)) continue;
    const Entity* e = entityOf(doc, id);
    if (!e || e->guid.rfind(kCopyMark, 0) != 0) continue;
    const auto it = original.find(e->guid.substr(e->guid.find_first_not_of(kCopyMark)));
    if (it != original.end() && entityOf(doc, it->second)) copies[it->second].push_back(id);
    else loose.push_back(id);
  }
  for (ObjectId id : loose) {
    Entity n = *entityOf(doc, id);
    n.guid = newGuid(), n.owner = kNoObject, n.key.clear();
    update(doc, id, n);
  }
  if (copies.empty()) return;
  std::size_t rounds = 0;
  for (auto& [id, v] : copies) rounds = std::max(rounds, v.size());
  std::vector<ObjectId> drop;
  for (std::size_t round = 0; round < rounds; ++round) {
    std::map<ObjectId, ObjectId> to;  // one set of copies: an array makes several
    for (auto& [id, v] : copies)
      if (round < v.size()) to[id] = v[round];
    auto turned = [&](ObjectId old) {
      const auto it = to.find(old);
      return it == to.end() ? old : it->second;
    };
    // A component comes along only with every one of its members; without them the copies of
    // what it made are not left behind to bolt themselves to the originals.
    std::set<ObjectId> leftOut;
    for (auto it = to.begin(); it != to.end();) {
      const JointData* j = entityOf(doc, it->second)->as<JointData>();
      if (j && !std::all_of(j->inputs.begin(), j->inputs.end(), [&](ObjectId i) { return to.count(i); })) {
        leftOut.insert(it->first);
        drop.push_back(it->second);
        it = to.erase(it);
      } else {
        ++it;
      }
    }
    for (auto it = to.begin(); it != to.end();) {
      if (leftOut.count(entityOf(doc, it->second)->owner)) {
        drop.push_back(it->second);
        it = to.erase(it);
      } else {
        ++it;
      }
    }
    for (auto& [was, id] : copies) {
      if (round >= id.size() || std::find(drop.begin(), drop.end(), id[round]) != drop.end()) continue;
      Entity n = *entityOf(doc, id[round]);
      n.guid = newGuid();
      if (n.owner != kNoObject) {
        if (to.count(n.owner)) n.owner = to[n.owner];
        else n.owner = kNoObject, n.key.clear();  // taken on its own: an ordinary piece
      }
      if (PartData* p = n.as<PartData>()) {
        std::erase_if(p->cuts, [&](const Cut& c) {
          if (c.owner == kNoObject || to.count(c.owner)) return false;
          const auto b = before.objects.find(c.owner);
          return b != before.objects.end() && b->second->steel && b->second->steel->as<JointData>();
        });
        for (Cut& c : p->cuts) c.owner = turned(c.owner);
      }
      if (JointData* j = n.as<JointData>())
        for (ObjectId& i : j->inputs) i = turned(i);
      if (BoltData* b = n.as<BoltData>()) {
        b->boltTo = turned(b->boltTo);
        for (ObjectId& i : b->others) i = turned(i);
      }
      if (WeldData* w = n.as<WeldData>()) {
        w->main = turned(w->main);
        for (ObjectId& i : w->others) i = turned(i);
      }
      update(doc, id[round], n);
    }
  }
  for (ObjectId id : drop) doc.remove(id), changed.erase(id);
}

// Applies a solved joint: makes, changes and removes what it owns.
void apply(Document& doc, ObjectId jointId, JointOutput& out) {
  std::map<std::string, ObjectId> had;
  for (auto& [id, o] : doc.state().objects)
    if (o->steel && o->steel->owner == jointId) had[o->steel->key] = id;
  const Entity* je = entityOf(doc, jointId);
  if (!je) return;
  JointData joint = *je->as<JointData>();
  std::set<std::string> omitted;
  if (auto it = joint.values.find("omit"); it != joint.values.end()) {
    std::size_t at = 0;
    const std::string& s = it->second;
    while (at <= s.size()) {
      const std::size_t next = std::min(s.find(' ', at), s.size());
      if (next > at) omitted.insert(s.substr(at, next - at));
      at = next + 1;
    }
  }
  std::vector<ObjectId> ids(out.made.size(), kNoObject);
  auto real = [&](ObjectId id) { return id >= kMade && id - kMade < ids.size() ? ids[id - kMade] : id; };
  if (out.state != JointData::Failed) {
    // Parts first, so that bolts and welds can name them.
    for (int round = 0; round < 2; ++round)
      for (std::size_t i = 0; i < out.made.size(); ++i) {
        Made& m = out.made[i];
        const bool isPart = m.entity.as<PartData>() != nullptr;
        if (isPart != (round == 0) || omitted.count(m.key)) continue;
        m.entity.owner = jointId, m.entity.key = m.key;
        if (BoltData* b = m.entity.as<BoltData>()) {
          b->boltTo = real(b->boltTo);
          for (auto& o : b->others) o = real(o);
        }
        if (WeldData* w = m.entity.as<WeldData>()) {
          w->main = real(w->main);
          for (auto& o : w->others) o = real(o);
        }
        auto it = had.find(m.key);
        if (it == had.end()) {
          ids[i] = add(doc, m.entity);
          continue;
        }
        ids[i] = it->second;
        const Entity* was = entityOf(doc, it->second);
        Entity n = m.entity;
        n.guid = was->guid, n.phase = was->phase;
        n.holes = was->holes, n.boltAt = was->boltAt, n.grip = was->grip, n.boltLength = was->boltLength;
        if (PartData* p = n.as<PartData>())
          if (const PartData* q = was->as<PartData>()) p->partMark = q->partMark, p->assemblyMark = q->assemblyMark;
        had.erase(it);
        if (!(n == *was)) update(doc, ids[i], n);
      }
  }
  for (auto& [key, id] : had) doc.remove(id);
  // Cuts on the inputs.
  for (ObjectId part : joint.inputs) {
    const Entity* e = entityOf(doc, part);
    if (!e || !e->as<PartData>()) continue;
    Entity n = *e;
    PartData& p = *n.as<PartData>();
    std::vector<Cut> own;
    for (auto& c : p.cuts)
      if (c.owner == jointId) own.push_back(c);
    std::erase_if(p.cuts, [&](const Cut& c) { return c.owner == jointId; });
    Project pr = project(doc);
    int nextCut = pr.nextCut;
    if (out.state != JointData::Failed)
      for (auto& [to, cut] : out.cuts) {
        if (to != part) continue;
        Cut c = cut;
        c.owner = jointId;
        auto kept = std::find_if(own.begin(), own.end(), [&](const Cut& o) { return o.key == c.key; });
        c.id = kept != own.end() ? kept->id : nextCut++;
        p.cuts.push_back(c);
      }
    if (nextCut != pr.nextCut) pr.nextCut = nextCut, setProject(doc, pr);
    if (!(*n.as<PartData>() == *e->as<PartData>())) update(doc, part, n);
  }
  if (joint.state != out.state || joint.notes != out.notes) {
    Entity n = *entityOf(doc, jointId);
    n.as<JointData>()->state = out.state;
    n.as<JointData>()->notes = out.notes;
    update(doc, jointId, n);
  }
}
}  // namespace

const Entity* entityOf(const Object& o) { return o.steel.get(); }
const Entity* entityOf(const Document& doc, ObjectId id) {
  const ObjectPtr o = doc.get(id);
  return o ? o->steel.get() : nullptr;  // the document keeps the object alive
}
const PartData* partOf(const Document& doc, ObjectId id) {
  const Entity* e = entityOf(doc, id);
  return e ? e->as<PartData>() : nullptr;
}

std::string newGuid() {
  static std::mt19937_64 rng{std::random_device{}()};
  const std::uint64_t a = rng(), b = rng();
  char s[40];
  std::snprintf(s, sizeof s, "%08x-%04x-4%03x-%04x-%012llx", unsigned(a >> 32), unsigned(a >> 16 & 0xffff), unsigned(a & 0xfff),
                unsigned(0x8000 | (b >> 48 & 0x3fff)), static_cast<unsigned long long>(b & 0xffffffffffffull));
  return s;
}

ObjectId add(Document& doc, Entity e, const std::string& name) {
  Transaction tx(doc, "Steel");
  if (e.guid.empty()) e.guid = newGuid();
  Object o;
  o.layer = steelLayer(doc);
  o.name = name.empty() ? objectName(e) : name;
  o.color = colourFor(e);
  o.steel = std::make_shared<const Entity>(std::move(e));
  return doc.add(std::move(o));
}

void update(Document& doc, ObjectId id, const Entity& e) {
  const ObjectPtr was = doc.get(id);
  if (!was) return;
  Object o = *was;
  if (o.name.empty() || (was->steel && o.name == objectName(*was->steel))) o.name = objectName(e);
  o.color = colourFor(e);
  o.steel = std::make_shared<const Entity>(e);
  doc.replace(id, o);
}

Project project(const Document& doc) { return doc.state().steel ? *doc.state().steel : Project{}; }

void setProject(Document& doc, const Project& p) {
  if (doc.state().steel ? *doc.state().steel == p : p == Project{}) return;
  doc.editState("Steel", [&](Document::State& s) { s.steel = std::make_shared<const Project>(p); });
}

std::vector<ObjectId> steelObjects(const Document& doc) {
  std::vector<ObjectId> out;
  for (auto& [id, o] : doc.state().objects)
    if (o->steel) out.push_back(id);
  return out;
}

std::vector<ObjectId> partIds(const Document& doc) {
  std::vector<ObjectId> out;
  for (auto& [id, o] : doc.state().objects)
    if (o->steel && o->steel->as<PartData>()) out.push_back(id);
  return out;
}

std::vector<ObjectId> jointsOf(const Document& doc, ObjectId part) {
  std::vector<ObjectId> out;
  for (auto& [id, o] : doc.state().objects)
    if (o->steel)
      if (const JointData* j = o->steel->as<JointData>())
        if (std::find(j->inputs.begin(), j->inputs.end(), part) != j->inputs.end()) out.push_back(id);
  return out;
}

std::vector<ObjectId> boltGroupsOf(const Document& doc, ObjectId part) {
  std::vector<ObjectId> out;
  for (auto& [id, o] : doc.state().objects)
    if (o->steel)
      if (const BoltData* b = o->steel->as<BoltData>()) {
        const auto ids = listed(*b);
        if (std::find(ids.begin(), ids.end(), part) != ids.end()) out.push_back(id);
      }
  return out;
}

ObjectId ownedBy(const Document& doc, ObjectId joint, const std::string& key) {
  for (auto& [id, o] : doc.state().objects)
    if (o->steel && o->steel->owner == joint && o->steel->key == key) return id;
  return kNoObject;
}

// The sides a drilled hole is drawn with, by how large the model is; 0 leaves holes off the screen.
// How many sides a drawn hole has, 0 for holes not drawn: by the project's setting, else the size of the model.
int holeSidesIn(const Document::State& state) {
  if (state.steel) {
    const auto it = state.steel->settings.find("holes");
    if (it != state.steel->settings.end() && it->second == "off") return 0;
    if (it != state.steel->settings.end() && it->second == "on") return 12;
  }
  std::size_t count = 0;
  for (auto& [id, o] : state.objects)
    if (o->steel && o->steel->as<PartData>()) ++count;
  return count > kHolesDrawnUpTo ? 0 : 12;
}

void follow(Document& doc, const Document::State& started) {
  // A copy (cheap: objects are shared): each change made below opens a step of its own inside the
  // caller's, which may move the state this refers to.
  const Document::State before = started;
  auto beforeOf = [&](ObjectId id) -> const Entity* {
    auto it = before.objects.find(id);
    return it == before.objects.end() || !it->second->steel ? nullptr : it->second->steel.get();
  };
  std::set<ObjectId> changed;
  for (ObjectId id : doc.changedInTransaction())
    if (entityOf(doc, id) || beforeOf(id)) changed.insert(id);
  const bool projectChanged = before.steel != doc.state().steel;
  if (changed.empty() && !projectChanged) return;

  // ---- what was copied together stays joined to itself, not to the originals
  rejoinCopies(doc, before, changed);

  // ---- what was deleted takes its dependents with it
  std::set<ObjectId> gone;
  for (ObjectId id : changed)
    if (!doc.get(id) && beforeOf(id)) gone.insert(id);
  std::set<ObjectId> partsOfGoneGroups;
  if (!gone.empty()) {
    for (ObjectId id : gone)
      if (const Entity* b = beforeOf(id)) {
        // A component taken away gives its members back uncut.
        if (const JointData* jd = b->as<JointData>())
          for (ObjectId part : jd->inputs) removeJointCuts(doc, part, id);
        if (const BoltData* bd = b->as<BoltData>())
          for (ObjectId p : listed(*bd)) partsOfGoneGroups.insert(p);
        // A joint's own part deleted by hand stays out when the joint solves again.
        if (b->owner != kNoObject && !gone.count(b->owner) && entityOf(doc, b->owner)) {
          Entity j = *entityOf(doc, b->owner);
          std::string& omit = j.as<JointData>()->values["omit"];
          omit += (omit.empty() ? "" : " ") + b->key;
          update(doc, b->owner, j);
        }
      }
    for (bool again = true; again;) {
      again = false;
      std::vector<ObjectId> drop;
      for (auto& [id, o] : doc.state().objects) {
        if (!o->steel) continue;
        const Entity& e = *o->steel;
        if (e.owner != kNoObject && !doc.get(e.owner)) drop.push_back(id);
        else if (const JointData* j = e.as<JointData>()) {
          if (std::any_of(j->inputs.begin(), j->inputs.end(), [&](ObjectId i) { return !doc.get(i); })) drop.push_back(id);
        } else if (const BoltData* b = e.as<BoltData>()) {
          const auto ids = listed(*b);
          if (std::all_of(ids.begin(), ids.end(), [&](ObjectId i) { return !doc.get(i); })) drop.push_back(id);
        } else if (const WeldData* w = e.as<WeldData>()) {
          if (!doc.get(w->main) || std::all_of(w->others.begin(), w->others.end(), [&](ObjectId i) { return !doc.get(i); }))
            drop.push_back(id);
        }
      }
      for (ObjectId id : drop) {
        const Entity* e = entityOf(doc, id);
        if (!e) continue;
        if (const JointData* j = e->as<JointData>())
          for (ObjectId part : std::vector<ObjectId>(j->inputs)) removeJointCuts(doc, part, id);
        if (const BoltData* b = e->as<BoltData>())
          for (ObjectId p : listed(*b)) partsOfGoneGroups.insert(p);
        changed.insert(id);
        doc.remove(id);
        again = true;
      }
    }
    // Bolt groups and welds forget the parts that went.
    for (auto id : steelObjects(doc)) {
      const Entity* e = entityOf(doc, id);
      if (const BoltData* b = e->as<BoltData>()) {
        Entity n = *e;
        BoltData& nb = *n.as<BoltData>();
        std::erase_if(nb.others, [&](ObjectId i) { return !doc.get(i); });
        if (!doc.get(nb.boltTo) && !nb.others.empty()) nb.boltTo = nb.others.front(), nb.others.erase(nb.others.begin());
        if (!(nb == *b)) update(doc, id, n), changed.insert(id);
      } else if (const WeldData* w = e->as<WeldData>()) {
        Entity n = *e;
        std::erase_if(n.as<WeldData>()->others, [&](ObjectId i) { return !doc.get(i); });
        if (!(*n.as<WeldData>() == *w)) update(doc, id, n);
      }
    }
  }

  // ---- joints that are new, changed, or stand on changed parts
  std::vector<ObjectId> due;
  for (auto& [id, o] : doc.state().objects) {
    if (!o->steel) continue;
    const JointData* j = o->steel->as<JointData>();
    if (!j) continue;
    bool solve = false;
    const Entity* was = beforeOf(id);
    if (!was) {
      // A new joint with nothing of its own yet; a loaded or pasted one already has its things.
      solve = true;
      for (auto& [k, x] : doc.state().objects)
        if (x->steel && x->steel->owner == id) {
          solve = false;
          break;
        }
    } else {
      JointData a = *j, b = *was->as<JointData>();
      a.state = b.state = JointData::Ok, a.notes.clear(), b.notes.clear();
      solve = !(a == b);
      for (ObjectId in : j->inputs) {
        if (solve || !changed.count(in)) continue;
        const Entity* now = entityOf(doc, in);
        const Entity* old = beforeOf(in);
        if (now && old && now->as<PartData>() && old->as<PartData>())
          solve = !(shapeOnly(*now->as<PartData>(), id) == shapeOnly(*old->as<PartData>(), id));
      }
    }
    if (solve) due.push_back(id);
  }
  for (ObjectId id : due) {
    const Entity* e = entityOf(doc, id);
    if (!e) continue;
    const JointData joint = *e->as<JointData>();
    JointOutput out;
    try {
      out = solveJoint(doc, id, joint);
    } catch (const std::exception& ex) {
      out = {};
      out.fail(std::string("Could not be worked out: ") + ex.what());
    } catch (...) {
      out = {};
      out.fail("Could not be worked out");
    }
    apply(doc, id, out);
  }

  // ---- bolt groups: their places, grips and the holes they drill
  for (ObjectId id : doc.changedInTransaction())
    if (entityOf(doc, id) || beforeOf(id)) changed.insert(id);
  std::set<ObjectId> drill = partsOfGoneGroups;
  std::set<ObjectId> groups;
  std::set<ObjectId> movedParts;
  for (ObjectId id : changed) {
    const Entity* now = entityOf(doc, id);
    const Entity* old = beforeOf(id);
    for (const Entity* e : {now, old}) {
      if (!e) continue;
      if (const BoltData* b = e->as<BoltData>()) {
        if (now) groups.insert(id);
        for (ObjectId p : listed(*b)) drill.insert(p);
      }
    }
    if (now && now->as<PartData>()) {
      if (!old || !(shapeOnly(*now->as<PartData>(), kNoObject) == shapeOnly(*old->as<PartData>(), kNoObject))) movedParts.insert(id);
    }
  }
  if (!movedParts.empty())
    for (auto& [id, o] : doc.state().objects)
      if (o->steel)
        if (const BoltData* b = o->steel->as<BoltData>())
          for (ObjectId p : listed(*b))
            if (movedParts.count(p)) {
              groups.insert(id);
              for (ObjectId q : listed(*b)) drill.insert(q);
              break;
            }
  for (ObjectId id : groups) {
    const Entity* e = entityOf(doc, id);
    if (!e || !e->as<BoltData>()) continue;
    Entity n = *e;
    solveBolts(doc, n);
    if (!(n == *e)) update(doc, id, n), changed.insert(id);
    for (ObjectId p : listed(*n.as<BoltData>())) drill.insert(p);
  }
  for (ObjectId id : movedParts) drill.insert(id);
  if (!drill.empty()) {
    std::map<ObjectId, std::vector<ObjectId>> by;
    for (auto& [id, o] : doc.state().objects)
      if (o->steel)
        if (const BoltData* b = o->steel->as<BoltData>())
          for (ObjectId p : listed(*b))
            if (drill.count(p)) by[p].push_back(id);
    for (ObjectId id : drill) {
      const Entity* e = entityOf(doc, id);
      if (!e || !e->as<PartData>()) continue;
      const auto holes = holesFor(doc, id, by[id]);
      if (sameHoles(holes, e->holes)) continue;
      Entity n = *e;
      n.holes = holes;
      update(doc, id, n);
      changed.insert(id);
    }
  }

  // ---- shapes of what changed
  for (ObjectId id : doc.changedInTransaction())
    if (entityOf(doc, id)) changed.insert(id);
  const int sides = holeSidesIn(doc.state());
  // When holes start or stop being drawn (a setting, or the size of the model), every drilled part is drawn again.
  std::set<ObjectId> redraw;
  if (sides != holeSidesIn(before)) {
    for (auto& [id, o] : doc.state().objects)
      if (o->steel && !o->steel->holes.empty()) redraw.insert(id);
    changed.insert(redraw.begin(), redraw.end());
  }
  const double mm = units::mm(doc);
  for (ObjectId id : changed) {
    const ObjectPtr o = doc.get(id);
    if (!o || !o->steel) continue;
    const Entity* old = beforeOf(id);
    if (old && *old == *o->steel && !o->shape.IsNull() && !redraw.count(id)) continue;
    Object n = *o;
    n.shape = shownShape(*o->steel, mm, sides);
    n.names = {};
    doc.replace(id, n);
  }
}

// ---- assemblies -----------------------------------------------------------------------------
std::vector<Assembly> assemblies(const Document& doc) {
  const std::vector<ObjectId> ids = partIds(doc);
  std::map<ObjectId, ObjectId> up;
  for (ObjectId id : ids) up[id] = id;
  std::function<ObjectId(ObjectId)> root = [&](ObjectId a) { return up[a] == a ? a : up[a] = root(up[a]); };
  std::map<ObjectId, int> asMain, asSecondary;
  auto join = [&](ObjectId main, const std::vector<ObjectId>& others) {
    if (!up.count(main)) return;
    for (ObjectId o : others) {
      if (!up.count(o) || o == main) continue;
      ++asMain[main], ++asSecondary[o];
      up[root(o)] = root(main);
    }
  };
  std::vector<std::pair<ObjectId, ObjectId>> boltsIn, weldsIn;
  for (auto& [id, o] : doc.state().objects) {
    if (!o->steel) continue;
    if (const BoltData* b = o->steel->as<BoltData>()) {
      if (!b->site) {
        join(b->boltTo, b->others);
        boltsIn.push_back({id, b->boltTo});
      }
    } else if (const WeldData* w = o->steel->as<WeldData>()) {
      if (!w->site) {
        join(w->main, w->others);
        weldsIn.push_back({id, w->main});
      }
    }
  }
  std::map<ObjectId, std::vector<ObjectId>> groups;
  for (ObjectId id : ids) groups[root(id)].push_back(id);
  std::map<ObjectId, std::vector<ObjectId>> boltsAt, weldsAt;
  for (auto& [b, main] : boltsIn)
    if (up.count(main)) boltsAt[root(main)].push_back(b);
  for (auto& [w, main] : weldsIn)
    if (up.count(main)) weldsAt[root(main)].push_back(w);
  std::vector<Assembly> out;
  for (auto& [r, parts] : groups) {
    Assembly a;
    // The main part: one that is main and never secondary; else the heaviest.
    double best = -1;
    int bestRank = -1;
    for (ObjectId id : parts) {
      const Entity* e = entityOf(doc, id);
      const bool member = e->as<PartData>()->form == PartData::Beam;
      const int rank = (asSecondary.count(id) ? 0 : 2) + (member ? 4 : 0) + (asMain.count(id) ? 1 : 0);
      const double w = weightOf(*e);
      if (rank > bestRank || (rank == bestRank && w > best)) bestRank = rank, best = w, a.main = id;
    }
    a.parts = {a.main};
    for (ObjectId id : parts)
      if (id != a.main) a.parts.push_back(id);
    if (const auto it = boltsAt.find(r); it != boltsAt.end()) a.bolts = it->second;
    if (const auto it = weldsAt.find(r); it != weldsAt.end()) a.welds = it->second;
    out.push_back(std::move(a));
  }
  std::sort(out.begin(), out.end(), [](const Assembly& a, const Assembly& b) { return a.main < b.main; });
  return out;
}

std::map<ObjectId, std::size_t> assemblyIndex(const std::vector<Assembly>& all) {
  std::map<ObjectId, std::size_t> at;
  for (std::size_t i = 0; i < all.size(); ++i)
    for (ObjectId id : all[i].parts) at[id] = i;
  return at;
}

// ---- moving, turning and mirroring ------------------------------------------------------------
Entity mapped(const Entity& e, const double m[3][3], const Vec3& t) {
  auto turn = [&](const Vec3& v) {
    return Vec3{m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
                m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z};
  };
  auto pt = [&](const Vec3& p) { return turn(p) + t; };
  const Vec3 cx = turn({1, 0, 0}), cy = turn({0, 1, 0}), cz = turn({0, 0, 1});
  const double s = cx.length();
  if (std::fabs(cy.length() - s) > 1e-6 || std::fabs(cz.length() - s) > 1e-6 || std::fabs(cx.dot(cy)) > 1e-6 ||
      std::fabs(cy.dot(cz)) > 1e-6 || std::fabs(cz.dot(cx)) > 1e-6 || std::fabs(s - 1) > 1e-6)
    throw std::runtime_error("Steel parts can only be moved, turned and mirrored. Explode to a plain solid first (ConvertToSolid).");
  const bool mirrored = cx.cross(cy).dot(cz) < 0;
  auto d = [&](const Vec3& v) { return unit(turn(v)); };
  auto cutMap = [&](parts::Cut& c) {
    c.point = pt(c.point);
    c.normal = d(c.normal);
    c.dir = d(c.dir);
    for (auto& v : c.outline) v = pt(v);
  };
  Entity n = e;
  n.holes.clear(), n.boltAt.clear();
  if (PartData* p = n.as<PartData>()) {
    // The position is read about the work plane: mapping the plane keeps it, save that a
    // mirror changes which hand the section is on.
    const parts::Frame before = p->form == PartData::Beam ? memberFrame(*p) : plateFrame(*p);
    for (auto& v : p->points) v = pt(v);
    p->planeNormal = d(p->planeNormal);
    for (auto& c : p->cuts) cutMap(c.cut);
    if (mirrored && p->form == PartData::Beam) {
      if (p->position.plane == OnPlane::Left) p->position.plane = OnPlane::Right;
      else if (p->position.plane == OnPlane::Right) p->position.plane = OnPlane::Left;
      else p->position.planeOffset = -p->position.planeOffset;
      if (p->position.rotation == Turn::Front) p->position.rotation = Turn::Back;
      else if (p->position.rotation == Turn::Back) p->position.rotation = Turn::Front;
      p->position.rotationOffset = -p->position.rotationOffset;
      p->startOffset.z = -p->startOffset.z, p->endOffset.z = -p->endOffset.z;
    }
    if (p->form == PartData::Beam && p->points.size() >= 2 && std::fabs(unit(p->points[1] - p->points[0]).dot(p->planeNormal)) <= 0.999) {
      // Nothing more to keep.
    } else if (p->form == PartData::Beam) {
      // A vertical member is read about the front view: keep its section where the map put it.
      const Vec3 wantY = d(before.y);
      PartData probe = *p;
      probe.position.rotationOffset = 0;
      const parts::Frame now = memberFrame(probe);
      const double a = std::atan2(now.y.cross(wantY).dot(now.x), now.y.dot(wantY)) * 180 / 3.14159265358979323846;
      p->position.rotationOffset = std::round(a * 1000) / 1000;
    }
  } else if (BoltData* b = n.as<BoltData>()) {
    b->origin = pt(b->origin), b->xDir = d(b->xDir), b->normal = d(b->normal);
  } else if (WeldData* w = n.as<WeldData>()) {
    for (auto& [a, c] : w->path) a = pt(a), c = pt(c);
  } else if (JointData* j = n.as<JointData>()) {
    for (auto& v : j->picks) v = pt(v);
    j->up = d(j->up);
  } else if (GridData* g = n.as<GridData>()) {
    const double a = g->angle * 3.14159265358979323846 / 180;
    const Vec3 x = turn({std::cos(a), std::sin(a), 0});
    g->origin = pt(g->origin);
    g->angle = std::atan2(x.y, x.x) * 180 / 3.14159265358979323846;
  } else if (ConstructionData* c = n.as<ConstructionData>()) {
    c->a = pt(c->a), c->b = pt(c->b);
  }
  return n;
}

Entity scaledPlaces(const Entity& e, double f) {
  Entity n = e;
  const auto at = [f](Vec3& p) { p = p * f; };
  if (PartData* p = n.as<PartData>()) {
    for (auto& v : p->points) at(v);
    for (auto& c : p->cuts) {
      at(c.cut.point);
      for (auto& v : c.cut.outline) at(v);
    }
  } else if (BoltData* b = n.as<BoltData>()) {
    at(b->origin);
  } else if (WeldData* w = n.as<WeldData>()) {
    for (auto& [a, c] : w->path) at(a), at(c);
  } else if (JointData* j = n.as<JointData>()) {
    for (auto& v : j->picks) at(v);
  } else if (GridData* g = n.as<GridData>()) {
    at(g->origin);
    for (auto* all : {&g->x, &g->y, &g->z})
      for (double& v : *all) v *= f;
  } else if (ConstructionData* c = n.as<ConstructionData>()) {
    at(c->a), at(c->b);
  }
  return n;
}

}  // namespace ak::steel
