// Commands for SubD objects; those that change faces and edges work on meshes too.
#include "mesh_cmd.hpp"
#include "xform.hpp"

#include <gp_Pln.hxx>
#include <BRepOffsetAPI_MakeOffset.hxx>
#include <BRepFeat_SplitShape.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <akriti/sculpt/bridge.hpp>
#include <akriti/sculpt/trimesh.hpp>
#include <akriti/annotation.hpp>
#include <akriti/modelling.hpp>
#include <akriti/subd.hpp>
#include <akriti/surfaces.hpp>

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Geom_BSplineCurve.hxx>
#include <ShapeUpgrade_ShapeDivideContinuity.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace ak {

using namespace meshcmd;
using subd::Net;

namespace {
using std::size_t;
size_t S(int i) { return size_t(i); }

bool isSubD(const Object& o) { return o.subd != nullptr; }
bool netted(const Object& o) { return o.subd || isMesh(o); }
// Parts of an object reach a filter as shapes of their own, so those pass too; a whole curve or
// surface is turned away when the command runs.
bool partOrWhole(const Object& o) { return netted(o) || o.kind() == GeomKind::Surface || o.kind() == GeomKind::Curve; }

InputSpec facesIn(const std::string& prompt, bool many = true) {
  InputSpec s = objs(prompt, partOrWhole, 1, many);
  s.acceptFaces = true, s.meshPart = InputSpec::MeshPart::Face, s.fresh = true, s.orWhole = true;
  return s;
}
InputSpec edgesIn(const std::string& prompt, bool many = true) {
  InputSpec s = objs(prompt, partOrWhole, 1, many);
  s.acceptEdges = true, s.meshPart = InputSpec::MeshPart::Edge, s.fresh = true, s.orWhole = true;
  return s;
}

// A SubD or a mesh as a cage, with the parts that were picked.
struct Host {
  ObjectId id = 0;
  SubD cage;
  bool mesh = false;
  std::set<int> faces, edges;
  std::vector<int> order;                      // edges as they were picked
  std::vector<MeshPtr> looks;                  // the meshes the cage was made of, for what they carry
  bool joined = false;                         // another object was taken into the cage
};
std::vector<Host> hosts(const Document& d, const std::vector<ObjectId>& refs) {
  std::vector<Host> out;
  for (auto ref : refs) {
    const ObjectId id = refObject(ref);
    auto it = std::find_if(out.begin(), out.end(), [&](auto& h) { return h.id == id; });
    const auto o = d.get(id);
    if (!o || !netted(*o)) throw GeometryError("pick parts of a SubD or a mesh; ToSubD makes one of a surface or a solid");
    if (it == out.end()) {
      Host h;
      h.id = id;
      if (o->subd) {
        h.cage = o->subd->cage;
      } else {
        // One face for each face of the mesh, in the same order.
        h.mesh = true;
        const auto m = mesh::of(o->shape);
        h.looks = {m};
        const auto t = mesh::topologyOf(o->shape);
        for (int k : t->first) h.cage.v.push_back(m->v[S(k)]);
        for (auto& f : m->f) {
          std::vector<int> g;
          for (int k = 0; k < f.size(); ++k) g.push_back(t->at[S(f[k])]);
          h.cage.f.push_back(g);
        }
      }
      out.push_back(std::move(h)), it = out.end() - 1;
    }
    if (!isSubRef(ref)) {
      for (size_t i = 0; i < it->cage.f.size(); ++i) it->faces.insert(int(i));
      const Net n(it->cage);
      for (size_t i = 0; i < n.edges.size(); ++i) it->edges.insert(int(i)), it->order.push_back(int(i));
      continue;
    }
    const int k = refEdge(ref) - 1;
    if (isFaceRef(ref)) {
      const int f = it->mesh ? k : k < int(o->subd->faceOf.size()) ? o->subd->faceOf[S(k)] : -1;
      if (f >= 0) it->faces.insert(f);
    } else {
      int e = -1;
      if (it->mesh) {
        const auto t = mesh::topologyOf(o->shape);
        if (k < int(t->edges.size())) e = Net(it->cage).edge(t->edges[S(k)].a, t->edges[S(k)].b);
      } else if (k < int(o->subd->edgeOf.size())) {
        e = o->subd->edgeOf[S(k)];
      }
      if (e >= 0 && it->edges.insert(e).second) it->order.push_back(e);
    }
  }
  return out;
}
// Lines that cross or touch away from their ends are cut there, so that the pipes join.
std::vector<std::vector<Vec3>> splitWhereTheyMeet(std::vector<std::vector<Vec3>> lines, double tol) {
  struct Cut {
    std::size_t segment;
    double t;
    Vec3 at;
  };
  std::vector<std::vector<Cut>> cuts(lines.size());
  for (std::size_t i = 0; i < lines.size(); ++i)
    for (std::size_t j = i; j < lines.size(); ++j)
      for (std::size_t a = 0; a + 1 < lines[i].size(); ++a)
        for (std::size_t b = (i == j ? a + 2 : 0); b + 1 < lines[j].size(); ++b) {
          const Vec3 p = lines[i][a], u = lines[i][a + 1] - p, q = lines[j][b], v = lines[j][b + 1] - q, w = p - q;
          const double uu = u.dot(u), uv = u.dot(v), vv = v.dot(v), uw = u.dot(w), vw = v.dot(w);
          if (uu < tol * tol || vv < tol * tol) continue;
          const double den = uu * vv - uv * uv;
          if (den < 1e-9 * uu * vv) continue;  // side by side
          double s = (uv * vw - vv * uw) / den, t = (uu * vw - uv * uw) / den;
          if (s < -tol / std::sqrt(uu) || s > 1 + tol / std::sqrt(uu) || t < -tol / std::sqrt(vv) || t > 1 + tol / std::sqrt(vv)) continue;
          s = std::clamp(s, 0.0, 1.0), t = std::clamp(t, 0.0, 1.0);
          const Vec3 x = p + u * s, y = q + v * t;
          if ((x - y).length() > tol) continue;
          const Vec3 at = (x + y) * 0.5;
          cuts[i].push_back({a, s, at}), cuts[j].push_back({b, t, at});
        }
  std::vector<std::vector<Vec3>> out;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    auto& c = cuts[i];
    std::sort(c.begin(), c.end(), [](const Cut& x, const Cut& y) { return std::pair(x.segment, x.t) < std::pair(y.segment, y.t); });
    std::vector<Vec3> piece;
    std::size_t next = 0;
    for (std::size_t a = 0; a < lines[i].size(); ++a) {
      const Vec3 v = lines[i][a];
      if (piece.empty() || (v - piece.back()).length() > tol) piece.push_back(v);
      for (; next < c.size() && c[next].segment == a; ++next) {
        const Vec3 at = c[next].at;
        // At an end of the whole line there is nothing to cut off.
        if ((at - lines[i].front()).length() <= tol || (at - lines[i].back()).length() <= tol) continue;
        if ((at - piece.back()).length() > tol) piece.push_back(at);
        else piece.back() = at;
        if (piece.size() > 1) out.push_back(piece), piece = {at};
      }
    }
    if (piece.size() > 1) out.push_back(piece);
  }
  return out;
}
void put(CommandContext& c, const Host& h, SubD s) {
  const auto o = c.doc().get(h.id);
  if (h.mesh) {
    replaceMesh(c, h.id, mesh::keptLooks(subd::cageMesh(s), h.looks));
  } else {
    Object q = *o;
    // Two objects made one are not held to the first one's symmetry: that would mirror or cut the
    // second.
    if (h.joined) {
      if (s.mirror || s.around) c.print("The symmetry was taken off: the other object is not a mirror image of this one");
      s.mirror.reset(), s.around.reset();
      subd::reshape(q, s);
    } else {
      subd::reshape(q, subd::alike(s, o->subd->cage));
    }
    c.doc().replace(h.id, q);
  }
  c.created.push_back(h.id);
}
void show(CommandPreview& out, const SubD& s, bool mesh) {
  if (mesh) out.shapes.push_back(mesh::toShape(subd::cageMesh(s)));
  else out.shapes.push_back(subd::form(s)->shape);
}
// A command that changes each cage by its picked parts, with a preview.
CommandDef change(const std::string& name, const std::string& help, std::vector<InputSpec> in, std::vector<Opt> options, std::function<SubD(const Host&, const Answers&)> f) {
  CommandDef d = flow({name, {}, help, "SubD", Persona::Model, std::move(in), nullptr}, std::move(options));
  d.run = [f](CommandContext& c) {
    const Answers a = c.a();
    for (auto& h : hosts(c.doc(), a.objects("a0"))) put(c, h, f(h, a));
  };
  d.preview = [f](CommandContext& c, CommandPreview& out) {
    const Answers a = c.a();
    for (auto& h : hosts(c.doc(), a.objects("a0"))) show(out, f(h, a), h.mesh);
  };
  return d;
}
// A last look before it runs: the result is shown, the options can still be changed, Enter accepts.
CommandDef lookFirst(CommandDef d) {
  InputSpec look = xf::review(d.inputs.back().options, {}, "Press Enter to accept");
  d.next = [next = d.next, look](const Answers& a) -> std::optional<InputSpec> {
    if (next)
      if (auto in = next(a)) return in;
    if (!a.has("accept")) return look;
    return std::nullopt;
  };
  if (!d.preview)
    d.preview = [run = d.run, inputs = d.inputs](CommandContext& c, CommandPreview& out) {
      for (auto& in : inputs)
        if (!c.a().has(in.key)) return;
      c.tryOut(run, out);
    };
  return d;
}
int whole(const Answers& a, const char* name, int least) { return std::max(least, int(std::lround(a.num(name, least)))); }

ObjectId addSubD(CommandContext& c, SubD s, const char* tag) {
  const ObjectId id = c.doc().add(subd::object(std::move(s), tag));
  c.created.push_back(id);
  return id;
}
ObjectId addLikeSubD(CommandContext& c, ObjectId like, SubD s) {
  Object o = *c.doc().get(like);
  o.id = kNoObject, o.history.reset(), o.mapping.reset();
  subd::reshape(o, std::move(s));
  const ObjectId id = c.doc().add(std::move(o));
  c.created.push_back(id);
  return id;
}

// ---- curves as rows of points ------------------------------------------------------------------------

bool closedCurve(const TopoDS_Shape& s) {
  Vec3 a, b, ta, tb;
  mdl::curveEnds(s, a, b, ta, tb);
  return (a - b).length() < 1e-6;
}
std::vector<Vec3> rowOf(const TopoDS_Shape& s, int n) {
  auto p = mdl::divideCount(s, n);
  if (closedCurve(s) && int(p.size()) > n) p.resize(S(n));
  return p;
}
// Closed rows start where they lie nearest the row before, and go the same way.
void lineUp(std::vector<std::vector<Vec3>>& rows, bool closed) {
  for (size_t i = 1; i < rows.size(); ++i) {
    auto &a = rows[i - 1], &b = rows[i];
    const int n = int(a.size());
    double best = 1e300;
    std::vector<Vec3> to;
    for (int way = 0; way < 2; ++way)
      for (int k = 0; k < (closed ? n : 1); ++k) {
        std::vector<Vec3> q;
        for (int j = 0; j < n; ++j) q.push_back(closed ? b[S(((way ? k - j : k + j) % n + n) % n)] : b[S(way ? n - 1 - j : j)]);
        double d = 0;
        for (int j = 0; j < n; ++j) d += (q[S(j)] - a[S(j)]).length();
        if (d < best) best = d, to = q;
      }
    b = to;
  }
}
// The rows of a sweep go through every section: the division nearest to one moves onto it, or
// a row is added where none is near. The ends of an open sweep stay.
void throughSections(std::vector<double>& rows, const std::vector<double>& sections, double near, bool round) {
  std::set<double> taken(sections.begin(), sections.end());
  for (const double at : sections) {
    std::size_t best = 0;
    for (std::size_t i = 1; i < rows.size(); ++i)
      if (std::abs(rows[i] - at) < std::abs(rows[best] - at)) best = i;
    if (std::abs(rows[best] - at) < 1e-9) continue;
    const bool end = !round && (best == 0 || best + 1 == rows.size());
    if (std::abs(rows[best] - at) <= near && !end && !taken.count(rows[best])) rows[best] = at;
    else rows.push_back(at), std::sort(rows.begin(), rows.end());
  }
}
SubD unfolded(SubD s, bool faceOut) {
  if (faceOut && subd::closed(s) && geom::volume(subd::form(s)->shape) < 0)
    for (auto& f : s.f) std::reverse(f.begin(), f.end());
  return s;
}

int around(const TopoDS_Shape& s) {
  // Enough points to follow the curve: three for each span, four to a turn at least.
  int spans = 0;
  double turn = 0;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
    BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
    spans += c.GetType() == GeomAbs_Line ? 1 : c.GetType() == GeomAbs_BSplineCurve ? std::max(1, c.NbKnots() - 1) : 2;
    if (c.GetType() == GeomAbs_Circle || c.GetType() == GeomAbs_Ellipse) turn += std::abs(c.LastParameter() - c.FirstParameter());
  }
  return std::clamp(std::max(spans, int(std::ceil(turn / (kPi / 4)))), 2, 64);
}

// ---- from other objects --------------------------------------------------------------------------------

bool wholeFace(const TopoDS_Face& f) {
  // Untrimmed: its rim lies on the ends of its surface.
  BRepAdaptor_Surface a(f, false), b(f, true);
  double u0, u1, v0, v1;
  BRepTools::UVBounds(f, u0, u1, v0, v1);
  int edges = 0;
  for (TopExp_Explorer e(f, TopAbs_EDGE); e.More(); e.Next()) ++edges;
  if (edges > 4) return false;
  const double area = geom::area(f);
  double sum = 0;                              // of the patch between those bounds
  const int n = 12;
  for (int i = 0; i < n; ++i)
    for (int k = 0; k < n; ++k) {
      gp_Pnt p;
      gp_Vec du, dv;
      b.D1(u0 + (u1 - u0) * (i + 0.5) / n, v0 + (v1 - v0) * (k + 0.5) / n, p, du, dv);
      sum += du.Crossed(dv).Magnitude();
    }
  sum *= (u1 - u0) * (v1 - v0) / (n * n);
  return std::abs(sum - area) < 0.01 * area;
}
// A sharp edge wherever the mesh's faces do not share their points across it.
void creaseUnwelded(SubD& s, const Mesh& m) {
  const mesh::Topology t(m);
  std::vector<std::pair<Vec3, Vec3>> apart;
  for (auto& e : t.edges) {
    std::set<std::pair<int, int>> used;   // the mesh points each face has there
    for (auto [face, side] : e.uses) {
      const auto& q = m.f[S(face)];
      used.insert(std::minmax(q[side], q[(side + 1) % q.size()]));
    }
    if (used.size() > 1) apart.push_back({m.v[S(t.first[S(e.a)])], m.v[S(t.first[S(e.b)])]});
  }
  const Net n(s);
  auto same = [](const Vec3& a, const Vec3& b) { return (a - b).length() < 1e-7; };
  for (auto& e : n.edges)
    for (auto& [a, b] : apart)
      if ((same(s.v[S(e[0])], a) && same(s.v[S(e[1])], b)) || (same(s.v[S(e[0])], b) && same(s.v[S(e[1])], a))) s.crease[{e[0], e[1]}] = kSharp;
}

SubD anySubD(const Object& o, bool creases, bool corners, int faces) {
  if (o.subd) return o.subd->cage;
  if (auto m = mesh::of(o.shape)) return subd::fromMesh(*m, creases ? 40 : 180, corners);
  if (o.kind() == GeomKind::Surface) {
    TopExp_Explorer e(o.shape, TopAbs_FACE);
    if (wholeFace(TopoDS::Face(e.Current()))) return subd::fromSurface(e.Current());
  }
  // Even four-sided faces over all of it, with its edges kept.
  const BBox b = geom::boundingBox(o.shape);
  const Mesh m = mesh::fromShape(o.shape, b.diagonal() * 0.0007, 12, 0, false);
  mesh::QuadOptions q;
  q.faces = faces;
  if (!q.faces) {
    // As fine as its shortest side asks for, within reason.
    double least = b.diagonal();
    for (TopExp_Explorer x(o.shape, TopAbs_EDGE); x.More(); x.Next())
      if (const double l = geom::length(x.Current()); l > b.diagonal() * 0.02) least = std::min(least, l);
    q.faces = std::clamp(int(mesh::area(m) / (least * least / 4)), 60, 3000);
  }
  return subd::fromMesh(mesh::quads(m, q), creases ? 40 : 180, corners);
}

// ---- rims --------------------------------------------------------------------------------------------------

// The open rims that the picked edges lie on, whole.
std::vector<std::vector<int>> rims(const SubD& s, const std::set<int>& edges) {
  const Net n(s);
  std::vector<std::vector<int>> r;
  for (auto& l : subd::openLoops(s))
    for (size_t k = 0; k < l.size(); ++k)
      if (edges.count(n.edge(l[k], l[(k + 1) % l.size()]))) {
        r.push_back(l);
        break;
      }
  return r;
}
// The picked edges of an opening as points in order, the way the opening is gone round: all of it (ring),
// or one row of it. Never more than was picked.
struct Side {
  std::vector<int> points;
  bool ring = true;
};
Side sideOf(const SubD& s, const std::set<int>& edges) {
  const Net n(s);
  std::vector<Side> found;
  for (auto& l : subd::openLoops(s)) {
    const size_t m = l.size();
    std::vector<char> on(m, 0);
    size_t many = 0;
    for (size_t k = 0; k < m; ++k)
      if (edges.count(n.edge(l[k], l[(k + 1) % m]))) on[k] = 1, ++many;
    if (many == m) {
      found.push_back({l, true});
      continue;
    }
    for (size_t k = 0; k < m; ++k) {
      if (!on[k] || on[(k + m - 1) % m]) continue;
      Side r{{l[k]}, false};
      for (size_t q = k; on[q % m]; ++q) r.points.push_back(l[(q + 1) % m]);
      found.push_back(r);
    }
  }
  if (found.empty()) throw GeometryError("pick faces, or edges at an opening, on each side");
  if (found.size() > 1) throw GeometryError("the edges of one side must follow one another without a gap, along one opening");
  return found[0];
}
// Faces that hang together, among these.
std::vector<std::set<int>> islands(const SubD& s, const std::set<int>& faces) {
  const Net n(s);
  std::set<int> left = faces;
  std::vector<std::set<int>> r;
  while (!left.empty()) {
    std::set<int> one{*left.begin()};
    std::vector<int> todo{*left.begin()};
    left.erase(left.begin());
    while (!todo.empty()) {
      const int f = todo.back();
      todo.pop_back();
      for (int e : n.faceEdges[S(f)])
        for (int g : n.edgeFaces[S(e)])
          if (left.erase(g)) one.insert(g), todo.push_back(g);
    }
    r.push_back(one);
  }
  return r;
}
}  // namespace

// The same prompts as the mesh of that name make a smooth one of few faces (mesh_commands.cpp).
SubD softShape(const std::string& name, const Mesh& m, const Answers& a) {
  SubD s = subd::fromMesh(m, 180, name == "SubDPlane");
  if (name == "SubDBox") {
    if (a.on("Crease"))
      s = subd::fromMesh(m, 45);
    return s;
  }
  if (name == "SubDPlane") return s;
  const auto want = s.v;
  if (name == "SubDCylinder" || name == "SubDCone" || name == "SubDTruncatedCone") {
    // Lids of one face, with a sharp rim.
    const auto loops = subd::openLoops(s);
    if (a.on("Cap"))
      for (auto& l : loops) {
        s = subd::filled(s, l);
        for (size_t k = 0; k < l.size(); ++k) s.crease[subd::key(l[k], l[(k + 1) % l.size()])] = kSharp;
      }
    if (name == "SubDCone")
      for (size_t i = 0; i < s.v.size(); ++i)
        if (const Net n(s); n.vertexFaces[i].size() > 4 || (n.vertexFaces[i].size() > 2 && std::all_of(n.vertexFaces[i].begin(), n.vertexFaces[i].end(), [&](int f) { return s.f[S(f)].size() == 3; }))) s.corner.insert(int(i));
  }
  return subd::through(std::move(s), want);
}

int splitAtFolds(TopoDS_Shape& s) {
  TopTools_IndexedMapOfShape before, after;
  TopExp::MapShapes(s, TopAbs_FACE, before);
  if (before.IsEmpty()) return 0;
  ShapeUpgrade_ShapeDivideContinuity d(s);
  d.SetTolerance(1e-4), d.SetBoundaryCriterion(GeomAbs_C1), d.SetSurfaceCriterion(GeomAbs_C1), d.SetPCurveCriterion(GeomAbs_C0);
  if (!d.Perform() || d.Result().IsNull()) return 0;
  TopExp::MapShapes(d.Result(), TopAbs_FACE, after);
  if (after.Extent() <= before.Extent()) return 0;
  s = d.Result();
  return after.Extent() - before.Extent();
}

void registerSubDCommands(CommandRegistry& r) {
  using subd::key;
  auto n = [](const char* name, int v) { return Opt::number(name, std::to_string(v)); };

  // ---- into SubD and out of it
  {
    CommandDef d = flow({"ToSubD", {}, "Make smooth SubD objects of meshes, surfaces and solids", "SubD", Persona::Model, {objs("Meshes, surfaces or solids", [](const Object& o) { return isMesh(o) || hasFaces(o); })}, nullptr},
                        {Opt::toggle("Creases", true).as("Folded edges stay sharp"), Opt::list("CreaseBy", {"Angle", "Weld"}, "Angle").as("On meshes, sharp by fold angle or by unwelded edges"),
                         Opt::toggle("Corners", true).as("Open corners stay sharp"), Opt::number("Faces", "0").as("Faces for trimmed surfaces and solids, 0 as needed"), Opt::toggle("DeleteInput", true)});
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      int rough = 0;
      for (auto ref : a.objects("a0")) {
        const Object o = *c.doc().get(refObject(ref));
        const bool byWeld = a.on("Creases") && a.opt("CreaseBy") == "Weld" && !o.subd && mesh::of(o.shape);
        SubD s = anySubD(o, a.on("Creases") && !byWeld, a.on("Corners"), whole(a, "Faces", 0));
        if (byWeld) creaseUnwelded(s, *mesh::of(o.shape));
        rough += !o.subd && !isMesh(o) && !(o.kind() == GeomKind::Surface);
        addLikeSubD(c, o.id, std::move(s));
        if (a.on("DeleteInput")) c.doc().remove(o.id);
      }
      if (rough) c.resultMessage = "Solids and trimmed surfaces become even four-sided faces over the same form, close to it but not exactly it";
    };
    add(r, lookFirst(std::move(d)));
  }
  add(r, flow({"ToNURBS", {}, "Turn SubD objects and meshes into surfaces and solids that no cage holds any more", "SubD", Persona::Model, {objs("Objects", netted)}, [](CommandContext& c) {
                 const Answers a = c.a();
                 for (auto ref : a.objects("a0")) {
                   const Object o = *c.doc().get(refObject(ref));
                   Object q = o;
                   q.subd.reset();
                   if (o.subd) q.shape = subd::smoothShape(o);
                   if (auto m = mesh::of(o.shape)) q.shape = mesh::toBrep(*m, true);
                   q.names = nameFresh(q.shape, nextTag("nurbs"));
                   if (a.on("DeleteInput")) c.doc().replace(o.id, q), c.created.push_back(o.id);
                   else q.id = kNoObject, c.created.push_back(c.doc().add(q));
                 }
               }},
              {Opt::toggle("DeleteInput", true)}));
  auto remesh = [](const Object& o, const Answers& a) {
    const auto given = mesh::of(o.shape);
    const TopoDS_Shape form = subd::smoothShape(o);
    const BBox b = geom::boundingBox(form);
    mesh::QuadOptions q;
    q.faces = whole(a, "Faces", 6), q.keepAngle = a.on("KeepEdges") ? 35 : 180;
    const Mesh over = given ? *given : mesh::fromShape(form, b.diagonal() * 0.0005, 10, 0, false);
    // By the length of an edge instead: a face covers that length squared.
    if (const double edge = a.num("EdgeLength", 0); edge > 0) q.faces = int(std::clamp(mesh::area(over) / (edge * edge), 6.0, 2000000.0));
    // AlongForm: the faces run with the way the form bends (the sculpting remesher); Even: all one size.
    if (a.opt("Method") == "AlongForm") {
      sculpt::RemeshOptions flowing;
      flowing.quads = true, flowing.target = std::size_t(q.faces) * 2, flowing.sharpAngle = float(q.keepAngle);
      try {
        const sculpt::TriMesh out = sculpt::quadFlow(sculpt::fromMesh(over, b.center()), flowing);
        if (!out.t.empty()) return sculpt::toMesh(out, b.center());
      } catch (const std::exception&) {   // a mesh it cannot read: the even way still works
      }
    }
    return mesh::quads(over, q);
  };
  add(r, lookFirst(flow({"QuadRemesh", {}, "Even four-sided faces over a mesh, a surface or a solid", "Mesh", Persona::All, {objs("Meshes, surfaces or solids", [](const Object& o) { return isMesh(o) || hasFaces(o); })}, [remesh](CommandContext& c) {
                 const Answers a = c.a();
                 for (auto ref : a.objects("a0")) {
                   const Object o = *c.doc().get(refObject(ref));
                   Mesh m = remesh(o, a);
                   const std::string made = count(m.f.size(), "face");
                   if (a.on("SubD")) addLikeSubD(c, o.id, subd::fromMesh(m, a.on("KeepEdges") ? 40 : 180, true));
                   else {
                     Object q = o;
                     q.id = kNoObject, q.history.reset(), q.mapping.reset(), q.subd.reset(), q.faceMaterials.clear();
                     q.shape = mesh::toShape(std::move(m)), q.names = nameFresh(q.shape, nextTag("quads"));
                     c.created.push_back(c.doc().add(q));
                   }
                   if (a.on("DeleteInput")) c.doc().remove(o.id);
                   c.resultMessage = made;
                 }
               }},
              {n("Faces", 1000), Opt::toggle("KeepEdges", true).as("Folded and open edges stay"), Opt::toggle("SubD", false).as("Make a SubD of it"), Opt::toggle("DeleteInput", false),
               Opt::number("EdgeLength", "0", false).as("Or an edge length (0: by the number of faces)"),
               Opt::list("Method", {"AlongForm", "Even"}, "AlongForm")})));
  add(r, flow({"AutomaticSubDFromMesh", {"AutoSubDFromMesh"}, "A smooth SubD of few faces over a mesh", "SubD", Persona::Model, {objs("Meshes", meshable)}, [remesh](CommandContext& c) {
                 const Answers a = c.a();
                 for (auto ref : a.objects("a0")) {
                   const Object o = *c.doc().get(refObject(ref));
                   const SubD s = subd::fromMesh(remesh(o, a), a.on("KeepEdges") ? 40 : 180, true);
                   addLikeSubD(c, o.id, subd::through(s, s.v));
                   if (a.on("DeleteInput")) c.doc().remove(o.id);
                 }
               }},
              {n("Faces", 500), Opt::toggle("KeepEdges", true).as("Folded and open edges stay"), Opt::toggle("DeleteInput", false)}));

  // ---- from curves
  auto rows = [](const std::vector<TopoDS_Shape>& curves, int m, bool& closed) {
    closed = closedCurve(curves[0]);
    std::vector<std::vector<Vec3>> r;
    if (!m)
      for (auto& s : curves) m = std::max(m, around(s));
    if (closed) m = std::max(m, 3);
    for (auto& s : curves) {
      if (closedCurve(s) != closed) throw GeometryError("take closed curves only, or open ones only");
      r.push_back(rowOf(s, m));
    }
    lineUp(r, closed);
    return r;
  };
  auto shapes = [](CommandContext& c, const std::vector<ObjectId>& refs) {
    std::vector<TopoDS_Shape> r;
    for (auto ref : refs) r.push_back(shapeOfRef(c.doc(), ref));
    return r;
  };
  add(r, lookFirst(flow({"SubDLoft", {}, "A SubD through a row of curves", "SubD", Persona::Model, {objs("Curves in order", isCurve, 2)}, [rows, shapes](CommandContext& c) {
                 const Answers a = c.a();
                 bool ring = false;
                 auto l = rows(shapes(c, a.objects("a0")), whole(a, "Across", 0), ring);
                 const bool round = a.on("Closed");
                 if (round && l.size() < 3) throw GeometryError("three curves or more make a closed one");
                 // More rows between, on smooth lines through the points of all curves.
                 const int more = whole(a, "Between", 0);
                 std::vector<std::vector<Vec3>> all;
                 const int k = int(l.size());
                 for (int i = 0; i < (round ? k : k - 1); ++i) {
                   all.push_back(l[S(i)]);
                   for (int q = 1; q <= more; ++q) {
                     const double t = double(q) / (more + 1);
                     std::vector<Vec3> row;
                     auto at = [&](int j) -> const std::vector<Vec3>& { return l[S(round ? ((j % k) + k) % k : std::clamp(j, 0, k - 1))]; };
                     for (size_t p = 0; p < l[0].size(); ++p) {
                       const Vec3 a0 = at(i - 1)[p], a1 = at(i)[p], a2 = at(i + 1)[p], a3 = at(i + 2)[p];
                       row.push_back((a1 * 2 + (a2 - a0) * t + (a0 * 2 - a1 * 5 + a2 * 4 - a3) * (t * t) + (a1 * 3 - a0 - a2 * 3 + a3) * (t * t * t)) * 0.5);
                     }
                     all.push_back(row);
                   }
                 }
                 if (!round) all.push_back(l.back());
                 addSubD(c, unfolded(subd::sweepRings(all, ring, round, a.on("Cap")), true), "loft");
               }},
              {Opt::number("Across", "0").as("Faces along each curve, 0 as needed"), Opt::number("Between", "0").as("Rows between the curves"), Opt::toggle("Closed", false), Opt::toggle("Cap", false)})));
  auto along = [](const TopoDS_Shape& rail, int k) { return mdl::curveFrames(rail, k, mdl::FrameMode::Freeform, {0, 0, 1}); };
  add(r, lookFirst(flow({"SubDSweep1", {}, "A SubD that carries a section along a rail", "SubD", Persona::Model, {obj1("Rail", isCurve), objs("Sections", isCurve)}, [rows, shapes, along](CommandContext& c) {
                 const Answers a = c.a();
                 const auto rail = shapes(c, a.objects("a0"))[0];
                 bool ring = false;
                 const auto sec = rows(shapes(c, a.objects("a1")), whole(a, "Across", 0), ring);
                 const bool round = closedCurve(rail);
                 int k = whole(a, "Along", 0);
                 if (!k) k = std::max(around(rail), 2);
                 if (round) k = std::max(k, 3);
                 // Fine enough that a section is read and laid down again where it stands, not at the
                 // nearest of the divisions asked for.
                 constexpr int N = 1000;
                 const auto fine = along(rail, N + 1);
                 auto frameAt = [&](double t) { return fine[S(std::clamp(int(std::lround(t * N)), 0, N))]; };
                 const auto rp = mdl::divideCount(rail, N);
                 // Where along the rail each section stands, and the section as it is at the start.
                 std::vector<std::pair<double, std::vector<Vec3>>> at;
                 for (auto& s : sec) {
                   Vec3 mid;
                   for (auto& p : s) mid += p / double(s.size());
                   size_t best = 0;
                   for (size_t i = 0; i < rp.size(); ++i)
                     for (auto& p : s)
                       if ((rp[i] - p).length() < (rp[best] - p).length() - 1e-9 && (rp[i] - mid).length() <= (rp[best] - mid).length() + 1e-9) best = i;
                   const double t = double(best) / N;
                   gp_Trsf back = frameAt(t).Inverted();
                   std::vector<Vec3> q;
                   for (auto& p : s) q.push_back(occ::toVec(occ::P(p).Transformed(back)));
                   at.push_back({t, q});
                 }
                 std::sort(at.begin(), at.end(), [](auto& x, auto& y) { return x.first < y.first; });
                 std::vector<double> ts;
                 for (int i = 0; i < (round ? k : k + 1); ++i) ts.push_back(double(i) / k);
                 std::vector<double> stands;
                 for (auto& x : at) stands.push_back(x.first);
                 throughSections(ts, stands, 0.5 / k, round);
                 std::vector<std::vector<Vec3>> all;
                 for (const double t : ts) {
                   size_t hi = 0;
                   while (hi < at.size() && at[hi].first < t) ++hi;
                   const auto &x = at[hi ? hi - 1 : 0], &y = at[std::min(hi, at.size() - 1)];
                   const double w = y.first > x.first ? std::clamp((t - x.first) / (y.first - x.first), 0.0, 1.0) : 0;
                   std::vector<Vec3> row;
                   for (size_t p = 0; p < x.second.size(); ++p) row.push_back(occ::toVec(occ::P(x.second[p] * (1 - w) + y.second[p] * w).Transformed(frameAt(t))));
                   all.push_back(row);
                 }
                 addSubD(c, unfolded(subd::sweepRings(all, ring, round, a.on("Cap")), true), "sweep");
               }},
              {Opt::number("Across", "0").as("Faces along the section, 0 as needed"), Opt::number("Along", "0").as("Faces along the rail, 0 as needed"), Opt::toggle("Cap", false)})));
  add(r, lookFirst(flow({"SubDSweep2", {}, "A SubD that carries a section along two rails", "SubD", Persona::Model, {objs("Two rails", isCurve, 2), objs("Sections", isCurve)}, [rows, shapes](CommandContext& c) {
                 const Answers a = c.a();
                 auto rails = shapes(c, a.objects("a0"));
                 if (rails.size() != 2) throw GeometryError("pick two rails");
                 bool ring = false, round = false;
                 const auto sec = rows(shapes(c, a.objects("a1")), whole(a, "Across", 0), ring);
                 int k = whole(a, "Along", 0);
                 k = int(rows(rails, k, round)[0].size());
                 // The rails finely too, so that a section is used where it stands.
                 const int step = 20, spans = round ? k : k - 1;
                 const auto rr = rows(rails, spans * step, round);
                 const int n = int(rr[0].size());
                 // Each section in the frame between the rails where it stands: from one rail to the other, square to that, and up.
                 auto frame = [&](int i) {
                   const Vec3 o = rr[0][S(i)], x = rr[1][S(i)] - o;
                   const Vec3 t = rr[0][S(std::min(i + step, n - 1))] - rr[0][S(std::max(i - step, 0))];
                   const Vec3 up = x.cross(t).normalized();
                   return std::array<Vec3, 4>{o, x, up * x.length(), up.cross(x.normalized()) * x.length()};
                 };
                 std::vector<std::pair<double, std::vector<Vec3>>> at;
                 for (auto& s : sec) {
                   int best = 0;
                   double least = 1e300;
                   for (int i = 0; i < n; ++i) {
                     double d0 = 1e300, d1 = 1e300;
                     for (auto& p : s) d0 = std::min(d0, (p - rr[0][S(i)]).length()), d1 = std::min(d1, (p - rr[1][S(i)]).length());
                     if (d0 + d1 < least) least = d0 + d1, best = i;
                   }
                   const auto f = frame(best);
                   const double l2 = f[1].dot(f[1]);
                   std::vector<Vec3> q;
                   for (auto& p : s) q.push_back({(p - f[0]).dot(f[1]) / l2, (p - f[0]).dot(f[2]) / l2, (p - f[0]).dot(f[3]) / l2});
                   at.push_back({double(best), q});
                 }
                 std::sort(at.begin(), at.end(), [](auto& x, auto& y) { return x.first < y.first; });
                 std::vector<double> places, stands;
                 for (int i = 0; i < k; ++i) places.push_back(i * step);
                 for (auto& x : at) stands.push_back(x.first);
                 throughSections(places, stands, step * 0.5, round);
                 std::vector<std::vector<Vec3>> all;
                 for (const double place : places) {
                   const int i = std::clamp(int(std::lround(place)), 0, n - 1);
                   size_t hi = 0;
                   while (hi < at.size() && at[hi].first < i) ++hi;
                   const auto &x = at[hi ? hi - 1 : 0], &y = at[std::min(hi, at.size() - 1)];
                   const double w = y.first > x.first ? std::clamp((i - x.first) / (y.first - x.first), 0.0, 1.0) : 0;
                   const auto f = frame(i);
                   std::vector<Vec3> row;
                   for (size_t p = 0; p < x.second.size(); ++p) {
                     const Vec3 q = x.second[p] * (1 - w) + y.second[p] * w;
                     row.push_back(f[0] + f[1] * q.x + f[2] * q.y + f[3] * q.z);
                   }
                   all.push_back(row);
                 }
                 addSubD(c, unfolded(subd::sweepRings(all, ring, round, a.on("Cap")), true), "sweep");
               }},
              {Opt::number("Across", "0").as("Faces along the section, 0 as needed"), Opt::number("Along", "0").as("Faces along the rails, 0 as needed"), Opt::toggle("Cap", false)})));
  add(r, flow({"MultiPipe", {}, "One smooth SubD pipe round a network of curves", "SubD", Persona::Model, {objs("Curves", isCurve), num("Radius", "10")}, [shapes](CommandContext& c) {
                 const Answers a = c.a();
                 const double rad = a.number("a1");
                 if (rad <= 0) throw GeometryError("the radius must be larger than nothing");
                 std::vector<std::vector<Vec3>> lines;
                 for (auto& s : shapes(c, a.objects("a0")))
                   // Straight pieces of a polyline stay straight; bends get points as they need.
                   for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
                     const double l = geom::length(e.Current());
                     BRepAdaptor_Curve q(TopoDS::Edge(e.Current()));
                     int k = q.GetType() == GeomAbs_Line ? 1 : std::max(around(e.Current()), 2);
                     if (const double step = a.num("Step", 0); step > 0) k = std::max(k, int(std::ceil(l / step)));
                     auto p = mdl::divideCount(e.Current(), k);
                     if (closedCurve(e.Current())) p.push_back(p.front());
                     lines.push_back(p);
                   }
                 lines = splitWhereTheyMeet(std::move(lines), std::max(rad * 0.01, c.doc().state().absoluteTolerance));
                 addSubD(c, subd::pipes(lines, rad, a.on("Cap"), std::max(rad * 0.01, c.doc().state().absoluteTolerance)), "pipe");
               }},
              {Opt::toggle("Cap", true), Opt::number("Step", "0").as("Length of each face along the pipe, 0 as needed")}));

  // ---- faces
  add(r, lookFirst(change("ExtrudeSubD", "Push faces or open edges of a SubD or mesh out by a distance", {[&] {
                       auto s = facesIn("Faces or open edges to extrude");
                       s.acceptEdges = true;
                       return s;
                     }(), num("Distance", "10")},
                {Opt::list("Direction", {"Normal", "X", "Y", "Z"}, "Normal")}, [](const Host& h, const Answers& a) {
                  const double d = a.has("a1") ? a.number("a1") : 0;
                  const std::string way = a.opt("Direction");
                  const Net n(h.cage);
                  std::vector<Vec3> nrm(h.cage.v.size());
                  for (int f : h.faces) {
                    const auto& q = h.cage.f[S(f)];
                    Vec3 m;
                    for (size_t k = 1; k + 1 < q.size(); ++k) m += (h.cage.v[S(q[k])] - h.cage.v[S(q[0])]).cross(h.cage.v[S(q[k + 1])] - h.cage.v[S(q[0])]);
                    for (int k : q) nrm[S(k)] += m.length() > 0 ? m.normalized() : m;
                  }
                  const bool whole = h.faces.size() == h.cage.f.size();
                  const std::set<int> edges = h.faces.empty() || whole ? h.edges : std::set<int>{};
                  std::set<int> open;
                  for (int e : h.faces.empty() ? edges : std::set<int>{})
                    if (n.open(e)) {
                      open.insert(e);
                      // Out over the edge, in the plane of its face.
                      const int f = n.edgeFaces[S(e)][0];
                      Vec3 mid;
                      for (int k : h.cage.f[S(f)]) mid += h.cage.v[S(k)] / double(h.cage.f[S(f)].size());
                      const Vec3 p = h.cage.v[S(n.edges[S(e)][0])], q = h.cage.v[S(n.edges[S(e)][1])], t = (q - p).normalized();
                      Vec3 o = (p + q) * 0.5 - mid;
                      o = (o - t * o.dot(t)).normalized();
                      nrm[S(n.edges[S(e)][0])] += o, nrm[S(n.edges[S(e)][1])] += o;
                    }
                  if (h.faces.empty() && open.empty()) throw GeometryError("pick faces, or edges at an opening");
                  const Vec3 fixed = way == "X" ? a.cplane.xAxis : way == "Y" ? a.cplane.yAxis : a.cplane.normal();
                  return subd::extruded(h.cage, h.faces, open, [&](int k, const Vec3& p) { return p + (way == "Normal" ? (nrm[S(k)].length() > 0 ? nrm[S(k)].normalized() : Vec3{}) : fixed) * d; });
                })));
  CommandDef inset = change("Inset", "A smaller copy of faces inside them, joined to their sides", {facesIn("Faces to inset"), num("Distance", "5")}, {Opt::list("Faces", {"Together", "Each"}, "Together")}, [](const Host& h, const Answers& a) {
        const double d = a.has("a1") ? a.number("a1") : 0;
        if (h.faces.empty()) throw GeometryError("pick faces");
        if (h.faces.size() == h.cage.f.size() && a.opt("Faces") == "Together" && subd::closed(h.cage)) throw GeometryError("all faces of a closed object have no rim; use Faces=Each");
        return subd::inset(h.cage, h.faces, d, a.opt("Faces") == "Each");
      });
  // A flat face of a solid or a surface is inset too: a copy of its outline that far inside splits it, ready for PushPull.
  inset.inputs[0] = [] {
    InputSpec s = facesIn("Faces to inset");
    s.filter = [](const Object& o) { return partOrWhole(o) || o.kind() == GeomKind::PolySurface || o.kind() == GeomKind::Solid; };
    return s;
  }();
  inset.next = [first = inset.inputs[0], second = inset.inputs[1], options = std::vector<Opt>{Opt::list("Faces", {"Together", "Each"}, "Together")}](const Answers& a) -> std::optional<InputSpec> {
    InputSpec s;
    if (!a.has("a0")) s = first, s.key = "a0";
    else if (!a.has("a1")) s = second, s.key = "a1";
    else return std::nullopt;
    s.options = options;
    return s;
  };
  // The faces of solids among the picks, inset; `made` takes what each object becomes and the new faces inside.
  auto insetSolid = [](const Document& doc, const std::vector<ObjectId>& refs, double d) {
    std::map<ObjectId, std::pair<TopoDS_Shape, std::vector<TopoDS_Shape>>> made;
    for (auto ref : refs) {
      const ObjectId id = refObject(ref);
      const auto o = doc.get(id);
      if (!o || netted(*o)) continue;
      if (!isFaceRef(ref)) throw GeometryError("on a solid or a surface pick the flat faces to inset");
      if (!(d > 0)) throw GeometryError("the distance must be more than zero");
      auto& [shape, inner] = made[id];
      if (shape.IsNull()) shape = o->shape;
      const TopoDS_Face face = TopoDS::Face(shapeOfRef(doc, ref));
      if (BRepAdaptor_Surface(face).GetType() != GeomAbs_Plane) throw GeometryError("only flat faces of solids and surfaces can be inset");
      BRepOffsetAPI_MakeOffset off(BRepBuilderAPI_MakeFace(BRepAdaptor_Surface(face).Plane(), BRepTools::OuterWire(face), Standard_True).Face(), GeomAbs_Intersection);
      off.Perform(-d);
      if (!off.IsDone() || off.Shape().IsNull() || !TopExp_Explorer(off.Shape(), TopAbs_WIRE).More()) throw GeometryError("the face is too small for that distance");
      BRepFeat_SplitShape split(shape);
      for (TopExp_Explorer w(off.Shape(), TopAbs_WIRE); w.More(); w.Next()) {
        double area = 0;
        const BRepBuilderAPI_MakeFace inside(BRepAdaptor_Surface(face).Plane(), TopoDS::Wire(w.Current()), Standard_True);
        if (inside.IsDone()) area = std::abs(geom::area(inside.Face()));
        if (area < 1e-9 || area >= std::abs(geom::area(face))) throw GeometryError("the face is too small for that distance");
        split.Add(TopoDS::Wire(w.Current()), face);
        inner.push_back(inside.Face());
      }
      split.Build();
      if (!split.IsDone()) throw GeometryError("that face could not be inset");
      shape = split.Shape();
    }
    return made;
  };
  inset.run = [insetSolid, cages = inset.run](CommandContext& c) {
    const Answers a = c.a();
    const auto refs = a.objects("a0");
    const auto made = insetSolid(c.doc(), refs, a.has("a1") ? a.number("a1") : 0);
    if (made.empty()) return cages(c);
    for (auto ref : refs)
      if (const auto o = c.doc().get(refObject(ref)); o && netted(*o)) throw GeometryError("inset SubD and mesh faces by themselves, not along with solids");
    for (auto& [id, what] : made) {
      Object o = *c.doc().get(id);
      o.shape = what.first;
      o.names = nameFresh(o.shape, nextTag("inset"));
      c.doc().replace(id, o);
      c.created.push_back(id);
      // The faces inside are left picked, for PushPull or Delete next.
      TopTools_IndexedMapOfShape faces;
      TopExp::MapShapes(o.shape, TopAbs_FACE, faces);
      for (auto& in : what.second) {
        const Vec3 at = geom::centroid(in);
        const double size = geom::area(in);
        for (int i = 1; i <= faces.Extent(); ++i)
          if ((geom::centroid(faces(i)) - at).length() < 1e-6 && std::abs(geom::area(faces(i)) - size) < 1e-6 * size) c.parts.push_back(faceRef(id, i));
      }
    }
  };
  inset.preview = [insetSolid, cages = inset.preview](CommandContext& c, CommandPreview& out) {
    const Answers a = c.a();
    const auto made = insetSolid(c.doc(), a.objects("a0"), a.has("a1") ? a.number("a1") : 0);
    if (made.empty()) return cages(c, out);
    for (auto& [id, what] : made)
      for (auto& in : what.second) out.shapes.push_back(in);
  };
  add(r, lookFirst(std::move(inset)));
  add(r, change("DeleteFaces", "Take faces out of SubD objects and meshes", {facesIn("Faces to delete")}, {}, [](const Host& h, const Answers&) { return subd::withoutFaces(h.cage, h.faces); }));
  add(r, change("SubDivide", "Split every face, or the picked ones, into four", {facesIn("Faces, or whole objects")}, {}, [](const Host& h, const Answers&) {
        if (h.mesh && h.faces.size() == h.cage.f.size()) {   // a mesh keeps its form
          const Net n(h.cage);
          SubD s = subd::refined(h.cage);
          for (size_t i = 0; i < h.cage.v.size(); ++i) s.v[i] = h.cage.v[i];
          for (size_t e = 0; e < n.edges.size(); ++e) s.v[h.cage.v.size() + e] = (h.cage.v[S(n.edges[e][0])] + h.cage.v[S(n.edges[e][1])]) * 0.5;
          return s;
        }
        return subd::splitFaces(h.cage, h.faces);
      }));
  add(r, lookFirst(flow({"Bridge", {}, "Join two sets of faces, or two openings, by a tunnel", "SubD", Persona::Model, {[&] {
                 auto s = facesIn("Faces or open edges on one side");
                 s.acceptEdges = true;
                 return s;
               }(), [&] {
                 auto s = facesIn("Faces or open edges on the other side");
                 s.acceptEdges = true;
                 return s;
               }()}, [](CommandContext& c) {
                 const Answers a = c.a();
                 auto one = hosts(c.doc(), a.objects("a0")), two = hosts(c.doc(), a.objects("a1"));
                 if (one.size() != 1 || two.size() != 1) throw GeometryError("pick parts of one object for each side");
                 Host h = one[0];
                 const int off = int(h.cage.v.size()), foff = int(h.cage.f.size());
                 const bool same = one[0].id == two[0].id;
                 // Points on both rims are kept apart by number; two objects become one first.
                 auto rimOf = [&](const Host& q, bool& ring) {
                   if (!q.faces.empty() && q.faces.size() < q.cage.f.size()) {
                     const auto is = islands(q.cage, q.faces);
                     if (is.size() != 1) throw GeometryError("the faces of one side must hang together");
                     std::map<int, int> next;
                     const Net n(q.cage);
                     for (int f : q.faces)
                       for (size_t k = 0; k < q.cage.f[S(f)].size(); ++k) {
                         int inside = 0;
                         for (int g : n.edgeFaces[S(n.faceEdges[S(f)][k])]) inside += q.faces.count(g) ? 1 : 0;
                         if (inside == 1) next[q.cage.f[S(f)][k]] = q.cage.f[S(f)][(k + 1) % q.cage.f[S(f)].size()];
                       }
                     std::vector<int> l;
                     for (int v = next.begin()->first; l.size() < next.size();) {
                       l.push_back(v), v = next[v];
                       if (v == l.front()) break;
                     }
                     if (l.size() != next.size()) throw GeometryError("the faces of one side must have a single rim");
                     std::reverse(l.begin(), l.end());   // as the opening they leave is gone round
                     return l;
                   }
                   const Side side = sideOf(q.cage, q.edges);
                   ring = side.ring;
                   return side.points;
                 };
                 bool ringA = true, ringB = true;
                 auto A = rimOf(one[0], ringA), B = rimOf(two[0], ringB);
                 if (ringA != ringB) throw GeometryError("one side is a whole opening and the other only part of one; pick a row of edges on both, or the whole of both");
                 if (same && !ringA && std::any_of(A.begin(), A.end(), [&](int k) { return std::count(B.begin(), B.end(), k) > 0; }))
                   throw GeometryError("the two sides must not touch each other; Fill closes a corner");
                 std::set<int> gone;
                 if (one[0].faces.size() < one[0].cage.f.size()) gone = one[0].faces;
                 if (!same) {
                   if (one[0].mesh != two[0].mesh) throw GeometryError("both sides must be SubD, or both meshes");
                   h.joined = true;
                   h.cage.v.insert(h.cage.v.end(), two[0].cage.v.begin(), two[0].cage.v.end());
                   h.looks.insert(h.looks.end(), two[0].looks.begin(), two[0].looks.end());
                   for (auto f : two[0].cage.f) {
                     for (int& k : f) k += off;
                     h.cage.f.push_back(f);
                   }
                   for (auto& [k, v] : two[0].cage.crease) h.cage.crease[{k.first + off, k.second + off}] = v;
                   for (int k : two[0].cage.corner) h.cage.corner.insert(k + off);
                   for (int& k : B) k += off;
                   h.cage.mirror.reset(), h.cage.around.reset(), h.cage.turns = 0;
                 }
                 if (two[0].faces.size() < two[0].cage.f.size())
                   for (int f : two[0].faces) gone.insert(same ? f : f + foff);
                 std::vector<std::vector<int>> left;
                 for (size_t i = 0; i < h.cage.f.size(); ++i)
                   if (!gone.count(int(i))) left.push_back(h.cage.f[i]);
                 h.cage.f = left;
                 bool turned = false;
                 if (!ringA && !same) {
                   // Two objects may lie the other way up from one another: the shorter way across counts then.
                   double there = 0, back = 0;
                   for (size_t k = 0; k < std::min(A.size(), B.size()); ++k)
                     there += (h.cage.v[S(A[k])] - h.cage.v[S(B[B.size() - 1 - k])]).length(), back += (h.cage.v[S(A[k])] - h.cage.v[S(B[k])]).length();
                   if (back < there * (1 - 1e-9)) std::reverse(B.begin(), B.end()), turned = true;
                 }
                 const Net was(h.cage);
                 SubD s = subd::bridged(h.cage, A, B, whole(a, "Segments", 1), ringA, whole(a, "Seam", 0), a.num("Straightness", 0));
                 for (auto* l : {&A, &B})
                   for (size_t k = 0; k + (ringA ? 0 : 1) < l->size(); ++k) {
                     const auto e = subd::key((*l)[k], (*l)[(k + 1) % l->size()]);
                     if (a.on("Crease")) s.crease[e] = kSharp;
                     else if (!ringA) s.crease.erase(e);
                   }
                 if (!ringA && !a.on("Crease"))   // what was a corner of a side is in the middle of one now
                   for (auto* l : {&A, &B})
                     for (int k : *l)
                       if (was.vertexFaces[S(k)].size() == 1) s.corner.erase(k);
                 if (a.opt("Join") == "No") {   // the tunnel on its own; what it joins stays as it was
                   SubD t = s;
                   t.f.assign(s.f.begin() + std::ptrdiff_t(left.size()), s.f.end());
                   t.mirror.reset(), t.around.reset(), t.turns = 0;
                   t = subd::compact(std::move(t));
                   Object q = *c.doc().get(one[0].id);
                   if (h.mesh) q.shape = mesh::toShape(subd::cageMesh(t));
                   else subd::reshape(q, t);
                   q.id = kNoObject;
                   c.created.push_back(c.doc().add(q));
                   return;
                 }
                 if (turned) s = subd::repaired(s, 0);
                 put(c, h, subd::compact(std::move(s)));
                 if (!same) c.doc().remove(two[0].id);
               }},
              {n("Segments", 1), Opt::toggle("Crease", false).as("Sharp where the tunnel begins"), Opt::number("Seam", "0", false), Opt::toggle("Join", true, false),
               Opt::number("Straightness", "0").as("Straightness, 0 to 1 (seen with two segments or more)")})));
  add(r, change("Fill", "Close openings of SubD objects and meshes with a face", {edgesIn("Edges of the openings, or whole objects")}, {}, [](const Host& h, const Answers&) {
        SubD s = h.cage;
        const auto rs = rims(s, h.edges);
        if (rs.empty()) throw GeometryError("there is no opening there");
        for (auto& l : rs) s = subd::filled(s, l);
        return s;
      }));

  // ---- edges
  auto creases = [](bool on) {
    return [on](const Host& h, const Answers& a) {
      if (h.mesh) throw GeometryError("creases are for SubD objects; Unweld makes a mesh look sharp");
      SubD s = h.cage;
      const Net n(s);
      const double percent = on ? std::clamp(a.num("Sharpness", 100), 0.0, 100.0) : 0;
      for (int e : h.edges) {
        const subd::Key k{n.edges[S(e)][0], n.edges[S(e)][1]};
        if (percent >= 100) s.crease[k] = kSharp;
        else if (percent > 0) s.crease[k] = percent / 100 * kSoftest;
        else s.crease.erase(k);
        if (percent < 100)
          for (int v : {k.first, k.second}) s.corner.erase(v);
        else if (n.open(e) && a.on("Corners"))   // the ends of an open side become corners
          for (int v : {k.first, k.second})
            if (n.vertexFaces[S(v)].size() == 1) s.corner.insert(v);
      }
      return s;
    };
  };
  // On a mesh a crease is an edge that is not welded, so the faces either side are shaded apart.
  auto creaseBoth = [](CommandDef d, bool on) {
    d.run = [on, subd = d.run](CommandContext& c) {
      const bool softly = on && c.a().num("Sharpness", 100) < 100;
      std::map<ObjectId, std::vector<int>> meshes;
      std::vector<ObjectId> others;
      for (auto ref : c.a().objects("a0")) {
        const auto o = c.doc().get(refObject(ref));
        if (!o || o->subd || !mesh::of(o->shape)) {
          others.push_back(ref);
          continue;
        }
        auto& edges = meshes[refObject(ref)];
        if (isEdgeRef(ref)) {
          edges.push_back(refEdge(ref) - 1);
        } else {
          if (isSubRef(ref)) throw GeometryError("pick edges of the mesh, or the whole mesh");
          for (std::size_t e = 0; e < mesh::topologyOf(o->shape)->edges.size(); ++e) edges.push_back(int(e));
        }
      }
      if (!meshes.empty() && !others.empty()) throw GeometryError("pick edges of SubD objects or of meshes, not both at once");
      if (softly && !meshes.empty()) throw GeometryError("an edge of a mesh is sharp or smooth; soft creases are for SubD objects");
      for (auto& [id, edges] : meshes) {
        const auto m = mesh::of(c.doc().get(id)->shape);
        replaceMesh(c, id, on ? mesh::unweldEdges(*m, edges) : mesh::weldEdges(*m, edges));
        c.created.push_back(id);
      }
      if (!others.empty()) subd(c);
    };
    d.preview = [subd = d.preview](CommandContext& c, CommandPreview& out) {
      for (auto ref : c.a().objects("a0"))
        if (const auto o = c.doc().get(refObject(ref)); o && !o->subd && mesh::of(o->shape)) return;   // nothing to draw: only the shading changes
      subd(c, out);
    };
    return d;
  };
  {
    CommandDef sharp = change("Crease", "Make edges of a SubD or a mesh sharp", {edgesIn("Edges to make sharp")}, {Opt::toggle("Corners", true).as("Open corners too"), Opt::number("Sharpness", "100", false).as("Per cent: 100 is a full crease, less is softer")}, creases(true));
    CommandDef smooth = change("RemoveCrease", "Make sharp edges of a SubD or a mesh smooth again", {edgesIn("Edges to make smooth")}, {}, creases(false));
    add(r, creaseBoth(std::move(sharp), true));
    add(r, creaseBoth(std::move(smooth), false));
  }
  add(r, change("SubDCrease", "Turn smooth edges of a SubD sharp and sharp ones smooth", {edgesIn("Edges")}, {}, [](const Host& h, const Answers&) {
        if (h.mesh) throw GeometryError("creases are for SubD objects");
        SubD s = h.cage;
        const Net n(s);
        for (int e : h.edges)
          if (const subd::Key k{n.edges[S(e)][0], n.edges[S(e)][1]}; !s.crease.erase(k)) s.crease[k] = kSharp;
        return s;
      }));
  CommandDef bevel = change("Bevel", "Cut edges off by a strip of faces", {edgesIn("Edges to bevel"), num("Distance", "5")}, {n("Segments", 1)}, [](const Host& h, const Answers& a) {
        const double d = a.has("a1") ? a.number("a1") : 0;
        return d > 0 ? subd::beveled(h.cage, h.edges, d, whole(a, "Segments", 1), false) : h.cage;
      });
  bevel.run = [run = bevel.run](CommandContext& c) {
    const Answers a = c.a();
    const double d = a.has("a1") ? a.number("a1") : 0;
    bool cut = false;
    for (auto& h : hosts(c.doc(), a.objects("a0")))
      if (d > 0) subd::beveled(h.cage, h.edges, d, whole(a, "Segments", 1), false, &cut);
    run(c);
    if (cut) c.print("The distance was cut down where the edges beside are short");
  };
  add(r, lookFirst(std::move(bevel)));
  add(r, lookFirst(change("SubDExpandEdges", "New edges on both sides of the picked ones", {edgesIn("Edges"), num("Distance", "5")}, {}, [](const Host& h, const Answers& a) {
        const double d = a.has("a1") ? a.number("a1") : 0;
        return d > 0 ? subd::beveled(h.cage, h.edges, d, 2, true) : h.cage;
      })));
  CommandDef insert = change("InsertEdge", "Put rows of edges into a SubD or mesh", {edgesIn("Edges beside which they go, or which they cross"), num("Place, 0 to 1 along the faces", "0.5")},
                {Opt::list("Way", {"Loop", "Ring"}, "Ring").as("Along the edge, or across it"), Opt::toggle("BothSides", false),
                 Opt::number("Distance", "0").as("Distance, 0 to go by the place")},
                [](const Host& h, const Answers& a) {
                  if (h.order.empty()) throw GeometryError("pick an edge");
                  // One row for each edge picked. Edges are found again by their ends: numbers change as rows go in.
                  const Net first(h.cage);
                  SubD s = h.cage;
                  for (std::size_t i = 0; i < h.order.size(); ++i) {
                    int edge = h.order[i];
                    if (i) edge = Net(s).edge(first.edges[S(h.order[i])][0], first.edges[S(h.order[i])][1]);
                    if (edge < 0) continue;   // a row put in before went across this one
                    s = subd::withLoop(s, edge, a.has("a1") ? a.number("a1") : 0.5, a.opt("Way") == "Ring", a.on("BothSides"), a.num("Distance", 0));
                  }
                  return s;
                });
  insert.run = [run = insert.run](CommandContext& c) {
    // A loop ends at a face without four sides, which is left with a point more on its side: say so.
    auto many = [](const SubD& s) { return std::count_if(s.f.begin(), s.f.end(), [](const auto& f) { return f.size() > 4; }); };
    const Answers a = c.a();
    bool short_ = false;
    for (auto& h : hosts(c.doc(), a.objects("a0")))
      if (!h.order.empty())
        short_ = short_ || many(subd::withLoop(h.cage, h.order[0], a.has("a1") ? a.number("a1") : 0.5, a.opt("Way") == "Ring", a.on("BothSides"), a.num("Distance", 0))) > many(h.cage);
    run(c);
    if (short_) c.print("The new row stops at a face that does not have four sides");
  };
  add(r, std::move(insert));
  add(r, lookFirst(change("Slide", "Slide edges over the faces beside them", {edgesIn("Edges to slide"), num("How far, -1 to 1 towards the next edges", "0.25")},
                {Opt::number("Distance", "0").as("Or a distance (0: by the share above)")},
                [](const Host& h, const Answers& a) { return subd::slid(h.cage, h.edges, a.has("a1") ? a.number("a1") : 0, std::max(0.0, a.num("Distance", 0))); })));
  add(r, change("SubDSpinEdge", {"Turn an edge between two faces on by one corner"}, {edgesIn("Edges to turn")}, {}, [](const Host& h, const Answers&) {
        SubD s = h.cage;
        // By their ends: numbers change as edges turn.
        const Net n(s);
        for (int e : h.order)
          if (const int k = Net(s).edge(n.edges[S(e)][0], n.edges[S(e)][1]); k >= 0) s = subd::spun(s, k);
        return s;
      }));
  add(r, lookFirst(flow({"Stitch", {}, "Join two rows of open edges, meeting half way", "SubD", Persona::Model, {edgesIn("Edges of one side"), edgesIn("Edges of the other side")}, [](CommandContext& c) {
                 const Answers a = c.a();
                 auto one = hosts(c.doc(), a.objects("a0")), two = hosts(c.doc(), a.objects("a1"));
                 if (one.size() != 1 || two.size() != 1) throw GeometryError("pick edges of one object for each side");
                 // Each side as a row of points in order.
                 auto chain = [](const Host& h) {
                   const Net n(h.cage);
                   std::map<int, std::vector<int>> at;
                   for (int e : h.edges)
                     for (int v : n.edges[S(e)]) at[v].push_back(e);
                   int from = at.begin()->first;
                   for (auto& [v, l] : at)
                     if (l.size() == 1) from = v;
                   std::vector<int> r{from};
                   std::set<int> used;
                   for (int v = from;;) {
                     int e = -1;
                     for (int q : at[v])
                       if (!used.count(q)) e = q;
                     if (e < 0) break;
                     used.insert(e), v = n.edges[S(e)][0] == v ? n.edges[S(e)][1] : n.edges[S(e)][0];
                     if (v == from) break;
                     r.push_back(v);
                   }
                   if (used.size() != h.edges.size()) throw GeometryError("the edges of one side must follow one another");
                   return std::pair{r, at.begin()->second.size() == 2 && r.size() == h.edges.size()};
                 };
                 Host h = one[0];
                 auto [x, rx] = chain(one[0]);
                 auto [y, ry] = chain(two[0]);
                 if (x.size() != y.size() || rx != ry) throw GeometryError("both sides need the same number of edges");
                 if (one[0].id != two[0].id) {
                   const int off = int(h.cage.v.size());
                   if (h.mesh != two[0].mesh) throw GeometryError("both sides must be SubD, or both meshes");
                   h.joined = true;
                   h.cage.v.insert(h.cage.v.end(), two[0].cage.v.begin(), two[0].cage.v.end());
                   h.looks.insert(h.looks.end(), two[0].looks.begin(), two[0].looks.end());
                   for (auto f : two[0].cage.f) {
                     for (int& k : f) k += off;
                     h.cage.f.push_back(f);
                   }
                   for (auto& [k, v] : two[0].cage.crease) h.cage.crease[{k.first + off, k.second + off}] = v;
                   for (int k : two[0].cage.corner) h.cage.corner.insert(k + off);
                   for (int& k : y) k += off;
                   h.cage.mirror.reset(), h.cage.around.reset(), h.cage.turns = 0;
                 }
                 double best = 1e300;
                 std::vector<int> to;
                 const int m = int(x.size());
                 for (int way = 0; way < 2; ++way)
                   for (int k = 0; k < (rx ? m : 1); ++k) {
                     std::vector<int> q;
                     for (int i = 0; i < m; ++i) q.push_back(y[S(rx ? (((way ? k - i : k + i) % m) + m) % m : way ? m - 1 - i : i)]);
                     double d = 0;
                     for (int i = 0; i < m; ++i) d += (h.cage.v[S(q[S(i)])] - h.cage.v[S(x[S(i)])]).length();
                     if (d < best) best = d, to = q;
                   }
                 // Stitching meets half way; with one side staying, the other is brought onto it first.
                 const std::string keep = a.opt("Stays");
                 for (int i = 0; i < m && keep != "Neither"; ++i) {
                   if (keep == "First") h.cage.v[S(to[S(i)])] = h.cage.v[S(x[S(i)])];
                   else h.cage.v[S(x[S(i)])] = h.cage.v[S(to[S(i)])];
                 }
                 SubD s = subd::repaired(subd::stitched(h.cage, x, to), 0);
                 put(c, h, s);
                 if (one[0].id != two[0].id) c.doc().remove(two[0].id);
               }},
              {Opt::list("Stays", {"Neither", "First", "Second"}, "Neither").as("Which side stays where it is")})));
  add(r, {"InsertPoint", {}, "New points and edges where you click on a SubD or mesh", "SubD", Persona::Model, {obj1("SubD or mesh", netted), [] {
                                                                                                                 InputSpec s = pts("Places on edges, one after another; Enter when done", 1);
                                                                                                                 s.onObject = 0;
                                                                                                                 return s;
                                                                                                               }()},
          [](CommandContext& c) {
            for (auto& h : hosts(c.doc(), {c.object(0)})) put(c, h, subd::withPath(h.cage, c.points(1)));
          }});

  // ---- the whole
  {
    CommandDef d = change("OffsetSubD", "A second skin at a distance; closed at the rims when solid", {objs("SubD objects", isSubD), num("Distance", "5")},
                          {Opt::toggle("Solid", true), Opt::toggle("BothSides", false), Opt::toggle("DeleteInput", false),
                           Opt::toggle("FlipAll", false)}, [](const Host& h, const Answers& a) {
      const double d = (a.has("a1") ? a.number("a1") : 0) * (a.on("FlipAll") ? -1 : 1);
      if (std::abs(d) < 1e-9) return h.cage;
      return subd::offset(h.cage, d, a.on("Solid"));
    });
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      const double d = a.number("a1") * (a.on("FlipAll") ? -1 : 1);
      if (std::abs(d) < 1e-9) throw GeometryError("the distance must not be zero");
      const bool solid = a.on("Solid"), both = a.on("BothSides"), drop = a.on("DeleteInput");
      for (auto& h : hosts(c.doc(), a.objects("a0"))) {
        if (both && !solid) {   // a skin each side
          addLikeSubD(c, h.id, subd::offset(h.cage, d, false));
          addLikeSubD(c, h.id, subd::offset(h.cage, -d, false));
          if (drop) c.doc().remove(h.id);
          continue;
        }
        // Both ways round a solid: the skin starts a distance behind and is twice as thick.
        SubD s = both ? subd::offset(subd::offset(h.cage, -d, false), 2 * d, true) : subd::offset(h.cage, d, solid);
        if (solid) put(c, h, std::move(s));
        else {
          addLikeSubD(c, h.id, std::move(s));   // the one it was made from stays
          if (drop) c.doc().remove(h.id);
        }
      }
    };
    add(r, lookFirst(std::move(d)));
  }
  {
    CommandDef d{"Reflect", {}, "Make a SubD the same on both sides of a plane", "SubD", Persona::Model, {objs("SubD objects", isSubD), pt("Point on the plane"), pt("Second point on the plane"), pt("Side to keep")}, nullptr};
    d = flow(std::move(d), {Opt::toggle("KeepAlike", true).as("Changes on one side go to the other too")});
    auto make = [](const SubD& s, const Answers& a) {
      Plane p;
      const Vec3 up = a.cplane.normal();
      p.origin = a.point("a1");
      Vec3 x = (a.has("a2") ? a.point("a2") : p.origin + a.cplane.yAxis) - p.origin;
      x = x - up * x.dot(up);
      if (x.length() < 1e-9) throw GeometryError("the two points must differ");
      p.xAxis = x.normalized(), p.yAxis = up;
      BBox b;
      for (auto& v : s.v) b.add(v);
      const Vec3 side = a.has("a3") ? a.point("a3") : b.center();
      if ((side - p.origin).dot(p.normal()) < 0) p.xAxis = p.xAxis * -1.0;
      return subd::reflected(s, p, a.on("KeepAlike"));
    };
    d.run = [make](CommandContext& c) {
      const Answers a = c.a();
      for (auto& h : hosts(c.doc(), a.objects("a0"))) {
        Object q = *c.doc().get(h.id);
        subd::reshape(q, make(h.cage, a));
        c.doc().replace(h.id, q), c.created.push_back(h.id);
      }
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      const Answers a = c.a();
      if (!a.has("a1")) return;
      for (auto& h : hosts(c.doc(), a.objects("a0"))) show(out, make(h.cage, a), false);
    };
    add(r, std::move(d));
  }
  {
    CommandDef d{"Radiate", {}, "Make a SubD the same all the way round: one slice of it, repeated", "SubD", Persona::Model, {objs("SubD objects", isSubD), pt("Centre"), pt("Where the slice starts"), num("How many times", "4")}, nullptr};
    d = flow(std::move(d), {Opt::toggle("KeepAlike", true).as("Changes to one part go to the others too")});
    auto make = [](const SubD& s, const Answers& a) {
      Plane p;
      const Vec3 up = a.cplane.normal();
      p.origin = a.point("a1");
      Vec3 x = (a.has("a2") ? a.point("a2") : p.origin + a.cplane.xAxis) - p.origin;
      x = x - up * x.dot(up);
      if (x.length() < 1e-9) throw GeometryError("the two points must differ");
      p.xAxis = x.normalized(), p.yAxis = up.cross(p.xAxis);
      return subd::radiated(s, p, int(std::lround(a.has("a3") ? a.number("a3") : 4)), a.on("KeepAlike"));
    };
    d.run = [make](CommandContext& c) {
      const Answers a = c.a();
      for (auto& h : hosts(c.doc(), a.objects("a0"))) {
        Object q = *c.doc().get(h.id);
        subd::reshape(q, make(h.cage, a));
        c.doc().replace(h.id, q), c.created.push_back(h.id);
      }
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      const Answers a = c.a();
      if (!a.has("a1")) return;
      for (auto& h : hosts(c.doc(), a.objects("a0"))) show(out, make(h.cage, a), false);
    };
    add(r, std::move(d));
  }
  add(r, {"RadiateFind", {}, "Find how a SubD goes round by two of its faces, and keep it the same all the way round", "SubD", Persona::Model, {facesIn("A face, and the next one of its kind round the axis")}, [](CommandContext& c) {
            const auto hs = hosts(c.doc(), c.objects(0));
            if (hs.size() != 1 || hs[0].mesh || hs[0].faces.size() != 2) throw GeometryError("pick two faces of one SubD");
            Object o = *c.doc().get(hs[0].id);
            const SubD s = subd::foundAround(hs[0].cage, *hs[0].faces.begin(), *hs[0].faces.rbegin());
            subd::reshape(o, s);
            c.doc().replace(o.id, o), c.created.push_back(o.id);
            c.resultMessage = "The same " + std::to_string(s.turns) + " times round. RemoveSymmetry lets the parts differ again.";
          }});
  auto plain = [](std::function<bool(SubD&, std::string&)> f) {
    return [f](CommandContext& c) {
      int n = 0;
      std::string text;
      for (auto id : c.objects(0)) {
        Object o = *c.doc().get(refObject(id));
        SubD s = o.subd->cage;
        std::string did;
        if (!f(s, did)) continue;
        if (!did.empty()) text = did;
        subd::reshape(o, s);
        c.doc().replace(o.id, o), c.created.push_back(o.id), ++n;
      }
      c.resultMessage = !text.empty() ? text : count(size_t(n), "object") + " changed";
    };
  };
  add(r, {"RemoveSymmetry", {}, "Let the sides of a SubD made alike by Reflect or Radiate differ again", "SubD", Persona::Model, {objs("SubD objects", isSubD)}, plain([](SubD& s, std::string&) {
            const bool any = s.mirror || s.around;
            s.mirror.reset(), s.around.reset(), s.turns = 0;
            return any;
          })});
  add(r, {"RepairSubD", {}, "Join stray points, drop bad faces and turn faces the same way", "SubD", Persona::Model, {objs("SubD objects", isSubD)}, plain([](SubD& s, std::string& did) {
            s = subd::repaired(s, 1e-4, &did);
            if (did.empty()) did = "Nothing to repair";
            return true;
          })});
  add(r, {"SubDDisplayToggle", {}, "Show SubD objects smooth, or as their cage of flat faces", "SubD", Persona::Model, {objs("SubD objects, or Enter for all", isSubD, 0)}, [](CommandContext& c) {
            std::vector<ObjectId> ids = c.objects(0);
            if (ids.empty())
              for (auto id : c.doc().objectIds())
                if (c.doc().get(id)->subd && c.doc().isSelectable(*c.doc().get(id))) ids.push_back(id);
            if (ids.empty()) throw GeometryError("there are no SubD objects");
            const bool flat = !c.doc().get(refObject(ids[0]))->subd->cage.flat;
            for (auto id : ids) {
              Object o = *c.doc().get(refObject(id));
              SubD s = o.subd->cage;
              s.flat = flat;
              subd::reshape(o, s);
              c.doc().replace(o.id, o);
            }
          }});
  auto sel = [&](const char* name, const char* help, std::function<bool(const Object&)> f) {
    add(r, {name, {}, help, "Select", Persona::All, {}, [f](CommandContext& c) {
              std::vector<ObjectId> ids(c.doc().selection().begin(), c.doc().selection().end());
              int n = 0;
              for (auto id : c.doc().objectIds())
                if (auto o = c.doc().get(id); f(*o) && c.doc().isSelectable(*o)) ids.push_back(id), ++n;
              c.doc().selectOnly(ids);
              c.resultMessage = count(size_t(n), "object") + " added to the selection";
            }});
  };
  // Rows of edges and faces, given back as picked parts.
  auto partsOf = [&](const std::string& name, const std::string& help, std::vector<InputSpec> in, std::vector<Opt> options, std::function<void(const Host&, const Answers&, std::set<int>& faces, std::set<int>& edges)> f) {
    CommandDef d = flow({name, {}, help, "Select", Persona::Model, std::move(in), nullptr}, std::move(options));
    d.modifiesDocument = false;
    d.run = [f](CommandContext& c) {
      const Answers a = c.a();
      size_t count = 0;
      for (auto& h : hosts(c.doc(), a.objects("a0"))) {
        std::set<int> faces, edges;
        f(h, a, faces, edges);
        count += faces.size() + edges.size();
        const auto o = c.doc().get(h.id);
        if (h.mesh) {
          for (int k : faces) c.parts.push_back(faceRef(h.id, k + 1));
          const auto t = mesh::topologyOf(o->shape);
          const Net n(h.cage);
          for (size_t k = 0; k < t->edges.size(); ++k)
            if (edges.count(n.edge(t->edges[k].a, t->edges[k].b))) c.parts.push_back(edgeRef(h.id, int(k) + 1));
        } else {
          for (size_t k = 0; k < o->subd->faceOf.size(); ++k)
            if (faces.count(o->subd->faceOf[k])) c.parts.push_back(faceRef(h.id, int(k) + 1));
          for (size_t k = 0; k < o->subd->edgeOf.size(); ++k)
            if (edges.count(o->subd->edgeOf[k])) c.parts.push_back(edgeRef(h.id, int(k) + 1));
        }
      }
      if (!count) throw GeometryError("there is nothing like that here");
      c.resultMessage = std::to_string(count) + (count == 1 ? " part picked" : " parts picked");
    };
    add(r, std::move(d));
  };
  partsOf("SelEdgeLoop", "Pick the edges that go on from an edge, end to end", {edgesIn("Edges")}, {}, [](const Host& h, const Answers&, auto&, auto& edges) {
    const Net n(h.cage);
    for (int e : h.edges)
      for (int k : subd::edgeLoop(h.cage, n, e)) edges.insert(k);
  });
  partsOf("SelEdgeRing", "Pick the edges that lie beside an edge, face after face", {edgesIn("Edges")}, {}, [](const Host& h, const Answers&, auto&, auto& edges) {
    const Net n(h.cage);
    for (int e : h.edges)
      for (int k : subd::edgeRing(h.cage, n, e)) edges.insert(k);
  });
  partsOf("SelFaceLoop", "Pick the row of faces that an edge crosses", {edgesIn("Edges")}, {}, [](const Host& h, const Answers&, auto& faces, auto&) {
    const Net n(h.cage);
    for (int e : h.edges)
      for (int k : subd::faceLoop(h.cage, n, e)) faces.insert(k);
  });
  partsOf("SelFacesToBoundary", "Pick the faces on one side of a row of edges", {edgesIn("Edges that go round the faces")}, {Opt::toggle("OtherSide", false)}, [](const Host& h, const Answers& a, auto& faces, auto&) {
    const Net n(h.cage);
    if (h.order.empty()) return;
    // From a face beside the first edge, without going over the edges.
    auto from = [&](int f) {
      std::set<int> in{f};
      std::vector<int> todo{f};
      while (!todo.empty()) {
        const int q = todo.back();
        todo.pop_back();
        for (int e : n.faceEdges[S(q)])
          if (!h.edges.count(e))
            for (int g : n.edgeFaces[S(e)])
              if (in.insert(g).second) todo.push_back(g);
      }
      return in;
    };
    const auto& f = n.edgeFaces[S(h.order[0])];
    const auto one = from(f[0]), two = f.size() > 1 ? from(f[1]) : std::set<int>{};
    const bool small = two.empty() || one.size() <= two.size();
    const auto& way = small != a.on("OtherSide") ? one : two;
    faces.insert(way.begin(), way.end());
  });
  partsOf("SelSubDEdges", "Pick the sharp, smooth or open edges of SubD objects", {objs("SubD objects", isSubD)}, {Opt::list("Which", {"Sharp", "Smooth", "Open"}, "Sharp")}, [](const Host& h, const Answers& a, auto&, auto& edges) {
    const Net n(h.cage);
    for (size_t e = 0; e < n.edges.size(); ++e) {
      const bool open = n.open(int(e)), sharp = h.cage.crease.count({n.edges[e][0], n.edges[e][1]}) > 0;
      const std::string w = a.opt("Which");
      if (w == "Open" ? open : w == "Sharp" ? sharp && !open : !sharp && !open) edges.insert(int(e));
    }
  });

  sel("SelSubD", "Select all SubD objects", isSubD);
  sel("SelOpenSubD", "Select SubD objects with openings", [](const Object& o) { return o.subd && !subd::closed(o.subd->cage); });
  sel("SelClosedSubD", "Select SubD objects without openings", [](const Object& o) { return o.subd && subd::closed(o.subd->cage); });

  // ---- curves that lie on SubD edges
  // An even cubic curve is what the edge of a SubD is: one point for each edge.
  auto friendly = [](const Object& o) {
    if (o.kind() != GeomKind::Curve) return false;
    int edges = 0;
    bool even = true;
    for (TopExp_Explorer e(o.shape, TopAbs_EDGE); e.More(); e.Next(), ++edges) {
      double a, b;
      TopLoc_Location l;
      const auto q = Handle(Geom_BSplineCurve)::DownCast(BRep_Tool::Curve(TopoDS::Edge(e.Current()), l, a, b));
      if (q.IsNull() || q->Degree() != 3 || q->IsRational()) return false;
      const double step = (q->LastParameter() - q->FirstParameter()) / (q->NbKnots() - 1);
      for (int k = 2; k <= q->NbKnots(); ++k) even &= std::abs(q->Knot(k) - q->Knot(k - 1) - step) < 1e-6 * step;
      for (int k = 2; k < q->NbKnots(); ++k) even &= q->Multiplicity(k) == 1;
    }
    return edges == 1 && even;
  };
  add(r, flow({"MakeSubDFriendly", {}, "Rebuild curves as SubD edges run, for lofts and sweeps that fit exactly", "SubD", Persona::Model, {objs("Curves", isCurve)}, [](CommandContext& c) {
                 const Answers a = c.a();
                 for (auto ref : a.objects("a0")) {
                   Object o = *c.doc().get(refObject(ref));
                   const bool ring = closedCurve(o.shape);
                   int k = whole(a, "Points", 0);
                   if (!k) k = std::max(around(o.shape), 3);
                   auto p = rowOf(o.shape, k);
                   // The points of the cage along this edge, then the curve they make.
                   SubD s;
                   const int m = int(p.size());
                   const Vec3 lift{0, 0, geom::boundingBox(o.shape).diagonal()};
                   for (int j = 0; j < 2; ++j)
                     for (auto& q : p) s.v.push_back(q + lift * j);
                   for (int i = 0; i < (ring ? m : m - 1); ++i) s.f.push_back({i, (i + 1) % m, m + (i + 1) % m, m + i});
                   if (!ring) s.corner = {0, m - 1, m, 2 * m - 1};
                   s = subd::through(s, s.v);
                   // Control points of the uniform cubic: the cage's own, with ends clamped.
                   const int spans = ring ? m : m - 1;
                   // Even knots with the ends drawn in: an open uniform spline, clamped by knot insertion. (Written out,
                   // because cutting a periodic curve open can fail inside OpenCASCADE 8.)
                   std::vector<Vec3> cp;
                   if (ring) {
                     for (int i = 0; i < m + 3; ++i) cp.push_back(s.v[S((i + m - 1) % m)]);
                   } else {
                     cp.push_back(s.v[0] * 2 - s.v[1]);
                     cp.insert(cp.end(), s.v.begin(), s.v.begin() + m);
                     cp.push_back(s.v[S(m - 1)] * 2 - s.v[S(m - 2)]);
                   }
                   TColgp_Array1OfPnt poles(1, spans + 3);
                   auto Q = [&](int i) { return cp[S(i)]; };
                   // First and last pieces as Bezier ends; inner control points stay.
                   std::vector<Vec3> b;
                   const auto n1 = spans + 3;
                   b.resize(S(n1));
                   for (int i = 0; i < n1; ++i) b[S(i)] = Q(i);
                   b[0] = (Q(0) + Q(1) * 4 + Q(2)) / 6;
                   b[S(n1 - 1)] = (Q(n1 - 1) + Q(n1 - 2) * 4 + Q(n1 - 3)) / 6;
                   b[1] = (Q(1) * 2 + Q(2)) / 3, b[S(n1 - 2)] = (Q(n1 - 2) * 2 + Q(n1 - 3)) / 3;
                   if (spans == 1) b[1] = (Q(1) * 2 + Q(2)) / 3, b[2] = (Q(1) + Q(2) * 2) / 3;
                   for (int i = 0; i < n1; ++i) poles.SetValue(i + 1, occ::P(b[S(i)]));
                   TColStd_Array1OfReal kn(1, spans + 1);
                   TColStd_Array1OfInteger mu(1, spans + 1);
                   for (int i = 0; i <= spans; ++i) kn.SetValue(i + 1, i), mu.SetValue(i + 1, i == 0 || i == spans ? 4 : 1);
                   Handle(Geom_BSplineCurve) q = new Geom_BSplineCurve(poles, kn, mu, 3);
                   NamedShape out;
                   out.shape = BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(q).Edge()).Wire();
                   o.shape = out.shape, o.names = nameFresh(o.shape, nextTag("curve")), o.history.reset();
                   if (a.on("DeleteInput")) c.doc().replace(o.id, o), c.created.push_back(o.id);
                   else o.id = kNoObject, c.created.push_back(c.doc().add(o));
                 }
               }},
              {Opt::number("Points", "0").as("Pieces, 0 as needed"), Opt::toggle("DeleteInput", true)}));
  sel("SelSubDFriendlyCrv", "Select curves that run as SubD edges do", friendly);
  add(r, {"SubDUnfriend", {}, "Give curves the plain knots of their length again", "SubD", Persona::Model, {objs("Curves", isCurve)}, [friendly](CommandContext& c) {
            int n = 0;
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(refObject(id));
              if (!friendly(o)) continue;
              // The same form with knots by length instead of even ones.
              const int k = std::max(around(o.shape) * 2, 4);
              auto p = mdl::divideCount(o.shape, k);
              const bool ring = closedCurve(o.shape);
              if (ring && int(p.size()) > k) p.pop_back();
              Handle(TColgp_HArray1OfPnt) h = new TColgp_HArray1OfPnt(1, int(p.size()));
              for (size_t i = 0; i < p.size(); ++i) h->SetValue(int(i) + 1, occ::P(p[i]));
              GeomAPI_Interpolate in(h, ring, 1e-7);
              in.Perform();
              if (!in.IsDone()) continue;
              o.shape = BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(in.Curve()).Edge()).Wire(), o.names = nameFresh(o.shape, nextTag("curve")), o.history.reset();
              c.doc().replace(o.id, o), c.created.push_back(o.id), ++n;
            }
            c.resultMessage = count(size_t(n), "curve") + " changed";
          }});
  add(r, {"DivideAlongCreases", {}, "Split surfaces where they fold", "Surfaces", Persona::Model, {objs("Surfaces", hasFaces)}, [](CommandContext& c) {
            int n = 0;
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(refObject(id));
              const int more = splitAtFolds(o.shape.edit());
              if (!more) continue;
              n += more;
              o.names = nameFresh(o.shape, nextTag("divide")), o.subd.reset();
              c.doc().replace(o.id, o), c.created.push_back(o.id);
            }
            c.resultMessage = n ? count(size_t(n), "face") + " more" : "No surface has a fold inside it";
          }});
}

}  // namespace ak
