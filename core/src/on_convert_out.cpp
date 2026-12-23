// OpenCASCADE -> openNURBS. See on_convert.hpp.
//
// Planes, cylinders, cones, spheres, tori, revolutions and extrusions are written as the
// openNURBS surface with the same parameters, B-splines as they are. Trim curves therefore
// stay on their surfaces untouched. Only kinds openNURBS has no match for (offset surfaces)
// are turned into NURBS first.
#if AKRITI_HAVE_3DM

#include <string>  // first: with MinGW, the standard headers say what processor this is

#include "opennurbs_public.h"

#include "on_convert.hpp"

#include <BRepBuilderAPI_NurbsConvert.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Tool.hxx>
#include <Geom2dConvert.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom2d_TrimmedCurve.hxx>
#include <GeomConvert.hxx>
#include <GeomProjLib.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_BezierSurface.hxx>
#include <Geom_Circle.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Line.hxx>
#include <Geom_Plane.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_SurfaceOfLinearExtrusion.hxx>
#include <Geom_SurfaceOfRevolution.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <ShapeAnalysis.hxx>
#include <Standard_Failure.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Cylinder.hxx>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

namespace ak::io::on3 {

namespace {

constexpr double kPi = 3.14159265358979323846;

ON_3dPoint pt(const gp_Pnt& p) { return ON_3dPoint(p.X(), p.Y(), p.Z()); }
ON_3dVector vc(const gp_Dir& d) { return ON_3dVector(d.X(), d.Y(), d.Z()); }

// A periodic curve as Rhino keeps closed smooth curves: wrapped control points and knots that
// run past the ends.
ON_NurbsCurve* periodicCurve(const Handle(Geom_BSplineCurve)& bc) {
  const int d = bc->Degree(), m = bc->NbPoles();
  const bool rat = bc->IsRational();
  std::vector<double> f;  // one period of knots
  for (int i = 1; i < bc->NbKnots(); ++i) f.insert(f.end(), bc->Multiplicity(i), bc->Knot(i));
  if (int(f.size()) != m || m < d) return nullptr;
  const double T = bc->Period();
  auto u = [&](int i) {
    const int q = i >= 0 ? i / m : -((-i + m - 1) / m);
    return f[i - q * m] + T * q;
  };
  for (int shift = 0; shift < m; ++shift) {
    std::unique_ptr<ON_NurbsCurve> nc(new ON_NurbsCurve(3, rat, d + 1, m + d));
    for (int i = 0; i < m + 2 * d - 1; ++i) nc->m_knot[i] = u(i - (d - 1));
    for (int i = 0; i < m + d; ++i) {
      const int j = (i + shift) % m + 1;
      const gp_Pnt p = bc->Pole(j);
      const double w = rat ? bc->Weight(j) : 1;
      if (rat) nc->SetCV(i, ON_4dPoint(p.X() * w, p.Y() * w, p.Z() * w, w));
      else nc->SetCV(i, pt(p));
    }
    bool same = true;
    for (int i = 0; i <= 16 && same; ++i) {
      const double t = bc->FirstParameter() + T * i / 16;
      const gp_Pnt p = bc->Value(t);
      same = nc->PointAt(t).DistanceTo(pt(p)) <= 1e-9 * std::max(100.0, p.XYZ().Modulus());
    }
    if (same) return nc.release();
  }
  return nullptr;
}

ON_NurbsCurve* nurbsCurve(Handle(Geom_BSplineCurve) bc) {
  if (bc->IsPeriodic()) {
    if (auto* p = periodicCurve(bc)) return p;
    bc = Handle(Geom_BSplineCurve)::DownCast(bc->Copy());
    bc->SetNotPeriodic();
  }
  const int d = bc->Degree(), n = bc->NbPoles();
  const bool rat = bc->IsRational();
  auto* nc = new ON_NurbsCurve(3, rat, d + 1, n);
  TColStd_Array1OfReal flat(1, n + d + 1);
  bc->KnotSequence(flat);
  for (int i = 0; i < n + d - 1; ++i) nc->m_knot[i] = flat(i + 2);
  for (int i = 1; i <= n; ++i) {
    const gp_Pnt p = bc->Pole(i);
    const double w = rat ? bc->Weight(i) : 1;
    if (rat) nc->SetCV(i - 1, ON_4dPoint(p.X() * w, p.Y() * w, p.Z() * w, w));
    else nc->SetCV(i - 1, pt(p));
  }
  return nc;
}

ON_NurbsCurve* nurbsCurve2d(const Handle(Geom2d_BSplineCurve)& bc) {
  const int d = bc->Degree(), n = bc->NbPoles();
  const bool rat = bc->IsRational();
  auto* nc = new ON_NurbsCurve(2, rat, d + 1, n);
  TColStd_Array1OfReal flat(1, n + d + 1);
  bc->KnotSequence(flat);
  for (int i = 0; i < n + d - 1; ++i) nc->m_knot[i] = flat(i + 2);
  for (int i = 1; i <= n; ++i) {
    const gp_Pnt2d p = bc->Pole(i);
    double* cv = nc->CV(i - 1);
    const double w = rat ? bc->Weight(i) : 1;
    cv[0] = p.X() * w, cv[1] = p.Y() * w;
    if (rat) cv[2] = w;
  }
  return nc;
}

// The part [a, b] of a curve, with that parameter range.
ON_Curve* curve3(Handle(Geom_Curve) c, double a, double b) {
  while (auto tc = Handle(Geom_TrimmedCurve)::DownCast(c)) c = tc->BasisCurve();
  if (auto l = Handle(Geom_Line)::DownCast(c); !l.IsNull()) {
    auto* r = new ON_LineCurve(pt(l->Value(a)), pt(l->Value(b)));
    r->SetDomain(a, b);
    return r;
  }
  if (auto ci = Handle(Geom_Circle)::DownCast(c); !ci.IsNull() && b - a <= 2 * kPi + 1e-9) {
    const gp_Ax2 ax = ci->Position();
    // Start the circle's own angle at the arc's start: angles stay between 0 and 360 degrees.
    const gp_Dir x = ax.XDirection().Rotated(gp_Ax1(ax.Location(), ax.Direction()), a);
    ON_Plane pl(pt(ax.Location()), vc(x), ON_CrossProduct(vc(ax.Direction()), vc(x)));
    auto* r = new ON_ArcCurve(ON_Arc(ON_Circle(pl, ci->Radius()), ON_Interval(0, std::min(b - a, 2 * kPi))));
    r->SetDomain(a, b);
    return r;
  }
  Handle(Geom_BSplineCurve) bs = Handle(Geom_BSplineCurve)::DownCast(c);
  if (!bs.IsNull()) {
    const double f = bs->FirstParameter(), l = bs->LastParameter(), eps = 1e-9 * std::max(1.0, l - f);
    if (std::abs(a - f) <= eps && std::abs(b - l) <= eps) return nurbsCurve(bs);
    bs = Handle(Geom_BSplineCurve)::DownCast(bs->Copy());
    if (!bs->IsPeriodic()) a = std::max(a, f), b = std::min(b, l);
    if (!(b - a > 1e-12)) return nullptr;
    bs->Segment(a, b);
  } else {
    bs = GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(c, a, b));
  }
  if (bs.IsNull()) return nullptr;
  auto* r = nurbsCurve(bs);
  r->SetDomain(a, b);
  return r;
}

ON_Curve* edgeCurve(const TopoDS_Edge& e) {
  double a, b;
  Handle(Geom_Curve) c = BRep_Tool::Curve(e, a, b);  // already moved to its place
  if (c.IsNull()) return nullptr;
  try {
    return curve3(c, a, b);
  } catch (const Standard_Failure&) {
    return nullptr;
  }
}

ON_NurbsSurface* nurbsSurface(const Handle(Geom_BSplineSurface)& in) {
  const int d[2] = {in->UDegree(), in->VDegree()};
  bool per[2] = {in->IsUPeriodic(), in->IsVPeriodic()};
  const bool rat = in->IsURational() || in->IsVRational();
  // Try with smooth closed directions kept, then with an ordinary seam.
  for (int pass = 0; pass < 2; ++pass) {
    Handle(Geom_BSplineSurface) bs = in;
    if (pass == 1 && (per[0] || per[1])) {
      bs = Handle(Geom_BSplineSurface)::DownCast(in->Copy());
      if (per[0]) bs->SetUNotPeriodic();
      if (per[1]) bs->SetVNotPeriodic();
      per[0] = per[1] = false;
    }
    const int n[2] = {bs->NbUPoles(), bs->NbVPoles()};
    std::vector<double> kn[2];
    bool ok = true;
    for (int i = 0; i < 2 && ok; ++i) {
      std::vector<double> f;
      const int nk = i ? bs->NbVKnots() : bs->NbUKnots();
      for (int k = 1; k <= (per[i] ? nk - 1 : nk); ++k)
        f.insert(f.end(), i ? bs->VMultiplicity(k) : bs->UMultiplicity(k), i ? bs->VKnot(k) : bs->UKnot(k));
      if (!per[i]) {
        kn[i].assign(f.begin() + 1, f.end() - 1);
        continue;
      }
      const int m = n[i];
      ok = int(f.size()) == m && m >= d[i];
      const double T = i ? bs->VPeriod() : bs->UPeriod();
      for (int k = -(d[i] - 1); ok && k < m + d[i]; ++k) {
        const int q = k >= 0 ? k / m : -((-k + m - 1) / m);
        kn[i].push_back(f[k - q * m] + T * q);
      }
    }
    if (!ok) continue;
    double u0, u1, v0, v1;
    bs->Bounds(u0, u1, v0, v1);
    for (int su = 0; su < (per[0] ? n[0] : 1); ++su)
      for (int sv = 0; sv < (per[1] ? n[1] : 1); ++sv) {
        const int cu = n[0] + (per[0] ? d[0] : 0), cv = n[1] + (per[1] ? d[1] : 0);
        std::unique_ptr<ON_NurbsSurface> ns(new ON_NurbsSurface(3, rat, d[0] + 1, d[1] + 1, cu, cv));
        for (std::size_t k = 0; k < kn[0].size(); ++k) ns->m_knot[0][k] = kn[0][k];
        for (std::size_t k = 0; k < kn[1].size(); ++k) ns->m_knot[1][k] = kn[1][k];
        for (int i = 0; i < cu; ++i)
          for (int j = 0; j < cv; ++j) {
            const int a = (i + su) % n[0] + 1, b = (j + sv) % n[1] + 1;
            const gp_Pnt p = bs->Pole(a, b);
            const double w = rat ? bs->Weight(a, b) : 1;
            if (rat) ns->SetCV(i, j, ON_4dPoint(p.X() * w, p.Y() * w, p.Z() * w, w));
            else ns->SetCV(i, j, pt(p));
          }
        bool same = true;
        if (per[0] || per[1])
          for (int i = 0; i <= 6 && same; ++i)
            for (int j = 0; j <= 6 && same; ++j) {
              const double u = u0 + (u1 - u0) * i / 6, v = v0 + (v1 - v0) * j / 6;
              const gp_Pnt p = bs->Value(u, v);
              same = ns->PointAt(u, v).DistanceTo(pt(p)) <= 1e-9 * std::max(100.0, p.XYZ().Modulus());
            }
        if (same) return ns.release();
      }
  }
  return nullptr;
}

Handle(Geom_Surface) basis(Handle(Geom_Surface) g) {
  while (auto t = Handle(Geom_RectangularTrimmedSurface)::DownCast(g)) g = t->BasisSurface();
  return g;
}

bool direct(const Handle(Geom_Surface)& g) {
  return !g.IsNull() &&
         (g->IsKind(STANDARD_TYPE(Geom_BSplineSurface)) || g->IsKind(STANDARD_TYPE(Geom_BezierSurface)) || g->IsKind(STANDARD_TYPE(Geom_Plane)) ||
          g->IsKind(STANDARD_TYPE(Geom_CylindricalSurface)) || g->IsKind(STANDARD_TYPE(Geom_ConicalSurface)) ||
          g->IsKind(STANDARD_TYPE(Geom_SphericalSurface)) || g->IsKind(STANDARD_TYPE(Geom_ToroidalSurface)) ||
          g->IsKind(STANDARD_TYPE(Geom_SurfaceOfRevolution)) || g->IsKind(STANDARD_TYPE(Geom_SurfaceOfLinearExtrusion)));
}

// The surface over [u0, u1] x [v0, v1] with those very parameters.
ON_Surface* surface(const Handle(Geom_Surface)& g, double u0, double u1, double v0, double v1) {
  if (auto bs = Handle(Geom_BSplineSurface)::DownCast(g); !bs.IsNull()) return nurbsSurface(bs);
  if (auto bz = Handle(Geom_BezierSurface)::DownCast(g); !bz.IsNull()) return nurbsSurface(GeomConvert::SurfaceToBSplineSurface(bz));
  if (auto el = Handle(Geom_SurfaceOfLinearExtrusion)::DownCast(g); !el.IsNull()) {
    Handle(Geom_Curve) c = el->BasisCurve();
    if (!c->IsPeriodic()) u0 = std::max(u0, c->FirstParameter()), u1 = std::min(u1, c->LastParameter());
    std::unique_ptr<ON_SumSurface> s(new ON_SumSurface());
    s->m_curve[0] = curve3(c, u0, u1);
    if (!s->m_curve[0]) return nullptr;
    const gp_Vec d(el->Direction());
    auto* l = new ON_LineCurve(ON_3dPoint(d.X() * v0, d.Y() * v0, d.Z() * v0), ON_3dPoint(d.X() * v1, d.Y() * v1, d.Z() * v1));
    l->SetDomain(v0, v1);
    s->m_curve[1] = l;
    s->m_basepoint = ON_3dVector(0, 0, 0);
    s->BoundingBox();
    return s.release();
  }
  auto el = Handle(Geom_ElementarySurface)::DownCast(g);
  if (el.IsNull() && !g->IsKind(STANDARD_TYPE(Geom_SurfaceOfRevolution))) return nullptr;
  if (auto pl = Handle(Geom_Plane)::DownCast(g); !pl.IsNull()) {
    const gp_Ax3 a = pl->Position();
    ON_Plane p(pt(a.Location()), vc(a.XDirection()), vc(a.YDirection()));
    std::unique_ptr<ON_PlaneSurface> s(new ON_PlaneSurface(p));
    s->SetExtents(0, ON_Interval(u0, u1), true);
    s->SetExtents(1, ON_Interval(v0, v1), true);
    return s.release();
  }
  // The rest are profiles turned about an axis.
  std::unique_ptr<ON_RevSurface> s(new ON_RevSurface());
  gp_Pnt o;
  gp_Dir w;  // angles run right-handed about this
  Handle(Geom_Curve) prof;
  if (auto rv = Handle(Geom_SurfaceOfRevolution)::DownCast(g); !rv.IsNull()) {
    o = rv->Location(), w = rv->Direction();
    prof = rv->BasisCurve();
    if (!prof->IsPeriodic()) v0 = std::max(v0, prof->FirstParameter()), v1 = std::min(v1, prof->LastParameter());
  } else {
    const gp_Ax3 a = el->Position();
    const gp_Dir x = a.XDirection(), z = a.Direction();
    o = a.Location();
    w = x.Crossed(a.YDirection());
    // Each profile, in the plane of x and z, has the same parameter v as the surface.
    if (auto cy = Handle(Geom_CylindricalSurface)::DownCast(g); !cy.IsNull()) {
      prof = new Geom_Line(o.Translated(gp_Vec(x) * cy->Radius()), z);
    } else if (auto co = Handle(Geom_ConicalSurface)::DownCast(g); !co.IsNull()) {
      const double sa = std::sin(co->SemiAngle()), ca = std::cos(co->SemiAngle());
      prof = new Geom_Line(o.Translated(gp_Vec(x) * co->RefRadius()), gp_Dir(gp_Vec(x) * sa + gp_Vec(z) * ca));
    } else if (auto sp = Handle(Geom_SphericalSurface)::DownCast(g); !sp.IsNull()) {
      v0 = std::max(v0, -kPi / 2), v1 = std::min(v1, kPi / 2);
      prof = new Geom_Circle(gp_Ax2(o, x.Crossed(z), x), sp->Radius());
    } else if (auto to = Handle(Geom_ToroidalSurface)::DownCast(g); !to.IsNull()) {
      prof = new Geom_Circle(gp_Ax2(o.Translated(gp_Vec(x) * to->MajorRadius()), x.Crossed(z), x), to->MinorRadius());
    } else {
      return nullptr;
    }
  }
  if (u1 - u0 > 2 * kPi) u1 = u0 + 2 * kPi;
  if (std::abs(u1 - u0 - 2 * kPi) < 1e-9) u1 = u0 + 2 * kPi;
  s->m_curve = curve3(prof, v0, v1);
  if (!s->m_curve) return nullptr;
  s->m_axis = ON_Line(pt(o), pt(o) + vc(w));
  s->m_angle.Set(u0, u1);
  s->m_t.Set(u0, u1);
  s->m_bTransposed = false;
  s->BoundingBox();
  return s.release();
}

// The part [f, l] of a 2D trim curve as a B-spline. Edges often carry parameters a hair
// outside a B-spline's own range; those are clamped.
Handle(Geom2d_BSplineCurve) trimSpan(Handle(Geom2d_Curve) c, double f, double l) {
  try {
    while (auto tc = Handle(Geom2d_TrimmedCurve)::DownCast(c)) c = tc->BasisCurve();
    if (!c->IsPeriodic()) f = std::max(f, c->FirstParameter()), l = std::min(l, c->LastParameter());
    if (!(l - f > 1e-12)) return nullptr;
    if (auto bs = Handle(Geom2d_BSplineCurve)::DownCast(c); !bs.IsNull()) {
      bs = Handle(Geom2d_BSplineCurve)::DownCast(bs->Copy());
      if (bs->IsPeriodic()) bs->SetNotPeriodic();
      const double eps = 1e-9 * std::max(1.0, l - f);
      if (std::abs(f - bs->FirstParameter()) > eps || std::abs(l - bs->LastParameter()) > eps) bs->Segment(f, l);
      return bs;
    }
    return Geom2dConvert::CurveToBSplineCurve(new Geom2d_TrimmedCurve(c, f, l));
  } catch (const Standard_Failure&) {
    return nullptr;
  }
}

double smallestWeight(const Handle(Geom2d_BSplineCurve)& c) {
  double w = 1e300;
  if (!c->IsRational()) return 1;
  for (int i = 1; i <= c->NbPoles(); ++i) w = std::min(w, c->Weight(i));
  return w;
}

struct Use {  // one edge in a loop, in loop direction
  TopoDS_Edge e;
  bool rev = false;
  std::unique_ptr<ON_NurbsCurve> c;
};

// A wire's edges with their trim curves, end to end around the loop.
std::vector<Use> loopOf(const TopoDS_Wire& w, const TopoDS_Face& face, std::string& problem) {
  std::vector<Use> all, out;
  for (TopoDS_Iterator it(w); it.More(); it.Next()) {
    if (it.Value().ShapeType() != TopAbs_EDGE) continue;
    Use u;
    u.e = TopoDS::Edge(it.Value());
    if (u.e.Orientation() != TopAbs_FORWARD && u.e.Orientation() != TopAbs_REVERSED) continue;
    u.rev = u.e.Orientation() == TopAbs_REVERSED;
    double f, l;
    Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(u.e, face, f, l);
    if (pc.IsNull()) {
      problem = "an edge has no curve on its face";
      continue;
    }
    Handle(Geom2d_BSplineCurve) bs = trimSpan(pc, f, l);
    if (!bs.IsNull() && smallestWeight(bs) <= 1e-9) {
      // A trim with a zero weight cannot be saved: project the edge onto the surface instead.
      double cf, cl;
      Handle(Geom_Curve) c3 = BRep_Tool::Curve(u.e, cf, cl);
      double tl = BRep_Tool::Tolerance(u.e);
      Handle(Geom2d_Curve) pr;
      if (!c3.IsNull()) pr = GeomProjLib::Curve2d(c3, cf, cl, BRep_Tool::Surface(face), tl);
      bs = pr.IsNull() ? nullptr : trimSpan(pr, pr->FirstParameter(), pr->LastParameter());
    }
    if (bs.IsNull()) {
      problem = "an edge's curve on its face could not be converted";
      continue;
    }
    u.c.reset(nurbsCurve2d(bs));
    if (u.rev) u.c->Reverse();
    all.push_back(std::move(u));
  }
  // Follow the loop: each edge starts where the last one ended, on the surface and in 3D.
  while (!all.empty()) {
    std::size_t pick = 0;
    if (!out.empty()) {
      const ON_3dPoint end = out.back().c->PointAtEnd();
      double best = 1e300;
      for (std::size_t i = 0; i < all.size(); ++i) {
        const double d = end.DistanceTo(all[i].c->PointAtStart());
        if (d < best * (1 - 1e-12) - 1e-300) best = d, pick = i;
      }
    }
    out.push_back(std::move(all[pick]));
    all.erase(all.begin() + std::ptrdiff_t(pick));
  }
  // openNURBS wants the ends to meet to the last digits; OpenCASCADE only within tolerance.
  for (std::size_t i = 0; i < out.size(); ++i) {
    ON_NurbsCurve &a = *out[i].c, &b = *out[(i + 1) % out.size()].c;
    const ON_3dPoint p = a.PointAtEnd(), q = b.PointAtStart();
    if (p == q) continue;
    ON_3dPoint m((p.x + q.x) / 2, (p.y + q.y) / 2, 0);
    // A straight trim along the side of a surface stays exactly on it.
    for (int k = 0; k < 2; ++k) {
      auto level = [&](const ON_NurbsCurve& c) {
        for (int j = 1; j < c.m_cv_count; ++j) {
          ON_3dPoint x, y;
          c.GetCV(0, x), c.GetCV(j, y);
          if (std::abs(x[k] - y[k]) > 1e-14 * std::max(1.0, std::abs(x[k]))) return false;
        }
        return true;
      };
      if (level(a)) m[k] = p[k];
      else if (level(b)) m[k] = q[k];
    }
    auto setEnd = [&](ON_NurbsCurve& c, int i) {
      double* cv = c.CV(i);
      const double w = c.IsRational() ? cv[2] : 1;
      cv[0] = m.x * w, cv[1] = m.y * w;
    };
    setEnd(a, a.m_cv_count - 1);
    setEnd(b, 0);
  }
  return out;
}

}  // namespace

ON_Curve* shapeToCurve(const TopoDS_Shape& s) {
  std::vector<ON_Curve*> segs;
  auto add = [&](const TopoDS_Edge& e) {
    if (BRep_Tool::Degenerated(e)) return;
    ON_Curve* c = edgeCurve(e);
    if (!c) return;
    if (e.Orientation() == TopAbs_REVERSED) c->Reverse();
    segs.push_back(c);
  };
  int edges = 0;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) ++edges;
  if (s.ShapeType() == TopAbs_WIRE) {
    // In order, so the pieces come out end to end.
    int seen = 0;
    for (BRepTools_WireExplorer we(TopoDS::Wire(s)); we.More(); we.Next()) add(we.Current()), ++seen;
    if (seen != edges) {
      for (auto* c : segs) delete c;
      segs.clear();
    }
  }
  if (segs.empty())
    for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) add(TopoDS::Edge(e.Current()));
  if (segs.empty()) return nullptr;
  if (segs.size() == 1) return segs[0];
  bool lines = true;
  for (auto* c : segs) lines = lines && ON_LineCurve::Cast(c);
  if (lines) {
    ON_3dPointArray p;
    p.Append(segs[0]->PointAtStart());
    for (auto* c : segs) {
      if (p[p.Count() - 1].DistanceTo(c->PointAtStart()) > 1e-6) lines = false;
      p.Append(c->PointAtEnd());
    }
    if (lines) {
      if (p[0].DistanceTo(p[p.Count() - 1]) < 1e-6) p[p.Count() - 1] = p[0];
      for (auto* c : segs) delete c;
      return new ON_PolylineCurve(p);
    }
  }
  auto* pc = new ON_PolyCurve(int(segs.size()));
  for (auto* c : segs) pc->AppendAndMatch(c);
  return pc;
}

ON_Brep* shapeToBrep(const TopoDS_Shape& in, std::string& problem) {
  TopoDS_Shape s = in;
  for (TopExp_Explorer fe(in, TopAbs_FACE); fe.More(); fe.Next())
    if (!direct(basis(BRep_Tool::Surface(TopoDS::Face(fe.Current()))))) {
      s = BRepBuilderAPI_NurbsConvert(in, true).Shape();
      break;
    }
  std::unique_ptr<ON_Brep> b(ON_Brep::New());
  TopTools_IndexedMapOfShape vs, es;  // place counts: the same edge in two places is two edges
  std::vector<int> vIndex, eIndex;

  auto vertexOf = [&](const TopoDS_Vertex& v) {
    const int k = vs.Add(v.Oriented(TopAbs_FORWARD));
    if (k <= int(vIndex.size())) return vIndex[k - 1];
    vIndex.push_back(b->NewVertex(pt(BRep_Tool::Pnt(v)), BRep_Tool::Tolerance(v)).m_vertex_index);
    return vIndex.back();
  };
  auto edgeOf = [&](const TopoDS_Edge& eIn) -> int {
    TopoDS_Edge e = TopoDS::Edge(eIn.Oriented(TopAbs_FORWARD));
    const int k = es.Add(e);
    if (k <= int(eIndex.size())) return eIndex[k - 1];
    eIndex.push_back(-1);
    ON_Curve* c = edgeCurve(e);
    if (!c) return -1;
    TopoDS_Vertex v0, v1;
    TopExp::Vertices(e, v0, v1);
    if (v0.IsNull() || v1.IsNull()) {
      delete c;
      return -1;
    }
    const int c3 = b->AddEdgeCurve(c), i0 = vertexOf(v0), i1 = vertexOf(v1);
    eIndex.back() = b->NewEdge(b->m_V[i0], b->m_V[i1], c3, nullptr, BRep_Tool::Tolerance(e)).m_edge_index;
    return eIndex.back();
  };

  for (TopExp_Explorer fe(s, TopAbs_FACE); fe.More(); fe.Next()) {
    const TopoDS_Face placed = TopoDS::Face(fe.Current());
    const TopoDS_Face face = TopoDS::Face(placed.Oriented(TopAbs_FORWARD));
    Handle(Geom_Surface) g = basis(BRep_Tool::Surface(face));  // already moved to its place
    double u0, u1, v0, v1;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    ON_Surface* os = surface(g, u0, u1, v0, v1);
    if (!os) {
      problem = "a surface could not be converted";
      continue;
    }
    const int fi = b->NewFace(b->AddSurface(os)).m_face_index;
    // A surface built the other way round keeps its trims but faces the other way.
    b->m_F[fi].m_bRev = placed.Orientation() == TopAbs_REVERSED;
    TopoDS_Wire outer = ShapeAnalysis::OuterWire(face);
    std::vector<TopoDS_Wire> wires;
    if (!outer.IsNull()) wires.push_back(outer);
    for (TopoDS_Iterator it(face); it.More(); it.Next())
      if (it.Value().ShapeType() == TopAbs_WIRE && !it.Value().IsSame(outer)) wires.push_back(TopoDS::Wire(it.Value()));
    for (std::size_t wi = 0; wi < wires.size(); ++wi) {
      std::vector<Use> uses = loopOf(wires[wi], face, problem);
      if (uses.empty()) continue;
      const int li = b->NewLoop(wi == 0 ? ON_BrepLoop::outer : ON_BrepLoop::inner, b->m_F[fi]).m_loop_index;
      for (auto& u : uses) {
        const int ei = BRep_Tool::Degenerated(u.e) ? -1 : edgeOf(u.e);
        const int c2 = b->AddTrimCurve(u.c.release());
        if (ei < 0) {
          // A collapsed edge at a pole: a singular trim on a vertex.
          const int vi = vertexOf(TopExp::FirstVertex(u.e));
          ON_BrepTrim& t = b->NewSingularTrim(b->m_V[vi], b->m_L[li], ON_Surface::not_iso, c2);
          t.m_tolerance[0] = t.m_tolerance[1] = 1e-7;
        } else {
          ON_BrepTrim& t = b->NewTrim(b->m_E[ei], u.rev, b->m_L[li], c2);
          t.m_tolerance[0] = t.m_tolerance[1] = 1e-7;
        }
      }
    }
  }
  if (b->m_F.Count() == 0) return nullptr;
  b->SetTrimIsoFlags();
  b->SetTrimTypeFlags();
  b->SetTolerancesBoxesAndFlags(true, true, true, true, true, true, true, true);
  for (int i = 0; i < b->m_E.Count(); ++i)
    if (!(b->m_E[i].m_tolerance >= 0.0)) b->m_E[i].m_tolerance = 1e-7;
  for (int i = 0; i < b->m_V.Count(); ++i)
    if (!(b->m_V[i].m_tolerance >= 0.0)) b->m_V[i].m_tolerance = 1e-7;
  if (std::getenv("AKRITI_DEBUG_3DM")) {
    ON_wString w;
    ON_TextLog log(w);
    if (!b->IsValid(&log)) std::fprintf(stderr, "3dm export: %d faces, not valid: %s\n", b->m_F.Count(), ON_String(w).Array());
  }
  return b.release();
}

}  // namespace ak::io::on3

#endif
