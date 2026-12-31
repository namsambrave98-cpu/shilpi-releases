#include <akriti/parts/solid.hpp>

#include <akriti/geometry.hpp>

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Standard_Failure.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>

namespace ak::parts {

namespace {
gp_Pnt pnt(const Vec3& v) { return {v.x, v.y, v.z}; }
gp_Vec vec(const Vec3& v) { return {v.x, v.y, v.z}; }
gp_Dir dir(const Vec3& v) { return gp_Dir(vec(v)); }

struct V2 {
  double y, z;
};

// A wire through the corners at x, each corner rounded by its radius.
TopoDS_Wire cornerWire(const std::vector<Corner>& c, double x) {
  const std::size_t n = c.size();
  struct End {
    V2 in, out, mid;
    bool round = false;
  };
  std::vector<End> e(n);
  for (std::size_t i = 0; i < n; ++i) {
    const Corner &p = c[(i + n - 1) % n], &q = c[i], &r = c[(i + 1) % n];
    e[i].in = e[i].out = {q.y, q.z};
    if (q.r <= 0) continue;
    const double ay = p.y - q.y, az = p.z - q.z, by = r.y - q.y, bz = r.z - q.z;
    const double la = std::hypot(ay, az), lb = std::hypot(by, bz);
    if (la < 1e-9 || lb < 1e-9) continue;
    const double cosT = std::clamp((ay * by + az * bz) / (la * lb), -1.0, 1.0), half = std::acos(cosT) / 2;
    if (half < 0.05 || half > 1.55) continue;
    // Never more than the edges have room for, shared with the neighbouring corner.
    const double d = std::min(q.r / std::tan(half), std::min(la * (p.r > 0 ? 0.5 : 1.0), lb * (r.r > 0 ? 0.5 : 1.0)));
    const double radius = d * std::tan(half);
    e[i].in = {q.y + ay / la * d, q.z + az / la * d};
    e[i].out = {q.y + by / lb * d, q.z + bz / lb * d};
    const double my = ay / la + by / lb, mz = az / la + bz / lb, ml = std::hypot(my, mz);
    const double toCentre = radius / std::sin(half);
    e[i].mid = {q.y + my / ml * (toCentre - radius), q.z + mz / ml * (toCentre - radius)};
    e[i].round = true;
  }
  auto at = [&](const V2& v) { return gp_Pnt(x, v.y, v.z); };
  BRepBuilderAPI_MakeWire w;
  auto line = [&](const V2& a, const V2& b) {
    if (std::hypot(a.y - b.y, a.z - b.z) > 1e-6) w.Add(BRepBuilderAPI_MakeEdge(at(a), at(b)).Edge());
  };
  for (std::size_t i = 0; i < n; ++i) {
    if (e[i].round) w.Add(BRepBuilderAPI_MakeEdge(GC_MakeArcOfCircle(at(e[i].in), at(e[i].mid), at(e[i].out)).Value()).Edge());
    line(e[i].out, e[(i + 1) % n].in);
  }
  return w.Wire();
}

TopoDS_Shape prismOf(const std::vector<Vec3>& poly, const Vec3& d, double from, double to) {
  BRepBuilderAPI_MakeWire w;
  for (std::size_t i = 0; i < poly.size(); ++i) {
    const Vec3 a = poly[i] + d * from, b = poly[(i + 1) % poly.size()] + d * from;
    if ((a - b).length() > 1e-6) w.Add(BRepBuilderAPI_MakeEdge(pnt(a), pnt(b)).Edge());
  }
  const TopoDS_Face f = BRepBuilderAPI_MakeFace(w.Wire(), true).Face();
  return BRepPrimAPI_MakePrism(f, vec(d * (to - from))).Shape();
}

TopoDS_Shape build(const Part& p) {
  double sMin = 0, sMax = p.length, reach = 0;
  TopoDS_Shape body;
  if (p.form == Part::Member) {
    reach = 2 * (p.section.h + p.section.b) + 1000;
    for (auto& c : p.cuts)
      if (c.kind == Cut::Plane && c.fitting) {
        if (c.atEnd == 0) sMin = std::min(sMin, c.point.x - reach);
        else sMax = std::max(sMax, c.point.x + reach);
      }
    if (sMax - sMin < 0.1) return {};
    const auto loops = outlineOf(p.section);
    if (loops.empty()) return {};
    BRepBuilderAPI_MakeFace face(cornerWire(loops[0], sMin), true);
    for (std::size_t i = 1; i < loops.size(); ++i) face.Add(TopoDS::Wire(cornerWire(loops[i], sMin).Reversed()));
    body = BRepPrimAPI_MakePrism(face.Face(), gp_Vec(sMax - sMin, 0, 0)).Shape();
  } else {
    if (p.outline.size() < 3 || p.thickness <= 0) return {};
    body = prismOf(p.outline, {0, 0, 1}, -p.thickness / 2, p.thickness / 2);
    for (auto& v : p.outline) sMin = std::min(sMin, v.x), sMax = std::max(sMax, v.x), reach = std::max(reach, std::fabs(v.y));
    reach = 2 * (reach + sMax - sMin) + 1000;
  }

  TopTools_ListOfShape tools;
  for (const Cut& c : p.cuts) {
    if (c.kind == Cut::Plane) {
      const Vec3 n = c.normal.normalized();
      // A box standing on the plane, on the side that goes.
      const Vec3 a = (std::fabs(n.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0}).cross(n).normalized(), b = n.cross(a);
      const double r = std::max(reach, 2 * (sMax - sMin) + 1000);
      const Vec3 o = c.point;
      tools.Append(prismOf({o + a * r + b * r, o - a * r + b * r, o - a * r - b * r, o + a * r - b * r}, n, 0, r));
    } else if (c.outline.size() >= 3) {
      const double lim = 4 * (reach + std::fabs(sMax - sMin));
      tools.Append(prismOf(c.outline, c.dir.normalized(), std::max(c.from, -lim), std::min(c.to, lim)));
    }
  }
  for (const Hole& h : p.holes) {
    const Vec3 u = h.dir.normalized();
    const double lim = 4 * (reach + std::fabs(sMax - sMin));
    const double from = std::max(h.from, -lim), to = std::min(h.to, lim);
    if (h.diameter <= 0 || to - from < 1e-3) continue;
    const double r = h.diameter / 2;
    if (h.slotLength <= 1e-6) {
      tools.Append(BRepPrimAPI_MakeCylinder(gp_Ax2(pnt(h.at + u * from), dir(u)), r, to - from).Shape());
    } else {
      Vec3 s = h.slotDir - u * h.slotDir.dot(u);
      if (s.length() < 1e-9) s = std::fabs(u.x) < 0.9 ? Vec3{1, 0, 0} - u * u.x : Vec3{0, 1, 0} - u * u.y;
      s = s.normalized();
      const Vec3 t = u.cross(s), c1 = h.at + u * from - s * (h.slotLength / 2), c2 = h.at + u * from + s * (h.slotLength / 2);
      BRepBuilderAPI_MakeWire w;
      w.Add(BRepBuilderAPI_MakeEdge(pnt(c1 - t * r), pnt(c2 - t * r)).Edge());
      w.Add(BRepBuilderAPI_MakeEdge(GC_MakeArcOfCircle(pnt(c2 - t * r), pnt(c2 + s * r), pnt(c2 + t * r)).Value()).Edge());
      w.Add(BRepBuilderAPI_MakeEdge(pnt(c2 + t * r), pnt(c1 + t * r)).Edge());
      w.Add(BRepBuilderAPI_MakeEdge(GC_MakeArcOfCircle(pnt(c1 + t * r), pnt(c1 - s * r), pnt(c1 - t * r)).Value()).Edge());
      tools.Append(BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(w.Wire(), true).Face(), vec(u * (to - from))).Shape());
    }
  }
  if (tools.IsEmpty()) return body;
  TopTools_ListOfShape args;
  args.Append(body);
  BRepAlgoAPI_Cut cut;
  cut.SetArguments(args);
  cut.SetTools(tools);
  cut.Build();
  if (!cut.IsDone()) return body;
  return cut.Shape();
}

std::mutex gLock;
std::map<std::uint64_t, TopoDS_Shape> gSolids;
constexpr std::size_t kKeep = 4000;  // exact shapes are large: only so many are kept
}  // namespace

TopoDS_Shape exactSolid(const Part& p) {
  const std::uint64_t key = geometryKey(p);
  {
    std::lock_guard<std::mutex> lock(gLock);
    auto it = gSolids.find(key);
    if (it != gSolids.end()) return it->second;
  }
  TopoDS_Shape s;
  try {
    s = build(p);
  } catch (const Standard_Failure&) {
    return {};
  }
  std::lock_guard<std::mutex> lock(gLock);
  if (gSolids.size() >= kKeep) gSolids.clear();
  gSolids[key] = s;
  return s;
}

TopoDS_Shape placed(const TopoDS_Shape& shape, const Frame& f) {
  if (shape.IsNull()) return shape;
  gp_Trsf t;
  t.SetValues(f.x.x, f.y.x, f.z.x, f.origin.x,  //
              f.x.y, f.y.y, f.z.y, f.origin.y,  //
              f.x.z, f.y.z, f.z.z, f.origin.z);
  return shape.Moved(TopLoc_Location(t));
}

double exactVolume(const Part& p) {
  const TopoDS_Shape s = exactSolid(p);
  if (s.IsNull()) return 0;
  GProp_GProps g;
  BRepGProp::VolumeProperties(s, g);
  return g.Mass();
}

void forgetSolids() {
  std::lock_guard<std::mutex> lock(gLock);
  gSolids.clear();
}

}  // namespace ak::parts
