// Selection commands (SelCrv, SelSrf, SelLayer, SelDup, SelBoundary ...). Like Rhino,
// each adds what it finds to the current selection and says how many it added.
#include <gp_Pln.hxx>
#include <Bnd_Box.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepBndLib.hxx>
#include <akriti/commands.hpp>
#include <akriti/mesh.hpp>
#include <akriti/nurbs.hpp>
#include <akriti/subd.hpp>

#include "command_helpers.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepLib_FindSurface.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRepTools.hxx>
#include <TopoDS_Wire.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Failure.hxx>
#include <Geom_Plane.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <regex>
#include <set>

namespace ak {

using namespace cmdutil;

namespace {

using Pred = std::function<bool(const Document&, const Object&)>;

int edgeCount(const TopoDS_Shape& s) {
  int n = 0;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) ++n;
  return n;
}

bool allEdgesLines(const TopoDS_Shape& s) {
  bool any = false;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
    any = true;
    if (BRepAdaptor_Curve(TopoDS::Edge(e.Current())).GetType() != GeomAbs_Line) return false;
  }
  return any;
}

bool isPlanar(const TopoDS_Shape& s) {
  BRepLib_FindSurface fs(s, 1e-6, true);
  return fs.Found();
}

// Edges that belong to only one face (seams count as shared).
int nakedEdges(const TopoDS_Shape& s) {
  TopTools_IndexedDataMapOfShapeListOfShape m;
  TopExp::MapShapesAndAncestors(s, TopAbs_EDGE, TopAbs_FACE, m);
  int n = 0;
  for (int i = 1; i <= m.Extent(); ++i) {
    const TopoDS_Edge& e = TopoDS::Edge(m.FindKey(i));
    if (BRep_Tool::Degenerated(e)) continue;
    const auto& faces = m.FindFromIndex(i);
    if (faces.Extent() == 1 && !BRep_Tool::IsClosed(e, TopoDS::Face(faces.First()))) ++n;
  }
  return n;
}

int faceCount(const TopoDS_Shape& s) {
  int n = 0;
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) ++n;
  return n;
}

bool isTrimmedFace(const TopoDS_Face& f) {
  int wires = 0;
  for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) ++wires;
  if (wires > 1) return true;
  double u0, u1, v0, v1;
  BRepTools::UVBounds(f, u0, u1, v0, v1);
  Handle(Geom_Surface) s = BRep_Tool::Surface(f);
  if (!Handle(Geom_Plane)::DownCast(s).IsNull()) {
    // A plane has no edges of its own: it is untrimmed when what bounds it is a rectangle.
    std::vector<double> sides;
    for (BRepTools_WireExplorer e(BRepTools::OuterWire(f), f); e.More(); e.Next()) {
      BRepAdaptor_Curve c(e.Current());
      if (c.GetType() != GeomAbs_Line) return true;
      sides.push_back(std::abs(c.LastParameter() - c.FirstParameter()));
    }
    if (sides.size() != 4) return true;
    GProp_GProps area;
    BRepGProp::SurfaceProperties(f, area);
    return std::abs(area.Mass() - sides[0] * sides[1]) > 1e-6 * std::max(1.0, area.Mass());
  }
  double su0, su1, sv0, sv1;
  s->Bounds(su0, su1, sv0, sv1);
  auto close = [](double a, double b) { return std::isinf(b) || std::abs(a - b) < 1e-7 * std::max(1.0, std::abs(b)); };
  if (!(close(u0, su0) && close(u1, su1) && close(v0, sv0) && close(v1, sv1))) return true;
  // Natural bounds: trimmed only if the face is smaller than its full parameter rectangle.
  GProp_GProps a, b;
  BRepGProp::SurfaceProperties(f, a);
  TopoDS_Face full = BRepBuilderAPI_MakeFace(s, u0, u1, v0, v1, 1e-7).Face();
  BRepGProp::SurfaceProperties(full, b);
  return std::abs(a.Mass() - b.Mass()) > 1e-6 * std::max(1.0, b.Mass());
}

// Points that stand for an object's shape: vertices and samples along each edge.
std::vector<Vec3> samplePoints(const TopoDS_Shape& s) {
  std::vector<Vec3> out;
  if (auto m = mesh::of(s)) return m->v;   // a mesh has no edges or corners of the other kind
  for (TopExp_Explorer v(s, TopAbs_VERTEX); v.More(); v.Next())
    out.push_back(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(v.Current()))));
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
    const TopoDS_Edge& ed = TopoDS::Edge(e.Current());
    if (BRep_Tool::Degenerated(ed)) continue;
    BRepAdaptor_Curve c(ed);
    for (int k = 1; k < 16; ++k)
      out.push_back(occ::toVec(c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * k / 16.0)));
  }
  return out;
}

// Whether any of a shape is over a flat region, seen along the region's normal: the test is on the
// shape itself, so a long edge or a large face across the boundary is found.
// Whether a mesh crosses the outline of a region, or covers it, seen along the region's normal. (A
// vertex inside the region is found by the sample points.)
bool meshMeetsOutline(const Mesh& m, const TopoDS_Shape& outline, const gp_Pln& pln) {
  const gp_Ax3 ax = pln.Position();
  auto flat = [&](const gp_Pnt& p) {
    const gp_Vec d(ax.Location(), p);
    return std::array<double, 2>{d.Dot(gp_Vec(ax.XDirection())), d.Dot(gp_Vec(ax.YDirection()))};
  };
  std::vector<std::array<std::array<double, 2>, 2>> edge;
  for (TopExp_Explorer e(outline, TopAbs_EDGE); e.More(); e.Next()) {
    BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
    auto at = [&](int k) { return flat(c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * k / 64.0)); };
    for (int k = 0; k < 64; ++k) edge.push_back({at(k), at(k + 1)});
  }
  auto side = [](const std::array<double, 2>& a, const std::array<double, 2>& b, const std::array<double, 2>& p) {
    return (b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]);
  };
  for (auto& t : mesh::triangles(m)) {
    std::array<std::array<double, 2>, 3> q;
    for (int i = 0; i < 3; ++i) {
      const Vec3& v = m.v[std::size_t(t[i])];
      q[std::size_t(i)] = flat(gp_Pnt(v.x, v.y, v.z));
    }
    for (auto& [a, b] : edge) {
      for (int i = 0; i < 3; ++i) {
        const auto &c = q[std::size_t(i)], &d = q[std::size_t((i + 1) % 3)];
        if (side(a, b, c) * side(a, b, d) < 0 && side(c, d, a) * side(c, d, b) < 0) return true;
      }
      const double s0 = side(q[0], q[1], a), s1 = side(q[1], q[2], a), s2 = side(q[2], q[0], a);
      if ((s0 > 0 && s1 > 0 && s2 > 0) || (s0 < 0 && s1 < 0 && s2 < 0)) return true;
    }
  }
  return false;
}

bool meetsRegion(const TopoDS_Shape& s, const TopoDS_Face& region, const gp_Pln& pln) {
  if (auto m = mesh::of(s)) return meshMeetsOutline(*m, region, pln);
  if (!TopExp_Explorer(s, TopAbs_VERTEX).More()) return false;
  Bnd_Box box;
  BRepBndLib::Add(s, box);
  BRepBndLib::Add(region, box);
  if (box.IsVoid()) return false;
  double x0, y0, z0, x1, y1, z1;
  box.Get(x0, y0, z0, x1, y1, z1);
  const double reach = 2 * (std::abs(x1 - x0) + std::abs(y1 - y0) + std::abs(z1 - z0)) + 1;
  const gp_Vec n(pln.Axis().Direction());
  gp_Trsf down;
  down.SetTranslation(n * -reach);
  const TopoDS_Shape column = BRepPrimAPI_MakePrism(BRepBuilderAPI_Transform(region, down, true).Shape(), n * (2 * reach)).Shape();
  BRepExtrema_DistShapeShape d(column, s);
  return d.IsDone() && (d.InnerSolution() || d.Value() < 1e-6);
}

std::string lowerStr(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
  return s;
}

// Rhino-style name pattern: * any run, ? one character; case does not matter.
bool wildMatch(const std::string& pattern, const std::string& text) {
  std::string re;
  for (char ch : pattern) {
    if (ch == '*') re += ".*";
    else if (ch == '?') re += '.';
    else if (std::string("\\^$.|+()[]{}").find(ch) != std::string::npos) re += std::string("\\") + ch;
    else re += ch;
  }
  return std::regex_match(lowerStr(text), std::regex(lowerStr(re)));
}

// Add every visible object that passes `pred` to the selection.
void selectWhere(CommandContext& c, const Pred& pred) {
  int n = 0;
  for (auto id : c.doc().objectIds()) {
    auto o = c.doc().get(id);
    if (!o || !c.doc().isSelectable(*o)) continue;
    if (c.doc().selection().count(id)) continue;
    if (!pred(c.doc(), *o)) continue;
    if (!n) c.doc().rememberSelection();
    c.doc().select(id);
    ++n;
  }
  c.resultMessage = std::to_string(n) + (n == 1 ? " object" : " objects") + " added to the selection";
}

void addSel(CommandRegistry& r, const char* name, const char* help, Pred pred) {
  add(r, {name, {}, help, "Select", Persona::All, {}, [pred](CommandContext& c) { selectWhere(c, pred); }, false});
}

bool isAnno(const Object& o, std::initializer_list<const char*> kinds) {
  if (!o.annotation) return false;
  for (auto* k : kinds)
    if (o.annotation->kind == k) return true;
  return false;
}

bool plainCurve(const Object& o) {
  return !o.annotation && !(o.drafting && !o.drafting->hatch.empty()) && o.kind() == GeomKind::Curve;
}

// ---- duplicates: the same geometry in the same place, within the file's tolerance

// What an object is compared by. A SubD shown flat counts as the smooth form it stands for.
struct Look {
  ObjectId id = kNoObject;
  ObjectPtr o;
  TopoDS_Shape shape;
  BBox box;
};

bool alike(const BBox& a, const BBox& b, double tol) {
  if (!a.valid() || !b.valid()) return a.valid() == b.valid();
  // Boxes of one form made in two ways differ a little; what lies in them decides.
  const double slack = 2 * tol + 1e-5 * std::max(a.diagonal(), b.diagonal());
  return (a.min - b.min).length() <= slack && (a.max - b.max).length() <= slack;
}

// Vertices and faces, in any order, and faces from any corner on.
bool sameMesh(const Mesh& a, const Mesh& b, double tol) {
  if (a.f.size() != b.f.size()) return false;
  // Places of both, the same number where they lie within the tolerance.
  const double cell = std::max(2 * tol, 1e-9);
  std::map<std::array<long long, 3>, std::vector<int>> cells;
  std::vector<Vec3> places;
  auto key = [&](const Vec3& p) { return std::array<long long, 3>{std::llround(p.x / cell), std::llround(p.y / cell), std::llround(p.z / cell)}; };
  auto find = [&](const Vec3& p) {
    const auto k = key(p);
    int best = -1;
    double d = tol;
    for (int x = -1; x <= 1; ++x)
      for (int y = -1; y <= 1; ++y)
        for (int z = -1; z <= 1; ++z)
          if (auto it = cells.find({k[0] + x, k[1] + y, k[2] + z}); it != cells.end())
            for (int i : it->second)
              if (const double q = (places[std::size_t(i)] - p).length(); q <= d) d = q, best = i;
    return best;
  };
  std::vector<int> atA, atB;
  for (auto& p : a.v) {
    int i = find(p);
    if (i < 0) i = int(places.size()), places.push_back(p), cells[key(p)].push_back(i);
    atA.push_back(i);
  }
  for (auto& p : b.v) atB.push_back(find(p));
  auto faces = [](const Mesh& m, const std::vector<int>& at) {
    std::vector<std::vector<int>> r;
    for (auto& f : m.f) {
      std::vector<int> c;
      for (int k = 0; k < f.size(); ++k) c.push_back(at[std::size_t(f[k])]);
      std::sort(c.begin(), c.end());
      r.push_back(std::move(c));
    }
    std::sort(r.begin(), r.end());
    return r;
  };
  return faces(a, atA) == faces(b, atB);
}

std::vector<TopoDS_Shape> partsOf(const TopoDS_Shape& s, TopAbs_ShapeEnum what) {
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(s, what, m);
  std::vector<TopoDS_Shape> r;
  for (int i = 1; i <= m.Extent(); ++i) r.push_back(m(i));
  return r;
}

// Places on an edge, close enough together that a bend cannot hide between them.
std::vector<Vec3> along(const TopoDS_Shape& edge) {
  std::vector<Vec3> r;
  const TopoDS_Edge& e = TopoDS::Edge(edge);
  if (BRep_Tool::Degenerated(e)) return r;
  BRepAdaptor_Curve c(e);
  const int n = c.GetType() == GeomAbs_Line ? 2 : c.GetType() == GeomAbs_BSplineCurve ? std::clamp(4 * (c.NbKnots() - 1), 8, 200) : 16;
  for (int k = 0; k <= n; ++k) r.push_back(occ::toVec(c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * k / n)));
  return r;
}
// Places on the surface of a face; with `inside`, only those that its trims leave.
std::vector<Vec3> over(const TopoDS_Shape& face, bool inside) {
  const TopoDS_Face& f = TopoDS::Face(face);
  double u0, u1, v0, v1;
  BRepTools::UVBounds(f, u0, u1, v0, v1);
  BRepAdaptor_Surface s(f, false);
  const bool free = s.GetType() == GeomAbs_BSplineSurface;
  const int nu = free ? std::clamp(3 * (s.NbUKnots() - 1), 7, 40) : 7, nv = free ? std::clamp(3 * (s.NbVKnots() - 1), 7, 40) : 7;
  std::vector<Vec3> r;
  for (int i = 0; i < nu; ++i)
    for (int k = 0; k < nv; ++k) {
      const gp_Pnt p = s.Value(u0 + (u1 - u0) * (i + 0.5) / nu, v0 + (v1 - v0) * (k + 0.5) / nv);
      if (inside && BRepClass_FaceClassifier(f, p, 1e-6).State() != TopAbs_IN) continue;
      r.push_back(occ::toVec(p));
    }
  return r;
}

// A copy: the same parts in the same order, each in its place. Quick, and what nearly every duplicate is.
bool sameParts(const TopoDS_Shape& a, const TopoDS_Shape& b, double tol) {
  auto close = [tol](const std::vector<Vec3>& x, const std::vector<Vec3>& y) {
    if (x.size() != y.size()) return false;
    for (std::size_t i = 0; i < x.size(); ++i)
      if ((x[i] - y[i]).length() > tol) return false;
    return true;
  };
  for (auto what : {TopAbs_VERTEX, TopAbs_EDGE, TopAbs_FACE}) {
    const auto x = partsOf(a, what), y = partsOf(b, what);
    if (x.size() != y.size()) return false;
    for (std::size_t i = 0; i < x.size(); ++i) {
      if (what == TopAbs_VERTEX) {
        if ((occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(x[i]))) - occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(y[i])))).length() > tol) return false;
      } else if (what == TopAbs_EDGE ? !close(along(x[i]), along(y[i])) : !close(over(x[i], false), over(y[i], false))) {
        return false;
      }
    }
  }
  return true;
}

// The same form made another way (a line drawn from its other end, a box from another corner):
// every place on each lies on the other.
bool sameForm(const TopoDS_Shape& a, const TopoDS_Shape& b, double tol) {
  const auto fa = partsOf(a, TopAbs_FACE), fb = partsOf(b, TopAbs_FACE), ea = partsOf(a, TopAbs_EDGE), eb = partsOf(b, TopAbs_EDGE);
  if (fa.empty() != fb.empty() || ea.empty() != eb.empty()) return false;
  if (ea.empty()) {   // points
    const auto va = partsOf(a, TopAbs_VERTEX), vb = partsOf(b, TopAbs_VERTEX);
    if (va.size() != vb.size()) return false;
    auto near1 = [tol](const std::vector<TopoDS_Shape>& x, const std::vector<TopoDS_Shape>& y) {
      return std::all_of(x.begin(), x.end(), [&](auto& p) {
        return std::any_of(y.begin(), y.end(), [&](auto& q) { return BRep_Tool::Pnt(TopoDS::Vertex(p)).Distance(BRep_Tool::Pnt(TopoDS::Vertex(q))) <= tol; });
      });
    };
    return near1(va, vb) && near1(vb, va);
  }
  // Large ones are only matched as copies: this takes long, and a wrong yes would cost real work.
  if (fa.size() > 60 || fb.size() > 60 || ea.size() > 300 || eb.size() > 300) return false;
  const double rel = 1e-5;
  auto about = [&](double x, double y, double room) { return std::abs(x - y) <= rel * std::max(std::abs(x), std::abs(y)) + room; };
  if (fa.empty()) {
    if (!about(geom::length(a), geom::length(b), 2 * tol * double(ea.size() + eb.size()))) return false;
  } else {
    const double x = geom::area(a), y = geom::area(b);
    if (!about(x, y, 10 * tol * std::sqrt(std::max(x, y)))) return false;
  }
  auto on = [tol](const std::vector<Vec3>& p, const TopoDS_Shape& s) {
    return std::all_of(p.begin(), p.end(), [&](const Vec3& q) { return (geom::closestPoint(s, q) - q).length() <= tol; });
  };
  for (auto& e : ea)
    if (!on(along(e), b)) return false;
  for (auto& e : eb)
    if (!on(along(e), a)) return false;
  for (auto& f : fa)
    if (!on(over(f, true), b)) return false;
  for (auto& f : fb)
    if (!on(over(f, true), a)) return false;
  return true;
}

bool sameCage(const SubD& a, const SubD& b, double tol) {
  if (a.f != b.f || a.crease != b.crease || a.corner != b.corner || a.v.size() != b.v.size()) return false;
  for (std::size_t i = 0; i < a.v.size(); ++i)
    if ((a.v[i] - b.v[i]).length() > tol) return false;
  return true;
}

// Two of one kind (kind and words were compared already), in the same box.
bool duplicates(const Look& a, const Look& b, double tol) {
  const Object &p = *a.o, &q = *b.o;
  if (p.detail || q.detail || p.clip != q.clip || p.light != q.light) return false;
  if (p.block || q.block) {
    if (!p.block || !q.block || p.block->block != q.block->block) return false;
    const double size = std::max(1.0, a.box.diagonal());
    for (std::size_t i = 0; i < 12; ++i)
      if (std::abs(p.block->at[i] - q.block->at[i]) > (i % 4 == 3 ? tol : tol / size)) return false;
    return true;
  }
  if (p.annotation) {
    const Annotation &x = *p.annotation, &y = *q.annotation;
    if (x.display != y.display || x.points.size() != y.points.size() || std::abs(x.height - y.height) > tol) return false;
    for (std::size_t i = 0; i < x.points.size(); ++i)
      if ((x.points[i] - y.points[i]).length() > tol) return false;
    return true;
  }
  if (p.drafting && !p.drafting->hatch.empty()) {
    const auto &x = p.drafting->fill, &y = q.drafting->fill;
    if (bool(x) != bool(y) || (x && (x->scale != y->scale || x->angle != y->angle || x->background != y->background))) return false;
  }
  if (p.subd && q.subd && sameCage(p.subd->cage, q.subd->cage, tol)) return true;
  const auto m = mesh::of(a.shape), n = mesh::of(b.shape);
  if (m || n) return m && n && sameMesh(*m, *n, tol);
  try {
    return sameParts(a.shape, b.shape, tol) || sameForm(a.shape, b.shape, tol);
  } catch (const Standard_Failure&) {
    return false;   // where it cannot be told, nothing is offered for deleting
  } catch (const std::exception&) {
    return false;
  }
}

}  // namespace

void registerSelectionCommands(CommandRegistry& r) {
  addSel(r, "SelCrv", "Select all curves", [](const Document&, const Object& o) { return plainCurve(o); });
  addSel(r, "SelPt", "Select all point objects", [](const Document&, const Object& o) { return !o.annotation && o.kind() == GeomKind::Point; });
  addSel(r, "SelSrf", "Select all single surfaces",
         [](const Document&, const Object& o) {  // a ball or a ring is one surface that happens to close
           return !o.annotation && (o.kind() == GeomKind::Surface || (o.kind() == GeomKind::Solid && faceCount(o.shape) == 1));
         });
  addSel(r, "SelPolysrf", "Select all polysurfaces, open or closed", [](const Document&, const Object& o) {
    return !o.annotation && (o.kind() == GeomKind::PolySurface || (o.kind() == GeomKind::Solid && faceCount(o.shape) > 1));
  });
  addSel(r, "SelClosedPolysrf", "Select all closed polysurfaces (solids)",
         [](const Document&, const Object& o) { return !o.annotation && o.kind() == GeomKind::Solid && faceCount(o.shape) > 1; });
  addSel(r, "SelOpenPolysrf", "Select all open polysurfaces", [](const Document&, const Object& o) {
    return !o.annotation && o.kind() == GeomKind::PolySurface && nakedEdges(o.shape) > 0;
  });
  addSel(r, "SelClosedSrf", "Select all single surfaces that close on themselves (sphere, torus ...)",
         [](const Document&, const Object& o) {
           return !o.annotation && (o.kind() == GeomKind::Surface || o.kind() == GeomKind::Solid) && faceCount(o.shape) == 1 && nakedEdges(o.shape) == 0;
         });
  addSel(r, "SelOpenSrf", "Select all single surfaces with open edges", [](const Document&, const Object& o) {
    return !o.annotation && o.kind() == GeomKind::Surface && nakedEdges(o.shape) > 0;
  });
  addSel(r, "SelPlanarSrf", "Select all flat single surfaces", [](const Document&, const Object& o) {
    return !o.annotation && o.kind() == GeomKind::Surface && isPlanar(o.shape);
  });
  addSel(r, "SelTrimmedSrf", "Select all trimmed single surfaces", [](const Document&, const Object& o) {
    if (o.annotation || o.kind() != GeomKind::Surface) return false;
    TopExp_Explorer f(o.shape, TopAbs_FACE);
    return f.More() && isTrimmedFace(TopoDS::Face(f.Current()));
  });
  addSel(r, "SelUntrimmedSrf", "Select all untrimmed single surfaces", [](const Document&, const Object& o) {
    if (o.annotation || o.kind() != GeomKind::Surface) return false;
    TopExp_Explorer f(o.shape, TopAbs_FACE);
    return f.More() && !isTrimmedFace(TopoDS::Face(f.Current()));
  });
  addSel(r, "SelClosedCrv", "Select all closed curves",
         [](const Document&, const Object& o) { return plainCurve(o) && drafting::isClosed(o.shape); });
  addSel(r, "SelOpenCrv", "Select all open curves",
         [](const Document&, const Object& o) { return plainCurve(o) && !drafting::isClosed(o.shape); });
  addSel(r, "SelPlanarCrv", "Select all flat curves",
         [](const Document&, const Object& o) { return plainCurve(o) && (edgeCount(o.shape) > 0 && (allEdgesLines(o.shape) && edgeCount(o.shape) == 1 ? true : isPlanar(o.shape))); });
  addSel(r, "SelLine", "Select all single straight lines",
         [](const Document&, const Object& o) { return plainCurve(o) && edgeCount(o.shape) == 1 && allEdgesLines(o.shape); });
  addSel(r, "SelPolyline", "Select all polylines (two or more straight segments)",
         [](const Document&, const Object& o) { return plainCurve(o) && edgeCount(o.shape) > 1 && allEdgesLines(o.shape); });
  addSel(r, "SelText", "Select all text", [](const Document&, const Object& o) { return isAnno(o, {"Text"}); });
  addSel(r, "SelDim", "Select all dimensions", [](const Document&, const Object& o) {
    return isAnno(o, {"Linear", "Aligned", "Rotated", "Radius", "Diameter", "Angle", "Ordinate", "Area", "Volume", "CurveLength", "CentreMark", "ArcLength", "Jogged"});
  });
  addSel(r, "SelDimLinear", "Select all linear and aligned dimensions",
         [](const Document&, const Object& o) { return isAnno(o, {"Linear", "Aligned", "Rotated"}); });
  addSel(r, "SelDimRadial", "Select all radius and diameter dimensions",
         [](const Document&, const Object& o) { return isAnno(o, {"Radius", "Diameter", "Jogged"}); });
  addSel(r, "SelDimAngular", "Select all angle dimensions", [](const Document&, const Object& o) { return isAnno(o, {"Angle"}); });
  addSel(r, "SelLeader", "Select all leaders", [](const Document&, const Object& o) { return isAnno(o, {"Leader"}); });
  addSel(r, "SelHatch", "Select all hatches",
         [](const Document&, const Object& o) { return o.drafting && !o.drafting->hatch.empty(); });
  addSel(r, "SelAnnotation", "Select all text, dimensions, leaders and hatches",
         [](const Document&, const Object& o) { return bool(o.annotation) || (o.drafting && !o.drafting->hatch.empty()); });
  addSel(r, "SelVisible", "Select every visible object", [](const Document&, const Object&) { return true; });
  // SelDup and SelDupAll need the whole document at once.
  auto dupRun = [](CommandContext& c, bool all) {
    const double tol = c.doc().state().absoluteTolerance;
    // Those with something in common that is quick to see, by the left side of their box; the first of each form only.
    struct First {
      Look look;
      std::vector<ObjectId> all;
    };
    std::vector<First> firsts;
    std::map<std::string, std::multimap<double, std::size_t>> known;
    for (auto id : c.doc().objectIds()) {
      auto o = c.doc().get(id);
      if (!o || !c.doc().isSelectable(*o)) continue;
      Look l{id, o, o->subd ? subd::smoothShape(*o) : o->shape.get(), {}};
      l.box = geom::boundingBox(l.shape, true);
      std::string kind = std::to_string(int(o->kind()));
      if (o->annotation) kind += "|" + o->annotation->kind + "|" + o->annotation->text;
      if (o->drafting && !o->drafting->hatch.empty()) kind += "|hatch " + o->drafting->hatch;
      auto& others = known[kind];
      const double x = l.box.valid() ? l.box.min.x : 0, reach = 2 * tol + 2e-5 * l.box.diagonal();
      bool found = false;
      for (auto it = others.lower_bound(x - reach); it != others.end() && it->first <= x + reach && !found; ++it)
        if (First& f = firsts[it->second]; alike(f.look.box, l.box, tol) && duplicates(f.look, l, tol)) f.all.push_back(id), found = true;
      if (!found) others.emplace(x, firsts.size()), firsts.push_back({std::move(l), {id}});
    }
    int n = 0;
    for (auto& f : firsts) {
      const auto& ids = f.all;
      if (ids.size() < 2) continue;
      for (std::size_t i = all ? 0 : 1; i < ids.size(); ++i)
        if (!c.doc().selection().count(ids[i])) c.doc().select(ids[i]), ++n;
    }
    c.resultMessage = std::to_string(n) + (n == 1 ? " duplicate" : " duplicates") + " added to the selection";
  };
  r.add({"SelDup", {}, "Select copies that sit exactly on another object (the first of each stays unselected)",
         "Select", Persona::All, {}, [dupRun](CommandContext& c) { dupRun(c, false); }, false});
  r.add({"SelDupAll", {}, "Select every object that has an exact copy, including the first", "Select", Persona::All,
         {}, [dupRun](CommandContext& c) { dupRun(c, true); }, false});

  // ---------------------------------------------------------------- groups
  auto setGroups = [](CommandContext& c, ObjectId id, std::vector<std::string> g) {
    Object o = *c.doc().get(id);
    o.groups = std::move(g);
    c.doc().replace(id, o);
    c.created.push_back(id);
  };
  auto membersOf = [](const Document& d, const std::string& g) {
    std::vector<ObjectId> out;
    for (auto id : d.objectIds())
      if (auto o = d.get(id); o && std::find(o->groups.begin(), o->groups.end(), g) != o->groups.end()) out.push_back(id);
    return out;
  };
  add(r, {"Group", {}, "Group objects so they are picked together", "Select", Persona::All,
          {objs("Objects to group", notEmpty, 2), text("Group name (Enter for automatic)", "Automatic")},
          [setGroups, membersOf](CommandContext& c) {
            std::string name = c.text(1);
            if (name.empty() || name == "Automatic") {
              for (int k = 1;; ++k) {
                char b[32];
                std::snprintf(b, sizeof b, "Group%02d", k);
                if (membersOf(c.doc(), b).empty()) {
                  name = b;
                  break;
                }
              }
            } else if (!membersOf(c.doc(), name).empty()) {
              throw GeometryError("there is already a group called " + name + "; use AddToGroup");
            }
            for (auto id : c.objects(0)) {
              auto g = c.doc().get(id)->groups;
              g.push_back(name);
              setGroups(c, id, g);
            }
            c.resultMessage = std::to_string(c.objects(0).size()) + " objects grouped as " + name;
          }});
  add(r, {"Ungroup", {}, "Break the outermost group of the picked objects", "Select", Persona::All,
          {objs("Grouped objects")},
          [setGroups, membersOf](CommandContext& c) {
            std::set<std::string> gone;
            for (auto id : c.objects(0))
              if (auto o = c.doc().get(id); o && !o->groups.empty()) gone.insert(o->groups.back());
            for (auto& g : gone)
              for (auto id : membersOf(c.doc(), g)) {
                auto gs = c.doc().get(id)->groups;
                gs.erase(std::remove(gs.begin(), gs.end(), g), gs.end());
                setGroups(c, id, gs);
              }
            c.resultMessage = std::to_string(gone.size()) + (gone.size() == 1 ? " group" : " groups") + " removed";
          }});
  add(r, {"UngroupAll", {}, "Remove the picked objects from every group they are in", "Select", Persona::All,
          {objs("Objects")},
          [setGroups](CommandContext& c) {
            for (auto id : c.objects(0))
              if (!c.doc().get(id)->groups.empty()) setGroups(c, id, {});
          }});
  {
    CommandDef d{"AddToGroup", {}, "Add objects to the group of another object, or to the group of a Name", "Select", Persona::All,
                 {objs("Objects to add"), obj1("An object in the group")},
                 [setGroups, membersOf](CommandContext& c) {
                   const Answers a = c.a();
                   std::string g;
                   if (a.on("Name")) {
                     g = a.text("name");
                     if (membersOf(c.doc(), g).empty()) throw GeometryError("there is no group called " + g);
                   } else {
                     auto target = c.doc().get(refObject(a.object("1")));
                     if (target->groups.empty()) throw GeometryError("that object is not in a group");
                     g = target->groups.back();
                   }
                   for (auto ref : a.objects("0")) {
                     const ObjectId id = refObject(ref);
                     auto gs = c.doc().get(id)->groups;
                     if (std::find(gs.begin(), gs.end(), g) == gs.end()) gs.push_back(g);
                     setGroups(c, id, gs);
                   }
                 }};
    d.next = [in = d.inputs](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("0")) {
        InputSpec s = in[0];
        s.key = "0";
        return s;
      }
      if (a.on("Name")) {
        if (a.has("name")) return std::nullopt;
        InputSpec s = text("Name of the group");
        s.key = "name";
        return s;
      }
      if (a.has("1")) return std::nullopt;
      InputSpec s = in[1];
      s.key = "1", s.options = {OptionSpec::action("Name")};
      return s;
    };
    add(r, std::move(d));
  }
  InputSpec leaving = objs("Objects to take out");
  leaving.options = {OptionSpec::toggle("Copy", false, false)};
  add(r, {"RemoveFromGroup", {}, "Take objects out of their outermost group, leaving the rest of it (Copy leaves them in and takes copies out)", "Select",
          Persona::All, {leaving},
          [setGroups](CommandContext& c) {
            const bool copy = c.a().on("Copy");
            for (auto id : c.objects(0)) {
              auto gs = c.doc().get(id)->groups;
              if (gs.empty()) continue;
              gs.pop_back();
              ObjectId out = id;
              if (copy) {
                Object o = *c.doc().get(id);
                o.id = kNoObject, o.history.reset();
                out = c.doc().add(std::move(o));
                c.created.push_back(out);
              }
              setGroups(c, out, gs);
            }
          }});
  add(r, {"SetGroupName", {}, "Rename the outermost group of an object", "Select", Persona::All,
          {obj1("An object in the group"), text("New group name")},
          [setGroups, membersOf](CommandContext& c) {
            auto o = c.doc().get(c.object(0));
            if (o->groups.empty()) throw GeometryError("that object is not in a group");
            std::string old = o->groups.back(), nu = c.text(1);
            if (nu.empty()) throw GeometryError("type a name");
            if (nu != old && !membersOf(c.doc(), nu).empty())
              c.resultMessage = "A group called " + nu + " is there already: the two are one group now (Undo takes it back)";
            for (auto id : membersOf(c.doc(), old)) {
              auto gs = c.doc().get(id)->groups;
              for (auto& g : gs)
                if (g == old) g = nu;
              setGroups(c, id, gs);
            }
          }});
  add(r, {"SelGroup", {}, "Select the objects in a group, by name (wildcards * and ?)", "Select", Persona::All,
          {text("Group name")},
          [](CommandContext& c) {
            std::string pat = c.text(0);
            selectWhere(c, [pat](const Document&, const Object& o) {
              for (auto& g : o.groups)
                if (wildMatch(pat, g)) return true;
              return false;
            });
          },
          false});

  add(r, {"SelLast", {}, "Select what the last command made or changed", "Select", Persona::All, {},
          [](CommandContext& c) {
            const auto& changed = c.doc().lastChanged().empty() ? c.doc().lastCreated() : c.doc().lastChanged();
            std::set<ObjectId> last(changed.begin(), changed.end());
            selectWhere(c, [last](const Document&, const Object& o) { return last.count(o.id) > 0; });
          },
          false});
  add(r, {"SelPrev", {}, "Select again what was selected before the last change of selection", "Select", Persona::All,
          {},
          [](CommandContext& c) {
            std::set<ObjectId> prev = c.doc().previousSelection();
            selectWhere(c, [prev](const Document&, const Object& o) { return prev.count(o.id) > 0; });
          },
          false});
  add(r, {"Invert", {"SelInvert"}, "Select everything visible that is not selected, and deselect the rest", "Select",
          Persona::All, {},
          [](CommandContext& c) {
            std::vector<ObjectId> flip;
            for (auto id : c.doc().objectIds())
              if (auto o = c.doc().get(id); o && c.doc().isSelectable(*o) && !c.doc().selection().count(id)) flip.push_back(id);
            c.doc().selectOnly(flip);
            c.resultMessage = std::to_string(flip.size()) + (flip.size() == 1 ? " object" : " objects") + " selected";
          },
          false});
  add(r, {"SelLayer", {}, "Select every object on a layer", "Select", Persona::All, {text("Layer name")},
          [](CommandContext& c) {
            auto* l = c.doc().layerByName(c.text(0));
            if (!l) throw GeometryError("there is no layer called " + c.text(0));
            LayerId lid = l->id;
            selectWhere(c, [lid](const Document&, const Object& o) { return o.layer == lid; });
          },
          false});
  add(r, {"SelName", {}, "Select objects by name; * and ? work as wildcards", "Select", Persona::All,
          {text("Object name (wildcards * and ?)")},
          [](CommandContext& c) {
            std::string pat = c.text(0);
            selectWhere(c, [pat](const Document&, const Object& o) { return !o.name.empty() && wildMatch(pat, o.name); });
          },
          false});
  add(r, {"SelColor", {}, "Select objects shown in a colour (#rrggbb)", "Select", Persona::All, {text("Colour as #rrggbb")},
          [](CommandContext& c) {
            Color want = Color::fromHex(c.text(0), Color{1, 2, 3, 4});
            if (want == Color{1, 2, 3, 4}) throw GeometryError("type a colour like #ff0000");
            selectWhere(c, [want](const Document& d, const Object& o) {
              Color dc = d.displayColor(o);
              return dc.r == want.r && dc.g == want.g && dc.b == want.b;
            });
          },
          false});
  add(r, {"SelKey", {}, "Select objects that have a user text key", "Select", Persona::All, {text("Key")},
          [](CommandContext& c) {
            std::string k = c.text(0);
            selectWhere(c, [k](const Document&, const Object& o) { return o.userText.count(k) > 0; });
          },
          false});
  add(r, {"SelKeyValue", {}, "Select objects whose user text key has a value (wildcards allowed)", "Select",
          Persona::All, {text("Key"), text("Value (wildcards * and ?)")},
          [](CommandContext& c) {
            std::string k = c.text(0), v = c.text(1);
            selectWhere(c, [k, v](const Document&, const Object& o) {
              auto it = o.userText.find(k);
              return it != o.userText.end() && wildMatch(v, it->second);
            });
          },
          false});
  add(r, {"SelID", {}, "Select an object by its number", "Select", Persona::All, {num("Object number")},
          [](CommandContext& c) {
            ObjectId want = ObjectId(c.integer(0));
            if (!c.doc().get(want)) throw GeometryError("there is no object " + std::to_string(want));
            selectWhere(c, [want](const Document&, const Object& o) { return o.id == want; });
          },
          false});
  add(r, {"SelShortCrv", {}, "Select curves shorter than a length", "Select", Persona::All, {num("Shorter than", "1")},
          [](CommandContext& c) {
            double L = c.number(0);
            selectWhere(c, [L](const Document&, const Object& o) { return plainCurve(o) && geom::length(o.shape) < L; });
          },
          false});
  add(r, {"SelSmall", {}, "Select objects whose bounding box is smaller than a size", "Select", Persona::All,
          {num("Bounding box diagonal smaller than", "1")},
          [](CommandContext& c) {
            double s = c.number(0);
            selectWhere(c, [s](const Document&, const Object& o) {
              return !o.annotation && geom::boundingBox(o.shape, true).diagonal() < s;
            });
          },
          false});
  // What a volume picks (Rhino's SelectionMode): what lies wholly inside it, what is inside or meets it,
  // or the objects those two leave.
  const std::vector<OptionSpec> mode{OptionSpec::list("SelectionMode", {"Window", "Crossing", "InvertWindow", "InvertCrossing"}, "Window")};
  auto takes = [](const std::string& mode, bool wholly, const std::function<bool()>& meets) {
    if (mode == "Crossing") return wholly || meets();
    if (mode == "InvertWindow") return !wholly && !meets();
    if (mode == "InvertCrossing") return !wholly;
    return wholly;
  };
  {
    InputSpec second = pt("Opposite corner");
    second.options = mode;
    add(r, {"SelBox", {}, "Select objects in a box given by two opposite corners (SelectionMode)", "Select",
            Persona::All, {pt("First corner of box"), second},
            [takes](CommandContext& c) {
              BBox box;
              box.add(c.point(0));
              box.add(c.point(1));
              // Two clicks in one view give a flat box; it then reaches all the way through, as a window does.
              for (double Vec3::*k : {&Vec3::x, &Vec3::y, &Vec3::z})
                if (box.max.*k - box.min.*k < 1e-9) box.min.*k = -1e7, box.max.*k = 1e7;
              const std::string how = c.a().opt("SelectionMode");
              const TopoDS_Shape solid = BRepPrimAPI_MakeBox(occ::P(box.min), occ::P(box.max)).Shape();
              selectWhere(c, [box, how, takes, solid](const Document&, const Object& o) {
                BBox b = geom::boundingBox(o.shape, true);
                const bool wholly = b.valid() && b.min.x >= box.min.x - 1e-9 && b.min.y >= box.min.y - 1e-9 &&
                                    b.min.z >= box.min.z - 1e-9 && b.max.x <= box.max.x + 1e-9 && b.max.y <= box.max.y + 1e-9 &&
                                    b.max.z <= box.max.z + 1e-9;
                return b.valid() && takes(how, wholly, [&] {
                  auto inside = [&](const Vec3& p) {
                    return p.x >= box.min.x && p.y >= box.min.y && p.z >= box.min.z && p.x <= box.max.x && p.y <= box.max.y && p.z <= box.max.z;
                  };
                  for (auto& p : samplePoints(o.shape))
                    if (inside(p)) return true;
                  if (mesh::of(o.shape)) return false;
                  BRepExtrema_DistShapeShape d(o.shape, solid);
                  return d.IsDone() && d.Value() < 1e-7;
                });
              });
            },
            false});
  }
  {
    InputSpec radius = num("Radius");
    radius.options = mode;
    add(r, {"SelVolumeSphere", {}, "Select objects in a sphere (SelectionMode)", "Select", Persona::All,
            {pt("Centre of sphere"), radius},
            [takes](CommandContext& c) {
              const Vec3 ctr = c.point(0);
              const double rad = c.number(1);
              const std::string how = c.a().opt("SelectionMode");
              selectWhere(c, [ctr, rad, how, takes](const Document&, const Object& o) {
                const auto pts = samplePoints(o.shape);
                if (pts.empty()) return false;
                bool wholly = true, some = false;
                for (auto& p : pts) {
                  const bool in = (p - ctr).length() <= rad + 1e-9;
                  wholly = wholly && in, some = some || in;
                }
                return takes(how, wholly, [&] {
                  if (some) return true;
                  if (mesh::of(o.shape)) return false;
                  BRepExtrema_DistShapeShape d(o.shape, BRepBuilderAPI_MakeVertex(occ::P(ctr)).Vertex());
                  return d.IsDone() && d.Value() <= rad;
                });
              });
            },
            false});
  }
  {
    InputSpec volumes = objs("Closed solids", isSolid);
    volumes.options = mode;
    add(r, {"SelVolumeObject", {}, "Select objects in closed solids (SelectionMode)", "Select", Persona::All, {volumes},
            [takes](CommandContext& c) {
              std::vector<TopoDS_Shape> vols;
              auto ids = c.objects(0);
              for (auto id : ids) vols.push_back(c.doc().get(id)->shape);
              const std::string how = c.a().opt("SelectionMode");
              selectWhere(c, [vols, ids, how, takes](const Document&, const Object& o) {
                if (std::find(ids.begin(), ids.end(), o.id) != ids.end()) return false;
                const auto pts = samplePoints(o.shape);
                if (pts.empty()) return false;
                bool wholly = false, some = false;
                for (auto& v : vols) {
                  bool all = true;
                  for (auto& p : pts) {
                    BRepClass3d_SolidClassifier sc(v, occ::P(p), 1e-6);
                    if (sc.State() == TopAbs_OUT) all = false;
                    else some = true;
                    if (!all && some) break;
                  }
                  wholly = wholly || all;
                }
                return takes(how, wholly, [&] {
                  if (some) return true;
                  if (mesh::of(o.shape)) return false;
                  for (auto& v : vols) {
                    BRepExtrema_DistShapeShape d(o.shape, v);
                    if (d.IsDone() && d.Value() < 1e-7) return true;
                  }
                  return false;
                });
              });
            },
            false});
  }
  add(r, {"SelBoundary", {}, "Select objects inside a closed flat curve, seen along the curve's plane normal",
          "Select", Persona::All,
          {obj1("Closed boundary curve", isClosedCurveObj), choice("Mode", {"Window", "Crossing", "InvertWindow", "InvertCrossing"}, "Window")},
          [](CommandContext& c) {
            auto bo = c.doc().get(c.object(0));
            BRepLib_FindSurface fs(bo->shape, 1e-6, true);
            if (!fs.Found()) throw GeometryError("the boundary curve must be flat");
            gp_Pln pln = Handle(Geom_Plane)::DownCast(fs.Surface())->Pln();
            TopoDS_Shape fill = geom::planarSurface({bo->shape}).shape;
            TopExp_Explorer fe(fill, TopAbs_FACE);
            if (!fe.More()) throw GeometryError("could not make a region from that curve");
            TopoDS_Face region = TopoDS::Face(fe.Current());
            // InvertWindow: nothing of it is inside; InvertCrossing: not all of it is.
            const bool invert = c.text(1) == "InvertWindow" || c.text(1) == "InvertCrossing";
            bool crossing = c.text(1) == "Crossing" || c.text(1) == "InvertWindow";
            ObjectId bid = bo->id;
            const std::function<bool(const Object&)> inside = [region, pln, crossing](const Object& o) {
              if (crossing && meetsRegion(o.shape, region, pln)) return true;
              auto pts = samplePoints(o.shape);
              if (pts.empty()) return false;
              int in = 0;
              gp_Dir n = pln.Axis().Direction();
              for (auto& p : pts) {
                gp_Pnt q = occ::P(p);
                double h = gp_Vec(pln.Location(), q).Dot(gp_Vec(n));
                q.Translate(gp_Vec(n) * -h);
                BRepClass_FaceClassifier fc(region, q, 1e-6);
                if (fc.State() != TopAbs_OUT) ++in;
              }
              return crossing ? in > 0 : in == int(pts.size());
            };
            selectWhere(c, [inside, invert, bid](const Document&, const Object& o) { return o.id != bid && inside(o) != invert; });
          },
          false});
  InputSpec start = obj1("Curve in the chain", isCurve);
  start.options = {OptionSpec::list("ChainContinuity", {"Position", "Tangency", "Curvature"}, "Position")};
  add(r, {"SelChain", {}, "Select curves that join end to end with a picked curve (ChainContinuity)", "Select", Persona::All, {start},
          [](CommandContext& c) {
            const std::string smooth = c.a().opt("ChainContinuity");
            auto& d = c.doc();
            double tol = std::max(1e-6, d.state().absoluteTolerance);
            std::map<ObjectId, std::vector<Vec3>> ends;
            for (auto id : d.objectIds()) {
              auto o = d.get(id);
              if (!o || !d.isSelectable(*o) || !plainCurve(*o)) continue;
              std::vector<Vec3> e;
              TopTools_IndexedDataMapOfShapeListOfShape vm;
              TopExp::MapShapesAndAncestors(o->shape, TopAbs_VERTEX, TopAbs_EDGE, vm);
              for (int i = 1; i <= vm.Extent(); ++i)
                if (vm.FindFromIndex(i).Extent() == 1) e.push_back(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(vm.FindKey(i)))));
              ends[id] = e;
            }
            std::set<ObjectId> chain{c.object(0)};
            std::vector<ObjectId> todo{c.object(0)};
            while (!todo.empty()) {
              ObjectId a = todo.back();
              todo.pop_back();
              for (auto& [b, eb] : ends) {
                if (chain.count(b)) continue;
                bool touch = false;
                for (auto& p : ends[a])
                  for (auto& q : eb)
                    if ((p - q).length() <= tol) {
                      if (smooth.empty() || smooth == "Position") touch = true;
                      else try {
                          const auto k = nurbs::curveContinuity(d.get(a)->shape, p, d.get(b)->shape, q);
                          if (k.angle <= 1 && (smooth != "Curvature" || k.curvatureRatio <= 0.05)) touch = true;
                        } catch (const std::exception&) {
                        }
                    }
                if (touch) chain.insert(b), todo.push_back(b);
              }
            }
            selectWhere(c, [chain](const Document&, const Object& o) { return chain.count(o.id) > 0; });
          },
          false});
}

}  // namespace ak
