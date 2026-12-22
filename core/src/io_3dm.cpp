// Reading and writing Rhino .3dm files through openNURBS (MIT).
//
// Import:  every curve becomes an exact B-spline (lines, arcs and polylines stay
//          exact); every NURBS surface and trimmed polysurface is rebuilt in
//          OpenCASCADE from its surface and its trim curves (p-curves), then
//          sewn and closed into a solid when it is watertight.
// Export:  shapes are converted to NURBS (BRepBuilderAPI_NurbsConvert), and each
//          face, loop, trim, edge and vertex is written to an ON_Brep with its
//          tolerance, so Rhino reads them as proper trimmed polysurfaces.
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>

#if AKRITI_HAVE_3DM

#include "opennurbs_public.h"

#include <BSplCLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <Precision.hxx>
#include <TopoDS_Solid.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_NurbsConvert.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepLib.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom2dConvert.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom2d_TrimmedCurve.hxx>
#include <GeomConvert.hxx>
#include <GeomProjLib.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_Plane.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <ShapeFix_Edge.hxx>
#include <ShapeFix_Face.hxx>
#include <Standard_Failure.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeFix_Solid.hxx>
#include <ShapeFix_Wire.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColStd_Array2OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_Array1OfPnt2d.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Wire.hxx>

#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <stdexcept>

namespace ak::io {

namespace {

std::string utf8(const ON_wString& w) {
  ON_String s(w);
  return s.Array() ? std::string(s.Array()) : std::string();
}

ON_wString wide(const std::string& s) { return ON_wString(s.c_str()); }

// ---- openNURBS -> OpenCASCADE -------------------------------------------------------------

// openNURBS stores order+cv_count-2 knots; OpenCASCADE wants distinct knots with multiplicities.
void knotsToOcct(const double* onKnots, int count, std::vector<double>& knots, std::vector<int>& mults) {
  // Rebuild the full knot vector by repeating the end knots once.
  std::vector<double> full;
  full.reserve(count + 2);
  full.push_back(onKnots[0]);
  for (int i = 0; i < count; ++i) full.push_back(onKnots[i]);
  full.push_back(onKnots[count - 1]);
  double span = std::max(1e-300, std::abs(full.back() - full.front()));
  for (double k : full) {
    if (!knots.empty() && std::abs(k - knots.back()) <= 1e-12 * span) mults.back()++;
    else knots.push_back(k), mults.push_back(1);
  }
}

// A periodic openNURBS curve as a periodic OpenCASCADE curve: the CVs without their
// wrapped copies, and one period of knots. Null when it does not come out the same.
Handle(Geom_BSplineCurve) periodicToOcct(const ON_NurbsCurve& nc, double scale) {
  if (!nc.IsPeriodic()) return nullptr;
  const int d = nc.m_order - 1, m = nc.m_cv_count - d;
  if (m < 2 || d < 1) return nullptr;
  std::vector<double> kv;
  std::vector<int> mv;
  const double* k = nc.m_knot;
  double span = std::max(1e-300, std::abs(k[d - 1 + m] - k[d - 1]));
  for (int i = d - 1; i <= d - 1 + m; ++i) {
    if (!kv.empty() && std::abs(k[i] - kv.back()) <= 1e-12 * span) mv.back()++;
    else kv.push_back(k[i]), mv.push_back(1);
  }
  if (kv.size() < 2) return nullptr;
  mv.back() = mv.front();
  int sum = 0;
  for (std::size_t i = 0; i + 1 < mv.size(); ++i) sum += mv[i];
  if (sum != m) return nullptr;
  TColStd_Array1OfReal knots(1, int(kv.size()));
  TColStd_Array1OfInteger mults(1, int(mv.size()));
  for (std::size_t i = 0; i < kv.size(); ++i) knots.SetValue(int(i) + 1, kv[i]), mults.SetValue(int(i) + 1, mv[i]);
  ON_Interval dom = nc.Domain();
  for (int shift = 0; shift < m; ++shift) {
    TColgp_Array1OfPnt poles(1, m);
    TColStd_Array1OfReal weights(1, m);
    for (int i = 0; i < m; ++i) {
      ON_4dPoint p;
      nc.GetCV((i + shift) % m, p);
      double w = nc.m_is_rat ? p.w : 1.0;
      poles.SetValue(i + 1, gp_Pnt(p.x / w * scale, p.y / w * scale, (nc.m_dim > 2 ? p.z / w : 0.0) * scale));
      weights.SetValue(i + 1, w);
    }
    Handle(Geom_BSplineCurve) bc;
    try {
      bc = nc.m_is_rat ? new Geom_BSplineCurve(poles, weights, knots, mults, d, true)
                       : new Geom_BSplineCurve(poles, knots, mults, d, true);
    } catch (...) {
      return nullptr;
    }
    bool same = true;
    for (int i = 0; i <= 16 && same; ++i) {
      double t = dom.ParameterAt(i / 16.0);
      ON_3dPoint a = nc.PointAt(t) * scale;
      same = bc->Value(t).Distance(gp_Pnt(a.x, a.y, a.z)) <= 1e-7 * std::max(1.0, a.DistanceTo(ON_3dPoint::Origin));
    }
    if (same) return bc;
  }
  return nullptr;
}

Handle(Geom_BSplineCurve) toOcct(ON_NurbsCurve nc, double scale) {
  if (auto per = periodicToOcct(nc, scale)) return per;
  nc.ClampEnd(2);
  const int d = nc.m_order - 1, n = nc.m_cv_count;
  std::vector<double> kv;
  std::vector<int> mv;
  knotsToOcct(nc.m_knot, nc.KnotCount(), kv, mv);
  TColgp_Array1OfPnt poles(1, n);
  TColStd_Array1OfReal weights(1, n);
  for (int i = 0; i < n; ++i) {
    ON_4dPoint p;
    nc.GetCV(i, p);
    double w = nc.m_is_rat ? p.w : 1.0;
    poles.SetValue(i + 1, gp_Pnt(p.x / w * scale, p.y / w * scale, (nc.m_dim > 2 ? p.z / w : 0.0) * scale));
    weights.SetValue(i + 1, w);
  }
  TColStd_Array1OfReal knots(1, int(kv.size()));
  TColStd_Array1OfInteger mults(1, int(mv.size()));
  for (std::size_t i = 0; i < kv.size(); ++i) knots.SetValue(int(i) + 1, kv[i]), mults.SetValue(int(i) + 1, mv[i]);
  if (nc.m_is_rat) return new Geom_BSplineCurve(poles, weights, knots, mults, d);
  return new Geom_BSplineCurve(poles, knots, mults, d);
}

Handle(Geom2d_BSplineCurve) toOcct2d(ON_NurbsCurve nc) {
  nc.ClampEnd(2);
  const int d = nc.m_order - 1, n = nc.m_cv_count;
  std::vector<double> kv;
  std::vector<int> mv;
  knotsToOcct(nc.m_knot, nc.KnotCount(), kv, mv);
  TColgp_Array1OfPnt2d poles(1, n);
  TColStd_Array1OfReal weights(1, n);
  for (int i = 0; i < n; ++i) {
    ON_4dPoint p;
    nc.GetCV(i, p);
    double w = nc.m_is_rat ? p.w : 1.0;
    poles.SetValue(i + 1, gp_Pnt2d(p.x / w, p.y / w));
    weights.SetValue(i + 1, w);
  }
  TColStd_Array1OfReal knots(1, int(kv.size()));
  TColStd_Array1OfInteger mults(1, int(mv.size()));
  for (std::size_t i = 0; i < kv.size(); ++i) knots.SetValue(int(i) + 1, kv[i]), mults.SetValue(int(i) + 1, mv[i]);
  if (nc.m_is_rat) return new Geom2d_BSplineCurve(poles, weights, knots, mults, d);
  return new Geom2d_BSplineCurve(poles, knots, mults, d);
}

Handle(Geom_BSplineSurface) toOcct(ON_NurbsSurface ns, double scale) {
  ns.ClampEnd(0, 2);
  ns.ClampEnd(1, 2);
  const int du = ns.m_order[0] - 1, dv = ns.m_order[1] - 1;
  const int nu = ns.m_cv_count[0], nv = ns.m_cv_count[1];
  std::vector<double> ku, kv;
  std::vector<int> mu, mv;
  knotsToOcct(ns.m_knot[0], ns.KnotCount(0), ku, mu);
  knotsToOcct(ns.m_knot[1], ns.KnotCount(1), kv, mv);
  TColgp_Array2OfPnt poles(1, nu, 1, nv);
  TColStd_Array2OfReal weights(1, nu, 1, nv);
  for (int i = 0; i < nu; ++i)
    for (int j = 0; j < nv; ++j) {
      ON_4dPoint p;
      ns.GetCV(i, j, p);
      double w = ns.m_is_rat ? p.w : 1.0;
      poles.SetValue(i + 1, j + 1, gp_Pnt(p.x / w * scale, p.y / w * scale, p.z / w * scale));
      weights.SetValue(i + 1, j + 1, w);
    }
  TColStd_Array1OfReal aku(1, int(ku.size())), akv(1, int(kv.size()));
  TColStd_Array1OfInteger amu(1, int(mu.size())), amv(1, int(mv.size()));
  for (std::size_t i = 0; i < ku.size(); ++i) aku.SetValue(int(i) + 1, ku[i]), amu.SetValue(int(i) + 1, mu[i]);
  for (std::size_t i = 0; i < kv.size(); ++i) akv.SetValue(int(i) + 1, kv[i]), amv.SetValue(int(i) + 1, mv[i]);
  if (ns.m_is_rat) return new Geom_BSplineSurface(poles, weights, aku, akv, amu, amv, du, dv);
  return new Geom_BSplineSurface(poles, aku, akv, amu, amv, du, dv);
}

TopoDS_Shape curveToShape(const ON_Curve* c, double scale) {
  if (auto* lc = ON_LineCurve::Cast(c)) {
    ON_3dPoint a = lc->m_line.from * scale, b = lc->m_line.to * scale;
    return BRepBuilderAPI_MakeEdge(gp_Pnt(a.x, a.y, a.z), gp_Pnt(b.x, b.y, b.z)).Edge();
  }
  if (auto* pc = ON_PolylineCurve::Cast(c)) {
    BRepBuilderAPI_MakePolygon mp;
    for (int i = 0; i < pc->m_pline.Count(); ++i) {
      ON_3dPoint p = pc->m_pline[i] * scale;
      mp.Add(gp_Pnt(p.x, p.y, p.z));
    }
    if (pc->IsClosed() && pc->m_pline.Count() > 3) {
      // BRepBuilderAPI_MakePolygon merges the repeated end point only through Close().
      BRepBuilderAPI_MakePolygon mc;
      for (int i = 0; i + 1 < pc->m_pline.Count(); ++i) {
        ON_3dPoint p = pc->m_pline[i] * scale;
        mc.Add(gp_Pnt(p.x, p.y, p.z));
      }
      mc.Close();
      if (mc.IsDone()) return mc.Wire();
    }
    if (mp.IsDone()) return mp.Wire();
  }
  if (auto* poly = ON_PolyCurve::Cast(c)) {
    BRepBuilderAPI_MakeWire mw;
    for (int i = 0; i < poly->Count(); ++i) {
      TopoDS_Shape s = curveToShape(poly->SegmentCurve(i), scale);
      for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) mw.Add(TopoDS::Edge(e.Current()));
    }
    if (mw.IsDone()) return mw.Wire();
  }
  ON_NurbsCurve nc;
  if (!c->GetNurbForm(nc)) return {};
  Handle(Geom_BSplineCurve) bc = toOcct(nc, scale);
  return BRepBuilderAPI_MakeEdge(bc).Edge();
}

TopoDS_Shape surfaceToFace(const ON_Surface* s, double scale) {
  ON_NurbsSurface ns;
  if (!s->GetNurbForm(ns)) return {};
  Handle(Geom_BSplineSurface) bs = toOcct(ns, scale);
  BRepBuilderAPI_MakeFace mf(bs, 1e-6);
  return mf.IsDone() ? TopoDS_Shape(mf.Face()) : TopoDS_Shape();
}

// Rebuild one trimmed face from its surface and the 2D trim curves of each loop.
TopoDS_Face brepFaceToOcct(const ON_Brep& b, const ON_BrepFace& f, double scale, int& problems) {
  const ON_Surface* srf = f.SurfaceOf();
  ON_NurbsSurface ns;
  if (!srf || !srf->GetNurbForm(ns)) {
    ++problems;
    return {};
  }
  Handle(Geom_BSplineSurface) bs = toOcct(ns, scale);
  // ON surfaces can have a domain other than the NURBS knot range when they are proxies.
  BRepBuilderAPI_MakeFace mf;
  bool haveOuter = false;
  std::vector<TopoDS_Wire> inner;
  TopoDS_Wire outer;
  for (int li = 0; li < f.m_li.Count(); ++li) {
    const ON_BrepLoop& loop = b.m_L[f.m_li[li]];
    BRepBuilderAPI_MakeWire mw;
    for (int ti = 0; ti < loop.m_ti.Count(); ++ti) {
      const ON_BrepTrim& t = b.m_T[loop.m_ti[ti]];
      if (t.m_type == ON_BrepTrim::singular) continue;  // collapsed edges at poles are rebuilt by ShapeFix
      const ON_Curve* c2 = t.TrimCurveOf();
      ON_NurbsCurve nc2;
      if (!c2 || !c2->GetNurbForm(nc2)) {
        ++problems;
        continue;
      }
      // Trim curves are in the surface's own (u,v) domain, the same as the NURBS form.
      Handle(Geom2d_BSplineCurve) pc = toOcct2d(nc2);
      BRepBuilderAPI_MakeEdge me(pc, bs);
      if (!me.IsDone()) {
        ++problems;
        continue;
      }
      TopoDS_Edge e = me.Edge();
      BRepLib::BuildCurves3d(e, 1e-5);
      mw.Add(e);
    }
    if (!mw.IsDone()) {
      ++problems;
      continue;
    }
    TopoDS_Wire w = mw.Wire();
    if (loop.m_type == ON_BrepLoop::outer && !haveOuter) {
      outer = w;
      haveOuter = true;
    } else {
      inner.push_back(w);
    }
  }
  TopoDS_Face face;
  if (haveOuter) {
    BRepBuilderAPI_MakeFace m(bs, outer, true);
    for (auto& w : inner) m.Add(w);
    if (!m.IsDone()) {
      ++problems;
      return {};
    }
    face = m.Face();
  } else {
    face = BRepBuilderAPI_MakeFace(bs, 1e-6).Face();
  }
  ShapeFix_Face fix(face);
  fix.SetPrecision(1e-6);
  fix.Perform();
  face = fix.Face();
  if (f.m_bRev) face.Reverse();
  return face;
}

// A 2D trim curve laid along its edge: reversed when the trim runs against the edge, and
// its parameters mapped linearly onto the edge's [e0, e1] (BRepLib::SameParameter then
// makes them agree exactly).
Handle(Geom2d_BSplineCurve) trimAlongEdge(const ON_BrepTrim& t, double e0, double e1) {
  ON_NurbsCurve nc;
  if (!t.GetNurbForm(nc)) return nullptr;
  Handle(Geom2d_BSplineCurve) c = toOcct2d(nc);
  if (t.m_bRev3d) c->Reverse();
  TColStd_Array1OfReal k(1, c->NbKnots());
  c->Knots(k);
  BSplCLib::Reparametrize(e0, e1, k);
  c->SetKnots(k);
  return c;
}

// Rebuild an openNURBS brep with its own topology: one OpenCASCADE edge per brep edge,
// shared by the faces that share it, seams as seam edges and collapsed trims at poles as
// degenerate edges. Nothing is sewn, so nothing moves or goes missing.
TopoDS_Shape brepToShapeTopo(const ON_Brep& b, double scale, double tol) {
  BRep_Builder bb;
  const double tolMin = std::max(1e-7, tol * 1e-3);
  auto tolOf = [&](double t) { return (t >= 0 && std::isfinite(t)) ? std::max(tolMin, t * scale) : std::max(tolMin, tol); };
  std::vector<TopoDS_Vertex> V(b.m_V.Count());
  for (int i = 0; i < b.m_V.Count(); ++i) {
    ON_3dPoint p = b.m_V[i].point * scale;
    bb.MakeVertex(V[i], gp_Pnt(p.x, p.y, p.z), tolOf(b.m_V[i].m_tolerance));
  }
  std::vector<TopoDS_Edge> E(b.m_E.Count());
  std::vector<std::pair<double, double>> range(b.m_E.Count());
  for (int i = 0; i < b.m_E.Count(); ++i) {
    const ON_BrepEdge& be = b.m_E[i];
    ON_NurbsCurve nc;
    if (!be.GetNurbForm(nc)) throw std::runtime_error("edge without a curve");
    Handle(Geom_BSplineCurve) c = toOcct(nc, scale);
    double e0 = c->FirstParameter(), e1 = c->LastParameter();
    const double et = tolOf(be.m_tolerance);
    bb.MakeEdge(E[i], c, et);
    TopoDS_Vertex v0 = V[be.m_vi[0]], v1 = V[be.m_vi[1]];
    bb.Add(E[i], v0.Oriented(TopAbs_FORWARD));
    bb.Add(E[i], v1.Oriented(TopAbs_REVERSED));
    bb.Range(E[i], e0, e1);
    range[i] = {e0, e1};
  }
  std::vector<TopoDS_Face> F;
  for (int fi = 0; fi < b.m_F.Count(); ++fi) {
    const ON_BrepFace& bf = b.m_F[fi];
    const ON_Surface* srf = bf.SurfaceOf();
    ON_NurbsSurface ns;
    // GetNurbForm returns 2 when the NURBS form is parameterised differently (the trims
    // would then not fit it); that case goes to the older path.
    if (!srf || srf->GetNurbForm(ns) != 1) throw std::runtime_error("surface parameterisation differs");
    Handle(Geom_BSplineSurface) gs = toOcct(ns, scale);
    TopoDS_Face face;
    bb.MakeFace(face, gs, Precision::Confusion());
    for (int li = 0; li < bf.m_li.Count(); ++li) {
      const ON_BrepLoop& loop = b.m_L[bf.m_li[li]];
      TopoDS_Wire w;
      bb.MakeWire(w);
      for (int ti = 0; ti < loop.m_ti.Count(); ++ti) {
        const ON_BrepTrim& t = b.m_T[loop.m_ti[ti]];
        if (t.m_type == ON_BrepTrim::singular) {
          // A pole: an edge of zero length with a 2D curve along the collapsed side.
          ON_NurbsCurve nc2;
          if (!t.GetNurbForm(nc2)) throw std::runtime_error("trim without a curve");
          Handle(Geom2d_BSplineCurve) pc = toOcct2d(nc2);
          TopoDS_Edge d;
          bb.MakeEdge(d);
          bb.UpdateEdge(d, pc, face, tolMin);
          bb.Degenerated(d, true);
          bb.Range(d, pc->FirstParameter(), pc->LastParameter());
          TopoDS_Vertex v = V[t.m_vi[0]];
          bb.Add(d, v.Oriented(TopAbs_FORWARD));
          bb.Add(d, v.Oriented(TopAbs_REVERSED));
          bb.Add(w, d);
          continue;
        }
        if (t.m_ei < 0) throw std::runtime_error("trim without an edge");
        auto [e0, e1] = range[t.m_ei];
        Handle(Geom2d_BSplineCurve) pc = trimAlongEdge(t, e0, e1);
        if (pc.IsNull()) throw std::runtime_error("trim without a curve");
        TopoDS_Edge& e = E[t.m_ei];
        if (t.m_type == ON_BrepTrim::seam) {
          // The other trim of the same edge in this face: the pair makes a seam.
          const ON_BrepTrim* mate = nullptr;
          for (int lj = 0; lj < bf.m_li.Count() && !mate; ++lj)
            for (int tj : b.m_L[bf.m_li[lj]].m_ti)
              if (&b.m_T[tj] != &t && b.m_T[tj].m_ei == t.m_ei) mate = &b.m_T[tj];
          if (!mate) throw std::runtime_error("seam without its mate");
          if (!t.m_bRev3d) {
            // Only once per seam, from its forward trim: C1 for the forward use, C2 for the reversed.
            Handle(Geom2d_BSplineCurve) pm = trimAlongEdge(*mate, e0, e1);
            bb.UpdateEdge(e, pc, pm, face, BRep_Tool::Tolerance(e));
          }
        } else {
          bb.UpdateEdge(e, pc, face, BRep_Tool::Tolerance(e));
        }
        if (std::getenv("AKRITI_DEBUG_3DM"))
          std::fprintf(stderr, "  import face %d trim %d edge %d rev %d pc (%g,%g)->(%g,%g) on [%g,%g]\n", fi, ti, t.m_ei,
                       int(t.m_bRev3d), pc->StartPoint().X(), pc->StartPoint().Y(), pc->EndPoint().X(), pc->EndPoint().Y(), e0, e1);
        bb.Add(w, t.m_bRev3d ? e.Reversed() : e.Oriented(TopAbs_FORWARD));
      }
      w.Closed(true);
      bb.Add(face, w);
    }
    if (bf.m_bRev) face.Reverse();
    F.push_back(face);
  }
  if (F.empty()) return {};
  TopoDS_Shape out;
  if (F.size() == 1 && !b.IsSolid()) {
    out = F[0];
  } else {
    TopoDS_Shell sh;
    bb.MakeShell(sh);
    for (auto& f : F) bb.Add(sh, f);
    out = sh;
  }
  BRepLib::SameParameter(out, tolMin, true);
  // SameParameter can leave a rational trim curve with zero weights, which nothing can
  // evaluate or save; those trims are worked out again from the edge and the surface.
  for (TopExp_Explorer fx(out, TopAbs_FACE); fx.More(); fx.Next()) {
    TopoDS_Face f = TopoDS::Face(fx.Current());
    for (TopExp_Explorer ex(f, TopAbs_EDGE); ex.More(); ex.Next()) {
      TopoDS_Edge e = TopoDS::Edge(ex.Current());
      if (BRep_Tool::Degenerated(e)) continue;
      double a, z;
      auto pc = Handle(Geom2d_BSplineCurve)::DownCast(BRep_Tool::CurveOnSurface(e, f, a, z));
      if (pc.IsNull() || !pc->IsRational()) continue;
      double lo = 1e300;
      for (int i = 1; i <= pc->NbPoles(); ++i) lo = std::min(lo, pc->Weight(i));
      if (lo > 1e-9) continue;
      ShapeFix_Edge sfe;
      const bool seam = BRep_Tool::IsClosed(e, f);
      sfe.FixRemovePCurve(e, f);
      sfe.FixAddPCurve(e, f, seam, tolMin);
      sfe.FixSameParameter(e, f, tolMin);
    }
  }
  if (std::getenv("AKRITI_DEBUG_3DM"))
    for (TopExp_Explorer fx(out, TopAbs_FACE); fx.More(); fx.Next())
      for (TopExp_Explorer ex(fx.Current(), TopAbs_EDGE); ex.More(); ex.Next()) {
        double a, z;
        auto pc = BRep_Tool::CurveOnSurface(TopoDS::Edge(ex.Current()), TopoDS::Face(fx.Current()), a, z);
        if (!pc.IsNull())
          std::fprintf(stderr, "  after sameparam pc (%g,%g)->(%g,%g) on [%g,%g]\n", pc->Value(a).X(), pc->Value(a).Y(),
                       pc->Value(z).X(), pc->Value(z).Y(), a, z);
      }
  BRepLib::UpdateTolerances(out, false);
  if (b.IsSolid()) {
    TopoDS_Shell sh = TopoDS::Shell(out);
    sh.Closed(true);
    TopoDS_Solid so;
    bb.MakeSolid(so);
    bb.Add(so, sh);
    BRepLib::OrientClosedSolid(so);
    out = so;
  }
  return out;
}

TopoDS_Shape brepToShape(const ON_Brep& b, double scale, double tol, int& problems) {
  // First, the brep's own topology: exact and complete when the file is clean.
  if (!std::getenv("AKRITI_3DM_SEW")) {
    try {
      TopoDS_Shape s = brepToShapeTopo(b, scale, tol);
      if (!s.IsNull()) {
        BRepCheck_Analyzer ok(s);
        if (ok.IsValid()) return s;
        ShapeFix_Shape fix(s);
        fix.SetPrecision(std::max(1e-7, tol * 1e-3));
        fix.SetMaxTolerance(std::max(tol, 1e-4));
        fix.Perform();
        if (std::getenv("AKRITI_DEBUG_3DM")) std::fprintf(stderr, "topology import needed ShapeFix\n");
        if (BRepCheck_Analyzer(fix.Shape()).IsValid()) return fix.Shape();
        if (std::getenv("AKRITI_DEBUG_3DM")) std::fprintf(stderr, "topology import not valid; sewing instead\n");
      }
    } catch (const std::exception& e) {
      if (std::getenv("AKRITI_DEBUG_3DM")) std::fprintf(stderr, "topology import: %s; sewing instead\n", e.what());
    } catch (const Standard_Failure& e) {
      if (std::getenv("AKRITI_DEBUG_3DM")) std::fprintf(stderr, "topology import: %s; sewing instead\n", e.GetMessageString());
    }
  }
  BRepBuilderAPI_Sewing sew(std::max(tol, 1e-4));
  int faces = 0;
  for (int fi = 0; fi < b.m_F.Count(); ++fi) {
    TopoDS_Face f = brepFaceToOcct(b, b.m_F[fi], scale, problems);
    if (f.IsNull()) continue;
    sew.Add(f);
    ++faces;
  }
  if (!faces) return {};
  sew.Perform();
  TopoDS_Shape s = sew.SewedShape();
  // Watertight polysurfaces become solids, as in Rhino.
  if (b.IsSolid()) {
    if (!TopExp_Explorer(s, TopAbs_SHELL).More()) {
      // A single closed face (a sphere) sews to a face, not a shell.
      TopoDS_Shell sh;
      BRep_Builder bb;
      bb.MakeShell(sh);
      for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) bb.Add(sh, e.Current());
      sh.Closed(true);
      s = sh;
    }
    std::vector<TopoDS_Shape> parts;
    for (TopExp_Explorer e(s, TopAbs_SHELL); e.More(); e.Next()) {
      ShapeFix_Solid fs;
      TopoDS_Solid solid = fs.SolidFromShell(TopoDS::Shell(e.Current()));
      parts.push_back(solid.IsNull() ? e.Current() : TopoDS_Shape(solid));
    }
    if (parts.size() == 1) {
      s = parts[0];
    } else if (parts.size() > 1) {
      TopoDS_Compound comp;
      BRep_Builder cb;
      cb.MakeCompound(comp);
      for (auto& p : parts) cb.Add(comp, p);
      s = comp;
    }
  }
  return s;
}

// ---- OpenCASCADE -> openNURBS -------------------------------------------------------------

// A periodic OpenCASCADE curve as a periodic openNURBS curve (wrapped CVs, unclamped
// knots), as Rhino keeps closed smooth curves. Null when it does not come out the same.
ON_NurbsCurve* periodicToOn(const Handle(Geom_BSplineCurve)& bc) {
  if (!bc->IsPeriodic()) return nullptr;
  const int d = bc->Degree(), m = bc->NbPoles();
  const bool rat = bc->IsRational();
  // One period of knots, repeated by multiplicity, then unrolled either side.
  std::vector<double> f;
  for (int i = 1; i < bc->NbKnots(); ++i)
    for (int j = 0; j < bc->Multiplicity(i); ++j) f.push_back(bc->Knot(i));
  if (int(f.size()) != m) return nullptr;
  const double T = bc->Knot(bc->NbKnots()) - bc->Knot(1);
  auto u = [&](int i) {
    int q = (i >= 0) ? i / m : -((-i + m - 1) / m);
    int r = i - q * m;
    return f[r] + T * q;
  };
  // Which pole comes first in openNURBS's wrapped list depends on how the period is cut;
  // try each start and keep the one that traces the same curve.
  for (int shift = 0; shift < m; ++shift) {
    auto* nc = new ON_NurbsCurve(3, rat, d + 1, m + d);
    for (int i = 0; i < m + 2 * d - 1; ++i) nc->m_knot[i] = u(i - (d - 1));
    for (int i = 0; i < m + d; ++i) {
      int j = (i + shift) % m + 1;
      gp_Pnt p = bc->Pole(j);
      if (rat) {
        double w = bc->Weight(j);
        nc->SetCV(i, ON_4dPoint(p.X() * w, p.Y() * w, p.Z() * w, w));
      } else {
        nc->SetCV(i, ON_3dPoint(p.X(), p.Y(), p.Z()));
      }
    }
    bool same = true;
    for (int i = 0; i <= 16 && same; ++i) {
      double t = bc->FirstParameter() + (bc->LastParameter() - bc->FirstParameter()) * i / 16;
      ON_3dPoint a = nc->PointAt(t);
      same = bc->Value(t).Distance(gp_Pnt(a.x, a.y, a.z)) <= 1e-7 * std::max(1.0, a.DistanceTo(ON_3dPoint::Origin));
    }
    if (same) return nc;
    delete nc;
  }
  return nullptr;
}

ON_NurbsCurve* toOn(Handle(Geom_BSplineCurve) bc) {
  if (auto* per = periodicToOn(bc)) return per;
  bc = Handle(Geom_BSplineCurve)::DownCast(bc->Copy());
  if (bc->IsPeriodic()) bc->SetNotPeriodic();
  const int d = bc->Degree(), n = bc->NbPoles();
  const bool rat = bc->IsRational();
  auto* nc = new ON_NurbsCurve(3, rat, d + 1, n);
  TColStd_Array1OfReal flat(1, n + d + 1);
  bc->KnotSequence(flat);
  for (int i = 0; i < n + d - 1; ++i) nc->m_knot[i] = flat(i + 2);
  for (int i = 1; i <= n; ++i) {
    gp_Pnt p = bc->Pole(i);
    if (rat) {
      double w = bc->Weight(i);
      nc->SetCV(i - 1, ON_4dPoint(p.X() * w, p.Y() * w, p.Z() * w, w));
    } else {
      nc->SetCV(i - 1, ON_3dPoint(p.X(), p.Y(), p.Z()));
    }
  }
  return nc;
}

ON_NurbsCurve* toOn2d(Handle(Geom2d_BSplineCurve) bc) {
  if (std::getenv("AKRITI_DEBUG_3DM") && bc->IsRational()) {
    double lo = 1e300, hi = 0;
    for (int i = 1; i <= bc->NbPoles(); ++i) lo = std::min(lo, bc->Weight(i)), hi = std::max(hi, bc->Weight(i));
    if (lo < 1e-6) std::fprintf(stderr, "toOn2d weights %g..%g poles %d degree %d\n", lo, hi, bc->NbPoles(), bc->Degree());
  }
  if (bc->IsPeriodic()) {
    bc = Handle(Geom2d_BSplineCurve)::DownCast(bc->Copy());
    bc->SetNotPeriodic();
  }
  const int d = bc->Degree(), n = bc->NbPoles();
  const bool rat = bc->IsRational();
  auto* nc = new ON_NurbsCurve(2, rat, d + 1, n);
  TColStd_Array1OfReal flat(1, n + d + 1);
  bc->KnotSequence(flat);
  for (int i = 0; i < n + d - 1; ++i) nc->m_knot[i] = flat(i + 2);
  for (int i = 1; i <= n; ++i) {
    gp_Pnt2d p = bc->Pole(i);
    double* cv = nc->CV(i - 1);
    if (rat) {
      double w = bc->Weight(i);
      cv[0] = p.X() * w, cv[1] = p.Y() * w, cv[2] = w;
    } else {
      cv[0] = p.X(), cv[1] = p.Y();
    }
  }
  return nc;
}

ON_NurbsSurface* toOn(Handle(Geom_BSplineSurface) bs) {
  bs = Handle(Geom_BSplineSurface)::DownCast(bs->Copy());
  if (bs->IsUPeriodic()) bs->SetUNotPeriodic();
  if (bs->IsVPeriodic()) bs->SetVNotPeriodic();
  const int du = bs->UDegree(), dv = bs->VDegree();
  const int nu = bs->NbUPoles(), nv = bs->NbVPoles();
  const bool rat = bs->IsURational() || bs->IsVRational();
  auto* ns = new ON_NurbsSurface(3, rat, du + 1, dv + 1, nu, nv);
  TColStd_Array1OfReal fu(1, nu + du + 1), fv(1, nv + dv + 1);
  bs->UKnotSequence(fu);
  bs->VKnotSequence(fv);
  for (int i = 0; i < nu + du - 1; ++i) ns->m_knot[0][i] = fu(i + 2);
  for (int i = 0; i < nv + dv - 1; ++i) ns->m_knot[1][i] = fv(i + 2);
  for (int i = 1; i <= nu; ++i)
    for (int j = 1; j <= nv; ++j) {
      gp_Pnt p = bs->Pole(i, j);
      if (rat) {
        double w = bs->Weight(i, j);
        ns->SetCV(i - 1, j - 1, ON_4dPoint(p.X() * w, p.Y() * w, p.Z() * w, w));
      } else {
        ns->SetCV(i - 1, j - 1, ON_3dPoint(p.X(), p.Y(), p.Z()));
      }
    }
  return ns;
}

Handle(Geom_BSplineCurve) edgeCurve(const TopoDS_Edge& e) {
  TopLoc_Location loc;
  double f, l;
  Handle(Geom_Curve) c = BRep_Tool::Curve(e, loc, f, l);
  if (c.IsNull()) return nullptr;
  c = Handle(Geom_Curve)::DownCast(c->Transformed(loc.Transformation()));
  // A whole periodic curve (a full circle, a closed smooth spline) stays periodic, as Rhino
  // keeps it; anything else is cut to the edge's range.
  if (c->IsPeriodic() && std::abs((l - f) - c->Period()) < 1e-9 * std::max(1.0, c->Period())) {
    Handle(Geom_BSplineCurve) whole = Handle(Geom_BSplineCurve)::DownCast(c->Copy());
    if (whole.IsNull()) whole = GeomConvert::CurveToBSplineCurve(c);
    if (!whole.IsNull() && whole->IsPeriodic() && std::abs(whole->FirstParameter() - f) < 1e-9) return whole;
  }
  if (auto bs = Handle(Geom_BSplineCurve)::DownCast(c);
      !bs.IsNull() && std::abs(bs->FirstParameter() - f) < 1e-12 && std::abs(bs->LastParameter() - l) < 1e-12)
    return Handle(Geom_BSplineCurve)::DownCast(bs->Copy());
  try {
    if (!c->IsPeriodic()) f = std::max(f, c->FirstParameter()), l = std::min(l, c->LastParameter());
    if (!(l - f > 1e-12)) return nullptr;
    Handle(Geom_TrimmedCurve) tc = new Geom_TrimmedCurve(c, f, l);
    return GeomConvert::CurveToBSplineCurve(tc);
  } catch (const Standard_Failure&) {
    return nullptr;
  }
}

ON_Curve* edgesToOnCurve(const TopoDS_Shape& s) {
  std::vector<ON_NurbsCurve*> segs;
  // Follow wires in order so polycurves come out connected.
  auto addEdge = [&](const TopoDS_Edge& e) {
    if (BRep_Tool::Degenerated(e)) return;
    auto bc = edgeCurve(e);
    if (bc.IsNull()) return;
    if (e.Orientation() == TopAbs_REVERSED) bc->Reverse();
    segs.push_back(toOn(bc));
  };
  if (s.ShapeType() == TopAbs_WIRE) {
    for (BRepTools_WireExplorer we(TopoDS::Wire(s)); we.More(); we.Next()) addEdge(we.Current());
  } else {
    for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) addEdge(TopoDS::Edge(e.Current()));
  }
  if (segs.empty()) return nullptr;
  if (segs.size() == 1) return segs[0];
  auto* pc = new ON_PolyCurve(int(segs.size()));
  for (auto* c : segs) pc->Append(c);
  return pc;
}

// The part [f, l] of a 2D trim curve as a B-spline. Edges often carry parameters a hair
// outside a B-spline's own range; those are clamped instead of failing.
Handle(Geom2d_BSplineCurve) pcurveSpan(const Handle(Geom2d_Curve)& pc, double f, double l) {
  try {
    Handle(Geom2d_Curve) c = pc;
    if (auto tc = Handle(Geom2d_TrimmedCurve)::DownCast(c); !tc.IsNull()) c = tc->BasisCurve();
    if (!c->IsPeriodic()) {
      const double a = c->FirstParameter(), b = c->LastParameter(), eps = 1e-9 * std::max(1.0, std::abs(b - a));
      if (f < a) f = a;
      if (l > b) l = b;
      if (auto bs = Handle(Geom2d_BSplineCurve)::DownCast(c);
          !bs.IsNull() && std::abs(f - a) <= eps && std::abs(l - b) <= eps)
        return Handle(Geom2d_BSplineCurve)::DownCast(bs->Copy());
    }
    if (!(l - f > 1e-12)) return nullptr;
    if (auto bs = Handle(Geom2d_BSplineCurve)::DownCast(c); !bs.IsNull()) {
      // A piece of a B-spline is cut exactly, keeping its weights.
      Handle(Geom2d_BSplineCurve) piece = Handle(Geom2d_BSplineCurve)::DownCast(bs->Copy());
      if (piece->IsPeriodic() && l > piece->LastParameter() + 1e-12) piece->SetNotPeriodic();
      piece->Segment(f, l);
      return piece;
    }
    return Geom2dConvert::CurveToBSplineCurve(new Geom2d_TrimmedCurve(c, f, l));
  } catch (const Standard_Failure& e) {
    if (std::getenv("AKRITI_DEBUG_3DM")) std::fprintf(stderr, "pcurve span [%g,%g] of %s: %s\n", f, l, pc->DynamicType()->Name(), e.GetMessageString());
    return nullptr;
  }
}

ON_Brep* shapeToBrep(const TopoDS_Shape& in, std::string& problem) {
  // Shapes that are already NURBS (or planes, whose parameters NURBS keeps) are written as
  // they are; NurbsConvert would rebuild every trim curve and can wrap the trims of closed
  // edges on closed surfaces the wrong way round.
  bool alreadyNurbs = true;
  for (TopExp_Explorer fe(in, TopAbs_FACE); fe.More() && alreadyNurbs; fe.Next()) {
    Handle(Geom_Surface) g = BRep_Tool::Surface(TopoDS::Face(fe.Current()));
    if (auto rt = Handle(Geom_RectangularTrimmedSurface)::DownCast(g); !rt.IsNull()) g = rt->BasisSurface();
    alreadyNurbs = !g.IsNull() && (g->IsKind(STANDARD_TYPE(Geom_BSplineSurface)) || g->IsKind(STANDARD_TYPE(Geom_Plane)));
  }
  TopoDS_Shape s = in;
  if (!alreadyNurbs) {
    BRepBuilderAPI_NurbsConvert nc(in, true);
    s = nc.Shape();
  }
  auto* b = ON_Brep::New();
  std::map<const void*, int> vIndex;  // TShape -> ON vertex index
  std::map<const void*, int> eIndex;  // TShape -> ON edge index

  auto vertexOf = [&](const TopoDS_Vertex& v) {
    const void* key = v.TShape().get();
    auto it = vIndex.find(key);
    if (it != vIndex.end()) return it->second;
    gp_Pnt p = BRep_Tool::Pnt(v);
    ON_BrepVertex& bv = b->NewVertex(ON_3dPoint(p.X(), p.Y(), p.Z()), BRep_Tool::Tolerance(v));
    return vIndex[key] = bv.m_vertex_index;
  };
  auto edgeOf = [&](const TopoDS_Edge& eIn) -> int {
    TopoDS_Edge e = TopoDS::Edge(eIn.Oriented(TopAbs_FORWARD));
    const void* key = e.TShape().get();
    auto it = eIndex.find(key);
    if (it != eIndex.end()) return it->second;
    auto bc = edgeCurve(e);
    if (bc.IsNull()) return -1;
    int c3 = b->AddEdgeCurve(toOn(bc));
    TopoDS_Vertex v0, v1;
    TopExp::Vertices(e, v0, v1);
    int i0 = vertexOf(v0), i1 = vertexOf(v1);
    ON_BrepEdge& be = b->NewEdge(b->m_V[i0], b->m_V[i1], c3, nullptr, BRep_Tool::Tolerance(e));
    return eIndex[key] = be.m_edge_index;
  };

  for (TopExp_Explorer fe(s, TopAbs_FACE); fe.More(); fe.Next()) {
    TopoDS_Face faceOrig = TopoDS::Face(fe.Current());
    TopoDS_Face face = TopoDS::Face(faceOrig.Oriented(TopAbs_FORWARD));
    TopLoc_Location loc;
    Handle(Geom_Surface) gs = BRep_Tool::Surface(face, loc);
    if (gs.IsNull()) continue;
    gs = Handle(Geom_Surface)::DownCast(gs->Transformed(loc.Transformation()));
    Handle(Geom_BSplineSurface) bs = Handle(Geom_BSplineSurface)::DownCast(gs);
    if (bs.IsNull()) {
      double u0, u1, v0, v1;
      BRepTools::UVBounds(face, u0, u1, v0, v1);
      bs = GeomConvert::SurfaceToBSplineSurface(new Geom_RectangularTrimmedSurface(gs, u0, u1, v0, v1));
    }
    int si = b->AddSurface(toOn(bs));
    ON_BrepFace& bf = b->NewFace(si);
    const int fi = bf.m_face_index;
    b->m_F[fi].m_bRev = faceOrig.Orientation() == TopAbs_REVERSED;
    TopoDS_Wire outer = BRepTools::OuterWire(face);
    std::vector<TopoDS_Wire> wires;
    if (!outer.IsNull()) wires.push_back(outer);
    for (TopExp_Explorer we(face, TopAbs_WIRE); we.More(); we.Next())
      if (!we.Current().IsSame(outer)) wires.push_back(TopoDS::Wire(we.Current()));
    for (std::size_t wi = 0; wi < wires.size(); ++wi) {
      ON_BrepLoop& loop = b->NewLoop(wi == 0 ? ON_BrepLoop::outer : ON_BrepLoop::inner, b->m_F[fi]);
      const int li = loop.m_loop_index;
      for (BRepTools_WireExplorer wex(wires[wi], face); wex.More(); wex.Next()) {
        const TopoDS_Edge& e = wex.Current();
        double f, l;
        Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(e, face, f, l);
        if (pc.IsNull()) {
          problem = "an edge has no curve on its face";
          continue;
        }
        Handle(Geom2d_BSplineCurve) pbs = pcurveSpan(pc, f, l);
        if (!pbs.IsNull() && pbs->IsRational()) {
          // A trim curve with a zero weight cannot be saved: project the edge onto the surface instead.
          double lo = 1e300;
          for (int i = 1; i <= pbs->NbPoles(); ++i) lo = std::min(lo, pbs->Weight(i));
          if (lo <= 1e-9) {
            double cf, cl;
            Handle(Geom_Curve) c3 = BRep_Tool::Curve(e, cf, cl);
            Handle(Geom_Surface) sf = BRep_Tool::Surface(face);
            Handle(Geom2d_Curve) proj;
            if (!c3.IsNull()) {
              try {
                double tl = BRep_Tool::Tolerance(e);
                proj = GeomProjLib::Curve2d(c3, cf, cl, sf, tl);
              } catch (const Standard_Failure&) {
              }
            }
            pbs = proj.IsNull() ? nullptr : pcurveSpan(proj, proj->FirstParameter(), proj->LastParameter());
            if (!pbs.IsNull()) {
              // Keep the trim on the same side of a seam as the original.
              gp_Vec2d shift(pc->Value(f), pbs->StartPoint());
              if (shift.Magnitude() > 1e-6 && pc->Value(f).Distance(pbs->StartPoint().Translated(-shift)) < 1e-9)
                pbs->Translate(-shift);
            }
          }
        }
        if (pbs.IsNull()) {
          problem = "an edge's curve on its face could not be converted";
          continue;
        }
        bool rev = e.Orientation() == TopAbs_REVERSED;
        if (BRep_Tool::Degenerated(e)) {
          // A collapsed edge at a pole: a singular trim on a vertex.
          ON_NurbsCurve* c2 = toOn2d(pbs);
          if (rev) c2->Reverse();
          int c2i = b->AddTrimCurve(c2);
          TopoDS_Vertex v = TopExp::FirstVertex(e);
          ON_BrepTrim& t = b->NewSingularTrim(b->m_V[vertexOf(v)], b->m_L[li], ON_Surface::not_iso, c2i);
          t.m_tolerance[0] = t.m_tolerance[1] = 1e-7;
          continue;
        }
        int ei = edgeOf(e);
        if (ei < 0) continue;
        ON_NurbsCurve* c2 = toOn2d(pbs);
        if (rev) c2->Reverse();
        if (std::getenv("AKRITI_DEBUG_3DM")) {
          ON_3dPoint a = c2->PointAtStart(), z = c2->PointAtEnd();
          gp_Pnt2d pa = pc->Value(f), pz = pc->Value(l), pm = pc->Value(0.5 * (f + l));
          std::fprintf(stderr, "    mid (%g,%g) surface %s uper=%d\n", pm.X(), pm.Y(), BRep_Tool::Surface(face)->DynamicType()->Name(), int(BRep_Tool::Surface(face)->IsUPeriodic()));
          std::fprintf(stderr, "  face %d loop %d edge %d rev=%d seam=%d f=%g l=%g pc=%s per=%d [%g,%g] occt (%g,%g)->(%g,%g) on (%g,%g)->(%g,%g)\n", fi, li, ei,
                       int(rev), int(BRep_Tool::IsClosed(e, face)), f, l, pc->DynamicType()->Name(), int(pc->IsPeriodic()),
                       pc->FirstParameter(), pc->LastParameter(), pa.X(), pa.Y(), pz.X(), pz.Y(), a.x, a.y, z.x, z.y);
        }
        int c2i = b->AddTrimCurve(c2);
        ON_BrepTrim& t = b->NewTrim(b->m_E[ei], rev, b->m_L[li], c2i);
        t.m_tolerance[0] = t.m_tolerance[1] = 1e-7;
      }
    }
  }
  b->SetTrimIsoFlags();
  b->SetTrimTypeFlags();
  b->SetTolerancesBoxesAndFlags(true, true, true, true, true, true, true, true);
  for (int i = 0; i < b->m_E.Count(); ++i)
    if (!(b->m_E[i].m_tolerance >= 0.0)) b->m_E[i].m_tolerance = 1e-7;
  for (int i = 0; i < b->m_V.Count(); ++i)
    if (!(b->m_V[i].m_tolerance >= 0.0)) b->m_V[i].m_tolerance = 1e-7;
  if (b->m_F.Count() == 0) {
    delete b;
    return nullptr;
  }
  if (std::getenv("AKRITI_DEBUG_3DM")) {
    ON_wString w;
    ON_TextLog log(w);
    bool ok = b->IsValid(&log);
    std::fprintf(stderr, "brep faces=%d edges=%d trims=%d valid=%d solid=%d\n%s\n", b->m_F.Count(), b->m_E.Count(),
                 b->m_T.Count(), ok ? 1 : 0, b->IsSolid() ? 1 : 0, utf8(w).c_str());
  }
  return b;
}

}  // namespace

bool has3dmSupport() { return true; }

static ImportReport importModel(Document& doc, const ONX_Model& model);
static void fillModel(ONX_Model& model, const Document& doc, const ExportOptions& opt);

ImportReport import3dm(Document& doc, const std::string& path) {
  ONX_Model model;
  ON_wString errs;
  ON_TextLog log(errs);
  if (!model.Read(path.c_str(), &log)) throw std::runtime_error("could not read " + path + ": " + utf8(errs));
  return importModel(doc, model);
}

ImportReport import3dmBytes(Document& doc, const std::vector<std::uint8_t>& bytes) {
  ONX_Model model;
  ON_wString errs;
  ON_TextLog log(errs);
  ON_Read3dmBufferArchive archive(bytes.size(), bytes.data(), false, 0, 0);
  if (!model.Read(archive, &log)) throw std::runtime_error("could not read the geometry: " + utf8(errs));
  return importModel(doc, model);
}

static ImportReport importModel(Document& doc, const ONX_Model& model) {
  ImportReport rep;
  double scale = ON::UnitScale(model.m_settings.m_ModelUnitsAndTolerances.m_unit_system, ON::LengthUnitSystem::Millimeters);
  if (!(scale > 0)) scale = 1.0;
  double tol = model.m_settings.m_ModelUnitsAndTolerances.m_absolute_tolerance * scale;

  Transaction tx(doc, "Import 3dm");
  std::map<int, LayerId> layerMap;
  ONX_ModelComponentIterator lit(model, ON_ModelComponent::Type::Layer);
  for (const ON_ModelComponent* mc = lit.FirstComponent(); mc; mc = lit.NextComponent()) {
    const ON_Layer* l = ON_Layer::Cast(mc);
    if (!l) continue;
    ON_Color c = l->Color();
    std::string name = utf8(l->Name());
    // Rhino nests layers; keep the full path so names stay unique.
    ON_UUID parent = l->ParentLayerId();
    while (ON_UuidIsNotNil(parent)) {
      const ON_Layer* p = ON_Layer::Cast(model.ComponentFromId(ON_ModelComponent::Type::Layer, parent).ModelComponent());
      if (!p) break;
      name = utf8(p->Name()) + "::" + name;
      parent = p->ParentLayerId();
    }
    LayerId id = doc.addLayer(name, Color{(std::uint8_t)c.Red(), (std::uint8_t)c.Green(), (std::uint8_t)c.Blue(), 255});
    Layer lay = *doc.layer(id);
    lay.visible = l->IsVisible();
    lay.locked = l->IsLocked();
    doc.setLayer(lay);
    layerMap[l->Index()] = id;
    rep.layers++;
  }

  std::map<int, std::string> groupNames;
  {
    ONX_ModelComponentIterator git(model, ON_ModelComponent::Type::Group);
    for (const ON_ModelComponent* mc = git.FirstComponent(); mc; mc = git.NextComponent())
      if (const ON_Group* g = ON_Group::Cast(mc)) {
        std::string nm = utf8(g->Name());
        groupNames[g->Index()] = nm.empty() ? "Group" + std::to_string(g->Index() + 1) : nm;
      }
  }
  ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
  for (const ON_ModelComponent* mc = it.FirstComponent(); mc; mc = it.NextComponent()) {
    const ON_ModelGeometryComponent* mg = ON_ModelGeometryComponent::Cast(mc);
    if (!mg) continue;
    const ON_Geometry* g = mg->Geometry(nullptr);
    const ON_3dmObjectAttributes* a = mg->Attributes(nullptr);
    if (!g) continue;
    TopoDS_Shape shape;
    int problems = 0;
    try {
      if (auto* p = ON_Point::Cast(g)) {
        ON_3dPoint q = p->point * scale;
        shape = BRepBuilderAPI_MakeVertex(gp_Pnt(q.x, q.y, q.z)).Vertex();
      } else if (auto* c = ON_Curve::Cast(g)) {
        shape = curveToShape(c, scale);
      } else if (auto* br = ON_Brep::Cast(g)) {
        shape = brepToShape(*br, scale, tol, problems);
      } else if (auto* ex = ON_Extrusion::Cast(g)) {
        std::unique_ptr<ON_Brep> br2(ex->BrepForm());
        if (br2) shape = brepToShape(*br2, scale, tol, problems);
      } else if (auto* sf = ON_Surface::Cast(g)) {
        shape = surfaceToFace(sf, scale);
      }
    } catch (const std::exception& e) {
      rep.warnings.push_back(std::string("object skipped: ") + e.what());
      shape.Nullify();
    } catch (...) {
      shape.Nullify();
    }
    if (shape.IsNull()) {
      rep.skipped++;
      continue;
    }
    if (problems) rep.warnings.push_back(std::to_string(problems) + " trim problem(s) in one object; check it");
    Object o;
    o.shape = shape;
    o.names = nameFresh(shape, nextTag("3dm"));
    if (a) {
      o.name = utf8(a->m_name);
      auto lm = layerMap.find(a->m_layer_index);
      o.layer = lm != layerMap.end() ? lm->second : doc.state().currentLayer;
      if (a->ColorSource() == ON::color_from_object)
        o.color = Color{(std::uint8_t)a->m_color.Red(), (std::uint8_t)a->m_color.Green(), (std::uint8_t)a->m_color.Blue(), 255};
      ON_ClassArray<ON_UserString> us;
      a->GetUserStrings(us);
      for (int i = 0; i < us.Count(); ++i) o.userText[utf8(us[i].m_key)] = utf8(us[i].m_string_value);
      ON_SimpleArray<int> gl;
      a->GetGroupList(gl);
      for (int i = 0; i < gl.Count(); ++i)
        if (groupNames.count(gl[i])) o.groups.push_back(groupNames[gl[i]]);
      if (a->Mode() == ON::hidden_object) o.hidden = 1;
      else if (a->Mode() == ON::locked_object) o.locked = 1;
    }
    doc.add(std::move(o));
    rep.objects++;
  }
  if (rep.skipped) rep.warnings.push_back(std::to_string(rep.skipped) + " object(s) of types Akriti does not read yet (meshes, SubD, annotations) were skipped");
  return rep;
}

void export3dm(const Document& doc, const std::string& path, const ExportOptions& opt) {
  ONX_Model model;
  fillModel(model, doc, opt);
  ON_wString errs;
  ON_TextLog log(errs);
  if (!model.Write(path.c_str(), 0, &log)) throw std::runtime_error("could not write " + path + ": " + utf8(errs));
}

std::vector<std::uint8_t> export3dmBytes(const Document& doc, const ExportOptions& opt, int version) {
  ONX_Model model;
  fillModel(model, doc, opt);
  ON_wString errs;
  ON_TextLog log(errs);
  ON_Write3dmBufferArchive archive(0, 0, version ? version * 10 : 0, ON::Version());
  if (!model.Write(archive, version, &log)) throw std::runtime_error("could not pack the geometry: " + utf8(errs));
  auto* b = static_cast<const std::uint8_t*>(archive.Buffer());
  return {b, b + archive.SizeOfArchive()};
}

static void fillModel(ONX_Model& model, const Document& doc, const ExportOptions& opt) {
  model.m_settings.m_ModelUnitsAndTolerances.m_unit_system = ON_UnitSystem(ON::LengthUnitSystem::Millimeters);
  model.m_settings.m_ModelUnitsAndTolerances.m_absolute_tolerance = doc.state().absoluteTolerance;
  model.m_properties.m_Application.m_application_name = L"Akriti";
  model.m_properties.m_Application.m_application_details = L"Open-source CAD (OpenCASCADE + openNURBS)";

  std::map<LayerId, int> layerIndex;
  for (auto& l : doc.state().layers) {
    ON_Layer layer;
    layer.SetName(wide(l.name).Array());
    layer.SetColor(ON_Color(l.color.r, l.color.g, l.color.b));
    layer.SetVisible(l.visible);
    layer.SetLocked(l.locked);
    auto ref = model.AddModelComponent(layer, true);
    const ON_Layer* added = ON_Layer::Cast(ref.ModelComponent());
    if (added) layerIndex[l.id] = added->Index();
  }

  std::map<std::string, int> groupIndex;
  for (auto& [id, o] : doc.state().objects)
    for (auto& g : o->groups)
      if (!groupIndex.count(g)) {
        ON_Group grp;
        grp.SetName(wide(g).Array());
        auto ref = model.AddModelComponent(grp, true);
        if (const ON_Group* added = ON_Group::Cast(ref.ModelComponent())) groupIndex[g] = added->Index();
      }

  int written = 0;
  std::string problems;
  for (auto& o : exportObjects(doc, opt)) {
    ON_Object* geom = nullptr;
    switch (o->kind()) {
      case GeomKind::Point: {
        TopExp_Explorer e(o->shape, TopAbs_VERTEX);
        gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(e.Current()));
        geom = new ON_Point(ON_3dPoint(p.X(), p.Y(), p.Z()));
        break;
      }
      case GeomKind::Curve:
        try {
          geom = edgesToOnCurve(o->shape);
        } catch (const Standard_Failure&) {
          geom = nullptr;
        }
        break;
      case GeomKind::Surface:
      case GeomKind::PolySurface:
      case GeomKind::Solid: {
        std::string why;
        try {
          geom = shapeToBrep(o->shape, why);
        } catch (const Standard_Failure& e) {
          why = std::string("a surface could not be written: ") + e.GetMessageString();
          geom = nullptr;
        }
        if (!why.empty()) problems = why;
        if (std::getenv("AKRITI_DEBUG_3DM")) std::fprintf(stderr, "export #%d: %s%s\n", int(o->id), geom ? "ok" : "FAILED ", why.c_str());
        break;
      }
      default:
        break;
    }
    if (!geom) continue;
    auto* attr = new ON_3dmObjectAttributes();
    attr->m_layer_index = layerIndex.count(o->layer) ? layerIndex[o->layer] : 0;
    attr->m_name = wide(o->name);
    if (o->color) {
      attr->SetColorSource(ON::color_from_object);
      attr->m_color = ON_Color(o->color->r, o->color->g, o->color->b);
    }
    for (auto& [k, v] : o->userText) attr->SetUserString(wide(k).Array(), wide(v).Array());
    for (auto& g : o->groups)
      if (groupIndex.count(g)) attr->AddToGroup(groupIndex[g]);
    if (o->hidden) attr->SetMode(ON::hidden_object);
    else if (o->locked) attr->SetMode(ON::locked_object);
    if (o->bim) {
      attr->SetUserString(L"IfcClass", wide(o->bim->ifcClass).Array());
      if (!o->bim->level.empty()) attr->SetUserString(L"Level", wide(o->bim->level).Array());
      if (!o->bim->material.empty()) attr->SetUserString(L"Material", wide(o->bim->material).Array());
    }
    model.AddManagedModelGeometryComponent(geom, attr);
    ++written;
  }
}

}  // namespace ak::io

#else  // no openNURBS in this build

namespace ak::io {
bool has3dmSupport() { return false; }
ImportReport import3dm(Document&, const std::string&) {
  throw std::runtime_error("this build was made without .3dm support");
}
void export3dm(const Document&, const std::string&, const ExportOptions&) {
  throw std::runtime_error("this build was made without .3dm support");
}
ImportReport import3dmBytes(Document&, const std::vector<std::uint8_t>&) {
  throw std::runtime_error("this build was made without .3dm support");
}
std::vector<std::uint8_t> export3dmBytes(const Document&, const ExportOptions&, int) {
  throw std::runtime_error("this build was made without .3dm support");
}
}  // namespace ak::io

#endif
