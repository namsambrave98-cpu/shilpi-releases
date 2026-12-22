// Internal helpers between Akriti value types and OpenCASCADE types.
#pragma once

#include <akriti/types.hpp>

#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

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

}  // namespace ak::occ
