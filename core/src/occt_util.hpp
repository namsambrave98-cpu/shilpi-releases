// Internal helpers between Akriti value types and OpenCASCADE types.
#pragma once

#include <akriti/types.hpp>

#include <Adaptor3d_Curve.hxx>
#include <GCPnts_QuasiUniformDeflection.hxx>
#include <GCPnts_TangentialDeflection.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <vector>

namespace ak::occ {

inline gp_Pnt P(const Vec3& v) { return gp_Pnt(v.x, v.y, v.z); }
inline gp_Vec V(const Vec3& v) { return gp_Vec(v.x, v.y, v.z); }
inline gp_Dir D(const Vec3& v) { return gp_Dir(v.x, v.y, v.z); }
inline Vec3 toVec(const gp_Pnt& p) { return {p.X(), p.Y(), p.Z()}; }
inline Vec3 toVec(const gp_Vec& p) { return {p.X(), p.Y(), p.Z()}; }
inline Vec3 toVec(const gp_Dir& p) { return {p.X(), p.Y(), p.Z()}; }
inline gp_Ax2 Ax2(const Plane& pl) { return gp_Ax2(P(pl.origin), D(pl.normal()), D(pl.xAxis)); }
inline gp_Ax3 Ax3(const Plane& pl) { return gp_Ax3(P(pl.origin), D(pl.normal()), D(pl.xAxis)); }
inline gp_Pln Pln(const Plane& pl) { return gp_Pln(Ax3(pl)); }

// A curve from `first` to `last` as points no farther than `deflection` from it, both ends included. A step judged
// by its middle alone passes an S for straight, so a free-form curve is taken knot span by knot span, by how it
// turns as well, with a few points in each. Empty when the kernel cannot walk it.
inline std::vector<gp_Pnt> pointsAlong(const Adaptor3d_Curve& c, double first, double last, double deflection) {
  std::vector<gp_Pnt> out;
  const GeomAbs_CurveType type = c.GetType();
  if (type == GeomAbs_Line) return {c.Value(first), c.Value(last)};
  if (type == GeomAbs_Circle || type == GeomAbs_Ellipse || type == GeomAbs_Parabola || type == GeomAbs_Hyperbola) {  // one way round: the middle tells
    GCPnts_QuasiUniformDeflection d(const_cast<Adaptor3d_Curve&>(c), deflection, first, last);
    if (d.IsDone())
      for (int i = 1; i <= d.NbPoints(); ++i) out.push_back(d.Value(i));
    return out;
  }
  std::vector<double> at{first};
  if (const int n = c.NbIntervals(GeomAbs_CN); n > 1) {
    TColStd_Array1OfReal knot(1, n + 1);
    c.Intervals(knot, GeomAbs_CN);
    for (int i = 2; i <= n; ++i)
      if (knot(i) > first + 1e-9 && knot(i) < last - 1e-9) at.push_back(knot(i));
  }
  at.push_back(last);
  for (std::size_t s = 0; s + 1 < at.size(); ++s) {
    GCPnts_TangentialDeflection d(c, at[s], at[s + 1], 0.1, deflection, at.size() > 2 ? 5 : 9);
    for (int i = s ? 2 : 1; i <= d.NbPoints(); ++i) out.push_back(d.Value(i));
  }
  return out;
}
inline std::vector<gp_Pnt> pointsAlong(const Adaptor3d_Curve& c, double deflection) { return pointsAlong(c, c.FirstParameter(), c.LastParameter(), deflection); }

}  // namespace ak::occ
