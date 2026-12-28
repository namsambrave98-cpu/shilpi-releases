// Akriti core: drafting operations (trim, split, extend, dimensions, hatches, cplanes).
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>

#include "occt_util.hpp"

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepLib_FindSurface.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom_Plane.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <sstream>

namespace ak::drafting {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTol = 1e-6;

double dist(const TopoDS_Shape& a, const TopoDS_Shape& b) {
  BRepExtrema_DistShapeShape d(a, b);
  if (!d.IsDone() || d.NbSolution() == 0) return 1e300;
  return d.Value();
}

TopoDS_Shape vertexAt(const Vec3& p) { return BRepBuilderAPI_MakeVertex(occ::P(p)).Vertex(); }

bool isClosedCurveImpl(const TopoDS_Shape& s) {
  TopTools_IndexedDataMapOfShapeListOfShape m;
  TopExp::MapShapesAndAncestors(s, TopAbs_VERTEX, TopAbs_EDGE, m);
  if (m.Extent() == 0) return false;
  for (int i = 1; i <= m.Extent(); ++i)
    if (m(i).Extent() < 2) return false;
  return true;
}

// Join edges into wires where they share vertices; one shape per connected chain.
std::vector<TopoDS_Shape> chains(const std::vector<TopoDS_Edge>& edges, const TopTools_IndexedMapOfShape& cutVertices) {
  std::vector<int> group(edges.size(), -1);
  // vertex -> edge indices
  TopTools_IndexedMapOfShape verts;
  std::map<int, std::vector<int>> byVertex;
  for (std::size_t i = 0; i < edges.size(); ++i)
    for (TopExp_Explorer ex(edges[i], TopAbs_VERTEX); ex.More(); ex.Next()) {
      if (cutVertices.Contains(ex.Current())) continue;
      int vi = verts.Add(ex.Current());
      byVertex[vi].push_back(int(i));
    }
  int groups = 0;
  for (std::size_t i = 0; i < edges.size(); ++i) {
    if (group[i] >= 0) continue;
    std::vector<int> stack{int(i)};
    group[i] = groups;
    while (!stack.empty()) {
      int e = stack.back();
      stack.pop_back();
      for (TopExp_Explorer ex(edges[e], TopAbs_VERTEX); ex.More(); ex.Next()) {
        int vi = verts.FindIndex(ex.Current());
        if (vi == 0) continue;
        for (int o : byVertex[vi])
          if (group[o] < 0) {
            group[o] = groups;
            stack.push_back(o);
          }
      }
    }
    ++groups;
  }
  std::vector<TopoDS_Shape> out;
  for (int g = 0; g < groups; ++g) {
    TopTools_ListOfShape list;
    int count = 0;
    TopoDS_Edge single;
    for (std::size_t i = 0; i < edges.size(); ++i)
      if (group[i] == g) {
        list.Append(edges[i]);
        single = edges[i];
        ++count;
      }
    if (count == 1) {
      out.push_back(single);
      continue;
    }
    BRepBuilderAPI_MakeWire mw;
    mw.Add(list);
    if (mw.IsDone()) out.push_back(mw.Wire());
    else
      for (TopTools_ListOfShape::Iterator it(list); it.More(); it.Next()) out.push_back(it.Value());
  }
  return out;
}

// `tolerance`: how close a cutter has to come to cut, as the file's tolerance has it.
std::vector<TopoDS_Shape> splitAt(const TopoDS_Shape& curve, const std::vector<TopoDS_Shape>& cutters, bool& didCut, double tolerance) {
  TopTools_ListOfShape args, tools;
  args.Append(curve);
  for (const auto& c : cutters)
    if (!c.IsNull()) tools.Append(c);
  if (tools.IsEmpty()) throw GeometryError("pick at least one cutting object");
  BRepAlgoAPI_Splitter sp;
  sp.SetArguments(args);
  sp.SetTools(tools);
  sp.SetFuzzyValue(std::max(1e-6, tolerance));
  sp.Build();
  if (!sp.IsDone()) throw GeometryError("could not cut the curve");
  std::vector<TopoDS_Edge> edges;
  for (TopExp_Explorer ex(sp.Shape(), TopAbs_EDGE); ex.More(); ex.Next()) edges.push_back(TopoDS::Edge(ex.Current()));
  // Vertices that lie on a cutter are cut points.
  TopTools_IndexedMapOfShape allV, cutV;
  TopExp::MapShapes(sp.Shape(), TopAbs_VERTEX, allV);
  for (int i = 1; i <= allV.Extent(); ++i)
    for (const auto& c : cutters)
      if (!c.IsNull() && dist(allV(i), c) < std::max(1e-4, 2 * tolerance)) {
        cutV.Add(allV(i));
        break;
      }
  didCut = cutV.Extent() > 0;
  return chains(edges, cutV);
}

// What a trim keeps is cut nowhere else, as in Rhino: pieces that still touch are one curve again, and
// a line or arc that a cutter only crossed is one edge again.
std::vector<TopoDS_Shape> joinKept(const std::vector<TopoDS_Shape>& pieces) {
  std::vector<TopoDS_Edge> edges;
  for (const auto& p : pieces)
    for (TopExp_Explorer ex(p, TopAbs_EDGE); ex.More(); ex.Next()) edges.push_back(TopoDS::Edge(ex.Current()));
  if (edges.size() < 2) return pieces;
  auto joined = chains(edges, {});
  // Edges from one curve merge; a corner that the curve had before (a polyline's) stays.
  for (auto& w : joined) {
    if (w.ShapeType() != TopAbs_WIRE) continue;
    ShapeUpgrade_UnifySameDomain unify(w, true, false, false);
    unify.Build();
    if (!unify.Shape().IsNull()) w = unify.Shape();
  }
  return joined;
}

}  // namespace

// ---------------------------------------------------------------- trim/split
bool isClosed(const TopoDS_Shape& curve) { return isClosedCurveImpl(curve); }

std::vector<TopoDS_Shape> splitCurve(const TopoDS_Shape& curve, const std::vector<TopoDS_Shape>& cutters, double tolerance) {
  bool cut = false;
  auto pieces = splitAt(curve, cutters, cut, tolerance);
  if (!cut || pieces.size() < 2) throw GeometryError("the cutting objects don't cross this curve");
  return pieces;
}

std::vector<TopoDS_Shape> trimCurve(const TopoDS_Shape& curve, const std::vector<TopoDS_Shape>& cutters,
                                    const Vec3& pick, double tolerance) {
  bool cut = false;
  auto pieces = splitAt(curve, cutters, cut, tolerance);
  if (!cut || pieces.size() < 2) {
    if (cut && isClosedCurveImpl(curve)) throw GeometryError("a closed curve must be cut in two places to trim it");
    throw GeometryError("the cutting objects don't cross this curve");
  }
  TopoDS_Shape pv = vertexAt(pick);
  std::size_t best = 0;
  double bestD = 1e300;
  for (std::size_t i = 0; i < pieces.size(); ++i) {
    double d = dist(pieces[i], pv);
    if (d < bestD) {
      bestD = d;
      best = i;
    }
  }
  pieces.erase(pieces.begin() + long(best));
  return joinKept(pieces);
}

TopoDS_Shape extendCurve(const TopoDS_Shape& curve, const Vec3& pick, double length) {
  if (length <= 0) throw GeometryError("the extension length must be positive");
  if (isClosedCurveImpl(curve)) throw GeometryError("a closed curve has no end to extend");
  TopoDS_Wire w;
  if (curve.ShapeType() == TopAbs_WIRE) w = TopoDS::Wire(curve);
  else if (curve.ShapeType() == TopAbs_EDGE) w = BRepBuilderAPI_MakeWire(TopoDS::Edge(curve)).Wire();
  else {
    BRepBuilderAPI_MakeWire mw;
    TopTools_ListOfShape l;
    for (TopExp_Explorer ex(curve, TopAbs_EDGE); ex.More(); ex.Next()) l.Append(ex.Current());
    mw.Add(l);
    if (!mw.IsDone()) throw GeometryError("pick a single connected curve");
    w = mw.Wire();
  }
  BRepAdaptor_CompCurve cc(w);
  double t0 = cc.FirstParameter(), t1 = cc.LastParameter();
  gp_Pnt p0, p1;
  gp_Vec d0, d1;
  cc.D1(t0, p0, d0);
  cc.D1(t1, p1, d1);
  bool atStart = (occ::toVec(p0) - pick).length() < (occ::toVec(p1) - pick).length();
  Vec3 end = atStart ? occ::toVec(p0) : occ::toVec(p1);
  Vec3 dir = atStart ? -occ::toVec(d0).normalized() : occ::toVec(d1).normalized();
  if (dir.length() < 0.5) throw GeometryError("the curve has no direction at that end");
  TopoDS_Edge ext = BRepBuilderAPI_MakeEdge(occ::P(end), occ::P(end + dir * length)).Edge();
  BRepBuilderAPI_MakeWire mw(w);
  mw.Add(ext);
  if (!mw.IsDone()) throw GeometryError("could not extend the curve");
  return mw.Wire();
}

// ---------------------------------------------------------------- cplanes
std::optional<Plane> planeOf(const TopoDS_Shape& s, const Plane& hint) {
  BRepLib_FindSurface fs(s, 1e-4, Standard_True);
  if (!fs.Found()) return std::nullopt;
  Handle(Geom_Plane) gp = Handle(Geom_Plane)::DownCast(fs.Surface());
  if (gp.IsNull()) return std::nullopt;
  gp_Pln pln = gp->Pln();
  Vec3 nrm = occ::toVec(pln.Axis().Direction());
  if (nrm.dot(hint.normal()) < 0) nrm = -nrm;
  Plane out;
  BBox bb = geom::boundingBox(s);
  Vec3 c = bb.center();
  out.origin = c - nrm * (c - occ::toVec(pln.Location())).dot(nrm);
  Vec3 x = hint.xAxis - nrm * hint.xAxis.dot(nrm);
  if (x.length() < 1e-6) x = hint.yAxis - nrm * hint.yAxis.dot(nrm);
  out.xAxis = x.normalized();
  out.yAxis = nrm.cross(out.xAxis).normalized();
  return out;
}

Plane plane3Pt(const Vec3& origin, const Vec3& xPoint, const Vec3& yPoint) {
  Vec3 x = (xPoint - origin).normalized();
  if (x.length() < 0.5) throw GeometryError("the x-axis point is on the origin");
  Vec3 y0 = yPoint - origin;
  Vec3 y = (y0 - x * y0.dot(x)).normalized();
  if (y.length() < 0.5) throw GeometryError("the three points are in a line");
  return {origin, x, y};
}

}  // namespace ak::drafting
