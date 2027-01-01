// Blocks: definitions, their uses, and the shapes the uses show.
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/steel.hpp>
#include <akriti/blocks.hpp>

#include <akriti/annotation.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/hatching.hpp>
#include <akriti/io.hpp>
#include <akriti/layers.hpp>
#include <akriti/mapping.hpp>
#include <akriti/materials.hpp>
#include <akriti/mesh.hpp>
#include <akriti/units.hpp>

#include "xform.hpp"

#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>

#include <algorithm>
#include <map>
#include <sstream>
#include <unordered_map>

namespace ak::blocks {

namespace {

xf::Map mapOf(const Matrix& m) {
  xf::Map f;
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) f.m[i][j] = m[std::size_t(i * 4 + j)];
  f.t = {m[3], m[7], m[11]};
  return f;
}
Matrix matrixOf(const xf::Map& f) {
  return {f.m[0][0], f.m[0][1], f.m[0][2], f.t.x, f.m[1][0], f.m[1][1], f.m[1][2], f.t.y, f.m[2][0], f.m[2][1], f.m[2][2], f.t.z};
}

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

TopoDS_Shape together(const std::vector<Object>& parts) {
  TopoDS_Compound c;
  BRep_Builder b;
  b.MakeCompound(c);
  int n = 0;
  for (auto& o : parts)
    if (!o.shape.IsNull()) b.Add(c, o.shape), ++n;
  if (!n) throw GeometryError("that block is empty");
  return c;
}

// `words`: what the use says for the attribute fields of its texts.
void collect(const Document& doc, const BlockRef& ref, const std::map<std::string, std::string>& words, bool deep, int depth, std::vector<Object>& out) {
  auto def = find(doc, ref.block);
  if (!def || depth > 40) return;
  for (auto& m : def->objects) {
    if (deep && m->block) {
      BlockRef inner = *m->block;
      inner.at = then(inner.at, ref.at);
      const std::size_t from = out.size();
      collect(doc, inner, m->userText, deep, depth + 1, out);
      // Parts that go by their parent's material: by this use's, unless it goes by its own parent too.
      if (m->material != kMaterialByParent)
        for (std::size_t i = from; i < out.size(); ++i)
          if (out[i].material == kMaterialByParent) {
            const auto q = materialOf(doc, *m);
            out[i].material = q ? q->id : "";
          }
      continue;
    }
    try {
      Object o = placed(doc, *m, ref.at);
      if (o.annotation && annotation::hasFields(o.annotation->text) && annotation::fillAttributes(o.annotation->text, words)) {
        annotation::resolve(doc, *o.annotation);
        o.shape = drafting::build(*o.annotation);
      }
      out.push_back(std::move(o));
    } catch (const GeometryError&) {
      // a solid squeezed flat by the use: nothing to show
    }
  }
}

}  // namespace

Vec3 apply(const Matrix& m, const Vec3& p) {
  return {m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3], m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7], m[8] * p.x + m[9] * p.y + m[10] * p.z + m[11]};
}
Matrix then(const Matrix& a, const Matrix& b) { return matrixOf(mapOf(a).then(mapOf(b))); }
Matrix inverse(const Matrix& m) {
  const xf::Map f = mapOf(m);
  return matrixOf(xf::Map::frames(f.t, f.turn({1, 0, 0}), f.turn({0, 1, 0}), f.turn({0, 0, 1}), {}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}));
}
bool mirrored(const Matrix& m) { return mapOf(m).det() < 0; }
bool rigid(const Matrix& m) {
  const xf::Map f = mapOf(m);
  auto s = f.similarity();
  return s && std::abs(std::abs(f.det()) - 1) < 1e-9;
}
Matrix onto(const Plane& p, double sx, double sy, double sz, double deg) {
  const double a = deg * cmdutil::kPi / 180;
  const Vec3 x = p.xAxis * std::cos(a) + p.yAxis * std::sin(a), y = p.yAxis * std::cos(a) - p.xAxis * std::sin(a);
  return matrixOf(xf::Map::frames({}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, p.origin, x * sx, y * sy, p.normal() * sz));
}

BlockPtr find(const Document& doc, int id) {
  for (auto& b : doc.state().blocks)
    if (b->id == id) return b;
  return nullptr;
}
BlockPtr find(const Document& doc, const std::string& name) {
  const std::string n = lower(name);
  for (auto& b : doc.state().blocks)
    if (lower(b->name) == n) return b;
  return nullptr;
}
std::vector<BlockPtr> sorted(const Document& doc) {
  auto v = doc.state().blocks;
  std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return layers::naturalLess(a->name, b->name); });
  return v;
}
std::string freeName(const Document& doc, const std::string& base) {
  if (!base.empty() && !find(doc, base)) return base;
  std::string stem = base.empty() ? "Block" : base;
  while (!stem.empty() && (std::isdigit((unsigned char)stem.back()) || stem.back() == ' ')) stem.pop_back();
  if (stem.empty()) stem = "Block";
  for (int i = 1;; ++i) {
    std::string n = stem + (i < 10 ? " 0" : " ") + std::to_string(i);
    if (!find(doc, n)) return n;
  }
}
std::vector<ObjectId> uses(const Document& doc, int id) {
  std::vector<ObjectId> out;
  for (auto& [oid, o] : doc.state().objects)
    if (o->block && o->block->block == id) out.push_back(oid);
  return out;
}
int nestedUses(const Document& doc, int id) {
  int n = 0;
  for (auto& b : doc.state().blocks)
    for (auto& m : b->objects) n += m->block && m->block->block == id;
  return n;
}
bool contains(const Document& doc, int outer, int inner) {
  if (outer == inner) return true;
  auto b = find(doc, outer);
  if (!b) return false;
  for (auto& m : b->objects)
    if (m->block && contains(doc, m->block->block, inner)) return true;
  return false;
}

Object placed(const Document& doc, const Object& src, const Matrix& m) {
  const xf::Map f = mapOf(m);
  Object o = src;
  if (o.steel) {
    const double mm = units::mm(doc);
    xf::Map g = f;  // the same move for the steel's numbers, which are millimetres
    g.t = f.t * mm;
    // A use of a block is not followed as parts in the model are: its holes and bolt places go along as they are.
    auto e = steel::mapped(*o.steel, g.m, g.t);
    for (const Vec3& p : o.steel->boltAt) e.boltAt.push_back(g(p));
    for (parts::Hole h : o.steel->holes) {
      h.at = g(h.at), h.dir = g.turn(h.dir), h.slotDir = g.turn(h.slotDir);
      e.holes.push_back(h);
    }
    o.steel = std::make_shared<const steel::Entity>(std::move(e));
    o.shape = steel::shownShape(*o.steel, mm);
    return o;
  }
  if (o.block) {
    o.block->at = then(o.block->at, m);
    std::vector<Object> parts;
    collect(doc, *o.block, o.userText, true, 0, parts);
    o.shape = together(parts);
    return o;
  }
  if (o.annotation) {
    Annotation a = *o.annotation;
    o.shape = drafting::mapAnnotation(a, [&](const Vec3& p) { return f(p); });
    o.annotation = a;
    return o;
  }
  if (hatching::isHatch(o)) {
    hatching::map(doc, o, [&](const TopoDS_Shape& s) { return xf::apply(s, f); }, [&](const Vec3& p) { return f(p); });
    return o;
  }
  if (rigid(m) && !mirrored(m) && !o.shape.IsNull() && !mesh::isMesh(o.shape)) o.shape = o.shape.Moved(TopLoc_Location(*f.similarity()));  // shares the triangles
  else o.shape = xf::apply(o.shape, f);
  mapping::follow(o);   // its textures go with it
  return o;
}

std::vector<Object> members(const Document& doc, const Object& u, bool deep) {
  std::vector<Object> out;
  if (u.block) collect(doc, *u.block, u.userText, deep, 0, out);
  if (auto it = u.userText.find(kLimit); it != u.userText.end()) {
    // Only what reaches into the box.
    std::istringstream s(it->second);
    Vec3 a, b;
    if (s >> a.x >> a.y >> a.z >> b.x >> b.y >> b.z)
      std::erase_if(out, [&](const Object& o) {
        const BBox q = geom::boundingBox(o.shape);
        return !q.valid() || q.max.x < a.x || q.min.x > b.x || q.max.y < a.y || q.min.y > b.y || q.max.z < a.z || q.min.z > b.z;
      });
  }
  return out;
}

Object use(const Document& doc, int id, const Matrix& at) {
  if (!find(doc, id)) throw GeometryError("that block is gone");
  Object o;
  o.layer = doc.state().currentLayer;
  o.block = BlockRef{id, at};
  for (auto& k : attributes(doc, id)) o.userText.emplace(k.key, k.standard);
  o.shape = together(members(doc, o, true));
  return o;
}

void limit(Document& doc, ObjectId id, const std::optional<BBox>& box) {
  auto o = doc.get(id);
  if (!o || !o->block) throw GeometryError("that is not a block or an attached file");
  Object n = *o;
  if (box) {
    std::ostringstream s;
    s.precision(17);
    s << box->min.x << ' ' << box->min.y << ' ' << box->min.z << ' ' << box->max.x << ' ' << box->max.y << ' ' << box->max.z;
    n.userText[kLimit] = s.str();
  } else {
    n.userText.erase(kLimit);
  }
  const auto parts = members(doc, n, true);
  if (parts.empty()) throw GeometryError("nothing of it lies in that box");
  n.shape = together(parts);
  doc.editState("Block", [&](Document::State& s) { s.objects.erase(id); });   // replace() keeps the shape of a block
  doc.add(std::move(n));
}

std::vector<Attribute> attributes(const Document& doc, int id) {
  std::vector<Attribute> out;
  if (auto b = find(doc, id))
    for (auto& m : b->objects)
      if (m->annotation && annotation::hasFields(m->annotation->text))
        for (auto& k : annotation::attributes(m->annotation->text))
          if (std::none_of(out.begin(), out.end(), [&](auto& o) { return o.key == k.key; })) out.push_back({k.key, k.prompt, k.standard});
  return out;
}

void rebuild(Document& doc, const std::set<int>& changed) {
  auto touched = [&](int id) {
    return std::any_of(changed.begin(), changed.end(), [&](int c) { return contains(doc, id, c); });
  };
  std::vector<std::pair<ObjectId, Object>> fresh;
  for (auto& [id, o] : doc.state().objects)
    if (o->block && touched(o->block->block)) {
      Object n = *o;
      n.shape = together(members(doc, n, true));
      fresh.push_back({id, std::move(n)});
    }
  doc.editState("Block", [&](Document::State& s) {
    // Not through replace(), which refuses to change the shape of a block.
    for (auto& [id, n] : fresh) {
      s.objects.erase(id);
      (void)n;
    }
  });
  for (auto& [id, n] : fresh) doc.add(std::move(n));
}

int define(Document& doc, const std::string& name, const std::vector<Object>& objects, const Plane& base, const std::string& description,
           const std::string& url, const std::string& file) {
  return defineAt(doc, name, objects, onto(base), description, url, file);
}
int defineAt(Document& doc, const std::string& name, const std::vector<Object>& objects, const Matrix& at, const std::string& description,
             const std::string& url, const std::string& file) {
  if (name.empty()) throw GeometryError("a block needs a name");
  if (objects.empty()) throw GeometryError("a block needs at least one object");
  auto old = find(doc, name);
  int id = old ? old->id : 1;
  if (!old)
    for (auto& b : doc.state().blocks) id = std::max(id, b->id + 1);
  const Matrix home = inverse(at);
  auto d = std::make_shared<BlockDef>();
  if (old) *d = *old;
  d->id = id, d->name = name, d->file = file;
  if (!old || !description.empty()) d->description = description;
  if (!old || !url.empty()) d->url = url;
  d->objects.clear();
  for (auto& o : objects) {
    if (o.block && old && contains(doc, o.block->block, id)) throw GeometryError("a block cannot hold itself");
    if (o.detail || o.clip) throw GeometryError("details and clipping planes cannot be part of a block");
    Object m = placed(doc, o, home);
    m.id = kNoObject, m.space = 0, m.hidden = m.locked = 0, m.history.reset(), m.revision = 0;
    d->objects.push_back(std::make_shared<const Object>(std::move(m)));
  }
  Transaction tx(doc, "Block");
  doc.editState("Block", [&](Document::State& s) {
    for (auto& b : s.blocks)
      if (b->id == id) {
        b = d;
        return;
      }
    s.blocks.push_back(d);
  });
  if (old) rebuild(doc, {id});
  return id;
}

void edit(Document& doc, int id, const std::function<void(BlockDef&)>& f) {
  auto old = find(doc, id);
  if (!old) throw GeometryError("that block is gone");
  auto d = std::make_shared<BlockDef>(*old);
  f(*d);
  if (d->name.empty()) throw GeometryError("a block needs a name");
  if (auto other = find(doc, d->name); other && other->id != id) throw GeometryError("there is a block called " + d->name + " already");
  const bool contents = d->objects != old->objects;
  if (contents && d->objects.empty()) throw GeometryError("a block needs at least one object");
  Transaction tx(doc, "Block");
  doc.editState("Block", [&](Document::State& s) {
    for (auto& b : s.blocks)
      if (b->id == id) b = d;
  });
  if (contents) rebuild(doc, {id});
}

void remove(Document& doc, int id) {
  if (auto& e = doc.state().blockEdit; e && contains(doc, e->block, id)) throw GeometryError("finish editing the block first (BlockEditEnd)");
  Transaction tx(doc, "Delete block");
  for (auto u : uses(doc, id)) doc.remove(u);
  std::set<int> changed, empty;
  for (auto& b : std::vector<BlockPtr>(doc.state().blocks)) {
    if (b->id == id) continue;
    auto d = std::make_shared<BlockDef>(*b);
    if (!std::erase_if(d->objects, [&](auto& m) { return m->block && m->block->block == id; })) continue;
    (d->objects.empty() ? empty : changed).insert(b->id);
    doc.editState("Delete block", [&](Document::State& s) {
      for (auto& x : s.blocks)
        if (x->id == d->id) x = d;
    });
  }
  doc.editState("Delete block", [&](Document::State& s) { std::erase_if(s.blocks, [&](auto& b) { return b->id == id; }); });
  for (int e : empty) remove(doc, e);   // it held nothing else
  if (!changed.empty()) rebuild(doc, changed);
}

LayerId bringLayer(Document& doc, const Document::State& from, LayerId id, const std::string& under) {
  std::vector<const Layer*> chain;   // the layer and its parents, the top one first
  int guard = 0;
  for (LayerId l = id; l != kNoLayer && guard++ < 64;) {
    auto it = std::find_if(from.layers.begin(), from.layers.end(), [&](auto& x) { return x.id == l; });
    if (it == from.layers.end()) break;
    chain.insert(chain.begin(), &*it);
    l = it->parent;
  }
  if (chain.empty()) return doc.state().currentLayer;
  std::string path = under;
  LayerId at = kNoLayer;
  if (!under.empty() && !doc.layerAt(under)) doc.addLayer(under, Color{128, 128, 128});
  for (const Layer* src : chain) {
    path += (path.empty() ? "" : "::") + src->name;
    if (auto* here = doc.layerAt(path)) {
      at = here->id;
      continue;
    }
    at = doc.addLayer(path, src->color);
    // It comes with its looks; it is not brought in hidden or locked.
    Layer made = *doc.layer(at);
    made.linetype = src->linetype, made.printColor = src->printColor, made.printWidth = src->printWidth, made.section = src->section;
    doc.setLayer(made);
    if (!src->material.empty())
      if (const std::string m = bringMaterial(doc, from, src->material); !m.empty()) assignMaterialToLayer(doc, at, m);
  }
  return at;
}

// Its materials and pictures, by their ids in this document.
static void bringLooks(Document& doc, const Document::State& from, Object& o) {
  if (&from == &doc.state()) return;
  o.material = bringMaterial(doc, from, o.material);
  for (auto& [f, m] : o.faceMaterials) m = bringMaterial(doc, from, m);
  std::erase_if(o.faceMaterials, [](auto& f) { return f.second.empty(); });
}

int bring(Document& doc, const Document::State& from, int id, std::map<int, int>& done) {
  if (auto it = done.find(id); it != done.end()) return it->second;
  auto src = std::find_if(from.blocks.begin(), from.blocks.end(), [&](auto& b) { return b->id == id; });
  if (src == from.blocks.end()) throw GeometryError("that block is gone");
  if (auto same = find(doc, (*src)->name); same && same->objects == (*src)->objects) return done[id] = same->id;
  auto d = std::make_shared<BlockDef>(**src);
  d->objects.clear();
  for (auto& m : (*src)->objects) {
    Object o = *m;
    o.layer = bringLayer(doc, from, o.layer);
    bringLooks(doc, from, o);
    if (o.block) o.block->block = bring(doc, from, o.block->block, done);
    d->objects.push_back(std::make_shared<const Object>(std::move(o)));
  }
  d->name = freeName(doc, d->name);
  d->id = 1;
  for (auto& b : doc.state().blocks) d->id = std::max(d->id, b->id + 1);
  doc.editState("Block", [&](Document::State& s) { s.blocks.push_back(d); });
  return done[id] = d->id;
}

int fromFile(Document& doc, const std::string& path, const std::string& name, bool linked, bool reference) {
  Document other;
  io::importFile(other, path);
  // A Design Studio file keeps its own unit, and other files arrive in mm: bring the parts to this file's unit,
  // at their real size.
  const double fit = unitToMm(other.state().units) / unitToMm(doc.state().units);
  units::change(other, doc.state().units, true);
  Transaction tx(doc, "Insert");
  std::map<int, int> done;
  std::vector<Object> parts;
  for (auto& [id, o] : other.state().objects) {
    if (o->space != 0 || o->detail || o->clip || o->hidden) continue;
    Object n = *o;
    n.layer = bringLayer(doc, other.state(), n.layer, reference ? name : std::string());
    bringLooks(doc, other.state(), n);
    n.groups.clear();
    if (n.block) n.block->block = bring(doc, other.state(), n.block->block, done);
    parts.push_back(std::move(n));
  }
  if (parts.empty()) throw GeometryError("that file holds nothing a block can use");
  Plane at = Plane::worldXY();   // the file's own base point (ModelBasepoint)
  if (auto it = other.state().notes.find("basepoint"); it != other.state().notes.end())
    std::sscanf(it->second.c_str(), "%lf,%lf,%lf", &at.origin.x, &at.origin.y, &at.origin.z);
  at.origin = at.origin * fit;
  if (reference)
    if (const Layer* top = doc.layerAt(name)) {
      Layer l = *top;
      l.locked = true;
      doc.setLayer(l);
    }
  const int made = define(doc, name, parts, at, "", "", linked ? path : "");
  edit(doc, made, [reference](BlockDef& b) { b.reference = reference; });
  return made;
}

void update(Document& doc, int id) {
  auto b = find(doc, id);
  if (!b) throw GeometryError("that block is gone");
  if (b->file.empty()) throw GeometryError(b->name + " is kept in this document, not linked to a file");
  fromFile(doc, b->file, b->name, true, b->reference);
}

void beginEdit(Document& doc, ObjectId id) {
  auto u = doc.get(id);
  if (!u || !u->block) throw GeometryError("pick a block to edit");
  if (doc.state().blockEdit) throw GeometryError("finish the block being edited first (BlockEditEnd)");
  auto def = find(doc, u->block->block);
  if (def && !def->file.empty()) throw GeometryError(def->name + " comes from a file; edit it there and update it in the block manager");
  Transaction tx(doc, "Edit block");
  BlockEditing e;
  e.block = u->block->block, e.use = u;
  doc.remove(id);
  for (auto& m : members(doc, *u, false)) {
    Object o = m;
    o.id = kNoObject, o.space = u->space, o.revision = 1;
    e.members.push_back(doc.add(std::move(o)));
  }
  e.first = e.members.empty() ? id : e.members.back() + 1;
  doc.selectOnly({});
  doc.editState("Edit block", [&](Document::State& s) { s.blockEdit = e; });
}

void endEdit(Document& doc, bool keep) {
  if (!doc.state().blockEdit) throw GeometryError("no block is being edited");
  const BlockEditing e = *doc.state().blockEdit;
  Transaction tx(doc, keep ? "Edit block" : "Leave block");
  std::vector<Object> now;
  std::set<ObjectId> mine(e.members.begin(), e.members.end());
  const std::set<ObjectId> out(e.left.begin(), e.left.end());
  for (auto id : doc.objectIds())
    if (auto o = doc.get(id); (!out.count(id) || (!keep && mine.count(id))) &&   // what was taken out stays in the model
                              (mine.count(id) || (id >= e.first && o->space == e.use->space && !o->detail && !o->clip))) {
      now.push_back(*o);
      doc.remove(id);
    }
  if (keep) {
    auto def = find(doc, e.block);
    if (!def) throw GeometryError("that block is gone");
    if (now.empty()) throw GeometryError("a block needs at least one object; delete the block instead");
    defineAt(doc, def->name, now, e.use->block->at, def->description, def->url);
  }
  Object u = use(doc, e.block, e.use->block->at);
  Object back = *e.use;
  back.shape = u.shape;
  doc.add(std::move(back));
  doc.editState("Edit block", [](Document::State& s) { s.blockEdit.reset(); });
}

const std::vector<ObjectPtr>& drawn(const Document& doc, const Object& u) {
  // By the use's own data and the definitions it came from, both kept alive so their addresses stay theirs.
  struct Kept {
    TopoDS_Shape shape;
    std::vector<BlockPtr> blocks;
    std::map<std::string, std::string> words;
    std::uint8_t hidden, locked;
    LayoutId space;
    std::vector<ObjectPtr> parts;
  };
  thread_local std::unordered_map<ObjectId, Kept> cache;
  auto& k = cache[u.id];
  if (!k.parts.empty() && k.shape.IsEqual(u.shape) && k.hidden == u.hidden && k.locked == u.locked && k.space == u.space && k.words == u.userText && k.blocks == doc.state().blocks)
    return k.parts;
  if (cache.size() > 50000) cache.clear();
  Kept n{u.shape, doc.state().blocks, u.userText, u.hidden, u.locked, u.space, {}};
  for (auto& m : members(doc, u, true)) {
    m.id = u.id, m.hidden = u.hidden, m.locked = u.locked, m.space = u.space, m.revision = u.revision;
    n.parts.push_back(std::make_shared<const Object>(std::move(m)));
  }
  return (cache[u.id] = std::move(n)).parts;
}

std::vector<ObjectPtr> flat(const Document& doc, const ViewContext& view, bool visibleOnly) {
  std::vector<ObjectPtr> out;
  for (auto& [id, o] : doc.state().objects) {
    if (visibleOnly && !doc.isVisible(*o, view)) continue;
    if (!o->block) {
      out.push_back(o);
      continue;
    }
    for (auto& m : drawn(doc, *o))
      if (!visibleOnly || doc.isVisible(*m, view)) out.push_back(m);
  }
  return out;
}

}  // namespace ak::blocks
