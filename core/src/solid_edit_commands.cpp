// More commands for solids and surfaces: rounding and bevelling picked edges, bosses and ribs,
// push-pull, merging faces, cutting with curves, variable offsets and blends, tweening, and
// measuring clashes, floating bodies and cut volumes.
#include <akriti/annotation.hpp>
#include <sstream>
#include <gp_Pnt2d.hxx>
#include <TColgp_Array1OfPnt2d.hxx>
#include "curve_chain.hpp"
#include "nurbs_core.hpp"
#include "xform.hpp"

#include <akriti/subd.hpp>
#include <akriti/hatching.hpp>
#include <akriti/modelling.hpp>
#include <akriti/nurbs.hpp>
#include <akriti/surfaces.hpp>

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_BuilderAlgo.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepClass3d_SolidExplorer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepLib.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepTools.hxx>
#include <BRepTools_ReShape.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_Surface.hxx>
#include <Precision.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <map>
#include <set>

namespace ak {

using namespace cmdutil;
using Opt = OptionSpec;
using xf::keyed;
using Next = std::optional<InputSpec>;

namespace {

double tolOf(const Document& d) { return std::max(d.state().absoluteTolerance, 1e-4); }
bool faceOne(const Object& o) { return o.kind() == GeomKind::Surface; }
std::vector<TopoDS_Face> facesOf(const TopoDS_Shape& s) {
  std::vector<TopoDS_Face> f;
  for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next()) f.push_back(TopoDS::Face(x.Current()));
  return f;
}
void put(CommandContext& c, ObjectId id, const TopoDS_Shape& s, const std::string& tag) {
  Object o = *c.doc().get(id);
  o.shape = s, o.names = nameFresh(s, nextTag(tag));
  c.doc().replace(id, o);
  c.created.push_back(id);
}
ObjectId addLike(CommandContext& c, const Object& src, const TopoDS_Shape& s, const std::string& tag) {
  Object o = src;
  o.id = kNoObject, o.shape = s, o.names = nameFresh(s, nextTag(tag)), o.history.reset(), o.mapping.reset(), o.faceMaterials.clear();
  const ObjectId id = c.doc().add(std::move(o));
  c.created.push_back(id);
  return id;
}

// Filters see a picked edge or face as an object without a number.
bool edgeOrFaces(const Object& o) { return hasFaces(o) || (o.id == kNoObject && isCurve(o)); }
bool faceOrSolid(const Object& o) { return isSolid(o) || (o.id == kNoObject && hasFaces(o)); }

InputSpec edgesInput(const std::string& prompt) {
  InputSpec s = objs(prompt, edgeOrFaces);
  s.acceptEdges = true, s.fresh = true;
  return s;
}
InputSpec faceInput(const std::string& prompt, int least = 1, bool many = false) {
  InputSpec s = objs(prompt, hasFaces, least, many);
  s.acceptFaces = true, s.fresh = true;
  return s;
}
// A distance that a click can give too, measured square to the face picked first.
InputSpec distanceFromFace() {
  InputSpec s = num("Distance (negative: inwards)", "5");
  s.alongFace = 0;
  return s;
}
void needFaces(const Document& d, ObjectId ref) {
  if (auto o = d.get(refObject(ref)); !o || !hasFaces(*o)) throw GeometryError("pick a surface, polysurface or solid, not a mesh or a block");
}
// The face a pick stands for: a face of an object, or a surface with just one.
TopoDS_Face pickedFace(CommandContext& c, ObjectId ref) {
  needFaces(c.doc(), ref);
  const auto f = facesOf(shapeOfRef(c.doc(), ref));
  if (f.size() != 1) throw GeometryError("pick one face (click it, or type #object.fN)");
  return f[0];
}
// Its flat plane, facing out of the object.
Plane flatPlane(const TopoDS_Face& f) {
  BRepAdaptor_Surface a(f);
  if (a.GetType() != GeomAbs_Plane) throw GeometryError("the face has to be flat");
  const auto fr = srf::frameAt(f, geom::centroid(f));
  Plane p;
  const gp_Ax3 ax = a.Plane().Position();
  p.origin = geom::centroid(f), p.xAxis = occ::toVec(ax.XDirection());
  p.yAxis = fr.normal.normalized().cross(p.xAxis).normalized();
  return p;
}

NamedShape freshShape(const TopoDS_Shape& s, const char* tag) { return {s, nameFresh(s, nextTag(tag))}; }

// Picked edges by object; a whole object stands for all of its edges.
std::map<ObjectId, std::vector<TopoDS_Edge>> edgesOf(CommandContext& c, const std::vector<ObjectId>& refs) {
  std::map<ObjectId, std::vector<TopoDS_Edge>> out;
  for (auto ref : refs) {
    needFaces(c.doc(), ref);
    auto& v = out[refObject(ref)];
    if (isEdgeRef(ref)) v.push_back(TopoDS::Edge(shapeOfRef(c.doc(), ref)));
    if (isFaceRef(ref)) {   // a face stands for all the edges round it
      TopTools_IndexedMapOfShape round;
      TopExp::MapShapes(shapeOfRef(c.doc(), ref), TopAbs_EDGE, round);
      for (int i = 1; i <= round.Extent(); ++i)
        if (std::none_of(v.begin(), v.end(), [&](const TopoDS_Edge& e) { return e.IsSame(round(i)); }))
          if (const TopoDS_Edge e = TopoDS::Edge(round(i)); !BRep_Tool::Degenerated(e)) v.push_back(e);
    }
  }
  return out;
}
NamedShape bevelled(const NamedShape& s, const std::vector<TopoDS_Edge>& edges, double r, double r2, bool chamfer) {
  if (!(r > 0) || r2 < 0) throw GeometryError(chamfer ? "the distance must be more than zero" : "the radius must be more than zero");
  if (edges.empty()) return chamfer ? geom::chamfer(s, r) : geom::fillet(s, r);
  const std::string tag = nextTag(chamfer ? "chamfer" : "fillet");
  if (chamfer) {
    BRepFilletAPI_MakeChamfer m(s.shape);
    TopTools_IndexedDataMapOfShapeListOfShape near;
    TopExp::MapShapesAndAncestors(s.shape, TopAbs_EDGE, TopAbs_FACE, near);
    for (auto& e : edges) {
      if (r2 > 0 && near.Contains(e)) m.Add(r, r2, e, TopoDS::Face(near.FindFromKey(e).First()));
      else m.Add(r, e);
    }
    m.Build();
    if (!m.IsDone()) throw GeometryError("the chamfer failed; try a smaller distance");
    return {m.Shape(), propagateNames({s}, m.Shape(), &m, tag)};
  }
  BRepFilletAPI_MakeFillet m(s.shape);
  for (auto& e : edges) {
    if (r2 > 0 && std::abs(r2 - r) > 1e-9) m.Add(r, r2, e);
    else m.Add(r, e);
  }
  m.Build();
  if (!m.IsDone()) throw GeometryError("the fillet failed; try a smaller radius");
  return {m.Shape(), propagateNames({s}, m.Shape(), &m, tag)};
}

// Every edge with its own radius or distance.
NamedShape bevelledEach(const NamedShape& s, const std::vector<std::pair<TopoDS_Edge, double>>& edges, bool chamfer) {
  for (auto& [e, r] : edges)
    if (!(r > 0)) throw GeometryError(chamfer ? "the distances must be more than zero" : "the radii must be more than zero");
  const std::string tag = nextTag(chamfer ? "chamfer" : "fillet");
  auto done = [&](BRepBuilderAPI_MakeShape& m) -> NamedShape {
    m.Build();
    if (!m.IsDone()) throw GeometryError(chamfer ? "the chamfer failed; try smaller distances" : "the fillet failed; try smaller radii");
    return {m.Shape(), propagateNames({s}, m.Shape(), &m, tag)};
  };
  if (chamfer) {
    BRepFilletAPI_MakeChamfer m(s.shape);
    for (auto& [e, r] : edges) m.Add(r, e);
    return done(m);
  }
  BRepFilletAPI_MakeFillet m(s.shape);
  for (auto& [e, r] : edges) {
    // Edges that run on from one another share one rounding: give the pieces one radius each through the law.
    if (const int ic = m.Contour(e); ic > 0) m.SetRadius(r, ic, e);
    else m.Add(r, e);
  }
  return done(m);
}

// Merging faces of a SubD works on its cage, so that it stays a SubD. `picked` are cage faces;
// `flat` merges only neighbours that lie in one plane (with one face picked, all of them round it).
// Returns how many faces went.
int mergeCageFaces(CommandContext& c, ObjectId id, const std::vector<ObjectId>& refs, bool flat) {
  Object o = *c.doc().get(id);
  const SubD cage = o.subd->cage;
  const subd::Net net(cage);
  std::set<int> picked;
  for (auto ref : refs) {
    if (!isFaceRef(ref)) {
      for (std::size_t f = 0; f < cage.f.size(); ++f) picked.insert(int(f));
      continue;
    }
    const std::size_t k = std::size_t(refEdge(ref) - 1);
    if (k < o.subd->faceOf.size() && o.subd->faceOf[k] >= 0) picked.insert(o.subd->faceOf[k]);
  }
  auto plane = [&](int f, Vec3& n, Vec3& mid) {
    const auto& q = cage.f[std::size_t(f)];
    n = {}, mid = {};
    for (std::size_t i = 0; i < q.size(); ++i) {
      const Vec3 a = cage.v[std::size_t(q[i])], b = cage.v[std::size_t(q[(i + 1) % q.size()])];
      n += a.cross(b);
      mid += a / double(q.size());
    }
    n = n.normalized();
  };
  double size = 0;
  for (const auto& v : cage.v) size = std::max(size, (v - cage.v[0]).length());
  auto level = [&](int f, int g) {
    Vec3 n, m, n2, m2;
    plane(f, n, m), plane(g, n2, m2);
    return n.dot(n2) > 1 - 1e-9 && std::abs((m2 - m).dot(n)) < 1e-7 * std::max(1.0, size);
  };
  if (flat && picked.size() == 1) {
    std::vector<int> todo{*picked.begin()};
    for (std::size_t i = 0; i < todo.size(); ++i)
      for (int e : net.faceEdges[std::size_t(todo[i])])
        for (int g : net.edgeFaces[std::size_t(e)])
          if (!picked.count(g) && level(todo[0], g)) picked.insert(g), todo.push_back(g);
  }
  std::set<int> shared;
  for (std::size_t e = 0; e < net.edges.size(); ++e) {
    const auto& fs = net.edgeFaces[e];
    if (fs.size() == 2 && picked.count(fs[0]) && picked.count(fs[1]) && (!flat || level(fs[0], fs[1]))) shared.insert(int(e));
  }
  if (shared.empty()) return 0;
  const SubD merged = subd::dissolved(cage, shared);
  subd::reshape(o, merged);
  o.history.reset();
  c.doc().replace(id, o);
  return int(cage.f.size() - merged.f.size());
}

// A flat region pushed along a direction until it meets an object, and joined to it.
TopoDS_Shape grown(const TopoDS_Shape& region, Vec3 dir, const TopoDS_Shape& target, double taper, bool join) {
  BBox b = geom::boundingBox(target);
  b.add(geom::boundingBox(region));
  const double far = b.diagonal() * 2 + 1;
  // Towards the side the object is met on; where both sides or neither meet it, towards its middle.
  auto meets = [&](const Vec3& d) {
    const Vec3 from = geom::centroid(region);
    return geom::distance(geom::line(from + d * 1e-4, from + d * far).shape, target) < 1e-7;
  };
  const bool ahead = meets(dir), behind = meets(-dir);
  if (ahead != behind ? behind : (geom::centroid(target) - geom::centroid(region)).dot(dir) < 0) dir = -dir;
  TopoDS_Shape bar;
  if (std::abs(taper) > 1e-9) {
    // Tapered only as deep as the object goes, or it would run to a point.
    bar = srf::extrudeSrfTapered(region, dir, std::min(far, geom::boundingBox(target).diagonal() + geom::distance(target, region)), taper);
  } else {
    bar = BRepPrimAPI_MakePrism(region, occ::V(dir * far)).Shape();
  }
  BRepAlgoAPI_Splitter sp;
  TopTools_ListOfShape args, tools;
  args.Append(bar), tools.Append(target);
  sp.SetArguments(args), sp.SetTools(tools);
  sp.Build();
  if (!sp.IsDone()) throw GeometryError("could not cut the extrusion at the object");
  TopoDS_Shape keep;
  for (TopExp_Explorer x(sp.Shape(), TopAbs_SOLID); x.More(); x.Next())
    if (geom::distance(x.Current(), region) < 1e-6) {
      if (keep.IsNull()) keep = x.Current();
      else keep = BRepAlgoAPI_Fuse(keep, x.Current()).Shape();
    }
  int parts = 0;
  for (TopExp_Explorer x(sp.Shape(), TopAbs_SOLID); x.More(); x.Next()) ++parts;
  if (keep.IsNull() || parts < 2) throw GeometryError("the extrusion does not run into the object all round");
  if (!join) return keep;
  if (!TopExp_Explorer(target, TopAbs_SOLID).More()) return keep;
  BRepAlgoAPI_Fuse fu(target, keep);
  if (!fu.IsDone()) throw GeometryError("could not join it to the object");
  ShapeUpgrade_UnifySameDomain u(fu.Shape(), true, true, false);
  u.Build();
  for (TopExp_Explorer x(u.Shape(), TopAbs_SOLID); x.More(); x.Next()) return x.Current();
  return u.Shape();
}

// The plane a flat curve lies in. For a straight line, the upright plane through it unless it lies
// on the construction plane.
Plane curvePlane(const TopoDS_Shape& s, const Plane& cp) {
  if (auto p = drafting::planeOf(s, cp)) return *p;
  const Chain k(s);
  const Vec3 a = k.point(0), d = (k.point(k.end()) - a).normalized();
  for (double t : {0.25, 0.5, 0.75})
    if (d.cross(k.point(k.end() * t) - a).length() > 1e-6) throw GeometryError("the curve has to be flat");
  Vec3 up = cp.normal() - d * cp.normal().dot(d);
  if (up.length() < 1e-6) up = cp.xAxis;
  Plane p;
  p.origin = a, p.xAxis = d, p.yAxis = up.normalized();
  return p;
}
// A shape cut by open surfaces: its solids, or its faces when it is open.
std::vector<TopoDS_Shape> cutBy(const TopoDS_Shape& s, const TopoDS_Shape& wall) {
  BRepAlgoAPI_Splitter sp;
  TopTools_ListOfShape x, y;
  x.Append(s), y.Append(wall);
  sp.SetArguments(x), sp.SetTools(y);
  sp.Build();
  if (!sp.IsDone()) throw GeometryError("the cut failed");
  std::vector<TopoDS_Shape> out;
  for (TopExp_Explorer e(sp.Shape(), TopAbs_SOLID); e.More(); e.Next()) out.push_back(e.Current());
  if (out.empty()) out = srf::splitSurface(s, {wall}, {0, 0, 1});
  return out;
}

// Faces of a shape in the same plane or surface made one; `only` keeps the rest apart.
TopoDS_Shape unified(const TopoDS_Shape& s, const TopTools_IndexedMapOfShape* only = nullptr) {
  ShapeUpgrade_UnifySameDomain u(s, true, true, false);
  if (only) {
    // An edge may go only when both faces beside it were picked.
    TopTools_IndexedDataMapOfShapeListOfShape near;
    TopExp::MapShapesAndAncestors(s, TopAbs_EDGE, TopAbs_FACE, near);
    for (int i = 1; i <= near.Extent(); ++i)
      for (auto& f : near(i))
        if (!only->Contains(f)) {
          u.KeepShape(near.FindKey(i));
          break;
        }
  }
  u.Build();
  TopoDS_Shape r = u.Shape();
  if (r.ShapeType() == TopAbs_COMPOUND) {
    TopExp_Explorer x(r, TopAbs_SOLID);
    if (x.More() && s.ShapeType() == TopAbs_SOLID) r = x.Current();
  }
  return r;
}

// A flat face of an open polysurface pushed by a vector: the face goes with it and walls follow round
// its border. Where a wall falls on a face that is there already (a box without a floor made lower),
// both go, so the faces around it are shortened.
TopoDS_Shape pushedOpen(const TopoDS_Shape& s, const TopoDS_Face& f, const Vec3& by, double tol) {
  BRepPrimAPI_MakePrism mk(f, occ::V(by));
  const TopoDS_Shape bar = mk.Shape(), start = mk.FirstShape();
  BRep_Builder b;
  TopoDS_Compound rest, walls;
  b.MakeCompound(rest), b.MakeCompound(walls);
  int others = 0;
  for (auto& g : facesOf(s))
    if (!g.IsSame(f)) b.Add(rest, g), ++others;
  for (auto& g : facesOf(bar))
    if (!g.IsSame(start) && !g.IsSame(f)) b.Add(walls, g);
  if (!others) return bar;
  BRepAlgoAPI_BuilderAlgo fuse;
  TopTools_ListOfShape both;
  both.Append(rest), both.Append(walls);
  fuse.SetArguments(both);
  fuse.Build();
  if (!fuse.IsDone() || fuse.HasErrors()) throw GeometryError("the face could not be pushed");
  TopTools_IndexedMapOfShape pieces;
  TopExp::MapShapes(fuse.Shape(), TopAbs_FACE, pieces);
  BRepBuilderAPI_Sewing sew(tol);
  int kept = 0;
  for (int i = 1; i <= pieces.Extent(); ++i) {
    gp_Pnt p;
    if (!BRepClass3d_SolidExplorer::FindAPointInTheFace(TopoDS::Face(pieces(i)), p)) throw GeometryError("the face could not be pushed");
    const TopoDS_Shape probe = geom::point(occ::toVec(p)).shape;
    const bool old = geom::distance(rest, probe) < 1e-6, made = geom::distance(walls, probe) < 1e-6;
    if (old && made) continue;
    if (old && BRepClass3d_SolidClassifier(bar, p, 1e-6).State() == TopAbs_IN)
      throw GeometryError("the face would run through other faces of the object; use a shorter distance");
    sew.Add(pieces(i)), ++kept;
  }
  if (!kept) throw GeometryError("nothing would be left of the object");
  sew.Perform();
  return unified(sew.SewedShape());
}

// Points on a net over a surface, by even parameters.
struct Samples {
  int nu = 0, nv = 0;
  std::vector<Vec3> p, n;
};
Samples sampled(const Handle(Geom_BSplineSurface)& s, int nu, int nv, bool flip = false) {
  Samples g;
  g.nu = nu, g.nv = nv;
  double u0, u1, v0, v1;
  s->Bounds(u0, u1, v0, v1);
  for (int i = 0; i < nu; ++i)
    for (int j = 0; j < nv; ++j) {
      gp_Pnt p;
      gp_Vec du, dv;
      s->D1(u0 + (u1 - u0) * i / (nu - 1), v0 + (v1 - v0) * j / (nv - 1), p, du, dv);
      gp_Vec n = du.Crossed(dv);
      if (n.Magnitude() > 1e-12) n.Normalize();
      g.p.push_back(occ::toVec(p)), g.n.push_back(occ::toVec(n) * (flip ? -1.0 : 1.0));
    }
  return g;
}
int countFor(const Handle(Geom_BSplineSurface)& s, bool u) {
  const int spans = (u ? s->NbUKnots() : s->NbVKnots()) - 1, deg = u ? s->UDegree() : s->VDegree();
  return std::clamp(spans * std::max(deg, 2) * 2 + 1, deg == 1 && spans == 1 ? 4 : 9, 61);
}

// A surface whose offset distance changes from corner to corner.
TopoDS_Shape variableOffset(const TopoDS_Shape& f, const std::vector<double>& d) {
  Handle(Geom_BSplineSurface) s;
  const TopoDS_Face face = nurbs::faceNurbs(f, s);
  if (!nurbs::untrimmed(face)) throw GeometryError("a trimmed surface has no corners of its own; use Untrim first");
  Samples g = sampled(s, countFor(s, true), countFor(s, false), face.Orientation() == TopAbs_REVERSED);
  for (int i = 0; i < g.nu; ++i)
    for (int j = 0; j < g.nv; ++j) {
      const double u = double(i) / (g.nu - 1), v = double(j) / (g.nv - 1);
      const std::size_t k = std::size_t(i * g.nv + j);
      g.p[k] += g.n[k] * (d[0] * (1 - u) * (1 - v) + d[1] * u * (1 - v) + d[2] * u * v + d[3] * (1 - u) * v);
    }
  return srf::srfPtGrid(g.p, g.nu);
}

// The fillet, chamfer or blend between two crossing surfaces with a radius that changes along it.
// "0.5:3,0.8:1.5": the size wanted at places along the way, as a share of the length from the start.
std::vector<std::pair<double, double>> handlesOf(const std::string& text) {
  std::vector<std::pair<double, double>> out;
  std::stringstream all(text);
  for (std::string one; std::getline(all, one, ',');) {
    if (one.empty() || one == "0") continue;
    double at = 0, size = 0;
    if (std::sscanf(one.c_str(), "%lf:%lf", &at, &size) != 2 || !(at > 0 && at < 1) || !(size > 0))
      throw GeometryError("write handles as place:size, the place between 0 and 1, for example 0.5:3,0.8:1.5");
    out.emplace_back(at, size);
  }
  std::sort(out.begin(), out.end());
  return out;
}
srf::FilletResult between(const TopoDS_Shape& a, const Vec3& pa, const TopoDS_Shape& b, const Vec3& pb, double r1, double r2, const std::string& what,
                          const std::vector<std::pair<double, double>>& handles = {}, std::pair<Vec3, Vec3>* ends = nullptr) {
  if (!(r1 > 0) || !(r2 > 0)) throw GeometryError("both radii must be more than zero");
  auto keep = [](const TopoDS_Shape& s, const TopoDS_Shape& tool, const Vec3& at) {
    BRepAlgoAPI_Splitter sp;
    TopTools_ListOfShape x, y;
    x.Append(s), y.Append(tool);
    sp.SetArguments(x), sp.SetTools(y);
    sp.Build();
    TopoDS_Shape best;
    double d = 1e300;
    for (auto& f : facesOf(sp.Shape()))
      if (const double q = geom::distance(f, geom::point(at).shape); q < d) d = q, best = f;
    return best;
  };
  const TopoDS_Shape fa = keep(a, b, pa), fb = keep(b, a, pb);
  BBox box = geom::boundingBox(a);
  box.add(geom::boundingBox(b));
  BRepBuilderAPI_Sewing sew(1e-5 * box.diagonal());
  sew.Add(fa), sew.Add(fb);
  sew.Perform();
  TopTools_IndexedDataMapOfShapeListOfShape ef;
  TopExp::MapShapesAndAncestors(sew.SewedShape(), TopAbs_EDGE, TopAbs_FACE, ef);
  std::vector<TopoDS_Edge> shared;
  for (int i = 1; i <= ef.Extent(); ++i)
    if (ef(i).Extent() == 2 && !BRep_Tool::IsClosed(TopoDS::Edge(ef.FindKey(i)), TopoDS::Face(ef(i).First()))) shared.push_back(TopoDS::Edge(ef.FindKey(i)));
  if (shared.empty()) throw GeometryError("the two surfaces have to cross each other, or share an edge");
  BRepFilletAPI_MakeFillet m(sew.SewedShape());
  // The size along the way: the two ends, and any handles between them.
  std::vector<std::pair<double, double>> sizes{{0, r1}};
  sizes.insert(sizes.end(), handles.begin(), handles.end());
  sizes.emplace_back(1, r2);
  auto sizeAt = [&](double u) {
    for (std::size_t i = 1; i < sizes.size(); ++i)
      if (u <= sizes[i].first) return sizes[i - 1].second + (sizes[i].second - sizes[i - 1].second) * (u - sizes[i - 1].first) / (sizes[i].first - sizes[i - 1].first);
    return r2;
  };
  if (shared.size() == 1) {
    if (ends) *ends = {Chain(shared[0]).point(0), Chain(shared[0]).point(Chain(shared[0]).end())};
    if (handles.empty()) m.Add(r1, r2, shared[0]);
    else {
      TColgp_Array1OfPnt2d law(1, int(sizes.size()));
      for (std::size_t i = 0; i < sizes.size(); ++i) law.SetValue(int(i) + 1, gp_Pnt2d(sizes[i].first, sizes[i].second));
      m.Add(law, shared[0]);
    }
  } else {
    // Along a chain the radius goes by the length covered.
    std::vector<TopoDS_Shape> parts(shared.begin(), shared.end());
    const Chain all(geom::joinCurves(parts, 1e-4).shape);
    const double len = all.length();
    if (ends) *ends = {all.point(0), all.point(all.end())};
    for (auto& e : shared) {
      const Chain k(e);
      auto share = [&](double s) { return std::clamp(all.length(0, all.nearest(k.point(s))) / len, 0.0, 1.0); };
      const double from = share(0), to = share(k.end());
      std::vector<std::pair<double, double>> inside{{0, sizeAt(from)}, {1, sizeAt(to)}};
      for (auto& [u, r] : handles)
        if (std::abs(to - from) > 1e-9)
          if (const double t = (u - from) / (to - from); t > 1e-3 && t < 1 - 1e-3) inside.emplace_back(t, r);
      std::sort(inside.begin(), inside.end());
      if (inside.size() == 2) m.Add(inside[0].second, inside[1].second, e);
      else {
        TColgp_Array1OfPnt2d law(1, int(inside.size()));
        for (std::size_t i = 0; i < inside.size(); ++i) law.SetValue(int(i) + 1, gp_Pnt2d(inside[i].first, inside[i].second));
        m.Add(law, e);
      }
    }
  }
  m.Build();
  if (!m.IsDone()) throw GeometryError("a radius is too big for these surfaces");
  srf::FilletResult out;
  const auto faces = facesOf(m.Shape());
  auto nearest = [&](const Vec3& p) {
    std::size_t best = 0;
    for (std::size_t i = 1; i < faces.size(); ++i)
      if (geom::distance(faces[i], geom::point(p).shape) < geom::distance(faces[best], geom::point(p).shape)) best = i;
    return best;
  };
  const std::size_t ia = nearest(pa), ib = nearest(pb);
  out.a = faces[ia], out.b = faces[ib];
  for (std::size_t i = 0; i < faces.size(); ++i) {
    if (i == ia || i == ib) continue;
    if (what == "fillet") {
      out.blend.push_back(faces[i]);
      continue;
    }
    // Its two long sides, where it touches the surfaces, carry the chamfer or the blend.
    std::vector<TopoDS_Shape> rail[2];
    for (TopExp_Explorer e(faces[i], TopAbs_EDGE); e.More(); e.Next())
      for (int side : {0, 1}) {
        const TopoDS_Shape& s = side ? out.b : out.a;
        const Chain k(e.Current());
        double off = 0;
        for (double t : {0.0, 0.3, 0.7, 1.0}) off = std::max(off, geom::distance(s, geom::point(k.point(t * k.end())).shape));
        if (off < 1e-4) rail[side].push_back(e.Current());
      }
    if (rail[0].empty() || rail[1].empty()) throw GeometryError("the surfaces are not long enough for that");
    Chain x(geom::joinCurves(rail[0], 1e-4).shape), y(geom::joinCurves(rail[1], 1e-4).shape);
    if ((x.point(0) - y.point(0)).length() > (x.point(0) - y.point(y.end())).length()) y.reverse();
    if (what == "chamfer") {
      out.blend.push_back(geom::loft({{x.shape(), {}}, {y.shape(), {}}}, false, true).shape);
      continue;
    }
    // Blend: smooth curves across, leaving each surface along it, with the fillet as a guide.
    const int nu = 33, nv = 9;
    std::vector<Vec3> grid;
    for (int u = 0; u < nu; ++u) {
      const Vec3 p = x.point(x.atLength(x.length() * u / (nu - 1))), q = y.point(y.nearest(y.point(y.atLength(y.length() * u / (nu - 1)))));
      const Vec3 np = srf::frameAt(out.a, p).normal, nq = srf::frameAt(out.b, q).normal, d = q - p;
      auto lead = [&](const Vec3& n, const Vec3& v) { return (v - n * v.dot(n)).normalized() * d.length() * 1.2; };
      const Vec3 ta = lead(np, d), tb = lead(nq, d);
      for (int v = 0; v < nv; ++v) {
        // A quintic with no curvature at its ends: smoother than the arc of a fillet.
        const double t = double(v) / (nv - 1), t3 = t * t * t, t4 = t3 * t, t5 = t4 * t;
        const double h0 = 1 - 10 * t3 + 15 * t4 - 6 * t5, h1 = t - 6 * t3 + 8 * t4 - 3 * t5, h2 = 10 * t3 - 15 * t4 + 6 * t5, h3 = -4 * t3 + 7 * t4 - 3 * t5;
        grid.push_back(p * h0 + ta * h1 + q * h2 + tb * h3);
      }
    }
    out.blend.push_back(srf::srfPtGrid(grid, nu));
  }
  return out;
}

std::string big(double v, int d = 3) { return fmt(v, d); }

}  // namespace

void registerSolidEditCommands(CommandRegistry& r) {
  // ---- edges
  auto edgeCommand = [&](const std::string& name, std::vector<std::string> aliases, const std::string& help, bool chamfer) {
    CommandDef d;
    d.name = name, d.aliases = std::move(aliases), d.group = "Solid tools", d.help = help, d.persona = Persona::Model;
    d.inputs = {edgesInput(chamfer ? "Edges to bevel, or whole solids" : "Edges to round, or whole solids"), num(chamfer ? "Distance" : "Radius", "1"), text("Edge names, or all", "all")};
    d.next = [chamfer](const Answers& a) -> Next {
      const std::string next = chamfer ? "NextDistance" : "NextRadius";
      std::vector<Opt> o{chamfer ? Opt::number("OtherDistance", "0", false) : Opt::number("EndRadius", "0", false), Opt::text("Names", "all", false),
                         Opt::toggle("EachEdge", false, false), Opt::toggle("FaceEdges", false, false)};
      if (!a.has("edges")) {
        // As in Rhino, a number typed here is the size to use.
        o.insert(o.begin(), Opt::text(next, "ask", false));
        InputSpec s = keyed(edgesInput(chamfer ? "Edges to bevel, or whole solids (a number sets the distance)" : "Edges to round, or whole solids (a number sets the radius)"), "edges", o);
        s.numberOption = next;
        s.acceptFaces = a.on("FaceEdges");   // a click on a face then takes the edges round it, not the whole solid
        return s;
      }
      // EachEdge: a size for every edge or face picked, one after another.
      if (a.on("EachEdge")) {
        const auto picked = a.objects("edges");
        for (std::size_t k = 0; k < picked.size(); ++k) {
          const std::string key = "size" + std::to_string(k);
          if (!a.has(key))
            return keyed(num(std::string(chamfer ? "Distance" : "Radius") + " for pick " + std::to_string(k + 1) + " of " + std::to_string(picked.size()), "1"), key, o);
        }
        return std::nullopt;
      }
      const std::string set = a.opt(next);
      if (!a.has("size") && (set.empty() || set == "ask"))
        return keyed(num(chamfer ? "Distance" : "Radius", "1"), "size", o);
      return std::nullopt;
    };
    auto sizeOf = [chamfer](const Answers& a) {
      return a.isNumber("size") ? a.number("size") : a.num(chamfer ? "NextDistance" : "NextRadius", 1);
    };
    auto make = [chamfer, sizeOf](const Answers& a, CommandContext& c) {
      std::vector<std::pair<ObjectId, NamedShape>> out;
      std::vector<std::string> names;
      if (a.opt("Names") != "all") {
        std::stringstream ss(a.opt("Names"));
        std::string n;
        while (std::getline(ss, n, ';'))
          if (!n.empty()) names.push_back(n);
      }
      // With EachEdge every pick has its own size; an edge picked twice takes the later one.
      std::map<ObjectId, std::vector<std::pair<TopoDS_Edge, double>>> own;
      if (a.on("EachEdge")) {
        const auto picked = a.objects("edges");
        for (std::size_t k = 0; k < picked.size(); ++k) {
          const std::string key = "size" + std::to_string(k);
          if (!a.isNumber(key)) return out;
          for (auto& [id, es] : edgesOf(c, {picked[k]})) {
            if (es.empty()) throw GeometryError("with EachEdge pick edges or faces, not whole solids");
            for (auto& e : es) {
              std::erase_if(own[id], [&](auto& q) { return q.first.IsSame(e); });
              own[id].push_back({e, a.number(key)});
            }
          }
        }
      }
      for (auto& [id, picked] : edgesOf(c, a.objects("edges"))) {
        const NamedShape s = named(c.doc(), id);
        if (a.on("EachEdge")) {
          out.push_back({id, bevelledEach(s, own[id], chamfer)});
          continue;
        }
        std::vector<TopoDS_Edge> es = picked;
        for (auto& n : names) {
          const TopoDS_Shape e = findEdge(s.shape, s.names, n);
          if (e.IsNull()) throw GeometryError("edge " + n + " no longer exists");
          es.push_back(TopoDS::Edge(e));
        }
        out.push_back({id, bevelled(s, es, sizeOf(a), a.num(chamfer ? "OtherDistance" : "EndRadius", 0), chamfer)});
      }
      return out;
    };
    d.preview = [make, chamfer](CommandContext& c, CommandPreview& out) {
      if (!c.a().on("EachEdge") && !c.a().has("size") && c.a().opt(chamfer ? "NextDistance" : "NextRadius") == "ask") return;
      for (auto& [id, s] : make(c.a(), c)) out.shapes.push_back(s.shape);
    };
    d.run = [make](CommandContext& c) {
      for (auto& [id, s] : make(c.a(), c)) replaceGeometry(c, id, s), c.created.push_back(id);
    };
    add(r, d);
  };
  edgeCommand("FilletEdge", {"FE"}, "Round edges of solids: the ones you pick, or all of them", false);
  edgeCommand("ChamferEdge", {}, "Bevel edges of solids: the ones you pick, or all of them", true);

  add(r, {"Shell", {}, "Hollow a solid with a wall of even thickness; the faces you pick are left open", "Solid tools", Persona::Model,
          {[] {
             InputSpec s = objs("Faces to leave open, or a whole solid to hollow it closed", faceOrSolid);
             s.acceptFaces = true, s.fresh = true;
             s.options = {OptionSpec::toggle("DeleteInput", true, false)};
             return s;
           }(), num("Wall thickness", "1")},
          [](CommandContext& c) {
            std::map<ObjectId, std::vector<std::string>> open;
            for (auto ref : c.objects(0)) {
              needFaces(c.doc(), ref);
              auto& v = open[refObject(ref)];
              if (!isFaceRef(ref)) continue;
              const auto& n = c.doc().get(refObject(ref))->names.faces;
              if (refFace(ref) > int(n.size())) throw GeometryError("that face has no name; explode and join the solid, then try again");
              v.push_back(n[std::size_t(refFace(ref) - 1)]);
            }
            for (auto& [id, names] : open) {
              const NamedShape made = geom::shell(named(c.doc(), id), c.number(1), names);
              if (c.a().opt("DeleteInput") != "No") {
                replaceGeometry(c, id, made), c.created.push_back(id);
                continue;
              }
              Object o = *c.doc().get(id);   // beside the original
              o.id = kNoObject, o.shape = made.shape, o.names = made.names, o.history.reset();
              c.created.push_back(c.doc().add(std::move(o)));
            }
          }});

  // ---- growing solids
  {
    InputSpec target = obj1("Object it runs into", hasFaces);
    add(r, {"Boss", {}, "Extrude flat closed curves into a solid and join them to it", "Solid tools", Persona::Model,
            {objs("Flat closed curves", isClosedCurveObj), target, num("Taper in degrees", "0"), choice("Join to it", {"Yes", "No"}, "Yes")}, [](CommandContext& c) {
              const ObjectId id = refObject(c.object(1));
              TopoDS_Shape body = c.doc().get(id)->shape;
              const bool join = c.text(3) == "Yes" && isSolid(*c.doc().get(id));
              for (auto& f : hatching::region(c.shapes(0))) {
                const TopoDS_Shape s = grown(f, flatPlane(TopoDS::Face(f)).normal(), body, c.number(2), join);
                if (join && std::abs(geom::volume(s) - geom::volume(body)) <= std::abs(geom::volume(body)) * 1e-9) {
                  // Inside the solid there is nothing to add: as in Rhino, the same push cuts a hole.
                  const TopoDS_Shape bar = grown(f, flatPlane(TopoDS::Face(f)).normal(), body, c.number(2), false);
                  BRepAlgoAPI_Cut cut(body, bar);
                  if (!cut.IsDone()) throw GeometryError("could not cut the hole");
                  TopExp_Explorer left(cut.Shape(), TopAbs_SOLID);
                  if (!left.More() || geom::volume(left.Current()) >= geom::volume(body) * (1 - 1e-9))
                    throw GeometryError("the curve lies inside the solid, so a boss would add nothing to it");
                  body = left.Current();
                  c.print("The curve lies inside the solid, so a hole was cut instead");
                } else if (join) body = s;
                else c.addResult(freshShape(s, "boss"));
              }
              if (join) put(c, id, body, "boss");
            }});
    add(r, {"Rib", {}, "Thicken flat curves into ribs that run into a solid", "Solid tools", Persona::Model,
            {objs("Flat curves", isCurve), num("Thickness", "2"), obj1("Object it runs into", hasFaces), choice("Thicken", {"InCurvePlane", "AcrossCurvePlane"}, "InCurvePlane")}, [](CommandContext& c) {
              const double t = c.number(1);
              if (t <= 0) throw GeometryError("the thickness must be more than zero");
              const ObjectId id = refObject(c.object(2));
              TopoDS_Shape body = c.doc().get(id)->shape;
              const bool join = isSolid(*c.doc().get(id));
              for (const TopoDS_Shape& s : c.shapes(0)) {   // each rib runs into what the ones before made
              const Chain k(s);
              const Plane pl = curvePlane(s, c.cplane());
              TopoDS_Shape made;
              if (c.text(3) == "InCurvePlane") {
                const auto pts = k.polyline(1e-3 * std::max(1.0, k.length() / 100));
                const Vec3 n = pl.normal();
                TopoDS_Shape strip;
                const TopoDS_Shape l = geom::offsetCurve(s, t / 2, pl).shape, m = geom::offsetCurve(s, -t / 2, pl).shape;
                if (k.closed()) strip = geom::planarSurface({l, m}).shape;
                else {
                  Chain x(l), y(m);
                  if ((x.point(0) - y.point(0)).length() > (x.point(0) - y.point(y.end())).length()) y.reverse();
                  strip = geom::planarSurface({geom::joinCurves({l, geom::line(x.point(x.end()), y.point(y.end())).shape, m, geom::line(y.point(0), x.point(0)).shape}, 1e-3).shape}).shape;
                }
                made = grown(strip, n, body, 0, join);
              } else {
                // The curve runs along its own plane into the object, and gets its thickness across it.
                if (k.closed()) throw GeometryError("a rib across its plane needs an open curve");
                const Vec3 n = pl.normal(), chord = k.point(k.end()) - k.point(0);
                Vec3 d = n.cross(chord).normalized();
                if ((geom::centroid(body) - k.point(k.end() / 2)).dot(d) < 0) d = -d;
                BBox b = geom::boundingBox(body);
                b.add(geom::boundingBox(s));
                const double far = b.diagonal() * 2 + 1;
                const TopoDS_Shape web = BRepPrimAPI_MakePrism(geom::move({s, {}}, n * (-t / 2)).shape, occ::V(d * far)).Shape();
                const TopoDS_Shape slab = BRepPrimAPI_MakePrism(web, occ::V(n * t)).Shape();
                BRepAlgoAPI_Splitter sp;
                TopTools_ListOfShape x, y;
                x.Append(slab), y.Append(body);
                sp.SetArguments(x), sp.SetTools(y);
                sp.Build();
                const TopoDS_Shape probe = geom::point(k.point(k.end() / 2)).shape;
                int parts = 0;
                for (TopExp_Explorer e(sp.Shape(), TopAbs_SOLID); e.More(); e.Next(), ++parts)
                  if (made.IsNull() && geom::distance(e.Current(), probe) < 1e-6) made = e.Current();
                if (made.IsNull() || parts < 2) throw GeometryError("the rib does not run into the object");
                if (join) made = unified(BRepAlgoAPI_Fuse(body, made).Shape());
                for (TopExp_Explorer e(made, TopAbs_SOLID); e.More(); e.Next()) {
                  made = e.Current();
                  break;
                }
              }
              if (join) body = made;
              else c.addResult(freshShape(made, "rib"));
              }
              if (join) put(c, id, body, "rib");
            }});
    // What the object becomes.
    auto pushed = [](CommandContext& c) -> TopoDS_Shape {
      const TopoDS_Face f = pickedFace(c, c.object(0));
      const ObjectId id = refObject(c.object(0));
      const double d = c.a().number("1");
      if (std::abs(d) < 1e-9) throw GeometryError("the distance is zero");
      const Vec3 n = flatPlane(f).normal();
      Vec3 way = n;
      if (c.a().on("Direction")) {
        way = c.a().point("d2") - c.a().point("d1");
        if (way.length() < 1e-9) throw GeometryError("the two points of the direction are the same");
        way = way.normalized();
        if (std::abs(way.dot(n)) < 1e-6) throw GeometryError("that direction runs along the face, so it cannot be pushed that way");
      }
      const Vec3 by = way * d;
      const TopoDS_Shape s = c.doc().get(id)->shape, bar = BRepPrimAPI_MakePrism(f, occ::V(by)).Shape();
      // One open surface becomes a block; an open polysurface keeps its other faces.
      if (!isSolid(*c.doc().get(id))) return pushedOpen(s, f, by, tolOf(c.doc()));
      TopoDS_Shape out = by.dot(n) > 0 ? BRepAlgoAPI_Fuse(s, bar).Shape() : BRepAlgoAPI_Cut(s, bar).Shape();
      out = unified(out);
      std::vector<TopoDS_Shape> solids;
      for (TopExp_Explorer x(out, TopAbs_SOLID); x.More(); x.Next()) solids.push_back(x.Current());
      if (solids.empty()) throw GeometryError("nothing would be left of the solid");
      return solids.size() == 1 ? solids[0] : out;
    };
    CommandDef pp{"PushPull", {"ExtrudeFace"}, "Pull a flat face out to add to a solid, or push it in to cut; Direction=Yes goes along two "
                  "picked points instead of square to the face", "Solid tools", Persona::Model, {faceInput("Flat face", 1, false), distanceFromFace()},
                  [pushed](CommandContext& c) { put(c, refObject(c.object(0)), pushed(c), "push"); }};
    pp.preview = [pushed](CommandContext& c, CommandPreview& out) {
      if (c.a().isNumber("1")) out.shapes.push_back(pushed(c));
    };
    pp.next = [](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("0")) {
        InputSpec s = faceInput("Flat face", 1, false);
        s.key = "0";
        return s;
      }
      if (a.on("Direction")) {
        for (const auto& [key, prompt] : {std::pair{"d1", "Start of the direction"}, std::pair{"d2", "Point the direction goes towards"}})
          if (!a.has(key)) {
            InputSpec s = pt(prompt);
            s.key = key;
            return s;
          }
      }
      if (a.has("1")) return std::nullopt;
      InputSpec s = a.on("Direction") ? num("Distance along the direction (negative: backwards)", "5") : distanceFromFace();
      s.key = "1";
      s.options = {OptionSpec::toggle("Direction", a.on("Direction"), false)};
      return s;
    };
    add(r, std::move(pp));
  }

  // ---- faces
  add(r, {"MergeCoplanarFace", {"MergeFace"}, "Make neighbouring faces that lie in one plane a single face", "Solid tools", Persona::Model, {faceInput("Faces to merge, two or more side by side", 1, true)}, [](CommandContext& c) {
            std::map<ObjectId, std::vector<ObjectId>> by;
            for (auto ref : c.objects(0)) needFaces(c.doc(), ref), by[refObject(ref)].push_back(ref);
            int gone = 0;
            for (auto& [id, refs] : by) {
              if (c.doc().get(id)->subd) {
                gone += mergeCageFaces(c, id, refs, true);
                continue;
              }
              const TopoDS_Shape s = c.doc().get(id)->shape;
              TopTools_IndexedMapOfShape only;
              for (auto ref : refs)
                if (isFaceRef(ref)) only.Add(shapeOfRef(c.doc(), ref));
              if (only.Extent() == 1) {
                // One face: with every neighbour in its plane.
                const TopoDS_Shape f = only(1);
                TopExp::MapShapes(s, TopAbs_FACE, only);
                const Plane p = flatPlane(TopoDS::Face(f));
                TopTools_IndexedMapOfShape same;
                for (auto& g : facesOf(s)) {
                  BRepAdaptor_Surface a(g);
                  if (a.GetType() == GeomAbs_Plane && std::abs(occ::toVec(a.Plane().Axis().Direction()).dot(p.normal())) > 1 - 1e-9 && std::abs((geom::centroid(g) - p.origin).dot(p.normal())) < 1e-5) same.Add(g);
                }
                only = same;
              }
              const TopoDS_Shape m = unified(s, only.Extent() ? &only : nullptr);
              const int less = int(facesOf(s).size()) - int(facesOf(m).size());
              if (less > 0) put(c, id, m, "merge"), gone += less;
            }
            if (!gone) throw GeometryError("those faces are not side by side in one plane");
            c.resultMessage = std::to_string(gone) + (gone == 1 ? " face fewer" : " faces fewer");
          }});
  add(r, {"MergeFaces", {}, "Make picked faces that lie on one surface, flat or round, a single face", "Solid tools", Persona::Model, {faceInput("Faces to merge, two or more side by side", 1, true)}, [](CommandContext& c) {
            std::map<ObjectId, TopTools_IndexedMapOfShape> by;
            std::map<ObjectId, std::vector<ObjectId>> cages;
            for (auto ref : c.objects(0)) {
              needFaces(c.doc(), ref);
              if (c.doc().get(refObject(ref))->subd) cages[refObject(ref)].push_back(ref);
              else if (isFaceRef(ref)) by[refObject(ref)].Add(shapeOfRef(c.doc(), ref));
              else TopExp::MapShapes(c.doc().get(ref)->shape, TopAbs_FACE, by[ref]);
            }
            int gone = 0;
            for (auto& [id, refs] : cages) gone += mergeCageFaces(c, id, refs, false);
            for (auto& [id, only] : by) {
              const TopoDS_Shape s = c.doc().get(id)->shape, m = unified(s, &only);
              const int less = int(facesOf(s).size()) - int(facesOf(m).size());
              if (less > 0) put(c, id, m, "merge"), gone += less;
            }
            if (!gone) throw GeometryError("those faces do not lie side by side on one surface");
            c.resultMessage = std::to_string(gone) + (gone == 1 ? " face fewer" : " faces fewer");
          }});
  add(r, {"MergeAllCoplanarFaces", {"MergeAllFaces"}, "Merge every pair of neighbouring faces that lie in one plane", "Solid tools", Persona::Model, {objs("Polysurfaces or solids", hasFaces)}, [](CommandContext& c) {
            int gone = 0;
            for (auto id : c.objects(0)) {
              if (c.doc().get(id)->subd) {
                gone += mergeCageFaces(c, id, {id}, true);
                continue;
              }
              const TopoDS_Shape s = c.doc().get(id)->shape;
              TopTools_IndexedMapOfShape flat;
              for (auto& f : facesOf(s))
                if (BRepAdaptor_Surface(f).GetType() == GeomAbs_Plane) flat.Add(f);
              if (!flat.Extent()) continue;
              const TopoDS_Shape m = unified(s, &flat);
              const int less = int(facesOf(s).size()) - int(facesOf(m).size());
              if (less > 0) put(c, id, m, "merge"), gone += less;
            }
            c.resultMessage = gone ? std::to_string(gone) + (gone == 1 ? " face fewer" : " faces fewer") : "Nothing to merge";
          }});
  add(r, {"UntrimBorder", {}, "Take away one trimmed border of a surface: a hole, or the outside", "Surfaces", Persona::Model, {[] {
             InputSpec s = objs("Edge of the border to take away", edgeOrFaces, 1, false);
             s.acceptEdges = true, s.fresh = true;
             s.options = {OptionSpec::toggle("KeepTrimObjects", false, false)};
             return s;
           }()},
          [](CommandContext& c) {
            const ObjectId ref = c.object(0), id = refObject(ref);
            needFaces(c.doc(), ref);
            if (!isEdgeRef(ref)) throw GeometryError("pick an edge of the border");
            const TopoDS_Shape s = c.doc().get(id)->shape, e = shapeOfRef(c.doc(), ref);
            const auto faces = facesOf(s);
            if (faces.size() != 1) throw GeometryError("this works on single surfaces; extract the surface first");
            const TopoDS_Face f = TopoDS::Face(faces[0].Oriented(TopAbs_FORWARD));
            const TopoDS_Wire outer = BRepTools::OuterWire(f);
            std::vector<TopoDS_Wire> keep;
            std::vector<TopoDS_Shape> taken;
            bool isOuter = false;
            for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) {
              TopTools_IndexedMapOfShape m;
              TopExp::MapShapes(w.Current(), TopAbs_EDGE, m);
              if (m.Contains(e)) isOuter = w.Current().IsSame(outer), taken.push_back(w.Current());
              else keep.push_back(TopoDS::Wire(w.Current()));
            }
            // The same surface, so that the borders that stay keep fitting it.
            BRep_Builder b;
            TopoDS_Face made;
            if (isOuter) {
              TopLoc_Location loc;
              const Handle(Geom_Surface) own = BRep_Tool::Surface(f, loc);
              double u0, u1, v0, v1;
              own->Bounds(u0, u1, v0, v1);
              for (double x : {u0, u1, v0, v1})
                if (Precision::IsInfinite(x)) {
                  BRepTools::UVBounds(f, u0, u1, v0, v1);
                  break;
                }
              made = BRepBuilderAPI_MakeFace(own, u0, u1, v0, v1, 1e-7).Face();
              made.Location(loc);
            } else {
              made = TopoDS::Face(f.EmptyCopied());
            }
            for (auto& w : keep) b.Add(made, w);
            if (faces[0].Orientation() == TopAbs_REVERSED) made.Reverse();
            put(c, id, made, "untrim");
            if (c.a().opt("KeepTrimObjects") == "Yes")
              for (auto& w : taken) c.addResult({w, {}});
          }});
  add(r, {"ConvertToSingleSpans", {}, "Split surfaces at their knots into pieces of one span each", "Surfaces", Persona::Model,
          {objs("Surfaces", faceOne), choice("Direction", {"Both", "U", "V"}, "Both"), choice("Delete input", {"Yes", "No"}, "Yes")}, [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              const auto src = c.doc().get(id);
              Handle(Geom_BSplineSurface) s;
              nurbs::faceNurbs(src->shape, s);
              const bool bu = c.text(1) != "V", bv = c.text(1) != "U";
              const int nu = bu ? s->NbUKnots() - 1 : 1, nv = bv ? s->NbVKnots() - 1 : 1;
              if (nu * nv == 1) continue;
              for (int i = 1; i <= nu; ++i)
                for (int j = 1; j <= nv; ++j) {
                  Handle(Geom_BSplineSurface) p = Handle(Geom_BSplineSurface)::DownCast(s->Copy());
                  const int u0 = bu ? i : 1, u1 = bu ? i + 1 : s->NbUKnots(), v0 = bv ? j : 1, v1 = bv ? j + 1 : s->NbVKnots();
                  p->Segment(s->UKnot(u0), s->UKnot(u1), s->VKnot(v0), s->VKnot(v1));
                  addLike(c, *src, BRepBuilderAPI_MakeFace(p, 1e-7).Face(), "span");
                }
              if (c.text(2) == "Yes") c.doc().remove(id);
            }
            c.resultMessage = c.created.empty() ? "They have one span each already" : std::to_string(c.created.size()) + " surfaces";
          }});
  add(r, {"RemoveAllNakedMicroEdges", {}, "Take very small open edges out of surfaces and polysurfaces", "Surfaces", Persona::All, {objs("Surfaces or polysurfaces", hasFaces)}, [](CommandContext& c) {
            int all = 0;
            for (auto id : c.objects(0)) {
              int f = 0, e = 0;
              const TopoDS_Shape s = nurbs::removeMicro(c.doc().get(id)->shape, std::max(tolOf(c.doc()) * 5, 1e-3), f, e);
              if (f + e) put(c, id, s, "micro"), all += f + e;
            }
            c.resultMessage = all ? "Took out " + std::to_string(all) : "No very small edges";
          }});

  // ---- cutting
  InputSpec otherSide = choice("Invert: keep the other side", {"No", "Yes"}, "No");
  InputSpec wire = obj1("Cutting curve or edge", isCurve);
  wire.acceptEdges = true;
  InputSpec cutting = choice("Direction", {"CurveNormal", "CPlaneNormal", "CPlaneX", "CPlaneY"}, "CurveNormal");
  cutting.options = {OptionSpec::toggle("DeleteInput", true)};
  const InputSpec solids = objs("Solids to cut", hasFaces), kept = choice("Keep all pieces", {"Yes", "No", "Pick"}, "Yes");
  CommandDef wc{"WireCut", {}, "Cut solids with a curve, an edge or a line through two points (Line), as with a hot wire; keep every piece, "
          "the largest, or the one you Pick; DeleteInput=No keeps the solids as they were", "Solid tools", Persona::Model,
          {wire, solids, cutting, kept, otherSide}, [](CommandContext& c) {
            const Answers a = c.a();
            const TopoDS_Shape s = a.on("Line") ? geom::polyline({a.point("l1"), a.point("l2")}).shape : shapeOfRef(c.doc(), a.object("0"));
            Chain k(s);
            const auto pl = drafting::planeOf(s, c.cplane());
            const std::string how = a.text("2"), keep = a.text("3");
            Vec3 d = how == "CPlaneX" ? c.cplane().xAxis : how == "CPlaneY" ? c.cplane().yAxis : c.cplane().normal();
            if (how == "CurveNormal" && pl) d = pl->normal();
            BBox b = geom::boundingBox(s);
            const auto ids = a.objects("1");
            for (auto id : ids) b.add(geom::boundingBox(c.doc().get(id)->shape));
            const double far = b.diagonal() * 2 + 1;
            // Depth: not right through, only so far from the curve into the objects, as a pocket.
            const double depth = std::abs(a.num("Depth", 0));
            if (depth > 0 && !k.closed()) throw GeometryError("a depth needs a closed curve; an open one is cut right through");
            if (!k.closed())
              for (bool atEnd : {false, true}) k.extend(atEnd, far, Chain::By::Line);  // the wire goes right through
            TopoDS_Shape wall;
            if (depth > 0) {
              BBox targets;
              for (auto id : ids) targets.add(geom::boundingBox(c.doc().get(id)->shape));
              const double side = (targets.center() - k.point(0)).dot(d) >= 0 ? 1 : -1;
              TopoDS_Shape flat;
              try {
                flat = geom::planarSurface({k.shape()}).shape;
              } catch (const GeometryError&) {
                throw GeometryError("a depth needs a flat closed curve");
              }
              wall = BRepPrimAPI_MakePrism(flat, occ::V(d * (side * depth))).Shape();
            } else
              wall = BRepPrimAPI_MakePrism(geom::move({k.shape(), {}}, d * -far).shape, occ::V(d * (2 * far))).Shape();
            int cut = 0;
            for (auto id : ids) {
              const auto src = c.doc().get(id);
              std::vector<TopoDS_Shape> pieces;
              if (depth > 0) {
                // What is left, and the plug that came out.
                const TopoDS_Shape rest = BRepAlgoAPI_Cut(src->shape, wall).Shape(), plug = BRepAlgoAPI_Common(src->shape, wall).Shape();
                for (auto& part : {rest, plug})
                  for (TopExp_Explorer x(part, TopAbs_SOLID); x.More(); x.Next()) pieces.push_back(x.Current());
              } else
                pieces = cutBy(src->shape, wall);
              if (pieces.size() < 2) continue;
              ++cut;
              // The largest first: by volume, and surfaces, which have none, by area.
              auto size = [](const TopoDS_Shape& x) {
                const double v = std::abs(geom::volume(x));
                return std::pair<double, double>{v, geom::area(x)};
              };
              std::sort(pieces.begin(), pieces.end(), [&](auto& x, auto& y) { return size(x) > size(y); });
              const bool all = keep == "Yes";
              if (keep == "Pick") {   // only the piece nearest the picked point stays
                const Vec3 at = a.point("at");
                auto away = [&](const TopoDS_Shape& x) { return geom::distance(x, geom::point(at).shape); };   // nothing inside it
                std::stable_sort(pieces.begin(), pieces.end(), [&](auto& x, auto& y) { return away(x) < away(y); });
              }
              // Keeping one side: the largest piece, or with Invert everything but it.
              const std::size_t first = keep == "No" && a.text("4") == "Yes" ? 1 : 0;
              if (c.a().opt("DeleteInput") != "No") put(c, id, pieces[first], "wirecut");
              else addLike(c, *src, pieces[first], "wirecut");
              if (all || first == 1)
                for (std::size_t i = first + 1; i < pieces.size(); ++i) addLike(c, *src, pieces[i], "wirecut");
            }
            if (!cut) throw GeometryError("the curve does not cut through any of them");
          }};
  wc.next = [wire, solids, cutting, kept, otherSide](const Answers& a) -> std::optional<InputSpec> {
    auto ask = [](InputSpec s, const char* key) {
      s.key = key;
      return s;
    };
    auto lineOption = [&](InputSpec s) {
      s.options.push_back(OptionSpec::toggle("Line", a.on("Line"), false));
      return s;
    };
    if (a.on("Line")) {
      if (!a.has("l1")) return lineOption(ask(pt("Start of the cutting line"), "l1"));
      if (!a.has("l2")) return ask(pt("End of the cutting line"), "l2");
    } else if (!a.has("0")) {
      return lineOption(ask(wire, "0"));
    }
    if (!a.has("1")) {
      InputSpec s = ask(solids, "1");
      s.options.push_back(OptionSpec::number("Depth", "0", false));
      return s;
    }
    if (!a.has("2")) return ask(cutting, "2");
    if (!a.has("3")) return ask(kept, "3");
    if (a.text("3") == "Pick" && !a.has("at")) return ask(pt("Point in or beside the piece to keep"), "at");
    if (a.text("3") == "No" && !a.has("4")) return ask(otherSide, "4");
    return std::nullopt;
  };
  wc.trailing = {OptionSpec::toggle("DeleteInput", true), OptionSpec::number("Depth", "0", false)};   // may be typed after the last answer too
  add(r, std::move(wc));
  auto slicePlane = [](CommandContext& c, const Plane& pl, const std::vector<ObjectId>& ids, std::vector<TopoDS_Shape>& out) {
    for (auto id : ids) {
      BBox b = geom::boundingBox(c.doc().get(id)->shape);
      const Vec3 m = b.center(), q = m - pl.normal() * (m - pl.origin).dot(pl.normal());
      Plane at = pl;
      at.origin = q;
      const double w = b.diagonal() + 1;
      out.push_back(geom::planeSurface(planeAt(at, q - at.xAxis * (w / 2) - at.yAxis * (w / 2)), w, w).shape);
    }
  };
  {
    CommandDef d;
    d.name = "CutPlane", d.group = "Surfaces", d.persona = Persona::Model;
    d.help = "Flat surfaces through objects along a line, to cut with; 3Point for a tilted one, Level for one along the construction plane";
    d.inputs = {objs("Objects", cuttable), pt("Start of the cutting line"), pt("End of the cutting line")};
    d.next = [in = d.inputs](const Answers& a) -> std::optional<InputSpec> {
      auto keyed = [](InputSpec s, const char* key) { s.key = key; return s; };
      if (!a.has("objects")) return keyed(in[0], "objects");
      if (!a.has("a")) {
        InputSpec s = keyed(pt(a.on("Level") ? "Point the level plane goes through" : "Start of the cutting line"), "a");
        if (!a.on("Level") && !a.on("3Point")) s.options = {OptionSpec::action("3Point"), OptionSpec::action("Level")};
        return s;
      }
      if (a.on("Level")) return std::nullopt;
      if (!a.has("b")) return keyed(a.on("3Point") ? pt("Second point of the plane") : in[2], "b");
      if (a.on("3Point") && !a.has("third")) return keyed(pt("Third point of the plane"), "third");
      return std::nullopt;
    };
    auto make = [slicePlane](CommandContext& c) {
      const Answers a = c.a();
      Plane p = c.cplane();
      p.origin = a.point("a");
      if (a.on("3Point")) {
        p.xAxis = (a.point("b") - p.origin).normalized();
        const Vec3 to = a.point("third") - p.origin;
        const Vec3 y = to - p.xAxis * to.dot(p.xAxis);
        if (p.xAxis.length() < 0.5 || y.length() < 1e-6) throw GeometryError("the three points must not be in one line");
        p.yAxis = y.normalized();
      } else if (!a.on("Level")) {
        p.xAxis = (a.point("b") - p.origin).normalized(), p.yAxis = c.cplane().normal();
        if (p.xAxis.cross(p.yAxis).length() < 1e-6) throw GeometryError("the line needs two different points on the construction plane");
        p.xAxis = (p.xAxis - p.yAxis * p.xAxis.dot(p.yAxis)).normalized();
      }
      std::vector<TopoDS_Shape> out;
      slicePlane(c, p, a.objects("objects"), out);
      return out;
    };
    d.run = [make](CommandContext& c) {
      for (auto& s : make(c)) c.addResult(freshShape(s, "cutplane"));
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      for (auto& s : make(c)) out.shapes.push_back(s);
    };
    add(r, std::move(d));
  }
  add(r, {"InfinitePlane", {"IP"}, "Curves and points where an endless plane meets objects", "Curves", Persona::All, {objs("Objects", [](const Object& o) { return notMesh(o) || o.kind() == GeomKind::Mesh; }), pt("Point on the plane"), choice("Plane", {"CPlane", "XY", "YZ", "ZX", "TwoPoints"}, "CPlane"), pt("Second point, for a plane by two points", "0,0")}, [](CommandContext& c) {
            const std::string w = c.text(2);
            Plane p = c.cplane();
            if (w == "XY") p = Plane::worldXY();
            else if (w == "YZ") p.xAxis = {0, 1, 0}, p.yAxis = {0, 0, 1};
            else if (w == "ZX") p.xAxis = {0, 0, 1}, p.yAxis = {1, 0, 0};
            else if (w == "TwoPoints") {
              const Vec3 d = c.point(3) - c.point(1);
              if (d.cross(c.cplane().normal()).length() < 1e-9) throw GeometryError("pick two different points");
              p.xAxis = d.normalized(), p.yAxis = c.cplane().normal();
              p.xAxis = (p.xAxis - p.yAxis * p.xAxis.dot(p.yAxis)).normalized();
            }
            p.origin = c.point(1);
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              if (o->kind() == GeomKind::Curve) {
                BBox b = geom::boundingBox(o->shape);
                b.add(p.origin);
                const double far = b.diagonal() * 2 + 1;
                const TopoDS_Shape sheet = geom::planeSurface(planeAt(p, p.origin - p.xAxis * far - p.yAxis * far), 2 * far, 2 * far).shape;
                for (auto& s : srf::intersect({o->shape, sheet})) c.addResult({s, {}});
              } else if (o->kind() != GeomKind::Point) {
                try {
                  c.addResult(geom::section(o->shape, p));
                } catch (const GeometryError&) {
                }
              }
            }
            if (c.created.empty()) throw GeometryError("the plane misses them all");
          }});

  // ---- surfaces that change along their way
  add(r, {"VariableOffsetSrf", {}, "Offset a surface by a different distance at each corner", "Surfaces", Persona::Model,
          {obj1("Surface", faceOne), num("Distance at the first corner", "1"), num("At the second (along U)", "1"), num("At the opposite corner", "1"), num("At the last (along V)", "1")},
          [](CommandContext& c) { c.addResult(freshShape(variableOffset(c.shapes(0)[0], {c.number(1), c.number(2), c.number(3), c.number(4)}), "offset")); }});
  auto variable = [&](const std::string& name, const std::string& what, const std::string& help) {
    CommandDef d;
    d.name = name, d.group = "Surfaces", d.help = help, d.persona = Persona::Model;
    d.inputs = {obj1("First surface", faceOne), obj1("Second surface", faceOne), num("Radius at the start", "1"), num("Radius at the end", "2"), choice("Trim and join", {"Trim", "TrimAndJoin", "No"}, "Trim")};
    const std::string word = what == "chamfer" ? "Distance" : "Radius";
    d.next = [word](const Answers& a) -> Next {
      const std::vector<Opt> o{Opt::list("TrimAndJoin", {"Trim", "TrimAndJoin", "No"}, "Trim"), Opt::text("Handles", "0", false)};
      auto face = [&](const std::string& p) {
        InputSpec s = obj1(p, faceOne);
        s.fresh = true;
        return s;
      };
      if (!a.has("a")) return keyed(face("First surface, on the side to keep"), "a", o);
      if (!a.has("b")) return keyed(face("Second surface, on the side to keep"), "b", o);
      if (!a.has("r1")) return keyed(num(word + " at the start", "1"), "r1", o);
      if (!a.has("r2")) return keyed(num(word + " at the end", "2"), "r2", o);
      if (!a.has("accept")) return xf::review(o, {}, "Press Enter to accept (Handles=0.5:3 gives a size part way along)");
      return std::nullopt;
    };
    auto build = [what](CommandContext& c, std::pair<Vec3, Vec3>* ends) {
      const Answers a = c.a();
      const ObjectId i = a.object("a"), j = a.object("b");
      const auto A = c.doc().get(i), B = c.doc().get(j);
      const Vec3 pa = geom::closestPoint(A->shape, a.picked(i).value_or(geom::centroid(A->shape))), pb = geom::closestPoint(B->shape, a.picked(j).value_or(geom::centroid(B->shape)));
      return between(A->shape, pa, B->shape, pb, a.number("r1"), a.number("r2"), what, handlesOf(a.opt("Handles")), ends);
    };
    // The blend as it would be, with its two ends named so that the sizes are not put the wrong way round.
    d.preview = [build](CommandContext& c, CommandPreview& out) {
      const Answers a = c.a();
      if (!a.has("r2") || a.object("a") == a.object("b")) return;
      std::pair<Vec3, Vec3> ends;
      for (auto& s : build(c, &ends).blend) out.shapes.push_back(s);
      for (auto [at, text] : {std::pair{ends.first, "start " + std::to_string(a.number("r1"))}, std::pair{ends.second, "end " + std::to_string(a.number("r2"))}}) {
        while (text.find('.') != std::string::npos && (text.back() == '0' || text.back() == '.')) {
          const bool dot = text.back() == '.';
          text.pop_back();
          if (dot) break;
        }
        Annotation n;
        n.text = text;
        n.plane = c.cplane();
        n.plane.origin = at;
        out.notes.push_back(n);
      }
    };
    d.run = [what, build](CommandContext& c) {
      const Answers a = c.a();
      const ObjectId i = a.object("a"), j = a.object("b");
      if (i == j) throw GeometryError("pick two different surfaces");
      const auto A = c.doc().get(i);
      const auto f = build(c, nullptr);
      const std::string trim = a.opt("TrimAndJoin");
      if (trim == "TrimAndJoin") {
        std::vector<TopoDS_Shape> all{f.a, f.b};
        all.insert(all.end(), f.blend.begin(), f.blend.end());
        c.doc().remove(j);
        return put(c, i, nurbs::joinSurfaces(all, 0.01, false), "blend");
      }
      if (trim == "Trim") put(c, i, f.a, "blend"), put(c, j, f.b, "blend");
      for (auto& s : f.blend) addLike(c, *A, s, "blend");
    };
    add(r, d);
  };
  variable("VariableFilletSrf", "fillet", "Round fillet between two surfaces with a radius that changes along it");
  variable("VariableChamferSrf", "chamfer", "Straight bevel between two surfaces with a width that changes along it");
  variable("VariableBlendSrf", "blend", "Smooth blend between two surfaces with a width that changes along it");
  add(r, {"TweenSurfaces", {}, "Surfaces in between two surfaces", "Surfaces", Persona::Model, {obj1("First surface", faceOne), obj1("Second surface", faceOne), num("Number of surfaces", "1"), choice("Flip the second", {"No", "U", "V", "Both"}, "No")}, [](CommandContext& c) {
            Handle(Geom_BSplineSurface) a, b;
            nurbs::faceNurbs(shapeOfRef(c.doc(), c.object(0)), a), nurbs::faceNurbs(shapeOfRef(c.doc(), c.object(1)), b);
            const std::string flip = c.text(3);
            if (flip == "U" || flip == "Both") b->UReverse();
            if (flip == "V" || flip == "Both") b->VReverse();
            const int n = std::clamp(c.integer(2), 1, 500);
            const int nu = std::max(countFor(a, true), countFor(b, true)), nv = std::max(countFor(a, false), countFor(b, false));
            bool same = a->UDegree() == b->UDegree() && a->VDegree() == b->VDegree() && a->NbUPoles() == b->NbUPoles() && a->NbVPoles() == b->NbVPoles() && a->NbUKnots() == b->NbUKnots() && a->NbVKnots() == b->NbVKnots() && !a->IsURational() && !b->IsURational() && !a->IsVRational() && !b->IsVRational() && a->IsUPeriodic() == b->IsUPeriodic() && a->IsVPeriodic() == b->IsVPeriodic();
            auto ratio = [](double x, double lo, double hi) { return (x - lo) / (hi - lo); };
            for (int i = 1; same && i <= a->NbUKnots(); ++i) same = std::abs(ratio(a->UKnot(i), a->UKnot(1), a->UKnot(a->NbUKnots())) - ratio(b->UKnot(i), b->UKnot(1), b->UKnot(b->NbUKnots()))) < 1e-9;
            for (int i = 1; same && i <= a->NbVKnots(); ++i) same = std::abs(ratio(a->VKnot(i), a->VKnot(1), a->VKnot(a->NbVKnots())) - ratio(b->VKnot(i), b->VKnot(1), b->VKnot(b->NbVKnots()))) < 1e-9;
            const Samples x = sampled(a, nu, nv), y = sampled(b, nu, nv);
            for (int k = 1; k <= n; ++k) {
              const double t = double(k) / (n + 1);
              if (same) {
                Handle(Geom_BSplineSurface) s = Handle(Geom_BSplineSurface)::DownCast(a->Copy());
                for (int i = 1; i <= s->NbUPoles(); ++i)
                  for (int j = 1; j <= s->NbVPoles(); ++j) s->SetPole(i, j, occ::P(occ::toVec(a->Pole(i, j)) * (1 - t) + occ::toVec(b->Pole(i, j)) * t));
                c.addResult(freshShape(BRepBuilderAPI_MakeFace(s, 1e-7).Face(), "tween"));
                continue;
              }
              std::vector<Vec3> p;
              for (std::size_t i = 0; i < x.p.size(); ++i) p.push_back(x.p[i] * (1 - t) + y.p[i] * t);
              c.addResult(freshShape(srf::srfPtGrid(p, nu), "tween"));
            }
          }});
  add(r, {"SphereTangentToThreeSurfaces", {}, "Sphere of a radius that touches three surfaces", "Solids", Persona::Model, {faceInput("Three surfaces", 3, true), num("Radius", "5"), pt("Point near where the middle of the sphere should be")}, [](CommandContext& c) {
            const auto s = c.shapes(0);
            if (s.size() != 3) throw GeometryError("pick three surfaces");
            const double r = c.number(1);
            Vec3 m = c.point(2);
            for (int it = 0; it < 80; ++it) {
              // Newton: the way each distance grows is the direction from the nearest point.
              Vec3 g[3];
              double e[3], worst = 0;
              for (int i = 0; i < 3; ++i) {
                const Vec3 d = m - geom::closestPoint(s[std::size_t(i)], m);
                const double l = d.length();
                if (l < 1e-9) throw GeometryError("pick a point away from the surfaces");
                g[i] = d / l, e[i] = r - l, worst = std::max(worst, std::abs(e[i]));
              }
              if (worst < 1e-7) {
                c.addResult(geom::sphere(m, r));
                return;
              }
              const double det = g[0].dot(g[1].cross(g[2]));
              if (std::abs(det) < 1e-9) break;
              Vec3 step = (g[1].cross(g[2]) * e[0] + g[2].cross(g[0]) * e[1] + g[0].cross(g[1]) * e[2]) / det;
              if (step.length() > 2 * r) step = step.normalized() * (2 * r);
              m = m + step;
            }
            throw GeometryError("no sphere of that radius touches all three near there");
          }});

  // ---- measuring
  auto tell = [&](const std::string& name, const std::string& help, std::vector<InputSpec> in, CommandFn run, bool changes = false) {
    CommandDef d{name, {}, help, "Analyze", Persona::Model, std::move(in), std::move(run)};
    d.modifiesDocument = changes;
    add(r, d);
  };
  tell("Clash", "Find objects of two sets that touch, overlap or come too near", {objs("First set", cuttable), objs("Second set; the same objects again compares them with each other", cuttable), num("Clearance", "0"), choice("Mark with points", {"Yes", "No"}, "Yes")}, [](CommandContext& c) {
    const auto a = c.objects(0), b = c.objects(1);
    const double gap = std::max(c.number(2), 0.0);
    std::set<std::pair<ObjectId, ObjectId>> done;
    std::set<ObjectId> hit;
    int n = 0;
    std::map<ObjectId, BBox> box;
    for (auto* v : {&a, &b})
      for (auto id : *v)
        if (!box.count(id)) box[id] = geom::boundingBox(c.doc().get(id)->shape);
    for (auto i : a)
      for (auto j : b) {
        if (i == j || !done.insert(std::minmax(i, j)).second) continue;
        const BBox &x = box[i], &y = box[j];
        if (x.min.x > y.max.x + gap || y.min.x > x.max.x + gap || x.min.y > y.max.y + gap || y.min.y > x.max.y + gap || x.min.z > y.max.z + gap || y.min.z > x.max.z + gap) continue;
        BRepExtrema_DistShapeShape d(c.doc().get(i)->shape, c.doc().get(j)->shape);
        if (!d.IsDone() || d.NbSolution() < 1 || d.Value() > gap + 1e-9) continue;
        ++n, hit.insert(i), hit.insert(j);
        const Vec3 p = (occ::toVec(d.PointOnShape1(1)) + occ::toVec(d.PointOnShape2(1))) * 0.5;
        c.print("Objects " + std::to_string(i) + " and " + std::to_string(j) + (d.Value() < 1e-9 ? " meet or overlap" : " are " + big(d.Value()) + " apart"));
        if (c.text(3) == "Yes") c.addResult(geom::point(p));
      }
    c.doc().selectOnly({hit.begin(), hit.end()});
    c.resultMessage = n ? std::to_string(n) + (n == 1 ? " clash" : " clashes") : "No clashes";
  }, true);
  tell("Hydrostatics", "How a closed body floats: volume, centre and areas below a water level", {objs("Closed solids", isSolid), num("Water level (Z)", "0"), num("Water density, in kg per cubic metre", "1025")}, [](CommandContext& c) {
    const double z = c.number(1);
    double vol = 0, wet = 0, plane = 0;
    Vec3 first, planeC;
    for (auto& s : c.shapes(0)) {
      const BBox b = geom::boundingBox(s);
      if (b.min.z >= z) continue;
      const Vec3 lo{b.min.x - 1, b.min.y - 1, b.min.z - 1}, hi{b.max.x + 1, b.max.y + 1, z};
      const TopoDS_Shape under = b.max.z <= z ? s : BRepAlgoAPI_Common(s, geom::box(lo, hi).shape).Shape();
      const double v = geom::volume(under);
      if (v < 1e-9) continue;
      vol += v, first += occ::toVec(geom::massProperties(under, true).CentreOfMass()) * v;
      for (auto& f : facesOf(under)) {
        const BBox fb = geom::boundingBox(f, true);
        const double ar = geom::area(f);
        if (b.max.z > z && fb.min.z > z - 1e-6) plane += ar, planeC += geom::centroid(f) * ar;
        else wet += ar;
      }
    }
    if (vol <= 0) throw GeometryError("nothing lies below that level");
    const Vec3 m = first / vol;
    const std::string unit = unitName(c.doc().state().units);
    const double metres = unitToMm(c.doc().state().units) / 1000, kg = vol * metres * metres * metres * c.number(2);
    c.print("Volume under water: " + big(vol) + " " + unit + "3");
    c.print("Displacement: " + big(kg, 4) + " kg");
    c.print("Centre of buoyancy: " + big(m.x) + ", " + big(m.y) + ", " + big(m.z));
    c.print("Wetted area: " + big(wet) + " " + unit + "2");
    if (plane > 0) c.print("Waterplane area: " + big(plane) + " " + unit + "2, centre " + big(planeC.x / plane) + ", " + big(planeC.y / plane));
    c.resultMessage = "Displacement " + big(kg, 4) + " kg";
  });
  tell("CutVolume", "The volume a closed solid shares with a box", {obj1("Closed solid", isSolid), obj1("Box", isSolid)}, [](CommandContext& c) {
    BRepAlgoAPI_Common k(c.shapes(0)[0], c.shapes(1)[0]);
    const double v = k.IsDone() ? geom::volume(k.Shape()) : 0;
    c.resultMessage = v > 1e-9 ? "Shared volume " + big(v) + " " + unitName(c.doc().state().units) + "3" : "They share nothing";
  });
}

TopoDS_Shape cmdutil::pushedOpenFace(const TopoDS_Shape& shape, const TopoDS_Face& face, const Vec3& by, double tol) {
  return pushedOpen(shape, face, by, tol);
}

}  // namespace ak
