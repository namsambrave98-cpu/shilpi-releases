// Shaping by hand: corners and edges of solids, a curve's direction handle, editing at a fixed
// length, mirror symmetry with smooth joints, profiles lined up, and carrying curves from a flat
// pattern back to its surface.
#include <akriti/corners.hpp>
#include <akriti/mesh.hpp>
#include <akriti/modelling.hpp>
#include <akriti/nurbs.hpp>

#include "curve_chain.hpp"
#include "nurbs_core.hpp"
#include "xform.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <ShapeFix_Face.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_NurbsConvert.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepLib.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRep_Tool.hxx>
#include <GeomConvert.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <Precision.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <map>
#include <set>

namespace ak {

using namespace cmdutil;
using Opt = OptionSpec;
using xf::keyed;
using Next = std::optional<InputSpec>;

namespace corners {

namespace {
TopTools_IndexedMapOfShape vertices(const TopoDS_Shape& s) {
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(s, TopAbs_VERTEX, m);
  return m;
}
}  // namespace

std::vector<Vec3> of(const TopoDS_Shape& s) {
  std::vector<Vec3> p;
  const auto m = vertices(s);
  for (int i = 1; i <= m.Extent(); ++i) p.push_back(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(m(i)))));
  return p;
}

int nearest(const TopoDS_Shape& s, const Vec3& p) {
  int best = -1, i = 0;
  double d = 1e300;
  for (auto& q : of(s)) {
    if ((q - p).length() < d) d = (q - p).length(), best = i;
    ++i;
  }
  if (best < 0) throw GeometryError("it has no corners");
  return best;
}

// Faces put together again: a solid when they close.
static TopoDS_Shape together(const std::vector<TopoDS_Shape>& faces, bool solid, double tol) {
  if (faces.size() == 1 && !solid) return faces[0];
  BRepBuilderAPI_Sewing sew(tol);
  for (auto& f : faces) sew.Add(f);
  sew.Perform();
  const TopoDS_Shape r = sew.SewedShape();
  if (!solid) return r;
  if (sew.NbFreeEdges() > 0) throw GeometryError("the faces no longer close after that move");
  TopExp_Explorer e(r, TopAbs_SHELL);
  if (!e.More()) throw GeometryError("the faces no longer close after that move");
  BRepBuilderAPI_MakeSolid ms(TopoDS::Shell(e.Current()));
  if (!ms.IsDone()) throw GeometryError("the faces no longer make a solid after that move");
  TopoDS_Solid so = ms.Solid();
  BRepLib::OrientClosedSolid(so);
  return so;
}

static TopoDS_Shape remade(const TopoDS_Shape& s, const std::vector<int>& which, const std::function<Vec3(const Vec3&)>& to, const gp_Trsf* rigid) {
  const auto vm = vertices(s);
  std::set<int> moved;
  for (int i : which) {
    if (i < 0 || i >= vm.Extent()) throw GeometryError("no such corner");
    moved.insert(i + 1);
  }
  if (moved.empty()) return s;
  auto goesTo = [&](const TopoDS_Vertex& v) { return to(occ::toVec(BRep_Tool::Pnt(v))) - occ::toVec(BRep_Tool::Pnt(v)); };
  auto goes = [&](const TopoDS_Vertex& v) { return moved.count(vm.FindIndex(v)) > 0; };
  TopTools_IndexedMapOfShape em;
  TopExp::MapShapes(s, TopAbs_EDGE, em);
  std::map<int, TopoDS_Edge> fresh;  // edges that change
  for (int i = 1; i <= em.Extent(); ++i) {
    const TopoDS_Edge e = TopoDS::Edge(em(i).Oriented(TopAbs_FORWARD));
    const TopoDS_Vertex a = TopExp::FirstVertex(e), b = TopExp::LastVertex(e);
    if (a.IsNull() || b.IsNull() || (!goes(a) && !goes(b))) continue;
    if (BRep_Tool::Degenerated(e)) throw GeometryError("the tip of a cone or a ball cannot be moved");
    const Vec3 da = goes(a) ? goesTo(a) : Vec3{}, db = goes(b) ? goesTo(b) : Vec3{};
    const bool wholly = a.IsSame(b) || goes(a) == goes(b);
    if (wholly && rigid) {
      fresh[i] = TopoDS::Edge(e.Moved(TopLoc_Location(*rigid)));
      continue;
    }
    BRepAdaptor_Curve c(e);
    if (c.GetType() == GeomAbs_Line) {
      const gp_Pnt p = occ::P(occ::toVec(BRep_Tool::Pnt(a)) + da), q = occ::P(occ::toVec(BRep_Tool::Pnt(b)) + db);
      if (p.Distance(q) < 1e-6) throw GeometryError("an edge would shrink to nothing");
      fresh[i] = BRepBuilderAPI_MakeEdge(p, q).Edge();
      continue;
    }
    double u0, u1;
    const Handle(Geom_Curve) g = BRep_Tool::Curve(e, u0, u1);
    Handle(Geom_BSplineCurve) n = GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(g, u0, u1));
    // Each control point goes as far as its own place along the edge says.
    double at = 0;
    const double x0 = n->FirstParameter(), x1 = n->LastParameter();
    for (int k = 1; k <= n->NbPoles(); ++k) {
      double sum = 0;
      int left = k;
      for (int q = 1; q <= n->Degree(); ++q) sum += n->KnotSequence()(left + q);
      at = (sum / n->Degree() - x0) / (x1 - x0);
      // Wholly moved: every control point goes by the same map as the corners.
      n->SetPole(k, occ::P(wholly ? to(occ::toVec(n->Pole(k))) : occ::toVec(n->Pole(k)) + da * (1 - at) + db * at));
    }
    fresh[i] = BRepBuilderAPI_MakeEdge(n).Edge();
  }
  std::vector<TopoDS_Shape> faces;
  for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next()) {
    const TopoDS_Face f = TopoDS::Face(x.Current());
    bool any = false, all = true;
    for (TopExp_Explorer e(f, TopAbs_EDGE); e.More(); e.Next()) any |= fresh.count(em.FindIndex(e.Current())) > 0;
    for (TopExp_Explorer v(f, TopAbs_VERTEX); v.More(); v.Next()) all &= goes(TopoDS::Vertex(v.Current()));
    if (!any) {
      faces.push_back(f);
      continue;
    }
    if (all && rigid) {
      faces.push_back(f.Moved(TopLoc_Location(*rigid)));
      continue;
    }
    // The borders again, the outer one first.
    const TopoDS_Wire outer = BRepTools::OuterWire(f);
    std::vector<TopoDS_Wire> wires;
    std::vector<TopoDS_Shape> sides;
    std::vector<Vec3> border;
    auto wire = [&](const TopoDS_Wire& w, bool first) {
      BRepBuilderAPI_MakeWire mw;
      for (BRepTools_WireExplorer e(w, f); e.More(); e.Next()) {
        const int k = em.FindIndex(e.Current());
        const TopoDS_Edge n = fresh.count(k) ? fresh[k] : TopoDS::Edge(em(k).Oriented(TopAbs_FORWARD));
        mw.Add(n);
        if (!mw.IsDone()) throw GeometryError("a face could not follow that move");
        if (!first) continue;
        sides.push_back(n);
        BRepAdaptor_Curve c(n);
        const int steps = c.GetType() == GeomAbs_Line ? 1 : 12;
        for (int q = 0; q <= steps; ++q) border.push_back(occ::toVec(c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * q / steps)));
      }
      wires.push_back(mw.Wire());
    };
    wire(outer, true);
    for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next())
      if (!w.Current().IsSame(outer)) wire(TopoDS::Wire(w.Current()), false);
    Vec3 mid, n;
    for (auto& p : border) mid += p / double(border.size());
    double size = 0;
    for (auto& p : border) size = std::max(size, (p - mid).length());
    for (std::size_t i = 0; i < border.size(); ++i)
      for (std::size_t j = i + 1; j < border.size(); ++j) {
        const Vec3 c = (border[i] - mid).cross(border[j] - mid);
        if (c.length() > n.length()) n = c;
      }
    if (n.length() < 1e-9 * size * size) throw GeometryError("a face would shrink to a line");
    n = n.normalized();
    bool flat = BRepAdaptor_Surface(f).GetType() == GeomAbs_Plane;
    for (auto& p : border) flat = flat && std::abs((p - mid).dot(n)) < 1e-6 * (1 + size);
    TopoDS_Shape now;
    if (flat) {
      // A hole cut through a face stays where it is: it has to lie in the face's new plane still.
      for (std::size_t k = 1; k < wires.size(); ++k)
        for (TopExp_Explorer v(wires[k], TopAbs_VERTEX); v.More(); v.Next())
          if (std::abs((occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(v.Current()))) - mid).dot(n)) > 1e-6 * (1 + size))
            throw GeometryError("that would tilt a face with a hole in it, and the hole cannot follow; remove the hole first");
      BRepBuilderAPI_MakeFace mf(gp_Pln(occ::P(mid), occ::D(n)), wires[0], true);
      for (std::size_t k = 1; k < wires.size() && mf.IsDone(); ++k) mf.Add(wires[k]);
      if (!mf.IsDone()) throw GeometryError("a face could not follow that move");
      // Which way round each hole's border runs is set by where it lies, not by how it was collected.
      ShapeFix_Face round(mf.Face());
      round.FixOrientation();
      now = round.Face();
    } else {
      if (wires.size() > 1 || sides.size() < 3 || sides.size() > 4) throw GeometryError("a face with more than four sides, or with a hole in it, would have to twist; move more corners together");
      now = srf::edgeSrf(sides);
    }
    faces.push_back(now);
  }
  const bool solid = TopExp_Explorer(s, TopAbs_SOLID).More();
  return together(faces, solid, 1e-4);
}
TopoDS_Shape move(const TopoDS_Shape& s, const std::vector<int>& which, const gp_Trsf& by) {
  return remade(s, which, [&](const Vec3& p) { return occ::toVec(occ::P(p).Transformed(by)); }, &by);
}
TopoDS_Shape moveBy(const TopoDS_Shape& s, const std::vector<int>& which, const std::function<Vec3(const Vec3&)>& to) { return remade(s, which, to, nullptr); }
TopoDS_Shape move(const TopoDS_Shape& s, const std::vector<int>& which, const Vec3& delta) {
  if (delta.length() < 1e-12) return s;
  gp_Trsf t;
  t.SetTranslation(occ::V(delta));
  return move(s, which, t);
}

}  // namespace corners

namespace {

bool curveOne(const Object& o) { return isCurve(o) && !o.cage && nurbs::isCurveShape(o.shape) && TopExp_Explorer(o.shape, TopAbs_EDGE).More(); }

void put(CommandContext& c, ObjectId id, const TopoDS_Shape& s, const std::string& tag) {
  Object o = *c.doc().get(id);
  o.shape = s, o.names = isCurve(o) ? FaceNames{} : nameFresh(s, nextTag(tag));
  c.doc().replace(id, o);
  c.created.push_back(id);
}

// Moves the control points of a curve as gently as it can so that some things come true.
class PoleSolver {
 public:
  explicit PoleSolver(int n) : n_(n), k_(std::size_t(n * n), 0.0) {
    // Gentle: neighbours move alike, and little.
    for (int i = 0; i + 2 < n; ++i)
      for (auto [a, x] : {std::pair{0, 1.0}, {1, -2.0}, {2, 1.0}})
        for (auto [b, y] : {std::pair{0, 1.0}, {1, -2.0}, {2, 1.0}}) at(i + a, i + b) += x * y;
    for (int i = 0; i < n; ++i) at(i, i) += 0.02;
  }
  // sum of row[i] . move[i] = value
  void want(std::vector<Vec3> row, double value) { rows_.push_back(std::move(row)), value_.push_back(value); }
  void wantPoint(const std::vector<double>& weights, const Vec3& v) {
    for (int k = 0; k < 3; ++k) {
      std::vector<Vec3> r;
      for (double w : weights) r.push_back(k == 0 ? Vec3{w, 0, 0} : k == 1 ? Vec3{0, w, 0} : Vec3{0, 0, w});
      want(r, k == 0 ? v.x : k == 1 ? v.y : v.z);
    }
  }
  std::vector<Vec3> solve() {
    // K move = A^T m and A move = value: first K^-1 A^T, then the small system for m.
    const std::size_t m = rows_.size();
    std::vector<std::vector<Vec3>> y;
    for (auto& r : rows_) y.push_back(through(r));
    std::vector<double> s(m * m), b = value_;
    for (std::size_t i = 0; i < m; ++i) {
      for (std::size_t j = 0; j < m; ++j)
        for (int q = 0; q < n_; ++q) s[i * m + j] += rows_[i][std::size_t(q)].dot(y[j][std::size_t(q)]);
      s[i * m + i] *= 1 + 1e-12;
    }
    gauss(s, b, m);
    std::vector<Vec3> d(std::size_t(n_), Vec3{});
    for (std::size_t j = 0; j < m; ++j)
      for (int q = 0; q < n_; ++q) d[std::size_t(q)] += y[j][std::size_t(q)] * b[j];
    return d;
  }

 private:
  double& at(int i, int j) { return k_[std::size_t(i * n_ + j)]; }
  std::vector<Vec3> through(const std::vector<Vec3>& r) {
    std::vector<Vec3> out(r.size());
    for (int k = 0; k < 3; ++k) {
      auto a = k_;
      std::vector<double> b;
      for (auto& v : r) b.push_back(k == 0 ? v.x : k == 1 ? v.y : v.z);
      gauss(a, b, std::size_t(n_));
      for (std::size_t i = 0; i < r.size(); ++i) (k == 0 ? out[i].x : k == 1 ? out[i].y : out[i].z) = b[i];
    }
    return out;
  }
  static void gauss(std::vector<double>& a, std::vector<double>& b, std::size_t n) {
    for (std::size_t c = 0; c < n; ++c) {
      std::size_t p = c;
      for (std::size_t r = c + 1; r < n; ++r)
        if (std::abs(a[r * n + c]) > std::abs(a[p * n + c])) p = r;
      if (std::abs(a[p * n + c]) < 1e-300) throw GeometryError("the curve cannot do that; it may need more control points (Rebuild)");
      if (p != c) {
        for (std::size_t q = 0; q < n; ++q) std::swap(a[p * n + q], a[c * n + q]);
        std::swap(b[p], b[c]);
      }
      for (std::size_t r = c + 1; r < n; ++r) {
        const double f = a[r * n + c] / a[c * n + c];
        if (f == 0) continue;
        for (std::size_t q = c; q < n; ++q) a[r * n + q] -= f * a[c * n + q];
        b[r] -= f * b[c];
      }
    }
    for (std::size_t c = n; c-- > 0;) {
      for (std::size_t q = c + 1; q < n; ++q) b[c] -= a[c * n + q] * b[q];
      b[c] /= a[c * n + c];
    }
  }
  int n_;
  std::vector<double> k_;
  std::vector<std::vector<Vec3>> rows_;
  std::vector<double> value_;
};

// What each control point counts for at u, and how that changes.
void pullOf(const Handle(Geom_BSplineCurve)& c, double u, std::vector<double>& w, std::vector<double>& d) {
  const int n = c->NbPoles();
  w.assign(std::size_t(n), 0.0), d.assign(std::size_t(n), 0.0);
  // One control point at a time, on a copy that is flat but for that one.
  Handle(Geom_BSplineCurve) t = Handle(Geom_BSplineCurve)::DownCast(c->Copy());
  for (int i = 1; i <= n; ++i) t->SetPole(i, gp_Pnt(0, 0, 0));
  for (int i = 1; i <= n; ++i) {
    t->SetPole(i, gp_Pnt(1, 0, 0));
    gp_Pnt p;
    gp_Vec v;
    t->D1(u, p, v);
    w[std::size_t(i - 1)] = p.X(), d[std::size_t(i - 1)] = v.X();
    t->SetPole(i, gp_Pnt(0, 0, 0));
  }
}

double lengthOf(const Handle(Geom_BSplineCurve)& c) { return geom::length(BRepBuilderAPI_MakeEdge(c).Edge()); }

// Every face as a spline surface with nothing trimmed away.
std::vector<Handle(Geom_BSplineSurface)> patches(const TopoDS_Shape& s) {
  std::vector<Handle(Geom_BSplineSurface)> out;
  for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next()) {
    Handle(Geom_BSplineSurface) b;
    const TopoDS_Face f = nurbs::faceNurbs(x.Current(), b);
    if (!nurbs::untrimmed(f)) throw GeometryError("every face has to be untrimmed for this; MoveEdge and MoveFace work on trimmed ones");
    out.push_back(b);
  }
  return out;
}
// Moves every control point that lies at one of these places.
TopoDS_Shape movePoles(const TopoDS_Shape& s, const std::vector<Vec3>& at, const Vec3& delta) {
  std::vector<TopoDS_Shape> faces;
  int k = 0;
  auto all = patches(s);
  for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next(), ++k) {
    auto& b = all[std::size_t(k)];
    for (int i = 1; i <= b->NbUPoles(); ++i)
      for (int j = 1; j <= b->NbVPoles(); ++j) {
        const Vec3 p = occ::toVec(b->Pole(i, j));
        for (auto& q : at)
          if ((p - q).length() < 1e-5) {
            b->SetPole(i, j, occ::P(p + delta));
            break;
          }
      }
    faces.push_back(BRepBuilderAPI_MakeFace(b, Precision::Confusion()).Face());
    if (x.Current().Orientation() == TopAbs_REVERSED) faces.back().Reverse();
  }
  return corners::together(faces, TopExp_Explorer(s, TopAbs_SOLID).More(), 1e-4);
}

InputSpec partInput(const std::string& prompt, bool edge) {
  InputSpec s = objs(prompt, [edge](const Object& o) { return hasFaces(o) || (edge && o.id == kNoObject && isCurve(o)); }, 1, false);
  (edge ? s.acceptEdges : s.acceptFaces) = true;
  s.fresh = true;
  return s;
}

}  // namespace

void registerShapingCommands(CommandRegistry& r) {
  // ---- corners, edges and faces
  auto mover = [&](const std::string& name, const std::string& help, bool edge, std::function<void(CommandContext&, ObjectId, const Vec3&)> run) {
    CommandDef d;
    d.name = name, d.group = "Solids", d.help = help, d.persona = Persona::Model;
    d.inputs = {partInput(edge ? "Edge to move" : "Face to move", edge), pt("Point to move from"), pt("Point to move to")};
    d.run = [run, edge](CommandContext& c) {
      const ObjectId ref = c.object(0);
      if (auto o = c.doc().get(refObject(ref)); !o || !hasFaces(*o)) throw GeometryError("pick a part of a surface, a polysurface or a solid, not of a mesh or a block");
      if (edge ? !isEdgeRef(ref) : !isFaceRef(ref) && c.doc().get(refObject(ref))->kind() != GeomKind::Surface) throw GeometryError(edge ? "pick one edge (click it, or type #object.eN)" : "pick one face (click it, or type #object.fN)");
      const Vec3 by = c.point(2) - c.point(1);
      if (by.length() < 1e-9) throw GeometryError("pick two different points");
      run(c, ref, by);
    };
    add(r, d);
  };
  {
    CommandDef d;
    d.name = "MoveEdge", d.group = "Solids", d.persona = Persona::Model;
    d.help = "Move edges of a solid or a joined surface; the faces around them follow (Several; Along keeps to one axis of the construction plane)";
    InputSpec pick = partInput("Edge to move", true);
    pick.options = {OptionSpec::toggle("Several", false, false), OptionSpec::list("Along", {"Any", "X", "Y", "Z"}, "Any")};
    d.inputs = {pick, pt("Point to move from"), pt("Point to move to")};
    d.next = [in = d.inputs](const Answers& a) -> std::optional<InputSpec> {
      for (std::size_t i = 0; i < in.size(); ++i)
        if (const std::string key = std::to_string(i); !a.has(key)) {
          InputSpec s = in[i];
          s.key = key;
          if (i == 0 && a.on("Several")) s.repeat = true, s.prompt = "Edges to move";
          if (i > 0) s.options = {in[0].options[1]};
          return s;
        }
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      Vec3 by = c.point(2) - c.point(1);
      const std::string along = c.a().opt("Along");
      const Plane cp = c.cplane();
      if (along == "X" || along == "Y" || along == "Z") {
        const Vec3 axis = along == "X" ? cp.xAxis : along == "Y" ? cp.yAxis : cp.normal();
        by = axis * by.dot(axis);
      }
      if (by.length() < 1e-9) throw GeometryError("pick two different points");
      std::map<ObjectId, std::set<int>> v;   // the corners that move, per object
      for (auto ref : c.objects(0)) {
        const auto o = c.doc().get(refObject(ref));
        if (!o || !hasFaces(*o)) throw GeometryError("pick a part of a surface, a polysurface or a solid, not of a mesh or a block");
        if (!isEdgeRef(ref)) throw GeometryError("pick edges (click them, or type #object.eN)");
        for (auto& p : corners::of(shapeOfRef(c.doc(), ref))) v[o->id].insert(corners::nearest(o->shape, p));
      }
      for (auto& [id, k] : v) put(c, id, corners::move(c.doc().get(id)->shape, {k.begin(), k.end()}, by), "moveedge");
    };
    add(r, std::move(d));
  }
  add(r, {"FoldFace", {}, "Turn faces of a solid or a joined surface about an axis; the faces around follow", "Solids", Persona::Model,
          {partInput("Faces to fold", false), pt("Start of the axis"), pt("End of the axis"),
           measuring(num("Angle in degrees", "15"), InputSpec::Measure::Angle)}, [](CommandContext& c) {
            const Vec3 a = c.point(1), d = c.point(2) - a;
            if (d.length() < 1e-9) throw GeometryError("pick two different points for the axis");
            gp_Trsf t;
            t.SetRotation(gp_Ax1(occ::P(a), occ::D(d)), c.number(3) * M_PI / 180);
            std::map<ObjectId, std::set<int>> v;
            for (auto ref : c.objects(0)) {
              const auto o = c.doc().get(refObject(ref));
              if (!o || !corners::holds(*o) || !isFaceRef(ref)) throw GeometryError("pick faces of a solid or a joined surface (click them, or type #object.fN)");
              for (auto& p : corners::of(shapeOfRef(c.doc(), ref))) v[o->id].insert(corners::nearest(o->shape, p));
            }
            for (auto& [id, k] : v) put(c, id, corners::move(c.doc().get(id)->shape, {k.begin(), k.end()}, t), "foldface");
          }});
  mover("MoveUntrimmedEdge", "Move an edge of untrimmed surfaces; the control points further in stay", true, [](CommandContext& c, ObjectId ref, const Vec3& by) {
    const TopoDS_Shape s = c.doc().get(refObject(ref))->shape;
    const auto e = shapeOfRef(c.doc(), ref);
    // The rows of control points that make this edge, on whichever faces have it as a side.
    std::vector<Vec3> at;
    const Vec3 mid = geom::centroid(e);
    for (auto& b : patches(s)) {
      const int nu = b->NbUPoles(), nv = b->NbVPoles();
      double u0, u1, v0, v1;
      b->Bounds(u0, u1, v0, v1);
      for (int side = 0; side < 4; ++side) {
        const Handle(Geom_Curve) iso = side == 0 ? b->UIso(u0) : side == 1 ? b->UIso(u1) : side == 2 ? b->VIso(v0) : b->VIso(v1);
        const double a = iso->FirstParameter(), z = iso->LastParameter();
        if (iso->Value(a).Distance(iso->Value((a + z) / 2)) < 1e-7) continue;
        const TopoDS_Edge i = BRepBuilderAPI_MakeEdge(iso).Edge();
        bool same = (geom::centroid(i) - mid).length() < 1e-4 && std::abs(geom::length(i) - geom::length(e)) < 1e-4;
        for (int k = 0; k <= 4 && same; ++k) same = geom::distance(e, geom::point(occ::toVec(iso->Value(a + (z - a) * k / 4))).shape) < 1e-4;
        if (!same) continue;
        for (int k = 1; k <= (side < 2 ? nv : nu); ++k) at.push_back(occ::toVec(side == 0 ? b->Pole(1, k) : side == 1 ? b->Pole(nu, k) : side == 2 ? b->Pole(k, 1) : b->Pole(k, nv)));
      }
    }
    if (at.empty()) throw GeometryError("that edge is not a whole side of a surface");
    put(c, refObject(ref), movePoles(s, at, by), "moveedge");
  });
  mover("MoveUntrimmedFace", "Move a face of untrimmed surfaces; the control points of its neighbours follow at the joints", false, [](CommandContext& c, ObjectId ref, const Vec3& by) {
    const TopoDS_Shape s = c.doc().get(refObject(ref))->shape;
    std::vector<Vec3> at;
    for (auto& b : patches(shapeOfRef(c.doc(), ref)))
      for (int i = 1; i <= b->NbUPoles(); ++i)
        for (int j = 1; j <= b->NbVPoles(); ++j) at.push_back(occ::toVec(b->Pole(i, j)));
    put(c, refObject(ref), movePoles(s, at, by), "moveface");
  });

  // ---- curves
  {
    CommandDef d;
    d.name = "HBar", d.group = "Curves", d.help = "Change a curve's direction at a point with a handle; the point stays", d.persona = Persona::Model;
    d.inputs = {obj1("Curve", curveOne), pt("Point on the curve"), pt("End of the handle: its direction and length")};
    d.next = [](const Answers& a) -> Next {
      if (!a.has("curve")) return keyed(obj1("Curve", curveOne), "curve");
      const TopoDS_Shape s = a.doc.get(refObject(a.object("curve")))->shape;
      InputSpec p = pt("Point on the curve");
      p.onShape = s;
      if (!a.has("at")) return keyed(p, "at");
      InputSpec q = pt("End of the handle: its direction and length");
      q.from = geom::closestPoint(s, a.point("at"));
      if (!a.has("to")) return keyed(q, "to");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      const ObjectId id = refObject(a.object("curve"));
      const auto n = nurbs::curveNurbs(c.doc().get(id)->shape);
      Handle(Geom_BSplineCurve) k = n->Degree() < 2 ? nurbs::curveNurbs(nurbs::changeDegree(c.doc().get(id)->shape, 3, 3, false)) : n;
      const double u = nurbs::nearestParameter(k, k->FirstParameter(), k->LastParameter(), occ::P(a.point("at")));
      gp_Pnt p;
      gp_Vec v;
      k->D1(u, p, v);
      const Vec3 h = a.point("to") - occ::toVec(p);
      if (h.length() < 1e-9) throw GeometryError("the handle needs a length");
      // A handle is a third of the change over one span, as on a Bezier curve.
      const double span = (k->LastParameter() - k->FirstParameter()) / std::max(1, k->NbKnots() - 1);
      std::vector<double> w, dw;
      pullOf(k, u, w, dw);
      PoleSolver s(k->NbPoles());
      s.wantPoint(w, {}), s.wantPoint(dw, h * (3 / span) - occ::toVec(v));
      const auto m = s.solve();
      for (int i = 1; i <= k->NbPoles(); ++i) k->SetPole(i, occ::P(occ::toVec(k->Pole(i)) + m[std::size_t(i - 1)]));
      put(c, id, nurbs::curveShape(k), "hbar");
    };
    add(r, d);
  }
  {
    CommandDef d;
    d.name = "FixedLengthCrvEdit", d.group = "Curves", d.help = "Pull a point of a curve somewhere else; its length and its ends stay", d.persona = Persona::Model;
    d.inputs = {obj1("Curve", curveOne), pt("Point on the curve"), pt("Where it goes")};
    d.next = [](const Answers& a) -> Next {
      if (!a.has("curve")) return keyed(obj1("Curve", curveOne), "curve");
      InputSpec p = pt("Point on the curve");
      p.onShape = a.doc.get(refObject(a.object("curve")))->shape;
      if (!a.has("at")) return keyed(p, "at");
      if (!a.has("to")) return keyed(pt("Where it goes"), "to");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      const ObjectId id = refObject(a.object("curve"));
      TopoDS_Shape s = c.doc().get(id)->shape;
      auto k = nurbs::curveNurbs(s);
      if (k->Degree() < 2) s = nurbs::changeDegree(s, 3, 3, false), k = nurbs::curveNurbs(s);
      for (int t = 0; t < 6 && k->NbPoles() < 12; ++t) s = nurbs::insertMidKnots(s), k = nurbs::curveNurbs(s);
      const double was = lengthOf(k), u0 = k->FirstParameter(), u1 = k->LastParameter();
      const double u = nurbs::nearestParameter(k, u0, u1, occ::P(a.point("at")));
      const Vec3 to = a.point("to"), p0 = occ::toVec(k->Value(u0)), p1 = occ::toVec(k->Value(u1));
      const bool first = (occ::toVec(k->Value(u)) - p0).length() < 1e-6, last = (occ::toVec(k->Value(u)) - p1).length() < 1e-6;
      const double least = first ? (to - p1).length() : last ? (to - p0).length() : (to - p0).length() + (to - p1).length();
      if (least > was) throw GeometryError("the curve is too short to reach there: it is " + fmt(was) + " " + unitName(c.doc().state().units) + " long");
      std::vector<double> w, dw, a0, a1, tmp;
      pullOf(k, u, w, dw), pullOf(k, u0, a0, tmp), pullOf(k, u1, a1, tmp);
      // Places to add up the length: how it grows with each control point.
      struct Gauss {
        std::vector<double> d;
        double h;
      };
      std::vector<Gauss> g;
      std::vector<double> knots;
      for (int i = 1; i <= k->NbKnots(); ++i) knots.push_back(k->Knot(i));
      for (std::size_t i = 0; i + 1 < knots.size(); ++i)
        for (auto [x, h] : {std::pair{-0.9061798459, 0.2369268851}, {-0.5384693101, 0.4786286705}, {0.0, 0.5688888889}, {0.5384693101, 0.4786286705}, {0.9061798459, 0.2369268851}}) {
          const double half = (knots[i + 1] - knots[i]) / 2, mid = (knots[i + 1] + knots[i]) / 2;
          Gauss q;
          pullOf(k, mid + half * x, tmp, q.d), q.h = h * half;
          g.push_back(std::move(q));
        }
      const int n = k->NbPoles();
      double sum = 0;
      std::vector<Vec3> grow;
      auto measure = [&] {
        sum = 0, grow.assign(std::size_t(n), Vec3{});
        for (auto& q : g) {
          Vec3 v;
          for (int i = 0; i < n; ++i) v += occ::toVec(k->Pole(i + 1)) * q.d[std::size_t(i)];
          const double l = v.length();
          sum += l * q.h;
          if (l > 1e-12)
            for (int i = 0; i < n; ++i) grow[std::size_t(i)] += v / l * (q.d[std::size_t(i)] * q.h);
        }
      };
      measure();
      const double goal = sum;  // the same sum before and after, so its small error cancels
      const Vec3 begin = occ::toVec(k->Value(u));
      double off = 1e300;
      // A straight piece has no way to bow by itself: a little push to one side starts it.
      const int stages = 8;
      for (int it = 0; it < 80; ++it) {
        const Vec3 aim = begin + (to - begin) * std::min(1.0, double(it + 1) / stages);
        measure();
        const Vec3 miss = aim - occ::toVec(k->Value(u));
        off = std::max(miss.length(), std::abs(goal - sum));
        if (it >= stages && off < 1e-7 * was) break;
        PoleSolver q(n);
        if (!first) q.wantPoint(a0, p0 - occ::toVec(k->Value(u0)));
        if (!last) q.wantPoint(a1, p1 - occ::toVec(k->Value(u1)));
        q.wantPoint(w, miss);
        q.want(grow, goal - sum);
        const auto m = q.solve();
        double most = 0;
        for (auto& v : m) most = std::max(most, v.length());
        const double f = most > was / 4 ? was / 4 / most : 1;
        for (int i = 1; i <= n; ++i) k->SetPole(i, occ::P(occ::toVec(k->Pole(i)) + m[std::size_t(i - 1)] * f));
      }
      if (off > 1e-4 * was) throw GeometryError("no smooth curve of that length was found; try a smaller move");
      put(c, id, nurbs::curveShape(k), "length");
      c.resultMessage = "Length " + fmt(lengthOf(k)) + " " + unitName(c.doc().state().units) + ", as before";
    };
    add(r, d);
  }
  add(r, {"AlignProfiles", {}, "Move and stretch a curve so that it is as long as another one in a direction", "Curves", Persona::Model,
          {obj1("Curve to change", isCurve), obj1("Curve to go by", isCurve), choice("Direction", {"X", "Y", "Z", "XY"}, "X")}, [](CommandContext& c) {
            const Plane p = c.cplane();
            auto range = [&](ObjectId id, const Vec3& d) {
              // Measured in a frame whose x axis is the direction.
              gp_Trsf t;
              t.SetTransformation(gp_Ax3(gp_Pnt(0, 0, 0), occ::D(std::abs(d.dot(p.normal())) > 0.9 ? p.xAxis : p.normal()), occ::D(d)));
              const BBox b = geom::boundingBox(shapeOfRef(c.doc(), id).Moved(TopLoc_Location(t)));
              return std::pair{b.min.x, b.max.x};
            };
            xf::Map m;
            const std::string way = c.text(2);
            TopoDS_Shape s = c.shapes(0)[0];
            for (auto [name, d] : {std::pair{'X', p.xAxis}, {'Y', p.yAxis}, {'Z', p.normal()}}) {
              if (way.find(name) == std::string::npos) continue;
              const auto [a0, a1] = range(c.object(0), d);
              const auto [b0, b1] = range(c.object(1), d);
              if (a1 - a0 < 1e-9 || b1 - b0 < 1e-9) throw GeometryError("one of the curves has no size in that direction");
              const double f = (b1 - b0) / (a1 - a0);
              const double lo = a0, base = b0;
              const Vec3 dir = d;
              s = srf::deform(s, [=](const Vec3& q) { return q + dir * ((q.dot(dir) - lo) * f + base - q.dot(dir)); }, 1);
            }
            put(c, refObject(c.object(0)), s, "align");
          }});

  {
    CommandDef d;
    d.name = "Symmetry", d.group = "Transform", d.help = "Mirror a curve or a surface so that the two halves join smoothly", d.persona = Persona::Model;
    auto fits = [](const Object& o) { return curveOne(o) || o.kind() == GeomKind::Surface; };
    d.inputs = {obj1("Curve end or surface edge", fits), pt("Start of the mirror line"), pt("End of the mirror line")};
    d.next = [fits](const Answers& a) -> Next {
      const std::vector<Opt> o{Opt::list("Continuity", {"None", "Position", "Tangency"}, "Tangency")};
      if (!a.has("object")) return keyed(obj1("Curve or surface to mirror", fits), "object", o);
      if (!a.has("a")) return keyed(pt("Start of the mirror line"), "a", o);
      if (!a.has("b")) return keyed(pt("End of the mirror line"), "b", o);
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      const ObjectId id = refObject(a.object("object"));
      const Vec3 o = a.point("a"), n = (a.point("b") - o).cross(c.cplane().normal()).normalized();
      if (n.length() < 0.5) throw GeometryError("pick two different points");
      const std::string how = a.opt("Continuity");
      const auto src = c.doc().get(id);
      TopoDS_Shape half = src->shape;
      auto on = [&](const Vec3& p) { return p - n * (p - o).dot(n); };
      if (how != "None") {
        if (isCurve(*src)) {
          auto k = nurbs::curveNurbs(half);
          if (how == "Tangency" && k->Degree() < 2) k = nurbs::curveNurbs(nurbs::changeDegree(half, 3, 3, false));
          const int m = k->NbPoles();
          const bool end = std::abs((occ::toVec(k->EndPoint()) - o).dot(n)) < std::abs((occ::toVec(k->StartPoint()) - o).dot(n));
          const int i = end ? m : 1, j = end ? m - 1 : 2;
          const Vec3 p = on(occ::toVec(k->Pole(i)));
          k->SetPole(i, occ::P(p));
          if (how == "Tangency") k->SetPole(j, occ::P(p + n * (occ::toVec(k->Pole(j)) - p).dot(n)));
          half = nurbs::curveShape(k);
        } else {
          Handle(Geom_BSplineSurface) b;
          TopoDS_Face f = nurbs::faceNurbs(half, b);
          if (!nurbs::untrimmed(f)) throw GeometryError("the surface has to be untrimmed; Continuity=None mirrors any");
          if (how == "Tangency" && (b->UDegree() < 2 || b->VDegree() < 2)) nurbs::faceNurbs(nurbs::changeDegree(half, std::max(3, b->UDegree()), std::max(3, b->VDegree()), false), b);
          const int nu = b->NbUPoles(), nv = b->NbVPoles();
          double best = 1e300;
          int side = 0;
          for (int q = 0; q < 4; ++q) {
            double away = 0;
            const int cnt = q < 2 ? nv : nu;
            for (int t = 1; t <= cnt; ++t) away += std::abs((occ::toVec(q == 0 ? b->Pole(1, t) : q == 1 ? b->Pole(nu, t) : q == 2 ? b->Pole(t, 1) : b->Pole(t, nv)) - o).dot(n)) / cnt;
            if (away < best) best = away, side = q;
          }
          for (int t = 1; t <= (side < 2 ? nv : nu); ++t) {
            const int i = side == 0 ? 1 : side == 1 ? nu : t, j = side == 2 ? 1 : side == 3 ? nv : t;
            const int i2 = side == 0 ? 2 : side == 1 ? nu - 1 : t, j2 = side == 2 ? 2 : side == 3 ? nv - 1 : t;
            const Vec3 p = on(occ::toVec(b->Pole(i, j)));
            b->SetPole(i, j, occ::P(p));
            if (how == "Tangency") b->SetPole(i2, j2, occ::P(p + n * (occ::toVec(b->Pole(i2, j2)) - p).dot(n)));
          }
          const bool rev = f.Orientation() == TopAbs_REVERSED;
          TopoDS_Face nf = BRepBuilderAPI_MakeFace(b, Precision::Confusion()).Face();
          half = rev ? nf.Reversed() : TopoDS_Shape(nf);
        }
        Object h = *src;
        h.shape = half;
        if (!isCurve(h)) h.names = nameFresh(half, nextTag("symmetry"));
        c.doc().replace(id, h);
      }
      c.created.push_back(xf::place(c, id, xf::Map::mirror(o, n), "symmetry"));
    };
    add(r, d);
  }

  // ---- flat patterns
  auto pattern = [](const Object& o) { return o.userText.count("Flattened from") > 0; };
  struct Laid {
    srf::FlatResult flat;
    ObjectPtr source, pattern;
    gp_Trsf there;  // from the pattern as first laid out to where it is now
  };
  auto laid = [](CommandContext& c, ObjectId id) {
    Laid l;
    l.pattern = c.doc().get(refObject(id));
    const auto& t = l.pattern->userText;
    const auto way = t.find("Flattened by");
    l.source = c.doc().get(ObjectId(std::strtoull(t.at("Flattened from").c_str(), nullptr, 10)));
    if (!l.source || !hasFaces(*l.source)) throw GeometryError("the surface it was flattened from is gone");
    l.flat = srf::flatten(l.source->shape, way == t.end() || way->second != "Smash");
    const auto a = corners::of(l.flat.flat), b = corners::of(l.pattern->shape);
    if (a.size() != b.size()) throw GeometryError("the surface or its pattern has changed since; flatten it again");
    // Three corners well apart tell how the pattern was moved.
    std::size_t i = 0, j = 0, k = 0;
    double far = 0, wide = 0;
    for (std::size_t q = 0; q < a.size(); ++q)
      if ((a[q] - a[i]).length() > far) far = (a[q] - a[i]).length(), j = q;
    for (std::size_t q = 0; q < a.size(); ++q)
      if ((a[q] - a[i]).cross(a[j] - a[i]).length() > wide) wide = (a[q] - a[i]).cross(a[j] - a[i]).length(), k = q;
    if (wide < 1e-9) {
      l.there.SetTranslation(occ::V(b[i] - a[i]));  // a round pattern has too few corners to show a turn
    } else {
      gp_Trsf x, y;
      x.SetTransformation(gp_Ax3(occ::P(a[i]), occ::D((a[j] - a[i]).cross(a[k] - a[i])), occ::D(a[j] - a[i])));
      y.SetTransformation(gp_Ax3(occ::P(b[i]), occ::D((b[j] - b[i]).cross(b[k] - b[i])), occ::D(b[j] - b[i])));
      l.there = y.Inverted() * x;
    }
    for (std::size_t q = 0; q < a.size(); ++q)
      if (wide > 1e-9 && (occ::toVec(occ::P(a[q]).Transformed(l.there)) - b[q]).length() > 0.01 + far * 1e-4) throw GeometryError("the surface or its pattern has changed since; flatten it again");
    return l;
  };
  add(r, {"SquishBack", {}, "Carry curves and points from a flat pattern back onto the surface it was made from", "Surfaces", Persona::Model,
          {obj1("Flat pattern (made by Squish or Smash)", pattern), objs("Curves and points on the pattern", [](const Object& o) { return isCurve(o) || o.kind() == GeomKind::Point; })},
          [laid](CommandContext& c) {
            const Laid l = laid(c, c.object(0));
            const gp_Trsf back = l.there.Inverted();
            const auto& t = l.flat.tris;
            auto up = [&](const Vec3& q) {
              const Vec3 p = occ::toVec(occ::P(q).Transformed(back));
              // The triangle it lies in, or the one it is least outside of.
              double best = -1e300;
              Vec3 out;
              for (auto& f : t) {
                const Vec3 &A = l.flat.laid[std::size_t(f[0])], &B = l.flat.laid[std::size_t(f[1])], &C = l.flat.laid[std::size_t(f[2])];
                const double den = (B.x - A.x) * (C.y - A.y) - (C.x - A.x) * (B.y - A.y);
                if (std::abs(den) < 1e-14) continue;
                const double v = ((p.x - A.x) * (C.y - A.y) - (C.x - A.x) * (p.y - A.y)) / den, w = ((B.x - A.x) * (p.y - A.y) - (p.x - A.x) * (B.y - A.y)) / den, u = 1 - v - w;
                const double in = std::min({u, v, w}) * std::sqrt(std::abs(den));
                if (in > best) {
                  best = in;
                  out = l.flat.from[std::size_t(f[0])] * u + l.flat.from[std::size_t(f[1])] * v + l.flat.from[std::size_t(f[2])] * w;
                  if (std::min({u, v, w}) >= 0) break;
                }
              }
              if (best < -1.0) throw GeometryError("something lies outside the pattern");
              return geom::closestPoint(l.source->shape, out);
            };
            for (auto id : c.objects(1)) {
              const auto o = c.doc().get(refObject(id));
              if (o->kind() == GeomKind::Point) {
                for (auto& p : corners::of(o->shape)) c.addResult(geom::point(up(p)));
                continue;
              }
              const Chain k(shapeOfRef(c.doc(), id));
              // Corners stay corners: one curve between each two.
              std::vector<double> at = k.kinks();
              at.insert(at.begin(), 0.0), at.push_back(k.end());
              std::sort(at.begin(), at.end());
              std::vector<TopoDS_Shape> parts;
              for (std::size_t i = 0; i + 1 < at.size(); ++i) {
                if (at[i + 1] - at[i] < 1e-9) continue;
                const double len = k.length(at[i], at[i + 1]), l0 = k.length(0, at[i]);
                const int n = 24;
                std::vector<Vec3> p;
                for (int q = 0; q <= n; ++q) p.push_back(up(k.point(k.atLength(l0 + len * q / n))));
                parts.push_back(geom::interpCurve(p, false).shape);
              }
              c.addResult(parts.size() > 1 ? geom::joinCurves(parts, 0.01) : NamedShape{parts.at(0), {}});
            }
          }});
  {
    CommandDef d{"SquishInfo", {}, "How much a flat pattern was stretched and squeezed", "Analyze", Persona::Model, {obj1("Flat pattern (made by Squish or Smash)", pattern)}, [laid](CommandContext& c) {
                   const Laid l = laid(c, c.object(0));
                   const double a = geom::area(l.source->shape), b = geom::area(l.pattern->shape);
                   double most = 0, least = 0;
                   for (auto& f : l.flat.tris)
                     for (int k = 0; k < 3; ++k) {
                       const auto i = std::size_t(f[std::size_t(k)]), j = std::size_t(f[std::size_t((k + 1) % 3)]);
                       const double was = (l.flat.from[i] - l.flat.from[j]).length();
                       if (was < 1e-9) continue;
                       const double x = (l.flat.laid[i] - l.flat.laid[j]).length() / was - 1;
                       most = std::max(most, x), least = std::min(least, x);
                     }
                   c.print("Area: " + fmt(a) + " " + unitName(c.doc().state().units) + "2 on the surface, " + fmt(b) + " " + unitName(c.doc().state().units) + "2 flat (" + (b >= a ? "+" : "") + fmt((b / a - 1) * 100, 2) + "%)");
                   c.print("Stretched by up to " + fmt(most * 100, 2) + "%, squeezed by up to " + fmt(-least * 100, 2) + "%");
                   c.resultMessage = "Made from object " + std::to_string(l.source->id);
                 }};
    d.modifiesDocument = false;
    add(r, d);
  }

  // ---- notes on objects and the model
  add(r, {"Hyperlink", {}, "Tie a web address or a file to objects (empty takes it away)", "Drafting", Persona::All, {objs("Objects"), text("Address", " ")}, [](CommandContext& c) {
            std::string t = c.text(1);
            while (!t.empty() && t.back() == ' ') t.pop_back();
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(refObject(id));
              if (t.empty()) o.userText.erase("Hyperlink");
              else o.userText["Hyperlink"] = t;
              c.doc().replace(o.id, o);
            }
            c.resultMessage = t.empty() ? "Links taken away" : "Linked to " + t;
          }});
}

}  // namespace ak
