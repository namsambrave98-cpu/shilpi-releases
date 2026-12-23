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
      for (TopTools_ListIteratorOfListOfShape it(list); it.More(); it.Next()) out.push_back(it.Value());
  }
  return out;
}

std::vector<TopoDS_Shape> splitAt(const TopoDS_Shape& curve, const std::vector<TopoDS_Shape>& cutters, bool& didCut) {
  TopTools_ListOfShape args, tools;
  args.Append(curve);
  for (const auto& c : cutters)
    if (!c.IsNull()) tools.Append(c);
  if (tools.IsEmpty()) throw GeometryError("pick at least one cutting object");
  BRepAlgoAPI_Splitter sp;
  sp.SetArguments(args);
  sp.SetTools(tools);
  sp.SetFuzzyValue(1e-6);
  sp.Build();
  if (!sp.IsDone()) throw GeometryError("could not cut the curve");
  std::vector<TopoDS_Edge> edges;
  for (TopExp_Explorer ex(sp.Shape(), TopAbs_EDGE); ex.More(); ex.Next()) edges.push_back(TopoDS::Edge(ex.Current()));
  // Vertices that lie on a cutter are cut points.
  TopTools_IndexedMapOfShape allV, cutV;
  TopExp::MapShapes(sp.Shape(), TopAbs_VERTEX, allV);
  for (int i = 1; i <= allV.Extent(); ++i)
    for (const auto& c : cutters)
      if (!c.IsNull() && dist(allV(i), c) < 1e-4) {
        cutV.Add(allV(i));
        break;
      }
  didCut = cutV.Extent() > 0;
  return chains(edges, cutV);
}

// ---- annotation helpers
struct Builder {
  BRep_Builder b;
  TopoDS_Compound c;
  Builder() { b.MakeCompound(c); }
  void line(const Vec3& p, const Vec3& q) {
    if ((q - p).length() < kTol) return;
    b.Add(c, BRepBuilderAPI_MakeEdge(occ::P(p), occ::P(q)).Edge());
  }
  void arrow(const Vec3& tip, const Vec3& dir, const Vec3& n, double h) {
    Vec3 d = dir.normalized();
    Vec3 perp = n.cross(d).normalized();
    double len = h * 0.9, w = h * 0.17;
    BRepBuilderAPI_MakePolygon poly(occ::P(tip), occ::P(tip - d * len + perp * w), occ::P(tip - d * len - perp * w),
                                    Standard_True);
    if (poly.IsDone()) b.Add(c, poly.Wire());
  }
  void arc(const Vec3& a, const Vec3& m, const Vec3& e) {
    GC_MakeArcOfCircle mk(occ::P(a), occ::P(m), occ::P(e));
    if (mk.IsDone()) b.Add(c, BRepBuilderAPI_MakeEdge(mk.Value()).Edge());
  }
  void vertex(const Vec3& p) { b.Add(c, BRepBuilderAPI_MakeVertex(occ::P(p)).Vertex()); }
};

Vec3 inPlane(const Plane& pl, const Vec3& v) {
  Vec3 n = pl.normal();
  return v - n * v.dot(n);
}

Vec3 project(const Plane& pl, const Vec3& p) { return p - pl.normal() * (p - pl.origin).dot(pl.normal()); }

// Make text read left to right, or bottom to top when vertical.
Vec3 readable(const Plane& pl, Vec3 dir) {
  double u = dir.dot(pl.xAxis), v = dir.dot(pl.yAxis);
  if (u < -1e-9 || (std::abs(u) <= 1e-9 && v < 0)) dir = -dir;
  return dir.normalized();
}

double approxTextWidth(const std::string& s, double h) {
  // Count UTF-8 code points.
  std::size_t n = 0;
  for (unsigned char ch : s)
    if ((ch & 0xC0) != 0x80) ++n;
  return 0.62 * h * double(n);
}

std::string fmtNumber(double v) {
  std::ostringstream os;
  if (std::abs(v - std::round(v)) < 0.05) os << static_cast<long long>(std::llround(v));
  else {
    os.setf(std::ios::fixed);
    os.precision(1);
    os << v;
  }
  return os.str();
}

// A horizontal shoulder at `at` heading away from `from`, with the text above it.
void shoulderText(Builder& B, Annotation& a, const Vec3& at, const Vec3& from) {
  const Plane& pl = a.plane;
  double side = (at - from).dot(pl.xAxis) >= 0 ? 1.0 : -1.0;
  double w = std::max(a.height * 1.2, approxTextWidth(a.display, a.height) + a.height * 0.4);
  Vec3 end = at + pl.xAxis * (side * w);
  B.line(at, end);
  a.textDir = pl.xAxis;
  a.textPoint = (at + end) * 0.5 + pl.yAxis * (a.height * 0.35);
}

}  // namespace

// ---------------------------------------------------------------- trim/split
bool isClosed(const TopoDS_Shape& curve) { return isClosedCurveImpl(curve); }

std::vector<TopoDS_Shape> splitCurve(const TopoDS_Shape& curve, const std::vector<TopoDS_Shape>& cutters) {
  bool cut = false;
  auto pieces = splitAt(curve, cutters, cut);
  if (!cut || pieces.size() < 2) throw GeometryError("the cutting objects don't cross this curve");
  return pieces;
}

std::vector<TopoDS_Shape> trimCurve(const TopoDS_Shape& curve, const std::vector<TopoDS_Shape>& cutters,
                                    const Vec3& pick) {
  bool cut = false;
  auto pieces = splitAt(curve, cutters, cut);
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
  return pieces;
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

// ---------------------------------------------------------------- annotations
double measure(const Annotation& a) {
  const auto& p = a.points;
  const Plane& pl = a.plane;
  if ((a.kind == "Linear" || a.kind == "Aligned") && p.size() >= 3) {
    Vec3 d = inPlane(pl, p[1] - p[0]);
    if (a.kind == "Aligned") return d.length();
    Vec3 mid = (p[0] + p[1]) * 0.5, off = inPlane(pl, p[2] - mid);
    bool horizontal = std::abs(off.dot(pl.yAxis)) >= std::abs(off.dot(pl.xAxis));
    return std::abs(d.dot(horizontal ? pl.xAxis : pl.yAxis));
  }
  if ((a.kind == "Radius" || a.kind == "Diameter") && p.size() >= 2) {
    double r = inPlane(pl, p[1] - p[0]).length();
    return a.kind == "Radius" ? r : 2 * r;
  }
  if (a.kind == "Angle" && p.size() >= 3) {
    Vec3 d1 = inPlane(pl, p[1] - p[0]).normalized(), d2 = inPlane(pl, p[2] - p[0]).normalized();
    return std::atan2(d1.cross(d2).length(), d1.dot(d2)) * 180.0 / kPi;
  }
  return 0.0;
}

std::string formatMeasure(const Annotation& a, double v) {
  if (a.kind == "Radius") return "R" + fmtNumber(v);
  if (a.kind == "Diameter") return "\xC3\x98" + fmtNumber(v);   // Ø
  if (a.kind == "Angle") return fmtNumber(v) + "\xC2\xB0";      // °
  return fmtNumber(v);
}

TopoDS_Shape build(Annotation& a) {
  Builder B;
  Plane& pl = a.plane;
  pl.xAxis = pl.xAxis.normalized();
  pl.yAxis = (pl.yAxis - pl.xAxis * pl.yAxis.dot(pl.xAxis)).normalized();
  const Vec3 n = pl.normal();
  const double h = a.height > 0 ? a.height : 3.5;
  std::vector<Vec3> p;
  for (const auto& q : a.points) p.push_back(project(pl, q));
  const double gap = h * 0.4, ext = h * 0.5;

  std::string measured = formatMeasure(a, a.kind == "Angle" ? measure(a) : measure(a) * a.measureScale);
  a.display = a.text;
  for (std::size_t pos; (pos = a.display.find("<>")) != std::string::npos;) a.display.replace(pos, 2, measured);

  auto need = [&](std::size_t k) {
    if (p.size() < k) throw GeometryError(a.kind + " needs " + std::to_string(k) + " points");
  };

  if (a.kind == "Text") {
    need(1);
    a.textPoint = p[0];
    a.textDir = pl.xAxis;
    B.vertex(p[0]);
  } else if (a.kind == "Linear" || a.kind == "Aligned") {
    need(3);
    Vec3 dirA;
    if (a.kind == "Aligned") {
      dirA = inPlane(pl, p[1] - p[0]).normalized();
      if (dirA.length() < 0.5) throw GeometryError("the two points are the same");
    } else {
      Vec3 mid = (p[0] + p[1]) * 0.5, off = p[2] - mid;
      dirA = std::abs(off.dot(pl.yAxis)) >= std::abs(off.dot(pl.xAxis)) ? pl.xAxis : pl.yAxis;
    }
    Vec3 dirB = n.cross(dirA).normalized();
    double lineAt = (p[2] - p[0]).dot(dirB);
    Vec3 q1 = p[0] + dirB * lineAt;
    Vec3 q2 = p[1] + dirB * ((p[0] - p[1]).dot(dirB) + lineAt);
    for (int i = 0; i < 2; ++i) {
      Vec3 from = i ? p[1] : p[0], to = i ? q2 : q1;
      double l = (to - from).dot(dirB);
      if (std::abs(l) > gap) {
        double s = l > 0 ? 1.0 : -1.0;
        B.line(from + dirB * (s * gap), to + dirB * (s * ext));
      }
    }
    Vec3 e = (q2 - q1);
    double len = e.length();
    if (len < kTol) throw GeometryError("the dimension has no length");
    e = e / len;
    if (len > 2.4 * h) {
      B.line(q1, q2);
      B.arrow(q1, -e, n, h);
      B.arrow(q2, e, n, h);
    } else {  // short: arrows outside, pointing in
      B.line(q1 - e * (1.8 * h), q2 + e * (1.8 * h));
      B.arrow(q1, e, n, h);
      B.arrow(q2, -e, n, h);
    }
    a.textDir = readable(pl, e);
    Vec3 up = n.cross(a.textDir).normalized();
    a.textPoint = (q1 + q2) * 0.5 + up * (h * 0.35);
  } else if (a.kind == "Radius" || a.kind == "Diameter") {
    need(3);
    Vec3 c = p[0];
    double r = (p[1] - c).length();
    Vec3 d = (p[2] - c).normalized();
    if (d.length() < 0.5) d = (p[1] - c).normalized();
    Vec3 tip = c + d * r;
    bool outside = (p[2] - c).length() > r;
    if (a.kind == "Radius") {
      B.line(c, outside ? p[2] : tip);
      B.arrow(tip, outside ? -d : d, n, h);
    } else {
      Vec3 tip2 = c - d * r;
      B.line(tip2, outside ? p[2] : tip);
      B.arrow(tip, d, n, h);
      B.arrow(tip2, -d, n, h);
    }
    if (outside) shoulderText(B, a, p[2], c);
    else {
      a.textDir = readable(pl, d);
      a.textPoint = (c + tip) * 0.5 + n.cross(a.textDir).normalized() * (h * 0.35);
    }
  } else if (a.kind == "Angle") {
    need(4);
    Vec3 v = p[0];
    Vec3 d1 = (p[1] - v).normalized(), d2 = (p[2] - v).normalized();
    if (d1.length() < 0.5 || d2.length() < 0.5) throw GeometryError("the angle legs need length");
    double R = (p[3] - v).length();
    if (R < kTol) throw GeometryError("pick the arc location away from the vertex");
    Vec3 bis = (d1 + d2).normalized();
    if (bis.length() < 0.5) bis = n.cross(d1).normalized();
    Vec3 s = v + d1 * R, m = v + bis * R, e = v + d2 * R;
    B.arc(s, m, e);
    for (int i = 0; i < 2; ++i) {
      Vec3 dl = i ? d2 : d1, leg = i ? p[2] : p[1];
      double legLen = (leg - v).length();
      if (R > legLen + gap) B.line(v + dl * (legLen + gap), v + dl * (R + ext));
    }
    Vec3 t1 = n.cross(d1).normalized(), t2 = n.cross(d2).normalized();
    if (t1.dot(bis) < 0) t1 = -t1;  // tangent pointing into the arc
    if (t2.dot(bis) < 0) t2 = -t2;
    B.arrow(s, -t1, n, h);
    B.arrow(e, -t2, n, h);
    a.textDir = readable(pl, n.cross(bis));
    a.textPoint = m + bis * (h * 0.4);
  } else if (a.kind == "Leader") {
    need(2);
    for (std::size_t i = 1; i < p.size(); ++i) B.line(p[i - 1], p[i]);
    B.arrow(p[0], p[0] - p[1], n, h);
    shoulderText(B, a, p.back(), p[p.size() - 2]);
  } else {
    throw GeometryError("unknown annotation kind " + a.kind);
  }
  return B.c;
}

TopoDS_Shape mapAnnotation(Annotation& a, const PointMap& f) {
  for (auto& q : a.points) q = f(q);
  Vec3 o = f(a.plane.origin);
  Vec3 x = f(a.plane.origin + a.plane.xAxis) - o, y = f(a.plane.origin + a.plane.yAxis) - o;
  double s = x.length();
  if (s > kTol) a.height *= s;
  a.plane.origin = o;
  a.plane.xAxis = x.normalized();
  a.plane.yAxis = (y - a.plane.xAxis * y.dot(a.plane.xAxis)).normalized();
  return build(a);
}

// ---------------------------------------------------------------- hatches
namespace {
struct Family {
  double angleDeg, spacing;
};
std::map<std::string, std::vector<Family>> patternTable() {
  return {{"Solid", {}},
          {"Lines", {{45, 3}}},
          {"Dense", {{45, 1.5}}},
          {"Cross", {{45, 3}, {135, 3}}},
          {"Grid", {{0, 5}, {90, 5}}},
          {"Horizontal", {{0, 3}}},
          {"Vertical", {{90, 3}}}};
}
}  // namespace

std::vector<std::string> hatchPatterns() {
  return {"Lines", "Cross", "Solid", "Grid", "Dense", "Horizontal", "Vertical"};
}

TopoDS_Shape hatch(const std::vector<TopoDS_Shape>& boundaries, const std::string& pattern, double scale,
                   double angleDeg) {
  auto table = patternTable();
  auto it = table.find(pattern);
  if (it == table.end()) throw GeometryError("unknown hatch pattern " + pattern);
  if (scale <= 0) throw GeometryError("the hatch scale must be positive");
  for (const auto& b : boundaries)
    if (!isClosedCurveImpl(b)) throw GeometryError("hatch boundaries must be closed curves");
  TopoDS_Shape region = geom::planarSurface(boundaries).shape;
  if (it->second.empty()) return region;

  TopExp_Explorer fx(region, TopAbs_FACE);
  if (!fx.More()) throw GeometryError("the boundaries don't make a flat region");
  BRepAdaptor_Surface surf(TopoDS::Face(fx.Current()));
  if (surf.GetType() != GeomAbs_Plane) throw GeometryError("hatch boundaries must be flat");
  gp_Pln pln = surf.Plane();
  Vec3 o = occ::toVec(pln.Location()), X = occ::toVec(pln.XAxis().Direction()), Y = occ::toVec(pln.YAxis().Direction());
  BBox bb = geom::boundingBox(region);
  std::vector<Vec3> corners;
  for (int i = 0; i < 8; ++i)
    corners.push_back({i & 1 ? bb.max.x : bb.min.x, i & 2 ? bb.max.y : bb.min.y, i & 4 ? bb.max.z : bb.min.z});

  BRep_Builder b;
  TopoDS_Compound lines;
  b.MakeCompound(lines);
  std::size_t count = 0;
  for (const auto& fam : it->second) {
    double th = (fam.angleDeg + angleDeg) * kPi / 180.0, sp = fam.spacing * scale;
    Vec3 t = X * std::cos(th) + Y * std::sin(th), m = X * -std::sin(th) + Y * std::cos(th);
    double tmin = 1e300, tmax = -1e300, mmin = 1e300, mmax = -1e300;
    for (const auto& c : corners) {
      double tc = (c - o).dot(t), mc = (c - o).dot(m);
      tmin = std::min(tmin, tc), tmax = std::max(tmax, tc), mmin = std::min(mmin, mc), mmax = std::max(mmax, mc);
    }
    long k0 = long(std::ceil(mmin / sp)), k1 = long(std::floor(mmax / sp));
    if (k1 - k0 > 4000) throw GeometryError("the pattern is too fine for this area; use a larger scale");
    for (long k = k0; k <= k1; ++k) {
      Vec3 base = o + m * (double(k) * sp);
      b.Add(lines, BRepBuilderAPI_MakeEdge(occ::P(base + t * (tmin - 1)), occ::P(base + t * (tmax + 1))).Edge());
      ++count;
    }
  }
  if (count == 0) throw GeometryError("the region is smaller than one pattern line; use a smaller scale");
  BRepAlgoAPI_Common common(lines, region);
  if (!common.IsDone()) throw GeometryError("could not clip the hatch to the region");
  TopoDS_Compound out;
  b.MakeCompound(out);
  for (TopExp_Explorer ex(common.Shape(), TopAbs_EDGE); ex.More(); ex.Next()) b.Add(out, ex.Current());
  return out;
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
