// openNURBS -> OpenCASCADE. See on_convert.hpp.
//
// Surfaces of revolution, extrusions and planes in a .3dm file are parameterised by angle and
// length. Their NURBS forms are not, so trim curves drawn on the original do not fit the
// NURBS form. Here each surface becomes the OpenCASCADE surface with the same parameters (up
// to a linear map), so every trim curve carries over as it is.
#if AKRITI_HAVE_3DM

#include <string>  // first: with MinGW, the standard headers say what processor this is

#include "opennurbs_public.h"

#include "on_convert.hpp"

#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <BSplCLib.hxx>
#include <GProp_GProps.hxx>
#include <Geom2dAPI_Interpolate.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <GeomAdaptor_Curve.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_Circle.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Line.hxx>
#include <Geom_Plane.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_SurfaceOfLinearExtrusion.hxx>
#include <Geom_SurfaceOfRevolution.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <OSD_Parallel.hxx>
#include <Precision.hxx>
#include <ShapeFix_Shape.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColStd_Array2OfReal.hxx>
#include <TColStd_HArray1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_Array1OfPnt2d.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TColgp_HArray1OfPnt2d.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <vector>

namespace ak::io::on3 {

namespace {

constexpr double kPi = 3.14159265358979323846;

bool debugOn() {
  static const bool on = std::getenv("AKRITI_DEBUG_3DM") != nullptr;
  return on;
}

gp_Pnt pnt(const ON_3dPoint& p, double s = 1) { return {p.x * s, p.y * s, p.z * s}; }
gp_Vec vec(const ON_3dVector& v) { return {v.x, v.y, v.z}; }

// ---- NURBS data ---------------------------------------------------------------------------

struct Knots {
  std::vector<double> k;
  std::vector<int> m;
};

// Distinct knots with multiplicities from a flat run of knots.
Knots distinct(const std::vector<double>& flat) {
  Knots r;
  const double span = std::max(1e-300, std::abs(flat.back() - flat.front()));
  for (double v : flat) {
    if (!r.k.empty() && std::abs(v - r.k.back()) <= 1e-12 * span) r.m.back()++;
    else r.k.push_back(v), r.m.push_back(1);
  }
  return r;
}

// openNURBS leaves out the first and last knot of the usual list; for a clamped end they repeat.
Knots clampedKnots(const double* on, int count) {
  std::vector<double> f;
  f.push_back(on[0]);
  f.insert(f.end(), on, on + count);
  f.push_back(on[count - 1]);
  return distinct(f);
}

// One period of a periodic knot run: `m` control points, degree d.
bool periodicKnots(const double* on, int d, int m, Knots& r) {
  r = distinct(std::vector<double>(on + d - 1, on + d + m));
  if (r.k.size() < 2) return false;
  r.m.back() = r.m.front();
  return std::accumulate(r.m.begin(), r.m.end() - 1, 0) == m;
}

struct OccKnots {
  TColStd_Array1OfReal k;
  TColStd_Array1OfInteger m;
  explicit OccKnots(const Knots& s) : k(1, int(s.k.size())), m(1, int(s.m.size())) {
    for (std::size_t i = 0; i < s.k.size(); ++i) k.SetValue(int(i) + 1, s.k[i]), m.SetValue(int(i) + 1, s.m[i]);
  }
};

// A knot repeated more often than the degree splits the curve in two there. When both halves
// meet, one copy of the doubled control point (and one knot) is enough.
void dropExtraKnots(ON_NurbsCurve& nc) {
  const int d = nc.m_order - 1;
  for (int i = d; i + d < nc.KnotCount() - 1;) {
    if (nc.m_cv_count <= nc.m_order + 1 || nc.m_knot[i] != nc.m_knot[i + d]) {
      ++i;
      continue;
    }
    // Knots i .. i+d are equal: control points i and i+1 sit on the two sides of the break.
    ON_3dPoint a, b;
    nc.GetCV(i, a), nc.GetCV(i + 1, b);
    if (a.DistanceTo(b) > 1e-9 * std::max(1.0, a.DistanceTo(ON_3dPoint::Origin)))
      throw std::runtime_error("a curve with a gap in it");
    ON_NurbsCurve r(nc.m_dim, nc.m_is_rat, nc.m_order, nc.m_cv_count - 1);
    for (int k = 0, j = 0; k < nc.KnotCount(); ++k)
      if (k != i) r.m_knot[j++] = nc.m_knot[k];
    for (int k = 0, j = 0; k < nc.m_cv_count; ++k)
      if (k != i) {
        ON_4dPoint p;
        nc.GetCV(k, p);
        r.SetCV(j++, p);
      }
    nc = r;
  }
}

bool close(const gp_Pnt& a, const gp_Pnt& b, double rel = 1e-9) {
  return a.Distance(b) <= rel * std::max({100.0, std::abs(a.X()), std::abs(a.Y()), std::abs(a.Z())});
}

Handle(Geom_BSplineCurve) periodicCurve(const ON_NurbsCurve& nc, double scale) {
  if (!nc.IsPeriodic()) return nullptr;
  const int d = nc.m_order - 1, m = nc.m_cv_count - d;
  Knots kn;
  if (m < 2 || !periodicKnots(nc.m_knot, d, m, kn)) return nullptr;
  OccKnots ok(kn);
  const ON_Interval dom = nc.Domain();
  // How the period is cut decides which control point comes first; keep the start that
  // traces the same curve.
  for (int shift = 0; shift < m; ++shift) {
    TColgp_Array1OfPnt p(1, m);
    TColStd_Array1OfReal w(1, m);
    for (int i = 0; i < m; ++i) {
      ON_4dPoint q;
      nc.GetCV((i + shift) % m, q);
      const double wt = nc.m_is_rat ? q.w : 1.0;
      p.SetValue(i + 1, gp_Pnt(q.x / wt * scale, q.y / wt * scale, (nc.m_dim > 2 ? q.z / wt : 0.0) * scale));
      w.SetValue(i + 1, wt);
    }
    try {
      Handle(Geom_BSplineCurve) c = nc.m_is_rat ? new Geom_BSplineCurve(p, w, ok.k, ok.m, d, true)
                                                : new Geom_BSplineCurve(p, ok.k, ok.m, d, true);
      bool same = true;
      for (int i = 0; i <= 16 && same; ++i) {
        const double t = dom.ParameterAt(i / 16.0);
        same = close(c->Value(t), pnt(nc.PointAt(t), scale));
      }
      if (same) return c;
    } catch (const Standard_Failure&) {
      return nullptr;
    }
  }
  return nullptr;
}

Handle(Geom_BSplineCurve) nurbsCurve(ON_NurbsCurve nc, double scale) {
  if (auto per = periodicCurve(nc, scale)) return per;
  nc.ClampEnd(2);
  dropExtraKnots(nc);
  const int d = nc.m_order - 1, n = nc.m_cv_count;
  OccKnots ok(clampedKnots(nc.m_knot, nc.KnotCount()));
  TColgp_Array1OfPnt p(1, n);
  TColStd_Array1OfReal w(1, n);
  for (int i = 0; i < n; ++i) {
    ON_4dPoint q;
    nc.GetCV(i, q);
    const double wt = nc.m_is_rat ? q.w : 1.0;
    p.SetValue(i + 1, gp_Pnt(q.x / wt * scale, q.y / wt * scale, (nc.m_dim > 2 ? q.z / wt : 0.0) * scale));
    w.SetValue(i + 1, wt);
  }
  if (nc.m_is_rat) return new Geom_BSplineCurve(p, w, ok.k, ok.m, d);
  return new Geom_BSplineCurve(p, ok.k, ok.m, d);
}

Handle(Geom2d_BSplineCurve) nurbsCurve2d(ON_NurbsCurve nc) {
  nc.ClampEnd(2);
  dropExtraKnots(nc);
  const int d = nc.m_order - 1, n = nc.m_cv_count;
  OccKnots ok(clampedKnots(nc.m_knot, nc.KnotCount()));
  TColgp_Array1OfPnt2d p(1, n);
  TColStd_Array1OfReal w(1, n);
  for (int i = 0; i < n; ++i) {
    ON_4dPoint q;
    nc.GetCV(i, q);
    const double wt = nc.m_is_rat ? q.w : 1.0;
    p.SetValue(i + 1, gp_Pnt2d(q.x / wt, q.y / wt));
    w.SetValue(i + 1, wt);
  }
  if (nc.m_is_rat) return new Geom2d_BSplineCurve(p, w, ok.k, ok.m, d);
  return new Geom2d_BSplineCurve(p, ok.k, ok.m, d);
}

Handle(Geom_BSplineSurface) nurbsSurface(ON_NurbsSurface ns, double scale) {
  const int d[2] = {ns.m_order[0] - 1, ns.m_order[1] - 1};
  // Smooth closed directions stay periodic, so editing them near the seam keeps it smooth.
  auto build = [&](const ON_NurbsSurface& s, const bool per[2], int su, int sv) -> Handle(Geom_BSplineSurface) {
    int n[2];
    Knots kn[2];
    for (int i = 0; i < 2; ++i) {
      n[i] = per[i] ? s.m_cv_count[i] - d[i] : s.m_cv_count[i];
      if (!per[i]) kn[i] = clampedKnots(s.m_knot[i], s.KnotCount(i));
      else if (n[i] < 2 || !periodicKnots(s.m_knot[i], d[i], n[i], kn[i])) return nullptr;
    }
    TColgp_Array2OfPnt p(1, n[0], 1, n[1]);
    TColStd_Array2OfReal w(1, n[0], 1, n[1]);
    for (int i = 0; i < n[0]; ++i)
      for (int j = 0; j < n[1]; ++j) {
        ON_4dPoint q;
        s.GetCV(per[0] ? (i + su) % n[0] : i, per[1] ? (j + sv) % n[1] : j, q);
        const double wt = s.m_is_rat ? q.w : 1.0;
        p.SetValue(i + 1, j + 1, gp_Pnt(q.x / wt * scale, q.y / wt * scale, q.z / wt * scale));
        w.SetValue(i + 1, j + 1, wt);
      }
    OccKnots ku(kn[0]), kv(kn[1]);
    if (s.m_is_rat) return new Geom_BSplineSurface(p, w, ku.k, kv.k, ku.m, kv.m, d[0], d[1], per[0], per[1]);
    return new Geom_BSplineSurface(p, ku.k, kv.k, ku.m, kv.m, d[0], d[1], per[0], per[1]);
  };
  const bool per[2] = {ns.IsPeriodic(0), ns.IsPeriodic(1)};
  if (per[0] || per[1]) {
    ON_NurbsSurface s = ns;
    for (int i = 0; i < 2; ++i)
      if (!per[i]) s.ClampEnd(i, 2);
    const int mu = per[0] ? s.m_cv_count[0] - d[0] : 1, mv = per[1] ? s.m_cv_count[1] - d[1] : 1;
    for (int su = 0; su < std::min(mu, d[0] + 1); ++su)
      for (int sv = 0; sv < std::min(mv, d[1] + 1); ++sv) {
        try {
          auto r = build(s, per, su ? mu - su : 0, sv ? mv - sv : 0);
          if (r.IsNull()) break;
          bool same = true;
          for (int i = 0; i <= 6 && same; ++i)
            for (int j = 0; j <= 6 && same; ++j) {
              const double u = ns.Domain(0).ParameterAt(i / 6.0), v = ns.Domain(1).ParameterAt(j / 6.0);
              same = close(r->Value(u, v), pnt(ns.PointAt(u, v), scale));
            }
          if (same) return r;
        } catch (const Standard_Failure&) {
        }
      }
  }
  ns.ClampEnd(0, 2);
  ns.ClampEnd(1, 2);
  const bool none[2] = {false, false};
  return build(ns, none, 0, 0);
}

// ---- curves -------------------------------------------------------------------------------

// A curve over [a, b], traced in the same direction as the openNURBS curve. `linear` says the
// two parameters differ by a linear map only.
struct Curve3 {
  Handle(Geom_Curve) c;
  double a = 0, b = 1;
  bool linear = true;
};

Curve3 curve3(const ON_Curve& c, double scale) {
  if (ON_CurveProxy::Cast(&c)) {
    std::unique_ptr<ON_Curve> real(c.DuplicateCurve());
    if (real && !ON_CurveProxy::Cast(real.get())) return curve3(*real, scale);
  }
  if (auto* pc = ON_PolyCurve::Cast(&c); pc && pc->Count() == 1 && pc->SegmentCurve(0)) return curve3(*pc->SegmentCurve(0), scale);
  if (auto* lc = ON_LineCurve::Cast(&c)) {
    gp_Pnt p = pnt(lc->m_line.from, scale), q = pnt(lc->m_line.to, scale);
    if (p.Distance(q) > 1e-12) return {new Geom_Line(p, gp_Dir(gp_Vec(p, q))), 0, p.Distance(q)};
  }
  if (auto* ac = ON_ArcCurve::Cast(&c); ac && ac->m_arc.IsValid()) {
    const ON_Arc& arc = ac->m_arc;
    const double sweep = arc.DomainRadians().Length();
    // The circle starts where the arc starts, so the range is [0, sweep].
    gp_Vec x(pnt(arc.Center()), pnt(arc.StartPoint()));
    if (x.Magnitude() > 1e-12 && sweep > 1e-12) {
      Handle(Geom_Circle) ci = new Geom_Circle(gp_Ax2(pnt(arc.Center(), scale), gp_Dir(vec(arc.Normal())), gp_Dir(x)), arc.radius * scale);
      return {ci, 0, std::min(sweep, 2 * kPi)};
    }
  }
  ON_NurbsCurve nc;
  const int rc = c.GetNurbForm(nc);
  if (!rc) throw std::runtime_error("a curve with no NURBS form");
  auto bs = nurbsCurve(nc, scale);
  return {bs, bs->FirstParameter(), bs->LastParameter(), rc == 1};
}

// ---- surfaces -----------------------------------------------------------------------------

// An OpenCASCADE surface and where the openNURBS parameters (s, t) lie on it.
struct Surf {
  Handle(Geom_Surface) g;
  // u = m[0][0] s + m[0][1] t + m[0][2], v = m[1][0] s + m[1][1] t + m[1][2]
  double m[2][3] = {{1, 0, 0}, {0, 1, 0}};
  std::function<gp_Pnt2d(double, double)> warp;  // set when the map is not linear
  gp_Pnt2d at(double s, double t) const {
    if (warp) return warp(s, t);
    return {m[0][0] * s + m[0][1] * t + m[0][2], m[1][0] * s + m[1][1] * t + m[1][2]};
  }
  bool flipped() const { return !warp && m[0][0] * m[1][1] - m[0][1] * m[1][0] < 0; }
};

struct Linear {  // y = k x + c, taking interval `from` to [a, b]
  double k = 1, c = 0;
  Linear() = default;
  Linear(const ON_Interval& from, double a, double b) : k((b - a) / from.Length()), c(a - k * from[0]) {}
};

bool planeSurface(const ON_PlaneSurface& s, double scale, Surf& r) {
  const ON_Plane& p = s.m_plane;
  r.g = new Geom_Plane(gp_Ax3(pnt(p.origin, scale), gp_Dir(vec(p.zaxis)), gp_Dir(vec(p.xaxis))));
  for (int i = 0; i < 2; ++i) {
    ON_Interval e = s.Extents(i);
    Linear l(s.Domain(i), e[0] * scale, e[1] * scale);
    r.m[i][0] = i == 0 ? l.k : 0, r.m[i][1] = i == 1 ? l.k : 0, r.m[i][2] = l.c;
  }
  return true;
}

bool revolution(const ON_RevSurface& s, double scale, Surf& r) {
  if (!s.m_curve || !s.m_t.IsIncreasing() || !s.m_angle.IsIncreasing()) return false;
  Curve3 c = curve3(*s.m_curve, scale);
  if (!c.linear) return false;
  gp_Pnt o = pnt(s.m_axis.from, scale);
  gp_Vec zv(pnt(s.m_axis.from), pnt(s.m_axis.to));
  if (zv.Magnitude() < 1e-12) return false;
  const gp_Dir z(zv);
  const double sweep = std::min(s.m_angle.Length(), 2 * kPi);
  // Turn the profile to the start angle, so angles run from 0 to `sweep`.
  Handle(Geom_Curve) prof = Handle(Geom_Curve)::DownCast(c.c->Rotated(gp_Ax1(o, z), s.m_angle[0]));

  // How (angle, profile parameter) lie on the surface: U = us * angle + uc, V = profile + vc.
  double us = 1, uc = 0, vc = 0;
  Handle(Geom_Surface) g;
  auto foot = [&](const gp_Pnt& p) { return o.Translated(gp_Vec(z) * gp_Vec(o, p).Dot(gp_Vec(z))); };
  auto turned = [&](const gp_Dir& x) { return x.Rotated(gp_Ax1(o, z), sweep); };
  auto axes = [&](const gp_Pnt& loc, const gp_Dir& x, bool up) {
    // Seen from the other end of the axis, angles run backwards.
    if (!up) us = -1, uc = sweep;
    return up ? gp_Ax3(loc, z, x) : gp_Ax3(loc, z.Reversed(), turned(x));
  };
  const double small = 1e-9 * std::max(1.0, scale);
  if (auto ln = Handle(Geom_Line)::DownCast(prof); !ln.IsNull()) {
    const gp_Pnt p0 = prof->Value(c.a), p1 = prof->Value(c.b);
    const gp_Vec d(ln->Position().Direction());
    const double dz = d.Dot(gp_Vec(z)), r0 = p0.Distance(foot(p0)), r1 = p1.Distance(foot(p1));
    const gp_Pnt& wide = r0 >= r1 ? p0 : p1;
    const double rf = std::max(r0, r1);
    if (rf > 1e-7 && std::abs(dz) > 1e-6) {
      const gp_Dir x(gp_Vec(foot(wide), wide));
      const double off = std::abs(gp_Vec(o, p0).Dot(gp_Vec(z).Crossed(gp_Vec(x)))) + std::abs(d.Dot(gp_Vec(z).Crossed(gp_Vec(x))));
      const double slope = d.Dot(gp_Vec(x));
      if (off < small && std::abs(slope) < 1e-12) {
        g = new Geom_CylindricalSurface(axes(foot(p0), x, dz > 0), rf);
        vc = -c.a;
      } else if (off < small && std::abs(r0 + slope * (c.b - c.a) - r1) < 1e-9 * std::max(1.0, rf) && std::abs(slope) > 1e-7) {
        g = new Geom_ConicalSurface(axes(foot(p0), x, dz > 0), std::asin(slope), r0);
        vc = -c.a;
      }
    }
  } else if (auto ci = Handle(Geom_Circle)::DownCast(prof); !ci.IsNull()) {
    const gp_Pnt cc = ci->Location(), mid = prof->Value(0.5 * (c.a + c.b)), base = foot(cc);
    const double major = cc.Distance(base), minor = ci->Radius();
    const gp_Vec n(ci->Axis().Direction());
    if (std::abs(n.Dot(gp_Vec(z))) < 1e-10 && std::abs(gp_Vec(base, cc).Dot(n)) < small) {
      const bool sphere = major < small;
      const gp_Vec xv = sphere ? gp_Vec(foot(mid), mid) : gp_Vec(base, cc);
      if (xv.Magnitude() > 1e-9 && (sphere || major > minor * (1 + 1e-6))) {
        const gp_Dir x(xv);
        // Does the profile's angle grow from x towards +z, or towards -z?
        const bool up = gp_Vec(x).Crossed(gp_Vec(z)).Dot(n) > 0;
        const gp_Ax3 ax = axes(base, x, up);
        const gp_Vec zz(ax.Direction()), rm(cc, mid);
        const double vm = std::atan2(rm.Dot(zz), rm.Dot(gp_Vec(x)));
        double start = vm - 0.5 * (c.b - c.a);
        if (sphere) {
          const double end = vm + 0.5 * (c.b - c.a);
          if (start > -kPi / 2 - 1e-9 && end < kPi / 2 + 1e-9) {
            g = new Geom_SphericalSurface(ax, minor);
            vc = start - c.a;
          }
        } else {
          while (start < -1e-12) start += 2 * kPi;
          g = new Geom_ToroidalSurface(ax, major, minor);
          vc = start - c.a;
        }
        if (g.IsNull()) us = 1, uc = 0;
      }
    }
  }
  if (g.IsNull()) {
    us = 1, uc = 0, vc = 0;
    g = new Geom_SurfaceOfRevolution(prof, gp_Ax1(o, z));
  }
  r.g = g;
  const Linear ang(s.m_t, 0, sweep), par(s.m_curve->Domain(), c.a, c.b);
  const int ia = s.m_bTransposed ? 1 : 0, ip = 1 - ia;
  for (auto& row : r.m) row[0] = row[1] = 0;
  r.m[0][ia] = us * ang.k, r.m[0][2] = us * ang.c + uc;
  r.m[1][ip] = par.k, r.m[1][2] = par.c + vc;
  return true;
}

bool extrusion(const ON_SumSurface& s, double scale, Surf& r) {
  if (!s.m_curve[0] || !s.m_curve[1]) return false;
  const int il = ON_LineCurve::Cast(s.m_curve[1]) ? 1 : ON_LineCurve::Cast(s.m_curve[0]) ? 0 : -1;
  if (il < 0) return false;
  Curve3 c = curve3(*s.m_curve[1 - il], scale), l = curve3(*s.m_curve[il], scale);
  auto ln = Handle(Geom_Line)::DownCast(l.c);
  if (!c.linear || ln.IsNull()) return false;
  // point = curve(a) + line(b) + base
  const gp_Dir d = ln->Position().Direction();
  gp_Vec move = gp_Vec(gp_Pnt(0, 0, 0), ln->Value(l.a)) + vec(s.m_basepoint) * scale;
  Handle(Geom_Curve) base = Handle(Geom_Curve)::DownCast(c.c->Translated(move));
  double vc = -l.a;
  double k = 1, kc = 0;  // U = k * curve parameter + kc
  if (auto ci = Handle(Geom_Circle)::DownCast(base); !ci.IsNull() && ci->Axis().Direction().IsParallel(d, 1e-12)) {
    const bool up = ci->Axis().Direction().Dot(d) > 0;
    const gp_Ax2 a = ci->Position();
    if (up) {
      r.g = new Geom_CylindricalSurface(gp_Ax3(a.Location(), d, a.XDirection()), ci->Radius());
    } else {
      r.g = new Geom_CylindricalSurface(gp_Ax3(a.Location(), d, a.XDirection().Rotated(gp_Ax1(a.Location(), a.Direction()), c.b)), ci->Radius());
      k = -1, kc = c.b;
    }
  } else if (auto bl = Handle(Geom_Line)::DownCast(base); !bl.IsNull() && bl->Position().Direction().IsNormal(d, 1e-12)) {
    const gp_Dir x = bl->Position().Direction();
    r.g = new Geom_Plane(gp_Ax3(bl->Position().Location(), x.Crossed(d), x));
  } else {
    r.g = new Geom_SurfaceOfLinearExtrusion(base, d);
  }
  const Linear cu(s.Domain(1 - il), c.a, c.b), li(s.Domain(il), l.a, l.b);
  for (auto& row : r.m) row[0] = row[1] = 0;
  r.m[0][1 - il] = k * cu.k, r.m[0][2] = k * cu.c + kc;
  r.m[1][il] = li.k, r.m[1][2] = li.c + vc;
  return true;
}

// The surface agrees with openNURBS's own evaluation over a grid of its domain.
bool agrees(const Surf& r, const ON_Surface& s, double scale) {
  for (int i = 0; i <= 4; ++i)
    for (int j = 0; j <= 4; ++j) {
      const double u = s.Domain(0).ParameterAt(i / 4.0), v = s.Domain(1).ParameterAt(j / 4.0);
      const gp_Pnt2d q = r.at(u, v);
      if (!close(r.g->Value(q.X(), q.Y()), pnt(s.PointAt(u, v), scale), 1e-9)) return false;
    }
  return true;
}

Surf surface(const ON_Surface& in, double scale) {
  const ON_Surface* s = &in;
  while (auto* p = ON_SurfaceProxy::Cast(s)) {
    if (p->ProxySurfaceIsTransposed() || !p->ProxySurface()) break;
    s = p->ProxySurface();
  }
  Surf r;
  try {
    bool ok = false;
    if (auto* ps = ON_PlaneSurface::Cast(s)) ok = planeSurface(*ps, scale, r);
    else if (auto* rs = ON_RevSurface::Cast(s)) ok = revolution(*rs, scale, r);
    else if (auto* ss = ON_SumSurface::Cast(s)) ok = extrusion(*ss, scale, r);
    if (ok && agrees(r, in, scale)) return r;
    if (ok && debugOn()) std::fprintf(stderr, "3dm import: %s did not come out the same; using its NURBS form\n", s->ClassId()->ClassName());
  } catch (const Standard_Failure&) {
  }
  r = Surf{};
  ON_NurbsSurface ns;
  const int rc = s->GetNurbForm(ns);
  if (!rc) throw std::runtime_error("a surface with no NURBS form");
  r.g = nurbsSurface(ns, scale);
  if (rc != 1)
    r.warp = [s](double a, double b) {
      double x = a, y = b;
      s->GetNurbFormParameterFromSurfaceParameter(a, b, &x, &y);
      return gp_Pnt2d(x, y);
    };
  return r;
}

// ---- trims --------------------------------------------------------------------------------

// A trim curve on the OpenCASCADE surface, in the direction of its edge, over [e0, e1].
Handle(Geom2d_BSplineCurve) trimCurve(const ON_BrepTrim& t, const Surf& s, bool reverse, double e0, double e1) {
  ON_NurbsCurve nc;
  if (!t.GetNurbForm(nc)) throw std::runtime_error("a trim without a curve");
  Handle(Geom2d_BSplineCurve) c;
  if (!s.warp) {
    c = nurbsCurve2d(nc);
    for (int i = 1; i <= c->NbPoles(); ++i) c->SetPole(i, s.at(c->Pole(i).X(), c->Pole(i).Y()));
  } else {
    // Each parameter is stretched on its own, so straight trims along a side stay straight;
    // others are followed closely.
    const ON_Interval d = nc.Domain();
    ON_3dPoint p = nc.PointAtStart(), q = nc.PointAtEnd();
    bool straight[2] = {true, true};
    for (int i = 0; i <= 8; ++i) {
      ON_3dPoint m = nc.PointAt(d.ParameterAt(i / 8.0));
      for (int k = 0; k < 2; ++k) straight[k] = straight[k] && std::abs(m[k] - p[k]) < 1e-12 * std::max(1.0, std::abs(p[k]));
    }
    if (straight[0] || straight[1]) {
      TColgp_Array1OfPnt2d po(1, 2);
      po(1) = s.at(p.x, p.y), po(2) = s.at(q.x, q.y);
      TColStd_Array1OfReal k(1, 2);
      TColStd_Array1OfInteger m(1, 2);
      k(1) = d[0], k(2) = d[1], m(1) = m(2) = 2;
      c = new Geom2d_BSplineCurve(po, k, m, 1);
    } else {
      const int n = std::max(33, 16 * nc.SpanCount() + 1);
      Handle(TColgp_HArray1OfPnt2d) pts = new TColgp_HArray1OfPnt2d(1, n);
      Handle(TColStd_HArray1OfReal) par = new TColStd_HArray1OfReal(1, n);
      for (int i = 0; i < n; ++i) {
        const double x = d.ParameterAt(double(i) / (n - 1));
        ON_3dPoint m = nc.PointAt(x);
        pts->SetValue(i + 1, s.at(m.x, m.y)), par->SetValue(i + 1, x);
      }
      Geom2dAPI_Interpolate it(pts, par, false, 1e-12);
      it.Perform();
      if (!it.IsDone()) throw std::runtime_error("a trim that could not be carried over");
      c = it.Curve();
    }
  }
  if (reverse) c->Reverse();
  TColStd_Array1OfReal k(1, c->NbKnots());
  c->Knots(k);
  BSplCLib::Reparametrize(e0, e1, k);
  c->SetKnots(k);
  return c;
}

double gapOf(const Handle(Geom_Curve)& c, const Handle(Geom2d_Curve)& pc, const Handle(Geom_Surface)& s, double a, double b, int n = 32) {
  double g = 0;
  for (int i = 0; i <= n; ++i) {
    const double t = a + (b - a) * i / n;
    const gp_Pnt2d q = pc->Value(t);
    g = std::max(g, c->Value(t).Distance(s->Value(q.X(), q.Y())));
  }
  return g;
}

// openNURBS only asks that a trim and its edge trace the same path; OpenCASCADE also wants
// them to run at the same speed. When they do not, the trim is re-timed: points stay on the
// original trim curve, at the parameters of the nearest points of the edge.
Handle(Geom2d_BSplineCurve) retimed(const Handle(Geom_Curve)& c, const Handle(Geom2d_BSplineCurve)& pc,
                                    const Handle(Geom_Surface)& s, double a, double b, double goal) {
  auto on = [&](double x) {
    const gp_Pnt2d q = pc->Value(x);
    return s->Value(q.X(), q.Y());
  };
  Handle(Geom2d_BSplineCurve) best = pc;
  double bestGap = gapOf(c, pc, s, a, b), before = 1e300;
  for (int n = 16; n <= 512 && bestGap > goal; n *= 2) {
    // What is left once the speeds agree is the file's own gap between edge and surface;
    // more points do not make that smaller.
    if (n > 64 && bestGap > 0.7 * before) break;
    before = bestGap;
    const int m = 4 * n;  // a run of points along the trim, to start each search from
    std::vector<gp_Pnt> run(m + 1);
    for (int i = 0; i <= m; ++i) run[i] = on(a + (b - a) * i / m);
    Handle(TColgp_HArray1OfPnt2d) pts = new TColgp_HArray1OfPnt2d(1, n + 1);
    Handle(TColStd_HArray1OfReal) par = new TColStd_HArray1OfReal(1, n + 1);
    int from = 0;
    bool ok = true;
    double last = a;
    for (int i = 0; i <= n && ok; ++i) {
      const double t = a + (b - a) * i / n;
      double x = i == 0 ? a : i == n ? b : 0;
      if (i > 0 && i < n) {
        const gp_Pnt p = c->Value(t);
        int k = from;
        double d = p.SquareDistance(run[from]);
        // Follow the trim while it gets nearer (allowing short stretches where it does not).
        for (int j = from + 1, worse = 0; j <= m && worse < m / 8; ++j) {
          const double dj = p.SquareDistance(run[j]);
          if (dj < d) d = dj, k = j, worse = 0;
          else ++worse;
        }
        // Newton steps to the nearest point, kept between the neighbours.
        const double lo = a + (b - a) * std::max(0, k - 1) / m, hi = a + (b - a) * std::min(m, k + 1) / m;
        x = a + (b - a) * k / m;
        for (int it = 0; it < 12; ++it) {
          gp_Pnt2d q;
          gp_Vec2d dq;
          pc->D1(x, q, dq);
          gp_Pnt sp;
          gp_Vec du, dv;
          s->D1(q.X(), q.Y(), sp, du, dv);
          const gp_Vec g = du * dq.X() + dv * dq.Y(), r(sp, p);
          const double gg = g.SquareMagnitude();
          if (gg < 1e-30) break;
          const double nx = std::clamp(x + r.Dot(g) / gg, lo, hi);
          if (std::abs(nx - x) < 1e-14 * (b - a)) break;
          x = nx;
        }
        from = std::max(0, k - 1);
        if (x <= last) x = last + 1e-9 * (b - a);
        ok = x < b;
      }
      last = x;
      pts->SetValue(i + 1, pc->Value(x)), par->SetValue(i + 1, t);
    }
    if (!ok) continue;
    try {
      Geom2dAPI_Interpolate it(pts, par, false, 1e-14);
      it.Perform();
      if (!it.IsDone()) continue;
      Handle(Geom2d_BSplineCurve) r = it.Curve();
      const double g = gapOf(c, r, s, a, b, 3 * n + 1);
      if (g < bestGap) best = r, bestGap = g;
    } catch (const Standard_Failure&) {
    }
  }
  return best;
}

// ---- breps --------------------------------------------------------------------------------

double volumeOf(const TopoDS_Shape& s) {
  GProp_GProps g;
  BRepGProp::VolumeProperties(s, g);
  return g.Mass();
}

TopoDS_Shape topology(const ON_Brep& b, double scale, double tol) {
  BRep_Builder bb;
  const double tolMin = Precision::Confusion();
  std::vector<TopoDS_Vertex> V(b.m_V.Count());
  std::vector<double> vtol(b.m_V.Count(), tolMin);
  for (int i = 0; i < b.m_V.Count(); ++i) bb.MakeVertex(V[i], pnt(b.m_V[i].point, scale), tolMin);
  std::vector<TopoDS_Edge> E(b.m_E.Count());
  std::vector<Curve3> C(b.m_E.Count());
  std::vector<double> etol(b.m_E.Count(), tolMin);
  auto widen = [&](int v, const gp_Pnt& p) { vtol[v] = std::max(vtol[v], 1.0001 * p.Distance(BRep_Tool::Pnt(V[v]))); };
  for (int i = 0; i < b.m_E.Count(); ++i) {
    const ON_BrepEdge& be = b.m_E[i];
    if (be.m_ti.Count() == 0) continue;  // a loose wire edge of the brep
    C[i] = curve3(be, scale);
    bb.MakeEdge(E[i], C[i].c, tolMin);
    bb.Add(E[i], V[be.m_vi[0]].Oriented(TopAbs_FORWARD));
    bb.Add(E[i], V[be.m_vi[1]].Oriented(TopAbs_REVERSED));
    bb.Range(E[i], C[i].a, C[i].b);
    widen(be.m_vi[0], C[i].c->Value(C[i].a));
    widen(be.m_vi[1], C[i].c->Value(C[i].b));
  }
  std::vector<TopoDS_Face> F;
  std::vector<int> faceOf;
  for (int fi = 0; fi < b.m_F.Count(); ++fi) {
    const ON_BrepFace& bf = b.m_F[fi];
    if (bf.m_face_index < 0 || !bf.SurfaceOf()) continue;
    const Surf s = surface(*bf.SurfaceOf(), scale);
    const bool flip = s.flipped();
    TopoDS_Face face;
    bb.MakeFace(face, s.g, tolMin);
    // The trim on its edge, at the edge's speed; widens tolerances by what is left.
    auto fitted = [&](const ON_BrepTrim& t) {
      const Curve3& c = C[t.m_ei];
      Handle(Geom2d_BSplineCurve) pc = trimCurve(t, s, t.m_bRev3d, c.a, c.b);
      double g = gapOf(c.c, pc, s.g, c.a, c.b);
      if (g > 1e-6) {
        pc = retimed(c.c, pc, s.g, c.a, c.b, 1e-6);
        g = gapOf(c.c, pc, s.g, c.a, c.b, 97);
      }
      etol[t.m_ei] = std::max(etol[t.m_ei], 1.01 * g);
      const ON_BrepEdge& be = b.m_E[t.m_ei];
      const gp_Pnt2d q0 = pc->Value(c.a), q1 = pc->Value(c.b);
      widen(be.m_vi[0], s.g->Value(q0.X(), q0.Y()));
      widen(be.m_vi[1], s.g->Value(q1.X(), q1.Y()));
      return pc;
    };
    for (int li = 0; li < bf.m_li.Count(); ++li) {
      const ON_BrepLoop& loop = b.m_L[bf.m_li[li]];
      if (loop.m_type != ON_BrepLoop::outer && loop.m_type != ON_BrepLoop::inner) continue;
      TopoDS_Wire w;
      bb.MakeWire(w);
      const int nt = loop.m_ti.Count();
      for (int k = 0; k < nt; ++k) {
        const int ti = loop.m_ti[flip ? nt - 1 - k : k];
        const ON_BrepTrim& t = b.m_T[ti];
        if (t.m_type == ON_BrepTrim::singular || t.m_ei < 0) {
          // A pole: an edge of zero length with a 2D curve along the collapsed side.
          ON_Interval d = t.Domain();
          Handle(Geom2d_BSplineCurve) pc = trimCurve(t, s, false, d[0], d[1]);
          TopoDS_Edge e;
          bb.MakeEdge(e);
          bb.UpdateEdge(e, pc, face, tolMin);
          bb.Degenerated(e, true);
          bb.Range(e, d[0], d[1]);
          TopoDS_Vertex v = V[t.m_vi[0]];
          bb.Add(e, v.Oriented(TopAbs_FORWARD));
          bb.Add(e, v.Oriented(TopAbs_REVERSED));
          const gp_Pnt2d q = pc->Value(d[0]);
          widen(t.m_vi[0], s.g->Value(q.X(), q.Y()));
          bb.Add(w, flip ? e.Reversed() : TopoDS_Shape(e));
          continue;
        }
        TopoDS_Edge& e = E[t.m_ei];
        const ON_BrepTrim* mate = nullptr;  // the other use of this edge by this face (a seam)
        for (int lj = 0; lj < bf.m_li.Count() && !mate; ++lj)
          for (int j = 0; j < b.m_L[bf.m_li[lj]].m_ti.Count(); ++j) {
            const int tj = b.m_L[bf.m_li[lj]].m_ti[j];
            if (tj != ti && b.m_T[tj].m_ei == t.m_ei) mate = &b.m_T[tj];
          }
        const bool rev = t.m_bRev3d != flip;  // orientation in the wire
        if (!mate) {
          bb.UpdateEdge(e, fitted(t), face, tolMin);
        } else if (!rev) {
          // Once per seam, from its forward use: the first curve is for the forward use.
          bb.UpdateEdge(e, fitted(t), fitted(*mate), face, tolMin);
        } else if (mate->m_bRev3d == t.m_bRev3d) {
          throw std::runtime_error("an edge used twice the same way by one face");
        }
        bb.Add(w, e.Oriented(rev ? TopAbs_REVERSED : TopAbs_FORWARD));
      }
      w.Closed(true);
      bb.Add(face, w);
    }
    if (bf.m_bRev != flip) face.Reverse();
    F.push_back(face);
    faceOf.push_back(fi);
  }
  if (F.empty()) return {};
  // Every edge's trims now run at its own speed; record how closely.
  for (int i = 0; i < b.m_E.Count(); ++i) {
    if (E[i].IsNull()) continue;
    bb.UpdateEdge(E[i], etol[i]);
    bb.SameRange(E[i], true);
    bb.SameParameter(E[i], true);
    for (int k = 0; k < 2; ++k) vtol[b.m_E[i].m_vi[k]] = std::max(vtol[b.m_E[i].m_vi[k]], etol[i]);
  }
  for (int i = 0; i < b.m_V.Count(); ++i) bb.UpdateVertex(V[i], vtol[i]);
  (void)tol;

  // Faces that share edges belong to one shell; a brep may hold several.
  std::vector<int> group(F.size());
  std::iota(group.begin(), group.end(), 0);
  std::function<int(int)> root = [&](int i) { return group[i] == i ? i : group[i] = root(group[i]); };
  std::vector<int> firstFace(b.m_E.Count(), -1);
  for (std::size_t k = 0; k < F.size(); ++k)
    for (int li = 0; li < b.m_F[faceOf[k]].m_li.Count(); ++li)
      for (int j = 0; j < b.m_L[b.m_F[faceOf[k]].m_li[li]].m_ti.Count(); ++j) {
        const int ei = b.m_T[b.m_L[b.m_F[faceOf[k]].m_li[li]].m_ti[j]].m_ei;
        if (ei < 0) continue;
        if (firstFace[ei] < 0) firstFace[ei] = int(k);
        else group[root(int(k))] = root(firstFace[ei]);
      }
  std::vector<std::vector<int>> parts;
  std::vector<int> partOf(F.size(), -1);
  for (std::size_t k = 0; k < F.size(); ++k) {
    const int r = root(int(k));
    if (partOf[r] < 0) partOf[r] = int(parts.size()), parts.emplace_back();
    parts[partOf[r]].push_back(int(k));
  }
  const bool solid = b.IsSolid();
  std::vector<TopoDS_Shape> out;
  for (auto& p : parts) {
    if (p.size() == 1 && !solid) {
      out.push_back(F[p[0]]);
      continue;
    }
    TopoDS_Shell sh;
    bb.MakeShell(sh);
    for (int k : p) bb.Add(sh, F[k]);
    sh.Closed(BRep_Tool::IsClosed(sh));
    out.push_back(sh);
  }
  if (solid) {
    // Closed shells become solids; a shell inside another, facing inwards, is a hole in it.
    std::vector<double> vol;
    double total = 0;
    for (auto& s : out) vol.push_back(volumeOf(s)), total += vol.back();
    if (total < 0)
      for (std::size_t i = 0; i < out.size(); ++i) out[i].Reverse(), vol[i] = -vol[i];
    std::vector<TopoDS_Shape> solids;
    std::vector<std::size_t> holes;
    for (std::size_t i = 0; i < out.size(); ++i) {
      if (vol[i] < 0 && out.size() > 1) {
        holes.push_back(i);
        continue;
      }
      TopoDS_Solid so;
      bb.MakeSolid(so);
      bb.Add(so, out[i]);
      solids.push_back(so);
    }
    for (std::size_t i : holes) {
      TopoDS_Shape* host = nullptr;
      if (solids.size() == 1) host = &solids[0];
      gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(TopExp_Explorer(out[i], TopAbs_VERTEX).Current()));
      for (auto& s : solids)
        if (!host && BRepClass3d_SolidClassifier(s, p, 1e-6).State() == TopAbs_IN) host = &s;
      if (host) {
        bb.Add(*host, out[i]);
      } else {
        TopoDS_Solid so;
        bb.MakeSolid(so);
        bb.Add(so, out[i].Reversed());
        solids.push_back(so);
      }
    }
    out = solids;
  }
  if (out.size() == 1) return out[0];
  TopoDS_Compound comp;
  bb.MakeCompound(comp);
  for (auto& s : out) bb.Add(comp, s);
  return comp;
}

}  // namespace

TopoDS_Shape curveToShape(const ON_Curve& c, double scale) {
  auto edge = [](const Curve3& k) -> TopoDS_Shape {
    if (k.c->IsPeriodic() && std::abs(k.b - k.a - k.c->Period()) < 1e-12) return BRepBuilderAPI_MakeEdge(k.c).Edge();
    return BRepBuilderAPI_MakeEdge(k.c, k.a, k.b).Edge();
  };
  if (auto* pc = ON_PolylineCurve::Cast(&c); pc && pc->m_pline.Count() > 2) {
    BRepBuilderAPI_MakePolygon mp;
    const bool closed = pc->IsClosed() && pc->m_pline.Count() > 3;
    for (int i = 0; i < pc->m_pline.Count() - (closed ? 1 : 0); ++i) mp.Add(pnt(pc->m_pline[i], scale));
    if (closed) mp.Close();
    if (mp.IsDone()) return mp.Wire();
  }
  if (auto* poly = ON_PolyCurve::Cast(&c); poly && poly->Count() > 1) {
    ON_PolyCurve flat(*poly);
    flat.RemoveNesting();
    BRepBuilderAPI_MakeWire mw;
    bool ok = true;
    for (int i = 0; i < flat.Count() && ok; ++i) {
      TopoDS_Shape s = curveToShape(*flat.SegmentCurve(i), scale);
      for (TopExp_Explorer e(s, TopAbs_EDGE); e.More() && ok; e.Next()) {
        mw.Add(TopoDS::Edge(e.Current()));
        ok = mw.IsDone();
      }
    }
    if (ok && mw.IsDone()) return mw.Wire();
  }
  return edge(curve3(c, scale));
}

TopoDS_Shape brepToShape(const ON_Brep& b, double scale, double tol, int& notes) {
  TopoDS_Shape s = topology(b, scale, tol);
  if (s.IsNull()) return s;
  if (BRepCheck_Analyzer(s, true, true).IsValid()) return s;
  // Something in the file itself is off (a trim that crosses itself, a gap over tolerance).
  // Take a repaired copy only when it is valid and has lost nothing.
  auto faces = [](const TopoDS_Shape& x) {
    int n = 0;
    for (TopExp_Explorer e(x, TopAbs_FACE); e.More(); e.Next()) ++n;
    return n;
  };
  try {
    ShapeFix_Shape fix(s);
    fix.SetPrecision(Precision::Confusion());
    fix.SetMaxTolerance(std::max(tol, 1e-3));
    fix.Perform();
    if (debugOn()) std::fprintf(stderr, "3dm import: a brep of %d faces needed repair\n", b.m_F.Count());
    if (BRepCheck_Analyzer(fix.Shape(), true, true).IsValid() && faces(fix.Shape()) == faces(s) && fix.Shape().ShapeType() == s.ShapeType())
      return fix.Shape();
  } catch (const Standard_Failure&) {
  }
  if (debugOn()) std::fprintf(stderr, "3dm import: a brep of %d faces stays as the file has it, not valid\n", b.m_F.Count());
  ++notes;
  return s;
}

TopoDS_Shape surfaceToShape(const ON_Surface& s, double scale, double tol, int& notes) {
  std::unique_ptr<ON_Brep> b(s.BrepForm());
  if (!b) throw std::runtime_error("a surface that could not be read");
  return brepToShape(*b, scale, tol, notes);
}

std::vector<Converted> convertAll(const std::vector<Source>& objects, double tol) {
  std::vector<Converted> out(objects.size());
  OSD_Parallel::For(0, int(objects.size()), [&](int i) {
    const ON_Geometry* g = objects[std::size_t(i)].geometry;
    const double scale = objects[std::size_t(i)].scale;
    Converted& r = out[std::size_t(i)];
    try {
      if (auto* p = ON_Point::Cast(g)) r.shape = BRepBuilderAPI_MakeVertex(pnt(p->point, scale)).Vertex();
      else if (auto* c = ON_Curve::Cast(g)) r.shape = curveToShape(*c, scale);
      else if (auto* b = ON_Brep::Cast(g)) r.shape = brepToShape(*b, scale, tol, r.notes);
      else if (auto* s = ON_Surface::Cast(g)) r.shape = surfaceToShape(*s, scale, tol, r.notes);
      else if (auto* m = ON_Mesh::Cast(g)) r.shape = meshToShape(*m, scale);
      else if (auto* x = ON_Extrusion::Cast(g)) {
        std::unique_ptr<ON_Brep> xb(x->BrepForm());
        if (xb) r.shape = brepToShape(*xb, scale, tol, r.notes);
      }
    } catch (const Standard_Failure& e) {
      r.error = e.GetMessageString();
    } catch (const std::exception& e) {
      r.error = e.what();
    }
    if (!r.error.empty()) r.shape.Nullify();
  });
  return out;
}

}  // namespace ak::io::on3

#endif
