// Affine maps and the shared way transform commands move, copy and preview objects.
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/steel.hpp>
#include <akriti/units.hpp>
#include "xform.hpp"

#include "analytic.hpp"
#include <akriti/mesh.hpp>
#include <akriti/subd.hpp>
#include <akriti/corners.hpp>
#include <akriti/surfaces.hpp>
#include <akriti/nurbs.hpp>

#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <BRepBuilderAPI_GTransform.hxx>
#include <ShapeFix_Shape.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRep_Tool.hxx>
#include <TopoDS.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_GTrsf.hxx>

#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <unordered_map>

namespace ak::xf {

using namespace cmdutil;

Map Map::then(const Map& n) const {
  Map r;
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) r.m[i][j] = n.m[i][0] * m[0][j] + n.m[i][1] * m[1][j] + n.m[i][2] * m[2][j];
  r.t = n(t);
  return r;
}
double Map::det() const {
  return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
         m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
}
bool Map::identity() const {
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j)
      if (std::abs(m[i][j] - (i == j)) > 1e-12) return false;
  return t.length() < 1e-12;
}
std::optional<gp_Trsf> Map::similarity() const {
  Vec3 c[3] = {{m[0][0], m[1][0], m[2][0]}, {m[0][1], m[1][1], m[2][1]}, {m[0][2], m[1][2], m[2][2]}};
  double s = c[0].length();
  if (s < 1e-12) return std::nullopt;
  for (int i = 0; i < 3; ++i) {
    if (std::abs(c[i].length() - s) > 1e-9 * s) return std::nullopt;
    if (std::abs(c[i].dot(c[(i + 1) % 3])) > 1e-9 * s * s) return std::nullopt;
  }
  gp_Trsf g;
  g.SetValues(m[0][0], m[0][1], m[0][2], t.x, m[1][0], m[1][1], m[1][2], t.y, m[2][0], m[2][1], m[2][2], t.z);
  return g;
}
Map Map::move(const Vec3& d) {
  Map r;
  r.t = d;
  return r;
}
Map Map::of(const gp_Trsf& g) {
  Map r;
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) r.m[i][j] = g.Value(i + 1, j + 1);
  r.t = {g.Value(1, 4), g.Value(2, 4), g.Value(3, 4)};
  return r;
}
Map Map::rotate(const Vec3& centre, const Vec3& axis, double deg) {
  if (axis.length() < 1e-12) throw GeometryError("the axis needs a direction");
  return of(cmdutil::rotation(centre, axis.normalized(), deg));
}
Map Map::scale(const Plane& p, const Vec3& o, double fx, double fy, double fz) {
  Vec3 x = p.xAxis.normalized(), y = p.yAxis.normalized(), z = p.normal();
  return frames(o, x, y, z, o, x * fx, y * fy, z * fz);
}
Map Map::mirror(const Vec3& p, const Vec3& nIn) {
  Vec3 n = nIn.normalized();
  if (n.length() < 0.5) throw GeometryError("the mirror plane needs a direction");
  Map r;
  double v[3] = {n.x, n.y, n.z};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) r.m[i][j] = (i == j) - 2 * v[i] * v[j];
  r.t = n * (2 * p.dot(n));
  return r;
}
Map Map::shear(const Vec3& o, const Vec3& along, const Vec3& slide, double k) {
  Vec3 u = along.normalized(), s = slide.normalized();
  double a[3] = {s.x, s.y, s.z}, b[3] = {u.x, u.y, u.z};
  Map r;
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) r.m[i][j] = (i == j) + k * a[i] * b[j];
  r.t = s * (-k * o.dot(u));
  return r;
}
Map Map::frames(const Vec3& o0, const Vec3& x0, const Vec3& y0, const Vec3& z0, const Vec3& o1, const Vec3& x1,
                const Vec3& y1, const Vec3& z1) {
  // M = [x1 y1 z1] [x0 y0 z0]^-1
  double d = x0.dot(y0.cross(z0));
  if (std::abs(d) < 1e-18) throw GeometryError("those points do not make a frame");
  Vec3 r0 = y0.cross(z0) / d, r1 = z0.cross(x0) / d, r2 = x0.cross(y0) / d;
  Map r;
  double c[3][3] = {{x1.x, y1.x, z1.x}, {x1.y, y1.y, z1.y}, {x1.z, y1.z, z1.z}};
  double inv[3][3] = {{r0.x, r0.y, r0.z}, {r1.x, r1.y, r1.z}, {r2.x, r2.y, r2.z}};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) r.m[i][j] = c[i][0] * inv[0][j] + c[i][1] * inv[1][j] + c[i][2] * inv[2][j];
  r.t = o1 - r.turn(o0);
  return r;
}
Map Map::planes(const Plane& a, const Plane& b) {
  return frames(a.origin, a.xAxis, a.yAxis, a.normal(), b.origin, b.xAxis, b.yAxis, b.normal());
}

// A stretch turns curved faces into splines, and where fillets meet the kernel can leave edges
// that no longer sit on their faces within tolerance. Such a result is repaired here.
static TopoDS_Shape sound(const TopoDS_Shape& from, const TopoDS_Shape& made) {
  if (BRepCheck_Analyzer(made).IsValid() || !BRepCheck_Analyzer(from).IsValid()) return made;
  ShapeFix_Shape fix(made);
  fix.Perform();
  return BRepCheck_Analyzer(fix.Shape()).IsValid() ? fix.Shape() : made;
}

TopoDS_Shape apply(const TopoDS_Shape& s, const Map& f, bool asSplines) {
  if (s.IsNull()) return s;
  if (auto m = mesh::of(s)) return mesh::toShape(mesh::mapped(*m, [&](const Vec3& p) { return f(p); }, f.det() < 0));
  // A compound with meshes in it, as a use of a block with steel or meshes: the kernel cannot move a mesh
  // face, so each piece is mapped by itself.
  if (const auto pieces = mesh::mixed(s); !pieces.empty()) {
    TopoDS_Compound all;
    BRep_Builder build;
    build.MakeCompound(all);
    for (const auto& piece : pieces) build.Add(all, apply(piece, f, asSplines));
    return all;
  }
  if (auto g = f.similarity()) {
    BRepBuilderAPI_Transform mk(s, *g, true);
    if (!mk.IsDone()) throw GeometryError("the transform failed");
    return mk.Shape();
  }
  if (s.ShapeType() == TopAbs_VERTEX) return BRepBuilderAPI_MakeVertex(occ::P(f(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(s)))))).Vertex();
  // How flat the result is, against the size of the map itself.
  double size = 0;
  for (auto& row : f.m)
    for (double v : row) size = std::max(size, std::abs(v));
  if (std::abs(f.det()) > 1e-9 * size * size * size) {
    gp_GTrsf g;
    g.SetVectorialPart(gp_Mat(f.m[0][0], f.m[0][1], f.m[0][2], f.m[1][0], f.m[1][1], f.m[1][2], f.m[2][0], f.m[2][1], f.m[2][2]));
    g.SetTranslationPart(gp_XYZ(f.t.x, f.t.y, f.t.z));
    BRepBuilderAPI_GTransform mk(s, g, true);
    if (!mk.IsDone()) throw GeometryError("the transform failed");
    if (asSplines) return sound(s, mk.Shape());
    return sound(s, analytic::restore(mk.Shape(), s, [f](const gp_Pnt& p) { return occ::P(f(occ::toVec(p))); }));
  }
  auto kind = classify(s);
  if (kind == GeomKind::Solid || kind == GeomKind::PolySurface)
    throw GeometryError("a solid or polysurface cannot be flattened; explode it, or use its curves");
  return analytic::restore(srf::deform(s, [f](const Vec3& p) { return f(p); }, 1), s);
}

BBox boxOf(const Document& doc, ObjectId id) {
  // The weak pointer tells an object apart from an older one that had the same address.
  static std::unordered_map<const void*, std::pair<std::weak_ptr<const Object>, BBox>> cache;
  static std::mutex lock;
  auto o = doc.get(id);
  if (!o) return {};
  {
    const std::lock_guard<std::mutex> g(lock);
    auto it = cache.find(o.get());
    if (it != cache.end() && it->second.first.lock() == o) return it->second.second;
  }
  BBox b = geom::boundingBox(o->shape, true);
  const std::lock_guard<std::mutex> g(lock);
  if (cache.size() > 20000) cache.clear();
  cache[o.get()] = {o, b};
  return b;
}
BBox boxOf(const Document& doc, const std::vector<ObjectId>& ids) {
  BBox b;
  for (auto id : ids) b.add(boxOf(doc, refObject(id)));
  return b;
}

std::vector<std::vector<ObjectId>> units(const Document& doc, const std::vector<ObjectId>& ids) {
  std::vector<std::vector<ObjectId>> out;
  std::map<std::string, std::size_t> at;
  for (auto id : ids) {
    auto o = doc.get(id);
    if (!o) continue;
    if (o->groups.empty()) {
      out.push_back({id});
      continue;
    }
    auto [it, fresh] = at.emplace(o->groups.back(), out.size());
    if (fresh) out.push_back({});
    out[it->second].push_back(id);
  }
  return out;
}

Map rigidOf(const Map& f, const Vec3& centre) { return Map::move(f(centre) - centre); }

ObjectId place(CommandContext& c, ObjectId id, const Map& f, const char* copyTag) {
  auto src = c.doc().get(id);
  if (!src) throw GeometryError("object " + std::to_string(id) + " is gone");
  if (src->steel) {  // steel moves its numbers; its shape is made from them
    Object moved = *src;
    const double mm = units::mm(c.doc());  // steel's numbers are millimetres
    moved.steel = std::make_shared<const steel::Entity>(steel::mapped(*src->steel, f.m, f.t * mm));
    if (copyTag) {
      steel::Entity e = *moved.steel;
      // Marked as a copy of the original: at the end of the undo step the copies made
      // together are joined to each other (steel/follow.cpp), and get identities of their own.
      e.guid = steel::kCopyMark + e.guid;
      if (auto* p = e.as<steel::PartData>()) p->partMark = {}, p->assemblyMark = {};
      moved.steel = std::make_shared<const steel::Entity>(std::move(e));
      moved.id = kNoObject, moved.revision = 0, moved.shape = steel::shownShape(*moved.steel, mm);
      return c.doc().add(std::move(moved));
    }
    moved.shape = steel::shownShape(*moved.steel, mm);
    c.doc().replace(id, moved);
    return id;
  }
  NamedShape res{src->annotation || src->block || hatching::isHatch(*src) ? src->shape.get() : apply(src->shape, f, src->subd != nullptr), src->names};
  if (classify(src->shape) == GeomKind::Solid && classify(res.shape) != GeomKind::Solid)
    c.print("#" + std::to_string(id) + " no longer closes after bending: it is now surfaces, not a solid");
  // A non-uniform map rebuilds faces in the same order, so their names carry over.
  return applyTransform(c, id, res, [f](const Vec3& p) { return f(p); }, copyTag, [f](const TopoDS_Shape& s) { return apply(s, f); });
}

void Regroup::operator()(ObjectId copy) {
  auto o = doc_.get(copy);
  if (!o || o->groups.empty()) return;
  Object n = *o;
  for (auto& g : n.groups) {
    auto it = fresh_.find(g);
    if (it == fresh_.end()) {
      std::set<std::string> used;
      for (auto& [id, x] : doc_.state().objects) used.insert(x->groups.begin(), x->groups.end());
      for (auto& [a, b] : fresh_) used.insert(b);
      std::string name;
      for (int i = 1; name.empty() || used.count(name); ++i) name = "Group" + std::to_string(i);
      it = fresh_.emplace(g, name).first;
    }
    g = it->second;
  }
  doc_.replace(copy, n);
}

namespace {
// The object with only the picked faces, edges and vertices under the map; the rest follows as it can.
Object withParts(const Document& doc, ObjectId id, const std::vector<ObjectId>& refs, const Map& f) {
  Object o = *doc.get(id);
  std::set<int> at;
  if (o.subd) {
    const auto& form = *o.subd;
    const subd::Net net(form.cage);
    for (auto r : refs) {
      const std::size_t i = std::size_t(refEdge(r) - 1);
      if (isVertexRef(r)) at.insert(int(i));
      else if (isFaceRef(r)) {
        if (i < form.faceOf.size() && form.faceOf[i] >= 0)
          for (int v : form.cage.f[std::size_t(form.faceOf[i])]) at.insert(v);
      } else if (i < form.edgeOf.size() && form.edgeOf[i] >= 0) {
        for (int v : net.edges[std::size_t(form.edgeOf[i])]) at.insert(v);
      }
    }
    std::erase_if(at, [&](int v) { return v < 0 || v >= int(form.cage.v.size()); });
    if (at.empty()) throw GeometryError("those parts are not there");
    const SubD was = form.cage;
    subd::reshape(o, subd::alike(subd::moved(was, at, [&](const Vec3& p) { return f(p); }), was));
  } else if (const auto m = mesh::of(o.shape)) {
    const auto top = mesh::topologyOf(o.shape);
    for (auto r : refs) {
      const std::size_t i = std::size_t(refEdge(r) - 1);
      if (isVertexRef(r)) at.insert(int(i));
      else if (isFaceRef(r)) {
        if (i < m->f.size())
          for (int k = 0; k < m->f[i].size(); ++k) at.insert(top->at[std::size_t(m->f[i][k])]);
      } else if (i < top->edges.size()) {
        at.insert(top->edges[i].a), at.insert(top->edges[i].b);
      }
    }
    if (at.empty()) throw GeometryError("those parts are not there");
    Mesh made = *m;
    for (std::size_t i = 0; i < made.v.size(); ++i)
      if (at.count(top->at[i])) made.v[i] = f(made.v[i]);
    made.n.clear();
    o.shape = mesh::toShape(std::move(made));
  } else if (!corners::holds(o) && std::all_of(refs.begin(), refs.end(), [](ObjectId r) { return isVertexRef(r); }) && srf::hasControlPoints(o.shape)) {
    // Control points of a curve or a single surface, by their place in the net.
    const auto net = nurbs::controlPoints(o.shape);
    std::vector<int> which;
    std::vector<Vec3> to;
    for (auto r : refs) {
      const std::size_t i = std::size_t(refEdge(r) - 1);
      if (i < net.at.size()) which.push_back(int(i)), to.push_back(f(net.at[i]));
    }
    if (which.empty()) throw GeometryError("those points are not there");
    o.shape = nurbs::setControlPoints(o.shape, which, to);
    o.names = nameFresh(o.shape, nextTag("points"));
  } else {
    if (!corners::holds(o)) throw GeometryError("faces and edges can be moved on solids, joined surfaces, meshes and SubD");
    const auto rigid = f.similarity();
    if (!rigid) throw GeometryError("faces and edges of solids can be moved, turned and scaled evenly, not stretched");
    for (auto r : refs) {
      if (!isFaceRef(r) && !isEdgeRef(r)) throw GeometryError("pick faces or edges of a solid");
      const TopoDS_Shape part = shapeOfRef(doc, r);
      for (TopExp_Explorer v(part, TopAbs_VERTEX); v.More(); v.Next())
        at.insert(corners::nearest(o.shape, occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(v.Current())))));
    }
    o.shape = corners::move(o.shape, {at.begin(), at.end()}, *rigid);
    o.names = nameFresh(o.shape, nextTag("corner"));
  }
  o.history.reset();  // an output edited by hand no longer follows its inputs
  return o;
}

// The ids split into whole objects and the picked parts of each object.
std::pair<std::vector<ObjectId>, std::map<ObjectId, std::vector<ObjectId>>> wholeAndParts(const std::vector<ObjectId>& ids) {
  std::pair<std::vector<ObjectId>, std::map<ObjectId, std::vector<ObjectId>>> out;
  for (auto id : ids)
    if (!isSubRef(id)) out.first.push_back(id);
  for (auto id : ids)
    if (isSubRef(id) && std::find(out.first.begin(), out.first.end(), refObject(id)) == out.first.end()) out.second[refObject(id)].push_back(id);
  return out;
}
}  // namespace

void run(CommandContext& c, const std::vector<ObjectId>& given, const std::vector<Placement>& at, bool copy, const char* tag) {
  if (at.empty()) return;
  const auto [ids, parts] = wholeAndParts(given);
  if (!parts.empty() && copy) {
    // A copy of a picked face, edge or vertex is a surface, curve or point of its own, on the same layer.
    const BBox all = boxOf(c.doc(), given);
    for (auto& [id, refs] : parts)
      for (const ObjectId ref : refs) {
        const TopoDS_Shape piece = shapeOfRef(c.doc(), ref);
        for (auto& p : at) {
          const Map m = p.rigid ? rigidOf(p.map, all.center()) : p.map;
          Object o = *c.doc().get(id);
          o.id = kNoObject, o.shape = apply(piece, m), o.names = {}, o.history.reset(), o.mapping.reset(), o.faceMaterials.clear();
          o.subd.reset();
          c.created.push_back(c.doc().add(std::move(o)));
        }
      }
  } else if (!parts.empty()) {
    if (at.size() > 1) throw GeometryError("faces, edges and vertices can be moved to one place only");
    const BBox all = boxOf(c.doc(), given);
    for (auto& [id, refs] : parts) {
      const Map m = at[0].rigid ? rigidOf(at[0].map, all.center()) : at[0].map;
      c.doc().replace(id, withParts(c.doc(), id, refs, m));
      c.created.push_back(id);
    }
  }
  if (at.size() * ids.size() > 100000) throw GeometryError("that would make more than 100,000 objects");
  if (!copy && at.size() > 1) throw GeometryError("only copies can go to several places");
  for (auto& p : at) {
    Regroup regroup(c.doc());
    for (auto id : ids) {
      Map m = p.rigid ? rigidOf(p.map, boxOf(c.doc(), id).center()) : p.map;
      ObjectId r = place(c, id, m, copy ? tag : nullptr);
      if (copy) regroup(r);
      c.created.push_back(r);
    }
  }
}

void show(CommandContext& c, CommandPreview& out, const std::vector<ObjectId>& given, const std::vector<Placement>& at, bool copy) {
  const auto [ids, parts] = wholeAndParts(given);
  if (copy) {
    for (auto& [id, refs] : parts)
      for (const ObjectId ref : refs)
        for (auto& p : at) out.shapes.push_back(apply(shapeOfRef(c.doc(), ref), p.map));
  } else if (!at.empty())
    for (auto& [id, refs] : parts) try {
        out.shapes.push_back(withParts(c.doc(), id, refs, at[0].map).shape);
      } catch (const std::exception&) {  // the command says why when it runs
      }
  for (auto& p : at)
    for (auto id : ids) {
      Map m = p.rigid ? rigidOf(p.map, boxOf(c.doc(), id).center()) : p.map;
      out.moved.push_back({id, [m](const Vec3& q) { return m(q); }});
    }
}

// ---- pieces of flows ----------------------------------------------------------------
namespace {
bool gRememberCopy = false;
}
bool rememberCopy() { return gRememberCopy; }
void setRememberCopy(bool on) { gRememberCopy = on; }

InputSpec keyed(InputSpec s, std::string key, std::vector<OptionSpec> options) {
  s.key = std::move(key);
  if (!options.empty()) s.options = std::move(options);
  return s;
}
InputSpec objects(const std::string& prompt, int minCount) { return keyed(objs(prompt, notEmpty, minCount), "obj"); }
InputSpec accept(std::vector<OptionSpec> options, const std::string& prompt) {
  InputSpec s = text(prompt);
  s.kind = InputKind::Choice;
  s.choices = {"Accept"};
  s.defaultValue = "Accept";
  return keyed(s, "accept", std::move(options));
}
InputSpec review(std::vector<OptionSpec> options, std::vector<std::string> words, const std::string& prompt) {
  InputSpec s = accept(std::move(options), prompt);
  s.review = s.window = true;
  s.words = std::move(words);
  return s;
}
OptionSpec copyOption(bool def) { return OptionSpec::toggle("Copy", def, gRememberCopy); }

OptionSpec planeOption(const std::string& def) {
  return OptionSpec::list("Plane", {"ActiveCPlane", "3Point", "Object", "FromView", "WorldTop", "WorldRight", "WorldFront"}, def);
}
std::optional<InputSpec> askPlane(const Answers& a) {
  std::string w = a.opt("Plane");
  if (w == "3Point") {
    if (!a.has("plane0")) return keyed(pt("Origin of the plane"), "plane0");
    if (!a.has("planeX")) return keyed(pt("Point on the plane's x axis"), "planeX");
    if (!a.has("planeY")) return keyed(pt("Point on the plane's y side"), "planeY");
  } else if (w == "Object" && !a.has("planeObj")) {
    InputSpec s = obj1("Flat object to take the plane from", notEmpty);
    s.acceptFaces = true;
    return keyed(s, "planeObj");
  }
  return std::nullopt;
}
Plane planeAnswer(const Answers& a) {
  std::string w = a.opt("Plane");
  if (w == "3Point") return drafting::plane3Pt(a.point("plane0"), a.point("planeX"), a.point("planeY"));
  if (w == "Object") {
    auto p = drafting::planeOf(shapeOfRef(a.doc, a.objects("planeObj").front()), a.cplane);
    if (!p) throw GeometryError("that object is not flat");
    return *p;
  }
  if (w == "FromView") return a.view.screen;
  if (w == "WorldTop") return Plane::worldXY();
  if (w == "WorldRight") return Plane::worldYZ();
  if (w == "WorldFront") return Plane::worldXZ();
  return a.cplane;
}

Vec3 alongPlane(const Plane& p, const Vec3& v) { return v - p.normal() * v.dot(p.normal()); }
double angleOn(const Plane& p, const Vec3& from, const Vec3& to) {
  Vec3 a = alongPlane(p, from), b = alongPlane(p, to);
  if (a.length() < 1e-12 || b.length() < 1e-12) throw GeometryError("pick points away from the centre");
  return std::atan2(a.cross(b).dot(p.normal()), a.dot(b)) * 180 / kPi;
}
std::string degrees(double a) { return fmt(a, 2) + "\xC2\xB0"; }

}  // namespace ak::xf
