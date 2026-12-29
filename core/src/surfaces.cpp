// Akriti core: surface modelling on OpenCASCADE.
#include <akriti/work.hpp>
#include <TColStd_Array2OfReal.hxx>
#include <akriti/geometry.hpp>
#include <akriti/nurbs.hpp>
#include <akriti/surfaces.hpp>
#include <akriti/mesh.hpp>

#include "nurbs_through.hpp"
#include "occt_util.hpp"

// Image reading for Heightfield; static, so it never clashes with the renderer's copy.
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <gp_Pln.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <BRepLib.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <gp.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Plane.hxx>
#include <functional>
#include <Geom2dAPI_Interpolate.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <GeomAdaptor_Curve.hxx>
#include <TColgp_HArray1OfPnt2d.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <Geom2d_Curve.hxx>
#include <ShapeFix_Face.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <TopoDS_Solid.hxx>
#include <BRepAlgo_NormalProjection.hxx>
#include <BRepOffsetAPI_MakePipe.hxx>
#include <BRepProj_Projection.hxx>
#include <BRepTools_ReShape.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <ShapeAnalysis.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepClass3d.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepFill.hxx>
#include <BRepLib_FindSurface.hxx>
#include <BRepOffsetAPI_MakeFilling.hxx>
#include <BRepOffsetAPI_MakeOffset.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepTools.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GCPnts_UniformAbscissa.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <GeomAPI_PointsToBSpline.hxx>
#include <GeomAPI_PointsToBSplineSurface.hxx>
#include <GeomConvert.hxx>
#include <GeomConvert_ApproxCurve.hxx>
#include <GeomFill_BSplineCurves.hxx>
#include <GeomLib.hxx>
#include <GeomPlate_BuildPlateSurface.hxx>
#include <GeomPlate_CurveConstraint.hxx>
#include <GeomPlate_MakeApprox.hxx>
#include <GeomPlate_PointConstraint.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <ShapeFix_Edge.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <TColStd_HArray1OfReal.hxx>
#include <Poly_Triangulation.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRepBuilderAPI_NurbsConvert.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Shell.hxx>
#include <gp_Lin.hxx>
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <TColgp_Array1OfPnt2d.hxx>
#include <Geom2dAPI_PointsToBSpline.hxx>
#include <Geom2d_TrimmedCurve.hxx>
#include <Geom2dConvert.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <Extrema_ExtPC.hxx>
#include <LocOpe_SplitShape.hxx>
#include <BRepFeat_SplitShape.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <Geom_BezierCurve.hxx>
#include <Geom_BezierSurface.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <Precision.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <TopTools_HSequenceOfShape.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <numeric>
#include <cstdlib>
#include <cstdio>
#include <array>
#include <set>
#include <map>
#include <memory>
#include <optional>
#include <cmath>

namespace ak::srf {

using namespace occ;

namespace {

constexpr double kPi = 3.14159265358979323846;

void require(bool ok, const char* msg) {
  if (!ok) throw GeometryError(msg);
}

TopoDS_Wire toWire(const TopoDS_Shape& s) {
  require(!s.IsNull(), "a curve is missing");
  if (s.ShapeType() == TopAbs_WIRE) return TopoDS::Wire(s);
  if (s.ShapeType() == TopAbs_EDGE) return BRepBuilderAPI_MakeWire(TopoDS::Edge(s)).Wire();
  TopTools_ListOfShape l;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) l.Append(e.Current());
  require(!l.IsEmpty(), "pick curves");
  BRepBuilderAPI_MakeWire mw;
  mw.Add(l);
  require(mw.IsDone(), "the curve pieces don't join into one curve");
  return mw.Wire();
}

bool isPoint(const TopoDS_Shape& s) {
  TopExp_Explorer e(s, TopAbs_EDGE);
  return !e.More() && TopExp_Explorer(s, TopAbs_VERTEX).More();
}

// Evenly spaced points along a curve (by length).
std::vector<Vec3> sample(const TopoDS_Shape& curve, int n) {
  BRepAdaptor_CompCurve c(toWire(curve));
  std::vector<Vec3> out;
  GCPnts_UniformAbscissa ua(c, n, Precision::Confusion());
  if (ua.IsDone() && ua.NbPoints() == n) {
    for (int i = 1; i <= n; ++i) out.push_back(toVec(c.Value(ua.Parameter(i))));
  } else {
    double a = c.FirstParameter(), b = c.LastParameter();
    for (int i = 0; i < n; ++i) out.push_back(toVec(c.Value(a + (b - a) * i / (n - 1))));
  }
  return out;
}

Vec3 tangentAt(const TopoDS_Shape& curve, double frac) {
  BRepAdaptor_CompCurve c(toWire(curve));
  double len = GCPnts_AbscissaPoint::Length(c);
  GCPnts_AbscissaPoint ap(c, len * std::clamp(frac, 0.0, 1.0), c.FirstParameter());
  double t = ap.IsDone() ? ap.Parameter() : c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * frac;
  gp_Pnt p;
  gp_Vec v;
  c.D1(t, p, v);
  return toVec(v).normalized();
}

// Length fraction (0..1) of the point of `curve` nearest p.
double fractionAt(const TopoDS_Shape& curve, const Vec3& p) {
  auto pts = sample(curve, 201);
  std::size_t best = 0;
  for (std::size_t i = 1; i < pts.size(); ++i)
    if ((pts[i] - p).length() < (pts[best] - p).length()) best = i;
  return double(best) / 200.0;
}

Handle(Geom_BSplineCurve) bspline(const TopoDS_Shape& curve) {
  TopoDS_Wire w = toWire(curve);
  int edges = 0;
  for (TopExp_Explorer e(w, TopAbs_EDGE); e.More(); e.Next()) ++edges;
  if (edges == 1) {
    TopExp_Explorer e(w, TopAbs_EDGE);
    TopoDS_Edge ed = TopoDS::Edge(e.Current());
    double a, b;
    Handle(Geom_Curve) gc = BRep_Tool::Curve(ed, a, b);
    if (!gc.IsNull()) {
      Handle(Geom_Curve) tc = new Geom_TrimmedCurve(gc, a, b);
      Handle(Geom_BSplineCurve) bs = GeomConvert::CurveToBSplineCurve(tc);
      if (ed.Orientation() == TopAbs_REVERSED) bs->Reverse();
      return bs;
    }
  }
  return nurbs::wholeCurve(w);  // exactly, corners and all
}

Handle(Geom_BSplineCurve) throughPoints(const std::vector<Vec3>& pts) {
  TColgp_Array1OfPnt a(1, int(pts.size()));
  for (std::size_t i = 0; i < pts.size(); ++i) a.SetValue(int(i) + 1, P(pts[i]));
  GeomAPI_PointsToBSpline fit(a, 3, 8, GeomAbs_C2, 1e-6);
  require(fit.IsDone(), "could not fit a curve through the section points");
  return fit.Curve();
}

double diag(const TopoDS_Shape& s) { return std::max(1.0, geom::boundingBox(s).diagonal()); }

TopoDS_Face firstFace(const TopoDS_Shape& s, const char* msg = "pick a surface") {
  TopExp_Explorer e(s, TopAbs_FACE);
  require(e.More(), msg);
  return TopoDS::Face(e.Current());
}

// Faces sewn into one face or shell. None is left out, also where they don't all meet.
TopoDS_Shape sewnFaces(const std::vector<TopoDS_Shape>& faces, double tol) {
  BRepBuilderAPI_Sewing sew(tol);
  for (auto& f : faces) sew.Add(f);
  sew.Perform();
  const TopoDS_Shape r = sew.SewedShape();
  if (!r.IsNull() && (r.ShapeType() == TopAbs_FACE || r.ShapeType() == TopAbs_SHELL)) return r;
  BRep_Builder b;
  TopoDS_Shell sh;
  b.MakeShell(sh);
  for (TopExp_Explorer e(r, TopAbs_FACE); e.More(); e.Next()) b.Add(sh, e.Current());
  sh.Closed(BRep_Tool::IsClosed(sh));
  return sh;
}

// A solid from the shells of one solid: the outer one first, its cavities facing the other way.
TopoDS_Shape solidOfShells(const std::vector<TopoDS_Shell>& shells) {
  auto outward = [](const TopoDS_Shell& sh) {
    BRepBuilderAPI_MakeSolid ms(sh);
    require(ms.IsDone(), "could not close the solid again");
    TopoDS_Solid so = ms.Solid();
    BRepLib::OrientClosedSolid(so);
    return so;
  };
  TopoDS_Solid solid = outward(shells.front());
  BRep_Builder b;
  for (std::size_t i = 1; i < shells.size(); ++i) {
    const TopoDS_Solid cavity = outward(shells[i]);  // kept while its parts are walked
    for (TopoDS_Iterator it(cavity); it.More(); it.Next()) b.Add(solid, it.Value().Reversed());
  }
  return solid;
}

// The same parts with each face remade: several bodies stay several, and a solid keeps its cavities.
struct Remake {
  double tol = 1e-4;
  std::function<TopoDS_Shape(const TopoDS_Face&)> face;
  std::function<TopoDS_Shape(const TopoDS_Shape&)> loose;     // curves and points that no face holds
  std::function<bool(const TopoDS_Shape&)> untouched;          // a part to hand back as it is
  bool mustClose = false;                                     // false: a solid is wrapped also where it stays open

  TopoDS_Shape operator()(const TopoDS_Shape& s) const {
    if (untouched && untouched(s)) return s;
    BRep_Builder b;
    switch (s.ShapeType()) {
      case TopAbs_COMPOUND:
      case TopAbs_COMPSOLID: {
        std::vector<TopoDS_Shape> parts;
        for (TopoDS_Iterator it(s); it.More(); it.Next()) parts.push_back((*this)(it.Value()));
        if (parts.size() == 1) return parts[0];
        TopoDS_Compound c;
        b.MakeCompound(c);
        for (auto& p : parts) b.Add(c, p);
        return c;
      }
      case TopAbs_SOLID: {
        const TopoDS_Shell outer = BRepClass3d::OuterShell(TopoDS::Solid(s));
        std::vector<TopoDS_Shell> shells;
        bool closed = true;
        for (TopoDS_Iterator it(s); it.More(); it.Next()) {
          if (it.Value().ShapeType() != TopAbs_SHELL) continue;
          const TopoDS_Shape made = (*this)(it.Value());
          TopoDS_Shell sh;
          if (made.ShapeType() == TopAbs_SHELL) {
            sh = TopoDS::Shell(made);
          } else {
            // A one-face solid (a sphere) sews back to a bare face: wrap it in a shell again.
            b.MakeShell(sh);
            for (TopExp_Explorer e(made, TopAbs_FACE); e.More(); e.Next()) b.Add(sh, e.Current());
          }
          sh.Closed(BRep_Tool::IsClosed(sh));
          closed = closed && sh.Closed();
          if (!outer.IsNull() && it.Value().IsSame(outer)) shells.insert(shells.begin(), sh);
          else shells.push_back(sh);
        }
        require(!shells.empty(), "nothing is left of the solid");
        if (closed || !mustClose) return solidOfShells(shells);
        if (shells.size() == 1) return shells[0];
        TopoDS_Compound c;
        b.MakeCompound(c);
        for (auto& sh : shells) b.Add(c, sh);
        return c;
      }
      case TopAbs_SHELL: {
        std::vector<TopoDS_Shape> faces;
        for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
          const TopoDS_Shape made = face(TopoDS::Face(e.Current()));
          for (TopExp_Explorer f(made, TopAbs_FACE); f.More(); f.Next()) faces.push_back(f.Current());
        }
        return sewnFaces(faces, tol);
      }
      case TopAbs_FACE: return face(TopoDS::Face(s));
      default: return loose ? loose(s) : s;
    }
  }
};

// The owner with some of its faces exchanged. Every other face and body stays, and a shell with an
// exchanged face is sewn again, so it stays joined wherever the new faces still meet the old ones.
TopoDS_Shape withFaces(const TopoDS_Shape& owner, const std::vector<std::pair<TopoDS_Face, TopoDS_Shape>>& swaps) {
  TopTools_IndexedMapOfShape all;
  TopExp::MapShapes(owner, TopAbs_FACE, all);
  if (all.Extent() == 1 && swaps.size() == 1) return swaps[0].second;
  auto swapped = [&](const TopoDS_Face& f) -> TopoDS_Shape {
    for (auto& [was, now] : swaps)
      if (was.IsSame(f)) return now;
    return f;
  };
  Remake r;
  r.tol = std::max(1e-4, diag(owner) * 1e-6);
  r.mustClose = true;
  r.face = swapped;
  r.untouched = [&](const TopoDS_Shape& s) {
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next())
      for (auto& [was, now] : swaps)
        if (was.IsSame(e.Current())) return false;
    return true;
  };
  return r(owner);
}

TopoDS_Face nearestFace(const TopoDS_Shape& s, const Vec3& p) {
  TopoDS_Face best;
  double bd = 1e300;
  TopoDS_Shape v = BRepBuilderAPI_MakeVertex(P(p)).Vertex();
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
    BRepExtrema_DistShapeShape d(e.Current(), v);
    if (d.IsDone() && d.Value() < bd) bd = d.Value(), best = TopoDS::Face(e.Current());
  }
  require(!best.IsNull(), "pick a surface");
  return best;
}

std::vector<TopoDS_Shape> topChildren(const TopoDS_Shape& s) {
  std::vector<TopoDS_Shape> out;
  if (s.ShapeType() != TopAbs_COMPOUND) return {s};
  for (TopoDS_Iterator it(s); it.More(); it.Next()) {
    auto sub = topChildren(it.Value());
    out.insert(out.end(), sub.begin(), sub.end());
  }
  return out;
}

double distTo(const TopoDS_Shape& s, const Vec3& p) {
  BRepExtrema_DistShapeShape d(s, BRepBuilderAPI_MakeVertex(P(p)).Vertex());
  return d.IsDone() ? d.Value() : 1e300;
}

}  // namespace

// ---------------------------------------------------------------- sweeps and fills
TopoDS_Shape sweep2(const TopoDS_Shape& rail1, const TopoDS_Shape& rail2, const std::vector<TopoDS_Shape>& sections, bool maintainHeight) {
  return nurbs::sweepTwoRails(rail1, rail2, sections, maintainHeight, 1e-3);
}

TopoDS_Shape edgeSrf(const std::vector<TopoDS_Shape>& curves) {
  require(curves.size() >= 2 && curves.size() <= 4, "EdgeSrf takes 2, 3 or 4 curves");
  std::vector<Handle(Geom_BSplineCurve)> c;
  for (auto& s : curves) {
    c.push_back(bspline(s));
    if (c.back()->Degree() < 3) c.back()->IncreaseDegree(3);  // Coons filling wants matching degrees
  }
  double tol = 1e-3 * std::max(1.0, diag(curves[0]));
  if (c.size() == 2) {
    gp_Pnt a0 = c[0]->StartPoint(), a1 = c[0]->EndPoint(), b0 = c[1]->StartPoint(), b1 = c[1]->EndPoint();
    if (a0.Distance(b0) + a1.Distance(b1) > a0.Distance(b1) + a1.Distance(b0)) c[1]->Reverse();
    TopoDS_Edge e1 = BRepBuilderAPI_MakeEdge(c[0]).Edge(), e2 = BRepBuilderAPI_MakeEdge(c[1]).Edge();
    return BRepFill::Face(e1, e2);
  }
  // Chain into a loop: each curve starts where the previous one ends.
  std::vector<Handle(Geom_BSplineCurve)> loop{c[0]};
  std::vector<bool> used(c.size(), false);
  used[0] = true;
  for (std::size_t n = 1; n < c.size(); ++n) {
    gp_Pnt end = loop.back()->EndPoint();
    bool found = false;
    for (std::size_t i = 0; i < c.size() && !found; ++i) {
      if (used[i]) continue;
      if (c[i]->StartPoint().Distance(end) < tol) found = true;
      else if (c[i]->EndPoint().Distance(end) < tol) c[i]->Reverse(), found = true;
      if (found) used[i] = true, loop.push_back(c[i]);
    }
    require(found, "the edge curves must meet end to end");
  }
  require(loop.back()->EndPoint().Distance(loop.front()->StartPoint()) < tol, "the edge curves must make a closed loop");
  GeomFill_BSplineCurves fill;
  if (loop.size() == 3) fill.Init(loop[0], loop[1], loop[2], GeomFill_CoonsStyle);
  else fill.Init(loop[0], loop[1], loop[2], loop[3], GeomFill_CoonsStyle);
  Handle(Geom_BSplineSurface) s = fill.Surface();
  require(!s.IsNull(), "could not build a surface from these edges");
  return BRepBuilderAPI_MakeFace(s, Precision::Confusion()).Face();
}

TopoDS_Shape networkSrf(const std::vector<TopoDS_Shape>& curves, std::string* note) {
  require(curves.size() >= 4, "NetworkSrf needs at least two curves in each direction");
  double tol = 1e-3 * diag(curves[0]);
  // Two families: curves of one family don't cross each other, so curves that meet are put on
  // opposite sides. Where two only touch end to end they may be a corner (opposite sides) or two
  // of one direction meeting at a pole, so true crossings are settled first. Where three or more
  // ends come together it is a pole, which says nothing.
  const int n = int(curves.size());
  std::vector<std::pair<Vec3, Vec3>> ends;
  for (auto& c : curves) {
    const auto p = sample(c, 2);
    ends.push_back({p.front(), p.back()});
  }
  auto atEnd = [&](int i, const Vec3& x) {
    return (ends[std::size_t(i)].first - x).length() < 2 * tol || (ends[std::size_t(i)].second - x).length() < 2 * tol;
  };
  std::vector<std::pair<int, int>> crossing, touching;
  for (int i = 0; i < n; ++i)
    for (int j = i + 1; j < n; ++j) {
      BRepExtrema_DistShapeShape d(curves[std::size_t(i)], curves[std::size_t(j)]);
      if (!d.IsDone() || d.Value() >= tol) continue;
      bool inside = false, corner = false;
      for (int k = 1; k <= d.NbSolution(); ++k) {
        const Vec3 x = toVec(d.PointOnShape1(k));
        if (!atEnd(i, x) || !atEnd(j, x)) {
          inside = true;
          continue;
        }
        int here = 0;
        for (int m = 0; m < n; ++m) here += atEnd(m, x);
        corner = corner || here == 2;
      }
      if (inside) crossing.push_back({i, j});
      else if (corner) touching.push_back({i, j});
    }
  std::vector<int> up(static_cast<std::size_t>(n)), side(std::size_t(n), 0);
  std::iota(up.begin(), up.end(), 0);
  auto root = [&](int i) {
    int s = 0;
    while (up[std::size_t(i)] != i) s ^= side[std::size_t(i)], i = up[std::size_t(i)];
    return std::pair<int, int>{i, s};
  };
  for (const auto* list : {&crossing, &touching})
    for (auto [i, j] : *list) {
      const auto [ri, si] = root(i);
      const auto [rj, sj] = root(j);
      if (ri != rj) up[std::size_t(rj)] = ri, side[std::size_t(rj)] = si ^ sj ^ 1;
    }
  std::vector<int> famA, famB;
  const auto first = root(0);
  for (int i = 0; i < n; ++i) {
    const auto r = root(i);
    (r.first == first.first && r.second != first.second ? famB : famA).push_back(i);
  }
  require(famA.size() >= 2 && famB.size() >= 2, "NetworkSrf needs at least two curves in each direction that cross");
  // Order each family along a curve of the other family.
  auto order = [&](std::vector<int>& fam, const TopoDS_Shape& across) {
    auto pts = sample(across, 2);
    std::sort(fam.begin(), fam.end(), [&](int a, int b) { return distTo(curves[a], pts[0]) < distTo(curves[b], pts[0]); });
  };
  order(famA, curves[famB[0]]);
  order(famB, curves[famA[0]]);
  {
    std::vector<TopoDS_Shape> a, b;
    for (int i : famA) a.push_back(curves[std::size_t(i)]);
    for (int i : famB) b.push_back(curves[std::size_t(i)]);
    try {
      return nurbs::networkSurface(a, b, 1e-3);
    } catch (const GeometryError&) {  // not a full grid, as when three sides meet: fit a surface instead
      for (auto& c : curves)
        if (const auto p = sample(c, 2); (p[0] - p[1]).length() < 1e-7) throw;  // a fitted one has no way round
    }
  }
  BRepOffsetAPI_MakeFilling fill(3, 15, 2, Standard_False, 1e-5, 1e-4, 0.01, 0.1, 8, 9);
  std::vector<int> bound{famA.front(), famB.front(), famA.back(), famB.back()};
  for (int i : bound)
    for (TopExp_Explorer e(curves[i], TopAbs_EDGE); e.More(); e.Next()) fill.Add(TopoDS::Edge(e.Current()), GeomAbs_C0, Standard_True);
  for (int i = 0; i < int(curves.size()); ++i) {
    if (std::find(bound.begin(), bound.end(), i) != bound.end()) continue;
    for (TopExp_Explorer e(curves[i], TopAbs_EDGE); e.More(); e.Next())
      fill.Add(TopoDS::Edge(e.Current()), GeomAbs_C0, Standard_False);
  }
  fill.Build();
  require(fill.IsDone(), "could not fit a surface through the network; check that the outer curves meet at the corners");
  if (note) *note = "The curves do not make a full grid, so a surface was fitted to them: check how closely it follows.";
  return fill.Shape();
}

TopoDS_Shape patch(const std::vector<TopoDS_Shape>& input, int spans, bool trim, std::string* note,
                   const std::vector<std::pair<TopoDS_Shape, TopoDS_Shape>>& tangentTo, const TopoDS_Shape& start, int samples) {
  require(!input.empty(), "pick curves or points to fit");
  samples = std::clamp(samples, 3, 200);
  for (std::size_t i = 0; i < input.size(); ++i)
    if (mesh::isMesh(input[i])) {   // a mesh is fitted through its points, a few hundred of them at most
      std::vector<TopoDS_Shape> with(input.begin(), input.end());
      const auto m = mesh::of(input[i]);
      BRep_Builder b;
      TopoDS_Compound points;
      b.MakeCompound(points);
      const std::size_t step = std::max<std::size_t>(1, m->v.size() / 300);
      for (std::size_t k = 0; k < m->v.size(); k += step) b.Add(points, BRepBuilderAPI_MakeVertex(P(m->v[k])).Vertex());
      with[i] = points;
      return patch(with, spans, trim, note, tangentTo, start, samples);
    }
  // Trim=Yes with one closed boundary: fill inside it, so the patch ends at it. The boundary may
  // be one closed curve or several that meet end to end (four lines round a square).
  if (trim) {
    int closedIndex = -1, closedCount = 0;
    for (int i = 0; i < int(input.size()); ++i)
      if (!isPoint(input[i]) && BRep_Tool::IsClosed(toWire(input[i]))) closedIndex = i, ++closedCount;
    if (closedCount == 0) {
      Handle(TopTools_HSequenceOfShape) edges = new TopTools_HSequenceOfShape, wires;
      for (auto& s : input)
        for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) edges->Append(e.Current());
      if (edges->Length() > 1) {
        ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1e-4, Standard_False, wires);
        if (wires->Length() == 1 && BRep_Tool::IsClosed(TopoDS::Wire(wires->Value(1)))) {
          std::vector<TopoDS_Shape> one{wires->Value(1)};
          for (auto& s : input)
            if (isPoint(s)) one.push_back(s);
          return patch(one, spans, trim, note, tangentTo, start, samples);
        }
      }
    }
    if (closedCount == 1) {
      BRepOffsetAPI_MakeFilling fill(3, std::max(samples, 3), 2, Standard_False, 1e-5, 1e-4, 0.01, 0.1, 8, std::clamp(spans, 1, 30));
      if (!start.IsNull()) fill.LoadInitSurface(firstFace(start));
      for (TopExp_Explorer e(input[closedIndex], TopAbs_EDGE); e.More(); e.Next()) {
        const TopoDS_Edge edge = TopoDS::Edge(e.Current());
        const TopoDS_Shape* face = nullptr;
        for (const auto& [own, f] : tangentTo)
          if (own.IsSame(edge)) face = &f;
        if (face) fill.Add(edge, TopoDS::Face(*face), GeomAbs_G1, Standard_True);
        else fill.Add(edge, GeomAbs_C0, Standard_True);
      }
      for (int i = 0; i < int(input.size()); ++i) {
        if (i == closedIndex) continue;
        if (isPoint(input[i])) {
          for (TopExp_Explorer v(input[i], TopAbs_VERTEX); v.More(); v.Next())
            fill.Add(BRep_Tool::Pnt(TopoDS::Vertex(v.Current())));
        } else {
          for (TopExp_Explorer e(input[i], TopAbs_EDGE); e.More(); e.Next())
            fill.Add(TopoDS::Edge(e.Current()), GeomAbs_C0, Standard_False);
        }
      }
      fill.Build();
      if (fill.IsDone()) return fill.Shape();
      if (note) *note = tangentTo.empty() ? "The patch could not be filled to its boundary, so it is not trimmed to it"
                                          : "The patch could not be filled tangent to those faces, so it is fitted to the curves only";
    }
    if (closedCount > 1 && note) *note = "Only one closed boundary can trim a patch: this one is not trimmed";
  }
  GeomPlate_BuildPlateSurface plate(3, std::max(samples + 3, 6), 2);
  if (!start.IsNull()) plate.LoadInitSurface(BRep_Tool::Surface(firstFace(start)));
  int constraints = 0;
  bool closedCurve = false;
  for (auto& s : input) {
    if (isPoint(s)) {
      for (TopExp_Explorer v(s, TopAbs_VERTEX); v.More(); v.Next()) {
        plate.Add(new GeomPlate_PointConstraint(BRep_Tool::Pnt(TopoDS::Vertex(v.Current())), 0));
        ++constraints;
      }
      continue;
    }
    for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
      Handle(BRepAdaptor_Curve) ad = new BRepAdaptor_Curve(TopoDS::Edge(e.Current()));
      plate.Add(new GeomPlate_CurveConstraint(ad, 0, samples, 1e-4));
      ++constraints;
    }
    if (BRep_Tool::IsClosed(toWire(s))) closedCurve = true;
  }
  require(constraints >= 2 || (closedCurve && constraints >= 1), "Patch needs at least two curves or three points");
  plate.Perform();
  require(plate.IsDone(), "could not fit a patch");
  GeomPlate_MakeApprox ap(plate.Surface(), 1e-3, std::max(1, spans), 8, 1e-2, 0);
  Handle(Geom_BSplineSurface) s = ap.Surface();
  require(!s.IsNull(), "could not fit a patch");
  return BRepBuilderAPI_MakeFace(s, Precision::Confusion()).Face();
}

TopoDS_Shape srfPt(const std::vector<Vec3>& c) {
  require(c.size() == 3 || c.size() == 4, "SrfPt takes 3 or 4 corner points");
  TColgp_Array2OfPnt poles(1, 2, 1, 2);
  poles.SetValue(1, 1, P(c[0]));
  poles.SetValue(2, 1, P(c[1]));
  poles.SetValue(2, 2, P(c[2]));
  poles.SetValue(1, 2, P(c.size() == 4 ? c[3] : c[2]));
  Handle(Geom_BezierSurface) s = new Geom_BezierSurface(poles);
  return BRepBuilderAPI_MakeFace(s, Precision::Confusion()).Face();
}

TopoDS_Shape extrudeSrf(const TopoDS_Shape& surface, const Vec3& dir) {
  require(TopExp_Explorer(surface, TopAbs_FACE).More(), "pick surfaces to extrude");
  require(dir.length() > 1e-9, "the extrusion needs a distance");
  BRepPrimAPI_MakePrism pr(surface, V(dir));
  require(pr.IsDone(), "could not extrude the surface");
  return pr.Shape();
}

namespace {
// The plane a shape's edges lie in; nothing when they are crooked, or all on one straight line.
struct Flat {
  Vec3 at, normal;
};
std::optional<Flat> flatOf(const TopoDS_Shape& s) {
  std::vector<Vec3> pts;
  for (TopExp_Explorer x(s, TopAbs_EDGE); x.More(); x.Next()) {
    const TopoDS_Edge e = TopoDS::Edge(x.Current());
    if (BRep_Tool::Degenerated(e)) continue;
    const BRepAdaptor_Curve c(e);
    const double a = c.FirstParameter(), b = c.LastParameter();
    int n = 24;
    if (c.GetType() == GeomAbs_Line) n = 1;
    else if (c.GetType() == GeomAbs_BSplineCurve) n = std::clamp(int(4 * c.NbKnots()), 24, 400);
    for (int i = 0; i <= n; ++i) pts.push_back(toVec(c.Value(a + (b - a) * i / n)));
  }
  if (pts.size() < 3) return std::nullopt;
  const Vec3 at = pts[0];
  Vec3 along, across;
  for (auto& p : pts)
    if ((p - at).length() > along.length()) along = p - at;
  const double size = along.length();
  if (size < 1e-9) return std::nullopt;
  const Vec3 x = along.normalized();
  for (auto& p : pts)
    if (const Vec3 d = (p - at) - x * (p - at).dot(x); d.length() > across.length()) across = d;
  if (across.length() < std::max(1e-9, 1e-6 * size)) return std::nullopt;
  const Vec3 n = x.cross(across).normalized();
  const double tol = std::clamp(1e-5 * size, 1e-6, 1e-4);
  for (auto& p : pts)
    if (std::abs((p - at).dot(n)) > tol) return std::nullopt;
  return Flat{at, n};
}
// The same for faces: the surfaces themselves must lie in the plane, not only their edges.
std::optional<Flat> flatFaces(const TopoDS_Shape& s) {
  const auto flat = flatOf(s);
  if (!flat) return flat;
  for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next()) {
    const TopoDS_Face f = TopoDS::Face(x.Current());
    Handle(Geom_Surface) g = BRep_Tool::Surface(f);
    double u0, u1, v0, v1;
    BRepTools::UVBounds(f, u0, u1, v0, v1);
    for (int i = 0; i <= 8; ++i)
      for (int j = 0; j <= 8; ++j) {
        const Vec3 p = toVec(g->Value(u0 + (u1 - u0) * i / 8, v0 + (v1 - v0) * j / 8));
        if (std::abs((p - flat->at).dot(flat->normal)) > 1e-3) return std::nullopt;
      }
  }
  return flat;
}

// The ruled walls from a curve to a point; closed off as a solid when asked.
TopoDS_Shape toApex(const TopoDS_Wire& w, const Vec3& apex, bool solid) {
  BRepOffsetAPI_ThruSections ts(solid ? Standard_True : Standard_False, Standard_True, 1e-6);
  ts.AddWire(w);
  ts.AddVertex(BRepBuilderAPI_MakeVertex(P(apex)).Vertex());
  ts.Build();
  require(ts.IsDone(), "could not extrude to the point");
  return ts.Shape();
}

// One closed flat outline pushed along the unit vector n. A positive angle draws the walls in, whichever
// way the distance goes.
TopoDS_Shape taperedLoop(const TopoDS_Wire& loop, const Vec3& n, double distance, double angleDeg) {
  const TopoDS_Wire w = TopoDS::Wire(loop.Oriented(TopAbs_FORWARD));
  BRepBuilderAPI_MakeFace mf(w, Standard_True);
  require(mf.IsDone(), "a tapered extrusion needs a closed flat curve");
  const TopoDS_Face base = mf.Face();
  if (std::abs(angleDeg) < 1e-9) return BRepPrimAPI_MakePrism(base, V(n * distance)).Shape();
  BRepOffsetAPI_MakeOffset off(base, GeomAbs_Intersection);
  off.Perform(-std::abs(distance) * std::tan(angleDeg * kPi / 180.0));
  require(off.IsDone(), "the draft angle is too steep for this curve");
  TopoDS_Shape top = off.Shape();
  require(!top.IsNull(), "the draft angle is too steep for this curve");
  gp_Trsf t;
  t.SetTranslation(V(n * distance));
  top = BRepBuilderAPI_Transform(top, t, true).Shape();
  TopExp_Explorer tw(top, TopAbs_WIRE);
  require(tw.More(), "the draft angle is too steep for this curve");
  const TopoDS_Wire end = TopoDS::Wire(tw.Current());
  tw.Next();
  require(!tw.More(), "at this draft angle and distance the outline falls apart into several; use less of either");
  BRepOffsetAPI_ThruSections ts(Standard_True, Standard_True, 1e-6);
  ts.AddWire(w);
  ts.AddWire(end);
  ts.CheckCompatibility(Standard_True);
  ts.Build();
  require(ts.IsDone(), "could not build the tapered extrusion");
  return ts.Shape();
}
}  // namespace

Vec3 extrudeDirection(const TopoDS_Shape& curve, const Vec3& cplaneNormal) {
  const Vec3 up = cplaneNormal.normalized();
  if (curve.IsNull() || TopExp_Explorer(curve, TopAbs_FACE).More()) return up;
  const auto flat = flatOf(curve);
  if (!flat) return up;
  const Vec3 n = flat->normal;
  const double same = n.dot(up);
  if (std::abs(same) > 1 - 1e-12) return up;  // no rounding noise in the everyday case
  if (std::abs(same) > 1e-6) return same > 0 ? n : n * -1.0;
  // Upright on the construction plane: the side that faces the viewer in a Front, Right or Top view.
  return n.dot(Vec3{1.0, -1.1, 1.2}) >= 0 ? n : n * -1.0;
}

TopoDS_Shape extrudeCrvToPoint(const TopoDS_Shape& curve, const Vec3& apex, bool cap) {
  const TopoDS_Wire w = toWire(curve);
  const bool solid = cap && BRep_Tool::IsClosed(w);
  if (solid)
    if (const auto flat = flatOf(w))  // see extrudeSrfToPoint: a solid with no volume must not be started
      require(std::abs((apex - flat->at).dot(flat->normal)) > 1e-6, "pick a point away from the plane of the curve: this one lies in it");
  return toApex(w, apex, solid);
}

TopoDS_Shape extrudeCrvTapered(const TopoDS_Shape& curve, const Vec3& normal, double distance, double angleDeg) {
  const TopoDS_Wire w = toWire(curve);
  require(w.Closed() || BRep_Tool::IsClosed(w), "a tapered extrusion needs a closed flat curve");
  require(std::abs(angleDeg) < 89, "the draft angle must be less than 89 degrees");
  require(std::abs(distance) > 1e-9, "the extrusion needs a distance");
  return taperedLoop(w, extrudeDirection(w, normal), distance, angleDeg);
}

TopoDS_Shape extrudeOpenTapered(const TopoDS_Shape& curve, const Plane& cplane, double distance, double angleDeg) {
  const TopoDS_Wire w = toWire(curve);
  require(std::abs(angleDeg) < 89, "the draft angle must be less than 89 degrees");
  require(std::abs(distance) > 1e-9, "the extrusion needs a distance");
  const Vec3 n = extrudeDirection(w, cplane.normal());
  if (std::abs(angleDeg) < 1e-9) return BRepPrimAPI_MakePrism(w, V(n * distance)).Shape();
  const auto off = geom::offsetCurves(w, std::abs(distance) * std::tan(angleDeg * kPi / 180.0), cplane, {});
  require(off.size() == 1, "at this draft angle and distance the curve falls apart; use less of either");
  gp_Trsf up;
  up.SetTranslation(V(n * distance));
  BRepOffsetAPI_ThruSections walls(Standard_False, Standard_True, 1e-6);
  walls.AddWire(w);
  walls.AddWire(toWire(BRepBuilderAPI_Transform(off.front().shape, up, true).Shape()));
  walls.Build();
  require(walls.IsDone(), "could not build the tapered extrusion");
  return walls.Shape();
}

TopoDS_Shape railRevolve(const TopoDS_Shape& profile, const TopoDS_Shape& rail, const Vec3& a0, const Vec3& a1) {
  const Vec3 ax = (a1 - a0).normalized();
  require(ax.length() > 0.5, "the axis needs two different points");
  auto radial = [&](const Vec3& p) {
    const Vec3 d = p - a0;
    return d - ax * d.dot(ax);
  };
  // The profile hangs on the rail where the two come nearest each other.
  Vec3 anchor, start;
  bool found = false;
  {
    BRepExtrema_DistShapeShape meet(profile, rail);
    require(meet.IsDone(), "could not find where the profile meets the rail");
    for (int i = 1; i <= meet.NbSolution() && !found; ++i) {
      anchor = toVec(meet.PointOnShape1(i)), start = toVec(meet.PointOnShape2(i));
      found = radial(anchor).length() > 1e-9;
    }
  }
  require(found, "the profile's rail end must be off the axis");
  // Seen along the axis, turning and scaling is a product of complex numbers: profile / anchor * rail. The
  // product of two splines is a surface whose control points are the products of theirs, so the result is
  // exact: corners of either curve stay corners, and heights along the axis simply add up.
  const Vec3 r0 = radial(anchor), e1 = r0.normalized(), e2 = ax.cross(e1);
  const double size = r0.length(), level = (start - a0).dot(ax);
  const nurbs::Spline round = nurbs::fromCurve(nurbs::wholeCurve(rail)), along = nurbs::fromCurve(nurbs::wholeCurve(profile));
  nurbs::Net net;
  net.u.deg = round.deg, net.u.t = round.t;
  net.degV = along.deg, net.tv = along.t;
  for (auto& r : round.cp) {
    const Vec3 q = Vec3{r[0] / r[3], r[1] / r[3], r[2] / r[3]} - a0;
    const double wx = q.dot(e1), wy = q.dot(e2), rise = q.dot(ax) - level;
    nurbs::Num row;
    for (auto& c : along.cp) {
      const Vec3 p = Vec3{c[0] / c[3], c[1] / c[3], c[2] / c[3]} - a0;
      const double px = p.dot(e1) / size, py = p.dot(e2) / size, w = r[3] * c[3];
      const Vec3 at = a0 + e1 * (px * wx - py * wy) + e2 * (px * wy + py * wx) + ax * (p.dot(ax) + rise);
      row.insert(row.end(), {at.x * w, at.y * w, at.z * w, w});
    }
    net.u.cp.push_back(std::move(row));
  }
  return nurbs::creasedSurface(net, 1e-4);
}

// ---------------------------------------------------------------- edits
namespace {
using nurbs::Num;

// A x = B for a symmetric positive A (its lower half is used and spoilt); the answer replaces B.
void solvePositive(std::vector<Num>& A, std::vector<Num>& B) {
  const std::size_t n = A.size();
  for (std::size_t i = 0; i < n; ++i)
    for (std::size_t j = 0; j <= i; ++j) {
      double x = A[i][j];
      for (std::size_t k = 0; k < j; ++k) x -= A[i][k] * A[j][k];
      if (i == j) {
        require(x > 0, "the fit is not settled; use fewer control points");
        A[i][i] = std::sqrt(x);
      } else {
        A[i][j] = x / A[j][j];
      }
    }
  auto take = [](Num& to, double f, const Num& from) {
    for (std::size_t c = 0; c < to.size(); ++c) to[c] -= f * from[c];
  };
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t k = 0; k < i; ++k)
      if (A[i][k] != 0) take(B[i], A[i][k], B[k]);
    for (double& x : B[i]) x /= A[i][i];
  }
  for (std::size_t i = n; i-- > 0;) {
    for (std::size_t k = i + 1; k < n; ++k)
      if (A[k][i] != 0) take(B[i], A[k][i], B[k]);
    for (double& x : B[i]) x /= A[i][i];
  }
}

// Where the i-th of m even places lies on 0..1. Going round, the last place is not 1: that is the first again.
double evenPlace(bool round, int i, int m) { return double(i) / (round ? m : m - 1); }

// The spline over 0..1 with n control points and even knots that comes nearest the rows of values at even
// places (least squares). An open one starts and ends exactly at the first and last row. A round one goes
// smoothly over the seam; its first `deg` control points come again at the end of the list.
nurbs::Spline evenFit(int deg, int n, bool round, const std::vector<Num>& rows) {
  const int m = int(rows.size());
  const std::size_t width = rows[0].size();
  nurbs::Spline s;
  s.deg = deg;
  if (round) {
    for (int i = 0; i <= n + 2 * deg; ++i) s.t.push_back(double(i - deg) / n);
    s.cp.assign(std::size_t(n + deg), Num(width, 0.0));
  } else {
    std::vector<double> in;
    for (int i = 1; i < n - deg; ++i) in.push_back(double(i) / (n - deg));
    s.t = nurbs::clampedKnots(deg, 0, 1, in);
    s.cp.assign(std::size_t(n), Num(width, 0.0));
    s.cp.front() = rows.front(), s.cp.back() = rows.back();
  }
  const int first = round ? 0 : 1, unknowns = round ? n : n - 2;
  if (unknowns > 0) {
    std::vector<Num> A(std::size_t(unknowns), Num(std::size_t(unknowns), 0.0));
    std::vector<Num> B(std::size_t(unknowns), Num(width, 0.0));
    for (int i = 0; i < m; ++i) {
      const double u = evenPlace(round, i, m);
      const int k = s.span(u);
      const Num N = s.basis(k, u);
      Num y = rows[std::size_t(i)];
      auto column = [&](int j) { return round ? (k - deg + j) % n : k - deg + j - first; };
      if (!round)
        for (int j = 0; j <= deg; ++j)
          if (const int at = k - deg + j; at == 0 || at == n - 1)
            for (std::size_t c = 0; c < width; ++c) y[c] -= N[std::size_t(j)] * s.cp[std::size_t(at)][c];
      for (int j = 0; j <= deg; ++j) {
        const int a = column(j);
        if (a < 0 || a >= unknowns) continue;
        for (std::size_t c = 0; c < width; ++c) B[std::size_t(a)][c] += N[std::size_t(j)] * y[c];
        for (int q = 0; q <= deg; ++q)
          if (const int b = column(q); b >= 0 && b < unknowns) A[std::size_t(a)][std::size_t(b)] += N[std::size_t(j)] * N[std::size_t(q)];
      }
    }
    solvePositive(A, B);
    for (int i = 0; i < unknowns; ++i) s.cp[std::size_t(i + first)] = B[std::size_t(i)];
  }
  if (round)
    for (int i = 0; i < deg; ++i) s.cp[std::size_t(n + i)] = s.cp[std::size_t(i)];
  return s;
}

int fitSamples(int n) { return n <= 200 ? std::max(101, 4 * n + 1) : 2 * n + 1; }

void evenKnots(int deg, int n, bool round, double a, double b, TColStd_Array1OfReal& k, TColStd_Array1OfInteger& m) {
  const int spans = round ? n : n - deg;
  k.Resize(1, spans + 1, false);
  m.Resize(1, spans + 1, false);
  for (int i = 0; i <= spans; ++i) {
    k.SetValue(i + 1, i == spans ? b : a + (b - a) * i / spans);
    m.SetValue(i + 1, !round && (i == 0 || i == spans) ? deg + 1 : 1);
  }
}

// Which of a round spline's control points OpenCASCADE wants first: measured on a small curve, not assumed.
int roundShift(int deg, int n) {
  nurbs::Spline s;
  s.deg = deg;
  for (int i = 0; i <= n + 2 * deg; ++i) s.t.push_back(double(i - deg) / n);
  auto pole = [n](int i) { return gp_Pnt(i % n, double(i % n) * (i % n) / n, 0); };
  for (int i = 0; i < n + deg; ++i) s.cp.push_back(Num{pole(i).X(), pole(i).Y()});
  TColStd_Array1OfReal k(1, 2);
  TColStd_Array1OfInteger m(1, 2);
  evenKnots(deg, n, true, 0, 1, k, m);
  for (int shift = 0; shift < n; ++shift) {
    TColgp_Array1OfPnt p(1, n);
    for (int i = 0; i < n; ++i) p.SetValue(i + 1, pole(i + shift));
    Handle(Geom_BSplineCurve) c = new Geom_BSplineCurve(p, k, m, deg, Standard_True);
    bool same = true;
    for (double u : {0.0, 0.37, 0.81}) {
      const Num want = s.eval(u);
      same = same && c->Value(u).Distance(gp_Pnt(want[0], want[1], 0)) < 1e-6 * n;
    }
    if (same) return shift;
  }
  throw GeometryError("could not close the shape smoothly");
}

TopoDS_Shape rebuildCurve(const TopoDS_Shape& s, int count, int degree) {
  auto pts = sample(s, fitSamples(count));
  const bool closed = (pts.front() - pts.back()).length() < 1e-6 * diag(s) && geom::length(s) > 1e-5;
  // A closed curve with a corner at its start keeps that corner.
  const bool round = closed && degree >= 2 && tangentAt(s, 0).dot(tangentAt(s, 1)) > std::cos(0.02);
  if (closed) {
    require(count >= 3, "a closed curve needs at least 3 points");
    pts.back() = pts.front();
  }
  if (round) pts.pop_back();
  std::vector<Num> rows;
  for (auto& p : pts) rows.push_back(Num{p.x, p.y, p.z});
  const nurbs::Spline f = evenFit(degree, count, round, rows);
  const int shift = round ? roundShift(degree, count) : 0;
  TColgp_Array1OfPnt poles(1, count);
  for (int i = 0; i < count; ++i) {
    const Num& p = f.cp[std::size_t((i + shift) % count)];
    poles.SetValue(i + 1, gp_Pnt(p[0], p[1], p[2]));
  }
  TColStd_Array1OfReal k(1, 2);
  TColStd_Array1OfInteger m(1, 2);
  evenKnots(degree, count, round, 0, 1, k, m);
  Handle(Geom_BSplineCurve) c = new Geom_BSplineCurve(poles, k, m, degree, round ? Standard_True : Standard_False);
  return nurbs::curveShape(c);
}

using Range = std::array<double, 4>;  // u0, u1, v0, v1

// Whether a surface runs all the way round from one end of a range to the other; with `smooth`, also
// whether it does so without a kink.
bool closedAcross(const Handle(Geom_Surface)& g, const Range& r, bool alongU, bool smooth) {
  double size = 0, gap = 0;
  auto at = [&](double t, double w, gp_Pnt& p, gp_Vec& d) {
    const double u = r[0] + (r[1] - r[0]) * (alongU ? t : w), v = r[2] + (r[3] - r[2]) * (alongU ? w : t);
    gp_Vec other;
    if (alongU) g->D1(u, v, p, d, other);
    else g->D1(u, v, p, other, d);
  };
  for (int i = 0; i <= 8; ++i) {
    gp_Pnt a, b, m, q;
    gp_Vec da, db, dm;
    at(0, i / 8.0, a, da), at(1, i / 8.0, b, db), at(0.5, i / 8.0, m, dm), at(0.27, i / 8.0, q, dm);
    size = std::max({size, a.Distance(m), a.Distance(q)});
    gap = std::max(gap, a.Distance(b));
    const double speed = std::max(da.Magnitude(), db.Magnitude());
    if (smooth && speed > 1e-9 && (da - db).Magnitude() > 0.02 * speed) return false;
  }
  return size > 1e-6 && gap <= 1e-6 * std::max(1.0, size);
}

// A face's surface with the range a new one has to cover, so that the face's trims still fit on it.
struct Ground {
  Handle(Geom_Surface) g;
  Range range{};
  std::array<bool, 2> round{};  // closed without a kink along u, along v
  double u(double t) const { return range[0] + (range[1] - range[0]) * t; }
  double v(double t) const { return range[2] + (range[3] - range[2]) * t; }
};
Ground groundOf(const TopoDS_Face& f, int degree) {
  Ground a;
  a.g = BRep_Tool::Surface(f);
  require(!a.g.IsNull(), "this face has no surface");
  BRepTools::UVBounds(f, a.range[0], a.range[1], a.range[2], a.range[3]);
  if (!Handle(Geom_BoundedSurface)::DownCast(a.g).IsNull()) {
    // A surface with ends of its own is done whole, also where it is trimmed away.
    Range all{};
    a.g->Bounds(all[0], all[1], all[2], all[3]);
    for (std::size_t d = 0; d < 4; d += 2) {
      if (d == 0 ? a.g->IsUPeriodic() : a.g->IsVPeriodic()) continue;
      if (Precision::IsInfinite(all[d]) || Precision::IsInfinite(all[d + 1])) continue;
      const double eps = 1e-6 * (all[d + 1] - all[d]);
      if (a.range[d] > all[d] - eps && a.range[d + 1] < all[d + 1] + eps) a.range[d] = all[d], a.range[d + 1] = all[d + 1];
    }
  }
  require(a.range[1] - a.range[0] > 1e-12 && a.range[3] - a.range[2] > 1e-12, "this surface has no extent");
  a.round[0] = degree >= 2 && closedAcross(a.g, a.range, true, true);
  a.round[1] = degree >= 2 && closedAcross(a.g, a.range, false, true);
  return a;
}

// Points of the surface at even places: a row for each place along u, with x y z for each place along v.
std::vector<Num> gridOf(const Ground& a, int mu, int mv) {
  std::vector<Num> rows;
  for (int i = 0; i < mu; ++i) {
    Num row;
    for (int j = 0; j < mv; ++j) {
      const gp_Pnt p = a.g->Value(a.u(evenPlace(a.round[0], i, mu)), a.v(evenPlace(a.round[1], j, mv)));
      row.insert(row.end(), {p.X(), p.Y(), p.Z()});
    }
    rows.push_back(std::move(row));
  }
  return rows;
}
std::vector<Num> transposed(const std::vector<Num>& rows) {
  std::vector<Num> r(rows[0].size() / 3, Num(3 * rows.size(), 0.0));
  for (std::size_t i = 0; i < rows.size(); ++i)
    for (std::size_t j = 0; j < r.size(); ++j)
      for (std::size_t c = 0; c < 3; ++c) r[j][3 * i + c] = rows[i][3 * j + c];
  return r;
}

// The surface with nu x nv control points nearest those points, over the same range as the old one.
Handle(Geom_BSplineSurface) evenSurface(const Ground& a, const std::vector<Num>& grid, int nu, int nv, int degree) {
  std::vector<Num> across = evenFit(degree, nu, a.round[0], grid).cp;
  across.resize(std::size_t(nu));  // without the repeats of a round one
  const std::vector<Num> net = evenFit(degree, nv, a.round[1], transposed(across)).cp;
  const int su = a.round[0] ? roundShift(degree, nu) : 0, sv = a.round[1] ? roundShift(degree, nv) : 0;
  TColgp_Array2OfPnt poles(1, nu, 1, nv);
  for (int i = 0; i < nu; ++i)
    for (int j = 0; j < nv; ++j) {
      const double* p = &net[std::size_t((j + sv) % nv)][std::size_t(3 * ((i + su) % nu))];
      poles.SetValue(i + 1, j + 1, gp_Pnt(p[0], p[1], p[2]));
    }
  TColStd_Array1OfReal ku(1, 2), kv(1, 2);
  TColStd_Array1OfInteger mu(1, 2), mv(1, 2);
  evenKnots(degree, nu, a.round[0], a.range[0], a.range[1], ku, mu);
  evenKnots(degree, nv, a.round[1], a.range[2], a.range[3], kv, mv);
  return new Geom_BSplineSurface(poles, ku, kv, mu, mv, degree, degree, a.round[0] ? Standard_True : Standard_False,
                                 a.round[1] ? Standard_True : Standard_False);
}

// The face with a new surface of the given range under it: its holes, cut edges and side stay.
TopoDS_Face onGround(const TopoDS_Face& f, const Ground& a, const Handle(Geom_BSplineSurface)& s) {
  int wires = 0;
  for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) ++wires;
  bool whole = wires <= 1;  // whether the border is just the four sides of the range
  const double eu = 1e-6 * (a.range[1] - a.range[0]), ev = 1e-6 * (a.range[3] - a.range[2]);
  for (TopExp_Explorer e(f, TopAbs_EDGE); e.More() && whole; e.Next()) {
    double p, q;
    Handle(Geom2d_Curve) c = BRep_Tool::CurveOnSurface(TopoDS::Edge(e.Current()), f, p, q);
    if (c.IsNull()) {
      whole = false;
      break;
    }
    std::array<bool, 4> on{true, true, true, true};
    for (int i = 0; i <= 6; ++i) {
      const gp_Pnt2d x = c->Value(p + (q - p) * i / 6);
      for (std::size_t k = 0; k < 4; ++k) on[k] = on[k] && std::abs((k < 2 ? x.X() : x.Y()) - a.range[k]) < (k < 2 ? eu : ev);
    }
    whole = on[0] || on[1] || on[2] || on[3];
  }
  if (!whole) return nurbs::withSurface(f, s, false);
  BRepBuilderAPI_MakeFace mk(s, Precision::Confusion());
  require(mk.IsDone(), "the surface came out degenerate");
  TopoDS_Face r = mk.Face();
  if (f.Orientation() == TopAbs_REVERSED) r.Reverse();
  return r;
}

TopoDS_Face onlyFace(const TopoDS_Shape& s) {
  TopExp_Explorer e(s, TopAbs_FACE);
  require(e.More(), "pick a surface");
  const TopoDS_Face f = TopoDS::Face(e.Current());
  e.Next();
  require(!e.More(), "this works on single surfaces; Explode the polysurface or ExtractSrf the face first");
  return f;
}
}  // namespace

TopoDS_Shape rebuild(const TopoDS_Shape& s, int count, int degree) {
  require(count >= 2 && degree >= 1 && degree <= 11, "use at least 2 points and a degree from 1 to 11");
  require(count > degree, "the point count must be more than the degree");
  require(count <= 1000, "use at most 1000 points");
  if (TopExp_Explorer(s, TopAbs_FACE).More()) return rebuildUV(s, count, count, degree);
  return rebuildCurve(s, count, degree);
}

std::vector<TopoDS_Shape> extractIsocurve(const TopoDS_Shape& s, const Vec3& at, const std::string& dir, bool all, bool ignoreTrims) {
  TopoDS_Face f = nearestFace(s, at);
  Handle(Geom_Surface) g = BRep_Tool::Surface(f);
  ShapeAnalysis_Surface sas(g);
  gp_Pnt2d uv = sas.ValueOfUV(P(at), 1e-6);
  double u0, u1, v0, v1;
  BRepTools::UVBounds(f, u0, u1, v0, v1);
  std::vector<TopoDS_Shape> out;
  auto add = [&](const Handle(Geom_Curve)& c, double a, double b) {
    if (c.IsNull() || b - a < 1e-12) return;
    TopoDS_Edge e = BRepBuilderAPI_MakeEdge(c, a, b).Edge();
    if (ignoreTrims) {
      out.push_back(e);
      return;
    }
    BRepAlgoAPI_Common cm(e, f);
    bool any = false;
    if (cm.IsDone())
      for (TopExp_Explorer x(cm.Shape(), TopAbs_EDGE); x.More(); x.Next()) out.push_back(x.Current()), any = true;
    if (!any) out.push_back(e);
  };
  // One through the point, or with `all` one at every knot inside (the middle one if there is none).
  auto places = [&](bool alongV) {
    std::vector<double> at;
    const double a = alongV ? v0 : u0, b = alongV ? v1 : u1;
    if (Handle(Geom_BSplineSurface) bs = Handle(Geom_BSplineSurface)::DownCast(g); !bs.IsNull())
      for (int i = 1; i <= (alongV ? bs->NbVKnots() : bs->NbUKnots()); ++i) {
        const double k = alongV ? bs->VKnot(i) : bs->UKnot(i);
        if (k > a + 1e-9 * (b - a) && k < b - 1e-9 * (b - a)) at.push_back(k);
      }
    if (at.empty()) at.push_back((a + b) / 2);
    return at;
  };
  if (dir == "U" || dir == "Both")  // runs in U at this V
    for (double v : all ? places(true) : std::vector<double>{uv.Y()}) add(g->VIso(v), u0, u1);
  if (dir == "V" || dir == "Both")
    for (double u : all ? places(false) : std::vector<double>{uv.X()}) add(g->UIso(u), v0, v1);
  require(!out.empty(), "no isocurve there");
  return out;
}

std::vector<TopoDS_Shape> dupEdges(const TopoDS_Shape& s) {
  std::vector<TopoDS_Shape> out;
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(s, TopAbs_EDGE, m);
  for (int i = 1; i <= m.Extent(); ++i)
    if (!BRep_Tool::Degenerated(TopoDS::Edge(m(i)))) out.push_back(BRepBuilderAPI_Copy(m(i)).Shape());
  require(!out.empty(), "no edges to copy");
  return out;
}

std::vector<TopoDS_Shape> dupBorder(const TopoDS_Shape& s) {
  // Naked edges: used by exactly one face (seams and degenerate edges excluded).
  TopTools_IndexedDataMapOfShapeListOfShape ef;
  TopExp::MapShapesAndAncestors(s, TopAbs_EDGE, TopAbs_FACE, ef);
  Handle(TopTools_HSequenceOfShape) naked = new TopTools_HSequenceOfShape;
  for (int i = 1; i <= ef.Extent(); ++i) {
    TopoDS_Edge e = TopoDS::Edge(ef.FindKey(i));
    if (BRep_Tool::Degenerated(e) || ef(i).Extent() != 1) continue;
    if (BRep_Tool::IsClosed(e, TopoDS::Face(ef(i).First()))) continue;  // seam of a closed surface
    naked->Append(BRepBuilderAPI_Copy(e).Shape());
  }
  require(naked->Length() > 0, "this object has no naked border (it is closed)");
  Handle(TopTools_HSequenceOfShape) wires;
  ShapeAnalysis_FreeBounds::ConnectEdgesToWires(naked, 1e-6, Standard_False, wires);
  std::vector<TopoDS_Shape> out;
  for (int i = 1; i <= wires->Length(); ++i) out.push_back(wires->Value(i));
  return out;
}

TopoDS_Shape untrim(const TopoDS_Shape& s) {
  TopoDS_Face f = firstFace(s);
  Handle(Geom_Surface) g = BRep_Tool::Surface(f);
  double u0, u1, v0, v1;
  g->Bounds(u0, u1, v0, v1);
  if (Precision::IsInfinite(u0) || Precision::IsInfinite(u1) || Precision::IsInfinite(v0) || Precision::IsInfinite(v1))
    BRepTools::UVBounds(f, u0, u1, v0, v1);  // planes and other unbounded surfaces: the trims' box
  TopoDS_Face out = BRepBuilderAPI_MakeFace(g, u0, u1, v0, v1, Precision::Confusion()).Face();
  if (f.Orientation() == TopAbs_REVERSED) out.Reverse();
  return out;
}

std::pair<TopoDS_Shape, TopoDS_Shape> untrimLoop(const TopoDS_Shape& s, const TopoDS_Shape& edge) {
  const TopoDS_Face f = firstFace(s);
  const TopoDS_Face ff = TopoDS::Face(f.Oriented(TopAbs_FORWARD));
  const TopoDS_Wire outer = BRepTools::OuterWire(ff);
  TopoDS_Wire picked;
  for (TopExp_Explorer w(ff, TopAbs_WIRE); w.More() && picked.IsNull(); w.Next())
    for (TopExp_Explorer e(w.Current(), TopAbs_EDGE); e.More(); e.Next())
      if (e.Current().IsSame(edge)) {
        picked = TopoDS::Wire(w.Current());
        break;
      }
  if (picked.IsNull()) return {s, TopoDS_Shape()};
  BRep_Builder b;
  TopoDS_Face out;
  if (picked.IsSame(outer)) out = TopoDS::Face(untrim(ff));   // the outside goes back to the whole surface; holes stay
  else out = TopoDS::Face(ff.EmptyCopied());
  for (TopExp_Explorer w(ff, TopAbs_WIRE); w.More(); w.Next())
    if (!w.Current().IsSame(picked) && !(picked.IsSame(outer) && w.Current().IsSame(outer))) b.Add(out, w.Current());
  out.Orientation(f.Orientation());
  return {out, picked};
}

TopoDS_Shape shrinkTrimmedSrf(const TopoDS_Shape& s) {
  TopoDS_Face f = firstFace(s);
  Handle(Geom_BSplineSurface) bs = Handle(Geom_BSplineSurface)::DownCast(BRep_Tool::Surface(f));
  if (bs.IsNull()) return s;  // planes, cylinders and other analytic surfaces already fit their trims
  double u0, u1, v0, v1;
  BRepTools::UVBounds(f, u0, u1, v0, v1);
  Handle(Geom_BSplineSurface) cut = Handle(Geom_BSplineSurface)::DownCast(bs->Copy());
  cut->Segment(u0, u1, v0, v1);
  TopoDS_Face nf = TopoDS::Face(BRepBuilderAPI_Copy(f).Shape());
  BRep_Builder b;
  TopLoc_Location loc;
  BRep_Tool::Surface(nf, loc);
  b.UpdateFace(nf, cut, loc, BRep_Tool::Tolerance(nf));
  return nf;
}

TopoDS_Shape flip(const TopoDS_Shape& s) { return s.Reversed(); }

// A face that is the whole rectangle of its (u, v) bounds: nothing has been trimmed out of it.
static bool fullRectangle(const TopoDS_Face& f) {
  int wires = 0;
  for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) ++wires;
  if (wires > 1 || BRep_Tool::Surface(f).IsNull()) return false;
  double u0, u1, v0, v1;
  BRepTools::UVBounds(f, u0, u1, v0, v1);
  BRepBuilderAPI_MakeFace whole(BRep_Tool::Surface(f), u0, u1, v0, v1, Precision::Confusion());
  if (!whole.IsDone()) return false;
  const double a = geom::area(f), b = geom::area(whole.Face());
  return std::abs(a - b) <= 1e-6 * std::max(1.0, b);
}

TopoDS_Shape extendSrf(const TopoDS_Shape& s, const Vec3& at, double length, bool smooth, TopoDS_Shape* added) {
  require(length > 0, "the extension length must be positive");
  TopoDS_Face f = nearestFace(s, at);
  require(fullRectangle(f), "a trimmed surface would lose its trims: UntrimAll it first");
  Handle(Geom_Surface) g = BRep_Tool::Surface(f);
  double u0, u1, v0, v1;
  BRepTools::UVBounds(f, u0, u1, v0, v1);
  Handle(Geom_BSplineSurface) bs = Handle(Geom_BSplineSurface)::DownCast(g);
  if (bs.IsNull()) bs = GeomConvert::SurfaceToBSplineSurface(new Geom_RectangularTrimmedSurface(g, u0, u1, v0, v1));
  else bs = Handle(Geom_BSplineSurface)::DownCast(bs->Copy()), bs->Segment(u0, u1, v0, v1);
  bs->Bounds(u0, u1, v0, v1);
  struct Side {
    bool inU, after;
    Vec3 mid;
  };
  Side sides[4] = {{true, false, toVec(bs->Value(u0, (v0 + v1) / 2))},
                   {true, true, toVec(bs->Value(u1, (v0 + v1) / 2))},
                   {false, false, toVec(bs->Value((u0 + u1) / 2, v0))},
                   {false, true, toVec(bs->Value((u0 + u1) / 2, v1))}};
  int best = 0;
  for (int i = 1; i < 4; ++i)
    if ((sides[i].mid - at).length() < (sides[best].mid - at).length()) best = i;
  Handle(Geom_BoundedSurface) bounded = bs;
  GeomLib::ExtendSurfByLength(bounded, length, smooth ? 2 : 1, sides[best].inU, sides[best].after);
  if (added) {
    Handle(Geom_BSplineSurface) part = Handle(Geom_BSplineSurface)::DownCast(bounded->Copy());
    require(!part.IsNull(), "the added part cannot be taken on its own");
    double a, b, c, d;
    part->Bounds(a, b, c, d);
    // The old stretch keeps its length in the parameter, so what is beyond it is new.
    if (sides[best].inU) (sides[best].after ? a = a + (u1 - u0) : b = b - (u1 - u0));
    else (sides[best].after ? c = c + (v1 - v0) : d = d - (v1 - v0));
    part->Segment(a, b, c, d);
    *added = BRepBuilderAPI_MakeFace(Handle(Geom_Surface)(part), Precision::Confusion()).Face().Oriented(f.Orientation());
  }
  return BRepBuilderAPI_MakeFace(Handle(Geom_Surface)(bounded), Precision::Confusion()).Face().Oriented(f.Orientation());
}

// ---------------------------------------------------------------- split and trim
namespace {
// The pieces the tools cut the object into; the tools lie on it or go through it.
std::vector<TopoDS_Shape> splitBy(const TopTools_ListOfShape& args, const TopTools_ListOfShape& tools) {
  BRepAlgoAPI_Splitter sp;
  sp.SetArguments(args);
  sp.SetTools(tools);
  sp.SetFuzzyValue(1e-6);
  sp.Build();
  require(sp.IsDone(), "could not cut the object");
  // Open polysurfaces, and single surfaces that came back in one shell, come apart along the cut.
  std::vector<TopoDS_Shape> cut, pieces;
  for (TopTools_ListOfShape::Iterator e(sp.SectionEdges()); e.More(); e.Next()) cut.push_back(e.Value());
  for (auto& piece : topChildren(sp.Shape())) {
    if (piece.ShapeType() == TopAbs_SHELL && !cut.empty()) {
      try {
        for (auto& part : nurbs::unjoinEdges(piece, cut)) pieces.push_back(part);
        continue;
      } catch (const GeometryError&) {  // the cut does not pass through this one
      }
    }
    pieces.push_back(piece);
  }
  require(pieces.size() >= 2, "the cutting objects don't cross this object");
  return pieces;
}
}  // namespace

std::vector<TopoDS_Shape> splitSurface(const TopoDS_Shape& s, const std::vector<TopoDS_Shape>& cutters,
                                       const Vec3& projection) {
  require(!cutters.empty(), "pick cutting objects");
  double L = 4 * diag(s);
  Vec3 d = projection.normalized();
  TopTools_ListOfShape args, tools;
  args.Append(s);
  for (auto& c : cutters) {
    if (TopExp_Explorer(c, TopAbs_FACE).More()) {
      tools.Append(c);
      continue;
    }
    // A curve cuts along the projection: make it a tall ruled surface first.
    gp_Trsf down;
    down.SetTranslation(V(d * -L));
    TopoDS_Shape moved = BRepBuilderAPI_Transform(c, down, true).Shape();
    tools.Append(BRepPrimAPI_MakePrism(moved, V(d * (2 * L))).Shape());
  }
  return splitBy(args, tools);
}

std::vector<TopoDS_Shape> splitAtIsocurves(const TopoDS_Shape& s, const std::vector<Vec3>& at, const std::string& direction) {
  require(!at.empty(), "pick a point on the surface");
  TopTools_ListOfShape args, tools;
  args.Append(s);
  for (auto& p : at)
    for (auto& e : extractIsocurve(s, p, direction, false, true)) tools.Append(e);
  return splitBy(args, tools);
}

std::vector<TopoDS_Shape> trimSurface(const TopoDS_Shape& s, const std::vector<TopoDS_Shape>& cutters,
                                      const Vec3& projection, const Vec3& pick) {
  auto pieces = splitSurface(s, cutters, projection);
  std::size_t best = 0;
  for (std::size_t i = 1; i < pieces.size(); ++i)
    if (distTo(pieces[i], pick) < distTo(pieces[best], pick)) best = i;
  pieces.erase(pieces.begin() + long(best));
  return pieces;
}

std::vector<TopoDS_Shape> contour(const TopoDS_Shape& s, const Vec3& base, const Vec3& direction, double interval) {
  require(interval > 0, "the contour spacing must be positive");
  if (auto parts = mesh::mixed(s); !parts.empty()) {
    std::vector<TopoDS_Shape> all;
    for (auto& p : parts)
      for (auto& c : contour(p, base, direction, interval)) all.push_back(c);
    return all;
  }
  Vec3 d = direction.normalized();
  require(d.length() > 0.5, "the contour direction needs two different points");
  BBox b = geom::boundingBox(s);
  double lo = 1e300, hi = -1e300;
  for (int i = 0; i < 8; ++i) {
    Vec3 c{i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z};
    double t = (c - base).dot(d);
    lo = std::min(lo, t), hi = std::max(hi, t);
  }
  long k0 = long(std::ceil(lo / interval)), k1 = long(std::floor(hi / interval));
  require(k1 - k0 < 2000, "the spacing is too small for this object");
  Vec3 x = std::abs(d.z) < 0.9 ? Vec3{0, 0, 1}.cross(d).normalized() : Vec3{1, 0, 0}.cross(d).normalized();
  Vec3 y = d.cross(x);
  std::vector<TopoDS_Shape> out;
  for (long k = k0; k <= k1; ++k) {
    Plane pl{base + d * (double(k) * interval), x, y};
    if (mesh::isMesh(s)) {
      try {
        const auto cut = geom::section(s, pl).shape;
        if (cut.ShapeType() != TopAbs_COMPOUND) out.push_back(cut);
        else
          for (TopoDS_Iterator it(cut); it.More(); it.Next()) out.push_back(it.Value());
      } catch (const GeometryError&) {  // nothing at this height
      }
      continue;
    }
    if (!TopExp_Explorer(s, TopAbs_FACE).More()) {   // curves are only crossed at points
      BRepAlgoAPI_Section cut(s, BRepBuilderAPI_MakeFace(gp_Pln(occ::P(pl.origin), gp_Dir(d.x, d.y, d.z))).Face(), true);
      if (cut.IsDone())
        for (TopExp_Explorer v(cut.Shape(), TopAbs_VERTEX); v.More(); v.Next()) out.push_back(v.Current());
      continue;
    }
    try {
      auto sec = geom::section(s, pl);
      if (TopExp_Explorer(sec.shape, TopAbs_EDGE).More()) out.push_back(sec.shape);

    } catch (const GeometryError&) {
    }
  }
  require(!out.empty(), "no contours cross this object");
  return out;
}

// ---------------------------------------------------------------- second set
std::pair<TopoDS_Shape, std::vector<TopoDS_Shape>> extractFaces(const TopoDS_Shape& s, const std::vector<TopoDS_Shape>& faces) {
  require(!faces.empty(), "pick faces to extract");
  Handle(BRepTools_ReShape) rs = new BRepTools_ReShape;
  std::vector<TopoDS_Shape> out;
  for (auto& f : faces) {
    require(f.ShapeType() == TopAbs_FACE, "pick faces to extract");
    rs->Remove(f);
    out.push_back(BRepBuilderAPI_Copy(f).Shape());
  }
  TopoDS_Shape rest = rs->Apply(s);
  if (rest.IsNull()) return {rest, out};
  // A solid with a face taken out is no longer closed: keep its shells, not the solid.
  if (rest.ShapeType() == TopAbs_SOLID || rest.ShapeType() == TopAbs_COMPSOLID) {
    std::vector<TopoDS_Shape> shells;
    for (TopExp_Explorer sh(rest, TopAbs_SHELL); sh.More(); sh.Next()) shells.push_back(sh.Current());
    if (shells.size() == 1) rest = shells[0];
    else {
      TopoDS_Compound comp;
      BRep_Builder b;
      b.MakeCompound(comp);
      for (auto& sh : shells) b.Add(comp, sh);
      rest = comp;
    }
  }
  int left = 0;
  for (TopExp_Explorer e(rest, TopAbs_FACE); e.More(); e.Next()) ++left;
  if (left == 0) rest.Nullify();
  else if (left == 1) rest = TopExp_Explorer(rest, TopAbs_FACE).Current();
  return {rest, out};
}

std::vector<TopoDS_Shape> dupFaceBorder(const TopoDS_Shape& face) {
  TopoDS_Face f = firstFace(face);
  std::vector<TopoDS_Shape> out;
  for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) out.push_back(BRepBuilderAPI_Copy(w.Current()).Shape());
  require(!out.empty(), "this face has no border");
  return out;
}

TopoDS_Shape extrudeSrfToPoint(const TopoDS_Shape& surface, const Vec3& apex) {
  const TopoDS_Face f = firstFace(surface);
  int faces = 0;
  bool seam = false;
  for (TopExp_Explorer x(surface, TopAbs_FACE); x.More(); x.Next()) ++faces;
  for (TopExp_Explorer x(f, TopAbs_EDGE); x.More(); x.Next()) seam = seam || BRep_Tool::IsClosed(TopoDS::Edge(x.Current()), f);
  // A point in the plane of a flat face, or on the face, gives a solid with no volume. The kernel of the
  // Windows build recurses without end on it and takes the program down, so it is turned away first.
  {
    const auto flat = flatFaces(surface);
    bool flatThrough = flat && std::abs((apex - flat->at).dot(flat->normal)) < 1e-6;
    if (!flatThrough) {
      const BRepExtrema_DistShapeShape gap(BRepBuilderAPI_MakeVertex(P(apex)).Vertex(), surface);
      flatThrough = gap.IsDone() && gap.Value() < 1e-6;
    }
    require(!flatThrough, "pick a point away from the surface: this one lies on it, or in its plane");
  }
  // Walls from every border: the outline and each hole. Edges between two faces, and seams, get none.
  std::vector<TopoDS_Wire> borders;
  if (faces == 1 && !seam) {
    for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) borders.push_back(TopoDS::Wire(w.Current()));
  } else {
    for (auto& b : dupBorder(surface)) {  // says so when there is no border: the object is closed
      TopTools_ListOfShape edges;
      for (TopExp_Explorer e(b, TopAbs_EDGE); e.More(); e.Next()) edges.Append(e.Current());
      BRepBuilderAPI_MakeWire mw;
      mw.Add(edges);
      borders.push_back(mw.IsDone() ? mw.Wire() : toWire(b));
    }
  }
  // Closed with the surface itself.
  BRepBuilderAPI_Sewing sew(1e-4);
  for (TopExp_Explorer x(surface, TopAbs_FACE); x.More(); x.Next()) sew.Add(x.Current());
  for (auto& w : borders) sew.Add(toApex(w, apex, false));
  sew.Perform();
  TopoDS_Shape shell = sew.SewedShape();
  TopExp_Explorer sh(shell, TopAbs_SHELL);
  require(sh.More(), "could not join the walls to the surface");
  const TopoDS_Shell first = TopoDS::Shell(sh.Current());
  sh.Next();
  if (!sh.More() && (BRep_Tool::IsClosed(first) || sew.NbFreeEdges() == 0)) {
    BRepBuilderAPI_MakeSolid ms(first);
    if (ms.IsDone()) {
      TopoDS_Solid so = ms.Solid();
      BRepClass3d_SolidClassifier cls(so);
      cls.PerformInfinitePoint(1e-7);
      if (cls.State() == TopAbs_IN) so.Reverse();
      return so;
    }
  }
  return shell;
}

TopoDS_Shape extrudeSrfTapered(const TopoDS_Shape& surface, const Vec3& normal, double distance, double angleDeg) {
  TopExp_Explorer x(surface, TopAbs_FACE);
  require(x.More(), "pick a surface");
  const TopoDS_Face f = TopoDS::Face(x.Current());
  x.Next();
  require(!x.More(), "a tapered extrusion takes single flat surfaces; Explode the polysurface or ExtractSrf the face first");
  require(std::abs(angleDeg) < 89, "the draft angle must be less than 89 degrees");
  require(std::abs(distance) > 1e-9, "the extrusion needs a distance");
  require(flatFaces(f).has_value(), "a tapered extrusion needs a flat surface");
  const TopoDS_Wire outer = ShapeAnalysis::OuterWire(f);
  const Vec3 n = extrudeDirection(outer, normal);
  if (std::abs(angleDeg) < 1e-9) return BRepPrimAPI_MakePrism(f, V(n * distance)).Shape();
  TopoDS_Shape made = taperedLoop(outer, n, distance, angleDeg);
  // Holes lean the other way, so that the material narrows on both sides of every wall.
  for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) {
    if (w.Current().IsSame(outer)) continue;
    BRepAlgoAPI_Cut cut(made, taperedLoop(TopoDS::Wire(w.Current()), n, distance, -angleDeg));
    require(cut.IsDone(), "could not carry a hole through; try a smaller draft angle or distance");
    std::vector<TopoDS_Shape> solids;
    for (TopExp_Explorer e(cut.Shape(), TopAbs_SOLID); e.More(); e.Next()) solids.push_back(e.Current());
    require(!solids.empty(), "the holes leave nothing at this draft angle; try a smaller one");
    made = solids.size() == 1 ? solids[0] : cut.Shape();
  }
  return made;
}

namespace {
// An edge as a NURBS that runs the way the edge does.
Handle(Geom_BSplineCurve) splineOf(const TopoDS_Edge& e) {
  double a = 0, b = 0;
  const Handle(Geom_Curve) g = BRep_Tool::Curve(e, a, b);
  if (g.IsNull()) return {};
  Handle(Geom_BSplineCurve) c = GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(g, a, b));
  if (c->IsPeriodic()) c->SetNotPeriodic();
  if (e.Orientation() == TopAbs_REVERSED) c->Reverse();
  return c;
}

// The surface a curve sweeps as it follows another without turning: each point is
// profile(u) + path(v) - start, which NURBS hold exactly.
TopoDS_Shape carried(const Handle(Geom_BSplineCurve)& a, const Handle(Geom_BSplineCurve)& b, const gp_Pnt& start) {
  const int n = a->NbPoles(), m = b->NbPoles();
  TColgp_Array2OfPnt poles(1, n, 1, m);
  TColStd_Array2OfReal weights(1, n, 1, m);
  for (int i = 1; i <= n; ++i)
    for (int j = 1; j <= m; ++j) {
      poles.SetValue(i, j, a->Pole(i).Translated(gp_Vec(start, b->Pole(j))));
      weights.SetValue(i, j, a->Weight(i) * b->Weight(j));
    }
  TColStd_Array1OfReal uk(1, a->NbKnots()), vk(1, b->NbKnots());
  TColStd_Array1OfInteger um(1, a->NbKnots()), vm(1, b->NbKnots());
  for (int i = 1; i <= a->NbKnots(); ++i) uk.SetValue(i, a->Knot(i)), um.SetValue(i, a->Multiplicity(i));
  for (int j = 1; j <= b->NbKnots(); ++j) vk.SetValue(j, b->Knot(j)), vm.SetValue(j, b->Multiplicity(j));
  Handle(Geom_BSplineSurface) s = new Geom_BSplineSurface(poles, weights, uk, vk, um, vm, a->Degree(), b->Degree());
  BRepBuilderAPI_MakeFace f(Handle(Geom_Surface)(s), Precision::Confusion());
  require(f.IsDone(), "could not extrude along the curve");
  return f.Face();
}
}  // namespace

TopoDS_Shape extrudeAlongCurve(const TopoDS_Shape& profile, const TopoDS_Shape& path) {
  // As in Rhino the profile moves along the path without turning.
  auto ends = sample(path, 2);
  TopoDS_Wire spine = toWire(path);
  BRepAdaptor_CompCurve c(spine);
  bool straight = std::abs(GCPnts_AbscissaPoint::Length(c) - (ends[1] - ends[0]).length()) < 1e-6 * diag(path);
  if (straight) return BRepPrimAPI_MakePrism(profile, V(ends[1] - ends[0])).Shape();
  std::vector<Handle(Geom_BSplineCurve)> way;
  for (BRepTools_WireExplorer e(spine); e.More(); e.Next())
    if (auto k = splineOf(e.Current()); !k.IsNull()) way.push_back(k);
  require(!way.empty(), "could not read the path");
  const gp_Pnt start = way.front()->StartPoint(), end = way.back()->EndPoint();
  const bool solid = profile.ShapeType() == TopAbs_FACE;
  TopTools_IndexedMapOfShape edges;  // of a face: its outline and its holes
  TopExp::MapShapes(profile, TopAbs_EDGE, edges);
  std::vector<TopoDS_Shape> faces;
  for (int i = 1; i <= edges.Extent(); ++i) {
    const TopoDS_Edge e = TopoDS::Edge(edges(i).Oriented(TopAbs_FORWARD));
    if (BRep_Tool::Degenerated(e)) continue;
    const auto k = splineOf(e);
    if (k.IsNull()) continue;
    for (auto& w : way) faces.push_back(carried(k, w, start));
  }
  require(!faces.empty(), "pick a curve or a surface to extrude");
  if (solid) {
    gp_Trsf t;
    t.SetTranslation(gp_Vec(start, end));
    faces.push_back(profile);
    faces.push_back(BRepBuilderAPI_Transform(profile, t, true).Shape());
  }
  if (faces.size() == 1) return faces.front();
  BRepBuilderAPI_Sewing sew(1e-6 * std::max(1.0, diag(path)));
  for (auto& f : faces) sew.Add(f);
  sew.Perform();
  TopoDS_Shape out = sew.SewedShape();
  if (solid) {
    TopExp_Explorer shell(out, TopAbs_SHELL);
    require(shell.More() && BRep_Tool::IsClosed(shell.Current()), "the surface and path do not make a closed solid");
    BRepBuilderAPI_MakeSolid ms(TopoDS::Shell(shell.Current()));
    require(ms.IsDone(), "could not extrude along the curve");
    TopoDS_Solid body = ms.Solid();
    BRepLib::OrientClosedSolid(body);
    return body;
  }
  return out;
}

static void sectionInto(const TopoDS_Shape& a, const TopoDS_Shape& b, std::vector<TopoDS_Shape>& out, double tolerance = 1e-6) {
  BRepAlgoAPI_Section sec(a, b, Standard_False);
  sec.ComputePCurveOn1(Standard_False);
  sec.Approximation(Standard_True);
  sec.Build();
  if (!sec.IsDone()) return;
  TopoDS_Shape r = sec.Shape();
  // Chain edges into curves; isolated vertices become points.
  Handle(TopTools_HSequenceOfShape) edges = new TopTools_HSequenceOfShape;
  for (TopExp_Explorer e(r, TopAbs_EDGE); e.More(); e.Next()) edges->Append(e.Current());
  if (edges->Length() > 0) {
    Handle(TopTools_HSequenceOfShape) wires;
    ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, std::max(tolerance, 1e-7), Standard_False, wires);
    for (int i = 1; i <= wires->Length(); ++i) out.push_back(wires->Value(i));
  }
  TopTools_IndexedMapOfShape used;
  for (TopExp_Explorer e(r, TopAbs_EDGE); e.More(); e.Next()) TopExp::MapShapes(e.Current(), TopAbs_VERTEX, used);
  for (TopExp_Explorer v(r, TopAbs_VERTEX); v.More(); v.Next())
    if (!used.Contains(v.Current())) out.push_back(v.Current());
}

std::vector<TopoDS_Shape> intersect(const std::vector<TopoDS_Shape>& shapes, double tolerance) {
  require(shapes.size() >= 2, "pick two or more objects to intersect");
  std::vector<TopoDS_Shape> out;
  for (std::size_t i = 0; i < shapes.size(); ++i)
    for (std::size_t j = i + 1; j < shapes.size(); ++j) sectionInto(shapes[i], shapes[j], out, tolerance);
  require(!out.empty(), "these objects do not meet");
  return out;
}

std::vector<TopoDS_Shape> intersectTwoSets(const std::vector<TopoDS_Shape>& a, const std::vector<TopoDS_Shape>& b, double tolerance) {
  std::vector<TopoDS_Shape> out;
  for (auto& x : a)
    for (auto& y : b) sectionInto(x, y, out, tolerance);
  require(!out.empty(), "the two sets do not meet");
  return out;
}

std::vector<TopoDS_Shape> project(const std::vector<TopoDS_Shape>& curves, const std::vector<TopoDS_Shape>& targets,
                                  const Vec3& direction) {
  std::vector<TopoDS_Shape> out;
  for (auto& c : curves)
    for (auto& t : targets) {
      BRepProj_Projection pr(c, t, D(direction));
      for (; pr.More(); pr.Next()) out.push_back(pr.Current());
    }
  require(!out.empty(), "nothing projects onto these objects along the construction plane normal");
  return out;
}

double farthest(const TopoDS_Shape& from, const TopoDS_Shape& to) {
  std::vector<Vec3> at;
  if (TopExp_Explorer f(from, TopAbs_FACE); f.More()) {
    for (; f.More(); f.Next()) {
      const TopoDS_Face face = TopoDS::Face(f.Current());
      Handle(Geom_Surface) g = BRep_Tool::Surface(face);
      double u0, u1, v0, v1;
      BRepTools::UVBounds(face, u0, u1, v0, v1);
      for (int i = 0; i <= 12; ++i)
        for (int j = 0; j <= 12; ++j) {
          const gp_Pnt2d uv(u0 + (u1 - u0) * i / 12, v0 + (v1 - v0) * j / 12);
          BRepClass_FaceClassifier in(face, uv, 1e-7);
          if (in.State() != TopAbs_OUT) at.push_back(toVec(g->Value(uv.X(), uv.Y())));
        }
    }
  } else {
    for (TopExp_Explorer e(from, TopAbs_EDGE); e.More(); e.Next()) {
      BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
      for (int i = 0; i <= 100; ++i) at.push_back(toVec(c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * i / 100)));
    }
  }
  double worst = 0;
  for (auto& p : at) worst = std::max(worst, distTo(to, p));
  return worst;
}

std::vector<Vec3> alongLine(const std::vector<TopoDS_Shape>& targets, const Vec3& p, const Vec3& direction) {
  std::vector<std::pair<double, Vec3>> hits;
  const gp_Lin line(P(p), D(direction));
  for (auto& t : targets) {
    IntCurvesFace_ShapeIntersector x;
    x.Load(t, 1e-7);
    x.Perform(line, -1e100, 1e100);
    for (int i = 1; i <= x.NbPnt(); ++i) hits.push_back({std::abs(x.WParameter(i)), toVec(x.Pnt(i))});
  }
  std::sort(hits.begin(), hits.end(), [](auto& a, auto& b) { return a.first < b.first; });
  std::vector<Vec3> out;
  for (auto& h : hits)
    if (out.empty() || (h.second - out.back()).length() > 1e-7) out.push_back(h.second);
  return out;
}

TopoDS_Shape movedPoles(const TopoDS_Shape& curve, const std::function<Vec3(const Vec3&)>& move) {
  Handle(TopTools_HSequenceOfShape) edges = new TopTools_HSequenceOfShape;
  for (TopExp_Explorer e(curve, TopAbs_EDGE); e.More(); e.Next()) {
    double a, b;
    TopLoc_Location loc;
    Handle(Geom_Curve) g = BRep_Tool::Curve(TopoDS::Edge(e.Current()), loc, a, b);
    if (g.IsNull()) continue;
    Handle(Geom_BSplineCurve) spline = GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(g, a, b));
    spline->Transform(loc.Transformation());
    for (int i = 1; i <= spline->NbPoles(); ++i) spline->SetPole(i, P(move(toVec(spline->Pole(i)))));
    BRepBuilderAPI_MakeEdge made(spline);
    require(made.IsDone(), "the curve collapses there");
    edges->Append(made.Edge());
  }
  require(edges->Length() > 0, "there is no curve to move");
  if (edges->Length() == 1) return edges->Value(1);
  Handle(TopTools_HSequenceOfShape) wires;
  ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1e-4, Standard_False, wires);
  require(wires->Length() == 1, "the moved pieces of the curve no longer meet");
  return wires->Value(1);
}

std::vector<TopoDS_Shape> pull(const std::vector<TopoDS_Shape>& curves, const TopoDS_Shape& target) {
  BRepAlgo_NormalProjection np(target);
  for (auto& c : curves) np.Add(c);
  np.SetParams(1e-4, 1e-3, GeomAbs_C2, 14, 16);
  np.Build();
  require(np.IsDone(), "could not pull the curves onto the surface");
  std::vector<TopoDS_Shape> out;
  Handle(TopTools_HSequenceOfShape) edges = new TopTools_HSequenceOfShape;
  for (TopExp_Explorer e(np.Projection(), TopAbs_EDGE); e.More(); e.Next()) edges->Append(e.Current());
  require(edges->Length() > 0, "the curves do not pull onto that surface");
  Handle(TopTools_HSequenceOfShape) wires;
  ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1e-4, Standard_False, wires);
  for (int i = 1; i <= wires->Length(); ++i) out.push_back(wires->Value(i));
  return out;
}

FilletResult filletSrf(const TopoDS_Shape& a, const Vec3& keepA, const TopoDS_Shape& b, const Vec3& keepB, double radius,
                       bool chamfer, double second) {
  require(radius > 0, "the radius must be more than 0");
  require(second >= 0, "a distance cannot be less than 0");
  // Cut each surface by the other and keep the parts nearest the picks.
  auto keepPart = [&](const TopoDS_Shape& s, const TopoDS_Shape& tool, const Vec3& keep) {
    BRepAlgoAPI_Splitter sp;
    TopTools_ListOfShape args, tools;
    args.Append(s);
    tools.Append(tool);
    sp.SetArguments(args);
    sp.SetTools(tools);
    sp.Build();
    require(sp.IsDone(), "could not cut the surfaces at their intersection");
    TopoDS_Shape best;
    double bd = 1e300;
    int pieces = 0;
    for (TopExp_Explorer f(sp.Shape(), TopAbs_FACE); f.More(); f.Next(), ++pieces) {
      double d = distTo(f.Current(), keep);
      if (d < bd) bd = d, best = f.Current();
    }
    require(pieces >= 1, "could not cut the surfaces at their intersection");
    return best;   // one piece: the surfaces only meet along an edge, and all of it is kept
  };
  TopoDS_Shape fa = keepPart(a, b, keepA), fb = keepPart(b, a, keepB);
  BRepBuilderAPI_Sewing sew(std::min(1e-4 * std::max(diag(a), diag(b)), 0.01));
  sew.Add(fa);
  sew.Add(fb);
  sew.Perform();
  TopoDS_Shape shell = sew.SewedShape();
  // The shared edge is the intersection.
  TopTools_IndexedDataMapOfShapeListOfShape ef;
  TopExp::MapShapesAndAncestors(shell, TopAbs_EDGE, TopAbs_FACE, ef);
  std::vector<TopoDS_Edge> shared;
  for (int i = 1; i <= ef.Extent(); ++i)
    if (ef(i).Extent() == 2) shared.push_back(TopoDS::Edge(ef.FindKey(i)));
  require(!shared.empty(), "the two surfaces must meet or cross each other");
  TopoDS_Shape result;
  if (chamfer) {
    BRepFilletAPI_MakeChamfer mc(shell);
    for (auto& e : shared) {
      if (second <= 0) {
        mc.Add(radius, e);
        continue;
      }
      const TopTools_ListOfShape& on = ef.FindFromKey(e);   // the first distance goes on the first surface
      const TopoDS_Shape first = distTo(on.First(), keepA) <= distTo(on.Last(), keepA) ? on.First() : on.Last();
      mc.Add(radius, second, e, TopoDS::Face(first));
    }
    mc.Build();
    require(mc.IsDone(), "the chamfer distance is too big for these surfaces");
    result = mc.Shape();
  } else {
    BRepFilletAPI_MakeFillet mf(shell);
    for (auto& e : shared) mf.Add(radius, e);
    mf.Build();
    require(mf.IsDone(), "the fillet radius is too big for these surfaces");
    result = mf.Shape();
  }
  // Sort the result's faces: the one nearest each kept part's pick is that surface, the rest are the blend.
  std::vector<TopoDS_Shape> faces;
  for (TopExp_Explorer f(result, TopAbs_FACE); f.More(); f.Next()) faces.push_back(f.Current());
  auto nearest = [&](const Vec3& p) {
    std::size_t best = 0;
    for (std::size_t i = 1; i < faces.size(); ++i)
      if (distTo(faces[i], p) < distTo(faces[best], p)) best = i;
    return best;
  };
  std::size_t ia = nearest(keepA), ib = nearest(keepB);
  FilletResult out;
  out.a = faces[ia];
  out.b = faces[ib];
  for (std::size_t i = 0; i < faces.size(); ++i)
    if (i != ia && i != ib) out.blend.push_back(faces[i]);
  return out;
}

// ---------------------------------------------------------------- control points
namespace {
bool singleEdge(const TopoDS_Shape& s, TopoDS_Edge& e) {
  int n = 0;
  for (TopExp_Explorer x(s, TopAbs_EDGE); x.More(); x.Next()) e = TopoDS::Edge(x.Current()), ++n;
  return n == 1 && !TopExp_Explorer(s, TopAbs_FACE).More();
}
bool singleFace(const TopoDS_Shape& s, TopoDS_Face& f) {
  int n = 0;
  for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next()) f = TopoDS::Face(x.Current()), ++n;
  return n == 1;
}
Handle(Geom_BSplineCurve) edgeNurbs(const TopoDS_Edge& e) {
  double a, b;
  Handle(Geom_Curve) c = BRep_Tool::Curve(e, a, b);
  if (c.IsNull()) return nullptr;
  Handle(Geom_BSplineCurve) bs = Handle(Geom_BSplineCurve)::DownCast(c);
  if (!bs.IsNull() && std::abs(bs->FirstParameter() - a) < 1e-9 && std::abs(bs->LastParameter() - b) < 1e-9)
    return Handle(Geom_BSplineCurve)::DownCast(bs->Copy());
  return GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(c, a, b));
}
Handle(Geom_BSplineSurface) faceNurbs(const TopoDS_Face& f) {
  TopLoc_Location loc;
  Handle(Geom_Surface) g = BRep_Tool::Surface(f, loc);
  if (g.IsNull()) return nullptr;
  Handle(Geom_BSplineSurface) bs = Handle(Geom_BSplineSurface)::DownCast(g);
  if (!bs.IsNull()) bs = Handle(Geom_BSplineSurface)::DownCast(bs->Copy());
  else {
    double u0, u1, v0, v1;
    g->Bounds(u0, u1, v0, v1);
    if (Precision::IsInfinite(u0) || Precision::IsInfinite(u1) || Precision::IsInfinite(v0) || Precision::IsInfinite(v1))
      BRepTools::UVBounds(f, u0, u1, v0, v1);
    bs = GeomConvert::SurfaceToBSplineSurface(new Geom_RectangularTrimmedSurface(g, u0, u1, v0, v1));
  }
  if (!loc.IsIdentity()) bs->Transform(loc.Transformation());
  return bs;
}
}  // namespace

bool hasControlPoints(const TopoDS_Shape& s) {
  TopoDS_Edge e;
  TopoDS_Face f;
  if (singleEdge(s, e) || singleFace(s, f)) return true;
  // A polyline or another joined curve, when its pieces run end to end.
  if (s.IsNull() || !nurbs::isCurveShape(s)) return false;
  try {
    return !nurbs::controlPoints(s).at.empty();
  } catch (const std::exception&) {
    return false;
  }
}

ControlNet controlPoints(const TopoDS_Shape& s) {
  auto p = nurbs::controlPoints(s);
  return {std::move(p.at), p.uCount, p.vCount, p.closedU, p.closedV};
}

TopoDS_Shape moveControlPoints(const TopoDS_Shape& s, const std::vector<int>& indices, const Vec3& delta) {
  // A mesh's points are its vertices; those that lie together move as one.
  if (mesh::isMesh(s)) {
    Mesh m = *mesh::of(s);
    const mesh::Topology t(m);
    std::set<int> picked;
    for (int i : indices) {
      require(i >= 0 && i < t.count(), "no such vertex");
      picked.insert(i);
    }
    for (std::size_t v = 0; v < m.v.size(); ++v)
      if (picked.count(t.at[v])) m.v[v] += delta;
    m.n.clear();
    return mesh::toShape(std::move(m));
  }
  const auto p = nurbs::controlPoints(s);
  std::vector<Vec3> to;
  for (int i : indices) {
    require(i >= 0 && i < int(p.at.size()), "no such control point");
    to.push_back(p.at[std::size_t(i)] + delta);
  }
  return nurbs::setControlPoints(s, indices, to);
}

// ---------------------------------------------------------------- third set
TopoDS_Shape fin(const TopoDS_Shape& curve, const TopoDS_Shape& surface, double distance) {
  require(std::abs(distance) > 1e-9, "the fin needs a height");
  auto normalAt = [&](const Vec3& p) {
    TopoDS_Face f = nearestFace(surface, p);
    Handle(Geom_Surface) g = BRep_Tool::Surface(f);
    ShapeAnalysis_Surface sas(g);
    gp_Pnt2d uv = sas.ValueOfUV(P(p), 1e-6);
    gp_Pnt q;
    gp_Vec du, dv;
    g->D1(uv.X(), uv.Y(), q, du, dv);
    gp_Vec n = du.Crossed(dv);
    require(n.Magnitude() > 1e-12, "the surface has no normal at a point of the curve");
    n.Normalize();
    if (f.Orientation() == TopAbs_REVERSED) n.Reverse();
    return toVec(n);
  };
  Handle(Geom_BSplineCurve) base = Handle(Geom_BSplineCurve)::DownCast(bspline(curve)->Copy());
  if (base->IsPeriodic()) base->SetNotPeriodic();
  // Enough spans that the offset points follow the surface, without changing the curve.
  const int spans = base->NbKnots() - 1, each = std::max(1, 48 / std::max(1, spans));
  std::vector<double> more;
  for (int i = 1; i <= spans; ++i)
    for (int k = 1; k < each; ++k) more.push_back(base->Knot(i) + (base->Knot(i + 1) - base->Knot(i)) * k / each);
  for (double t : more) base->InsertKnot(t);
  Handle(Geom_BSplineCurve) top = Handle(Geom_BSplineCurve)::DownCast(base->Copy());
  std::vector<double> flat;
  for (int i = 1; i <= base->NbKnots(); ++i)
    for (int k = 0; k < base->Multiplicity(i); ++k) flat.push_back(base->Knot(i));
  for (int i = 1; i <= base->NbPoles(); ++i) {
    double at = 0;  // where along the curve this pole has its say (its Greville point)
    for (int k = 0; k < base->Degree(); ++k) at += flat[std::size_t(i + k)] / base->Degree();
    const Vec3 p = toVec(base->Value(at));
    top->SetPole(i, P(toVec(base->Pole(i)) + normalAt(p) * distance));
  }
  return BRepFill::Face(BRepBuilderAPI_MakeEdge(base).Edge(), BRepBuilderAPI_MakeEdge(top).Edge());
}

TopoDS_Shape ribbon(const TopoDS_Shape& curve, const Vec3& planeNormal, double distance) {
  Plane pl = Plane::worldXY();
  auto pts = sample(curve, 3);
  // A plane through the curve with the given normal.
  Vec3 x = (pts[2] - pts[0]);
  if (x.length() < 1e-9) x = pts[1] - pts[0];
  x = (x - planeNormal.normalized() * x.dot(planeNormal.normalized())).normalized();
  pl = Plane{pts[0], x, planeNormal.normalized().cross(x)};
  auto off = geom::offsetCurve(curve, distance, pl);
  TopoDS_Edge a = BRepBuilderAPI_MakeEdge(bspline(curve)).Edge();
  TopoDS_Edge b = BRepBuilderAPI_MakeEdge(bspline(off.shape)).Edge();
  return BRepFill::Face(a, b);
}

TopoDS_Shape interpCrvOnSrf(const TopoDS_Shape& surface, const std::vector<Vec3>& points, bool closed) {
  require(points.size() >= 2, "pick two or more points on the surface");
  require(!closed || points.size() >= 3, "a closed curve needs three or more points");
  TopoDS_Face f = nearestFace(surface, points.front());
  Handle(Geom_Surface) g = BRep_Tool::Surface(f);
  ShapeAnalysis_Surface sas(g);
  Handle(TColgp_HArray1OfPnt2d) uv = new TColgp_HArray1OfPnt2d(1, int(points.size()));
  for (std::size_t i = 0; i < points.size(); ++i) uv->SetValue(int(i) + 1, sas.ValueOfUV(P(points[i]), 1e-6));
  // Round a surface that closes on itself the curve goes on the short way, over the seam if need be.
  for (int i = 2; i <= uv->Length(); ++i) {
    gp_Pnt2d q = uv->Value(i);
    const gp_Pnt2d last = uv->Value(i - 1);
    if (g->IsUPeriodic()) q.SetX(q.X() - g->UPeriod() * std::round((q.X() - last.X()) / g->UPeriod()));
    if (g->IsVPeriodic()) q.SetY(q.Y() - g->VPeriod() * std::round((q.Y() - last.Y()) / g->VPeriod()));
    uv->SetValue(i, q);
  }
  Geom2dAPI_Interpolate it(uv, closed ? Standard_True : Standard_False, 1e-9);
  it.Perform();
  require(it.IsDone(), "could not fit a curve through those points");
  TopoDS_Edge e = BRepBuilderAPI_MakeEdge(it.Curve(), g).Edge();
  BRepLib::BuildCurves3d(e);
  return e;
}

// ---------------------------------------------------------------- merge, unroll, curvature
namespace {
// Points of a face's boundary side: 0 u=u0, 1 u=u1, 2 v=v0, 3 v=v1, sampled along the other parameter.
std::vector<Vec3> sidePoints(const Handle(Geom_Surface)& g, double u0, double u1, double v0, double v1, int side, int n) {
  std::vector<Vec3> out;
  for (int i = 0; i < n; ++i) {
    double t = double(i) / (n - 1);
    double u = side == 0 ? u0 : side == 1 ? u1 : u0 + (u1 - u0) * t;
    double v = side == 2 ? v0 : side == 3 ? v1 : v0 + (v1 - v0) * t;
    out.push_back(toVec(g->Value(u, v)));
  }
  return out;
}
// A free-form surface that is straight one way and does not twist along those straight lines can be
// laid flat: a strip of small triangles is opened out, keeping every length. False: it cannot.
bool unrollRuled(const TopoDS_Face& f, const Handle(Geom_Surface)& g, TopoDS_Shape& out) {
  double u0, u1, v0, v1;
  BRepTools::UVBounds(f, u0, u1, v0, v1);
  const double size = std::max(1e-9, geom::boundingBox(f).diagonal());
  for (bool alongV : {true, false}) {   // which way the straight lines run
    auto at = [&](double s, double t) {   // s along the rails, t along a ruling
      return toVec(alongV ? g->Value(u0 + (u1 - u0) * s, v0 + (v1 - v0) * t) : g->Value(u0 + (u1 - u0) * t, v0 + (v1 - v0) * s));
    };
    auto normal = [&](double s, double t) {
      const double h = 1e-5;
      const double t0 = std::clamp(t, h, 1 - h), s0 = std::clamp(s, h, 1 - h);
      return (at(s0 + h, t0) - at(s0 - h, t0)).cross(at(s0, t0 + h) - at(s0, t0 - h)).normalized();
    };
    bool developable = true;
    for (int i = 0; developable && i <= 40; ++i) {
      const double s = i / 40.0;
      const Vec3 a = at(s, 0), b = at(s, 1);
      for (double t : {0.25, 0.5, 0.75})
        if ((at(s, t) - a).cross((b - a).normalized()).length() > 1e-6 * size) developable = false;
      const Vec3 n = normal(s, 0.02);
      for (double t : {0.5, 0.98})
        if (n.length() > 0.5 && normal(s, t).length() > 0.5 && n.cross(normal(s, t)).length() > 2e-3) developable = false;
    }
    if (!developable) continue;
    const int N = 201;
    std::vector<gp_Pnt> a(N), b(N);
    // The point so far from p and from q, on the given side of the line from p to q.
    auto place = [](const gp_Pnt& p, const gp_Pnt& q, double dp, double dq, bool right) {
      const double d = p.Distance(q);
      if (d < 1e-12) return gp_Pnt(p.X() + dp, p.Y(), 0);
      const double x = (dp * dp - dq * dq + d * d) / (2 * d), y = std::sqrt(std::max(0.0, dp * dp - x * x));
      const double ex = (q.X() - p.X()) / d, ey = (q.Y() - p.Y()) / d, side = right ? -1 : 1;
      return gp_Pnt(p.X() + ex * x - ey * y * side, p.Y() + ey * x + ex * y * side, 0);
    };
    a[0] = gp_Pnt(0, 0, 0);
    b[0] = gp_Pnt(0, (at(0, 1) - at(0, 0)).length(), 0);
    for (int i = 1; i < N; ++i) {
      const double s = double(i) / (N - 1), r = double(i - 1) / (N - 1);
      const Vec3 A = at(s, 0), B = at(s, 1), was = at(r, 0), up = at(r, 1);
      a[std::size_t(i)] = (A - was).length() < 1e-12
                              ? a[std::size_t(i - 1)]
                              : place(a[std::size_t(i - 1)], b[std::size_t(i - 1)], (A - was).length(), (A - up).length(), true);
      b[std::size_t(i)] = (B - up).length() < 1e-12
                              ? b[std::size_t(i - 1)]
                              : place(b[std::size_t(i - 1)], a[std::size_t(i)], (B - up).length(), (B - A).length(), false);
    }
    BRepBuilderAPI_MakeWire wire;
    auto line = [&](const gp_Pnt& p, const gp_Pnt& q) {
      if (p.Distance(q) > 1e-7) wire.Add(BRepBuilderAPI_MakeEdge(p, q).Edge());
    };
    auto rail = [&](const std::vector<gp_Pnt>& p) {
      double far = 0, length = 0;
      for (std::size_t i = 1; i < p.size(); ++i) length += p[i - 1].Distance(p[i]);
      if (length < 1e-7) return;   // the lines meet in one point there
      const gp_Vec chord(p.front(), p.back());
      if (chord.Magnitude() > 1e-9)
        for (auto& q : p) far = std::max(far, gp_Vec(p.front(), q).Crossed(chord).Magnitude() / chord.Magnitude());
      if (chord.Magnitude() > 1e-9 && far < 1e-7 * size) return line(p.front(), p.back());
      TColgp_Array1OfPnt pts(1, int(p.size()));
      for (std::size_t i = 0; i < p.size(); ++i) pts.SetValue(int(i) + 1, p[i]);
      GeomAPI_PointsToBSpline fit(pts, 3, 8, GeomAbs_C2, 1e-7 * size);
      require(fit.IsDone(), "could not lay an edge flat");
      Handle(Geom_BSplineCurve) c = fit.Curve();
      wire.Add(BRepBuilderAPI_MakeEdge(c).Edge());
    };
    rail(a);
    line(a.back(), b.back());
    std::vector<gp_Pnt> back(b.rbegin(), b.rend());
    rail(back);
    line(b.front(), a.front());
    require(wire.IsDone(), "could not close the flat outline");
    BRepBuilderAPI_MakeFace mf(wire.Wire(), Standard_True);
    require(mf.IsDone(), "could not build the flat shape");
    ShapeFix_Face fix(mf.Face());
    fix.Perform();
    out = fix.Face();
    return true;
  }
  return false;
}
}  // namespace

namespace {
// Where a point (u, v) of a plane, cylinder or cone goes when it is laid flat; empty for other surfaces.
std::function<gp_Pnt(double, double)> flatMap(const Handle(Geom_Surface)& g) {
  if (auto pl = Handle(Geom_Plane)::DownCast(g)) return [](double u, double v) { return gp_Pnt(u, v, 0); };
  if (auto cy = Handle(Geom_CylindricalSurface)::DownCast(g)) {
    const double r = cy->Radius();
    return [r](double u, double v) { return gp_Pnt(r * u, v, 0); };
  }
  if (auto co = Handle(Geom_ConicalSurface)::DownCast(g)) {
    const double R = co->RefRadius(), a = co->SemiAngle();
    require(std::abs(std::sin(a)) > 1e-9, "this cone is a cylinder; unroll it as one");
    const double s0 = R / std::sin(a);
    return [s0, a](double u, double v) {
      const double s = s0 + v, th = u * std::sin(a);
      return gp_Pnt(s * std::cos(th), s * std::sin(th), 0);
    };
  }
  return {};
}
}  // namespace

TopoDS_Shape unrollSrf(const TopoDS_Shape& surface) {
  TopoDS_Face f = firstFace(surface);
  TopLoc_Location loc;
  Handle(Geom_Surface) g = BRep_Tool::Surface(f, loc);
  if (auto rt = Handle(Geom_RectangularTrimmedSurface)::DownCast(g)) g = rt->BasisSurface();
  std::function<gp_Pnt(double, double)> flat = flatMap(g);
  if (!flat) {
    TopoDS_Shape laid;
    if (!fullRectangle(f)) throw GeometryError("a trimmed free-form surface cannot be unrolled yet; Untrim it first");
    if (!loc.IsIdentity()) g = Handle(Geom_Surface)::DownCast(g->Transformed(loc.Transformation()));
    if (unrollRuled(f, g, laid)) return laid;
    throw GeometryError("this surface is curved two ways, so it cannot be laid flat without stretching");
  }
  // Each trim loop: its 2D curve on the surface, sampled and laid flat.
  TopoDS_Face fwd = TopoDS::Face(f.Oriented(TopAbs_FORWARD));
  TopoDS_Wire outer = ShapeAnalysis::OuterWire(fwd);
  auto flatWire = [&](const TopoDS_Wire& w) {
    BRepBuilderAPI_MakeWire mw;
    for (BRepTools_WireExplorer we(w, fwd); we.More(); we.Next()) {
      double c0, c1;
      Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(we.Current(), fwd, c0, c1);
      require(!pc.IsNull(), "a trim edge has no curve on the surface");
      bool rev = we.Current().Orientation() == TopAbs_REVERSED;
      const int N = 24;
      TColgp_Array1OfPnt pts(1, N);
      for (int i = 0; i < N; ++i) {
        double t = c0 + (c1 - c0) * (rev ? double(N - 1 - i) : double(i)) / (N - 1);
        gp_Pnt2d q = pc->Value(t);
        pts.SetValue(i + 1, flat(q.X(), q.Y()));
      }
      if (pts(1).Distance(pts(N)) < 1e-9 && pts(1).Distance(pts(N / 2)) < 1e-9) continue;  // collapsed (a cone tip)
      // Straight in 2D stays straight; otherwise a smooth fit.
      gp_Vec chord(pts(1), pts(N));
      double dev = 0;
      for (int i = 2; i < N; ++i) dev = std::max(dev, gp_Vec(pts(1), pts(i)).Crossed(chord).Magnitude() / chord.Magnitude());
      if (dev < 1e-7) mw.Add(BRepBuilderAPI_MakeEdge(pts(1), pts(N)).Edge());
      else {
        GeomAPI_PointsToBSpline fit(pts, 3, 8, GeomAbs_C2, 1e-6);
        require(fit.IsDone(), "could not lay a trim edge flat");
        Handle(Geom_BSplineCurve) bc = fit.Curve();
        mw.Add(BRepBuilderAPI_MakeEdge(bc).Edge());
      }
    }
    require(mw.IsDone(), "could not close an unrolled loop");
    return mw.Wire();
  };
  BRepBuilderAPI_MakeFace mf(flatWire(outer), Standard_True);
  for (TopExp_Explorer w(fwd, TopAbs_WIRE); w.More(); w.Next())
    if (!w.Current().IsSame(outer)) mf.Add(flatWire(TopoDS::Wire(w.Current())));
  require(mf.IsDone(), "could not build the flat shape");
  ShapeFix_Face fix(mf.Face());
  fix.Perform();
  return fix.Face();
}

std::vector<TopoDS_Shape> unrollJoined(const TopoDS_Shape& shape, int* skipped, std::vector<UnrollLabel>* labels, std::vector<UnrollCarry>* carry) {
  struct Flat {
    TopoDS_Face face, laid;      // on the model, and flat (seen from the face's outer side)
    std::function<gp_Pnt(double, double)> map;
    bool mirrored = false;
    gp_Trsf place;               // where the flat piece has been moved to
    int piece = -1;
  };
  std::vector<Flat> all;
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(shape, TopAbs_FACE, faces);
  std::vector<int> index(std::size_t(faces.Extent()) + 1, -1);
  for (int i = 1; i <= faces.Extent(); ++i) {
    Flat f;
    f.face = TopoDS::Face(faces(i));
    try {
      f.laid = TopoDS::Face(TopExp_Explorer(unrollSrf(f.face), TopAbs_FACE).Current());
      TopLoc_Location loc;
      Handle(Geom_Surface) g = BRep_Tool::Surface(f.face, loc);
      if (auto rt = Handle(Geom_RectangularTrimmedSurface)::DownCast(g)) g = rt->BasisSurface();
      f.map = flatMap(g);
    } catch (const Standard_Failure&) {
      if (skipped) ++*skipped;
      continue;
    } catch (const GeometryError&) {
      if (skipped) ++*skipped;
      continue;
    }
    if (f.map) {
      // Turned over if laying it flat would show its back.
      double u0, u1, v0, v1;
      BRepTools::UVBounds(f.face, u0, u1, v0, v1);
      const double u = (u0 + u1) / 2, v = (v0 + v1) / 2, h = 1e-5 * std::max(1.0, u1 - u0), w = 1e-5 * std::max(1.0, v1 - v0);
      const gp_Vec du(f.map(u - h, v), f.map(u + h, v)), dv(f.map(u, v - w), f.map(u, v + w));
      f.mirrored = (du.Crossed(dv).Z() < 0) != (f.face.Orientation() == TopAbs_REVERSED);
      if (f.mirrored) {
        gp_Trsf m;
        m.SetMirror(gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)));   // x to -x, as onFlat does
        f.laid = TopoDS::Face(BRepBuilderAPI_Transform(f.laid, m, true).Shape());
      }
    }
    index[std::size_t(i)] = int(all.size());
    all.push_back(f);
  }
  TopTools_IndexedDataMapOfShapeListOfShape of;
  TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, of);
  // Where the ends of an edge lie on a flat piece.
  auto onFlat = [](const Flat& f, const TopoDS_Edge& e, gp_Pnt& a, gp_Pnt& b) {
    double first, last;
    Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(e, f.face, first, last);
    if (pc.IsNull()) return false;
    auto at = [&](double t) {
      const gp_Pnt2d q = pc->Value(t);
      gp_Pnt p = f.map(q.X(), q.Y());
      if (f.mirrored) p.SetX(-p.X());
      return p.Transformed(f.place);
    };
    a = at(first), b = at(last);
    return true;
  };
  auto overlaps = [&](const Flat& f, const TopoDS_Shape& moved) {
    const BBox box = geom::boundingBox(moved);
    for (auto& g : all) {
      if (g.piece != f.piece) continue;
      const TopoDS_Shape other = BRepBuilderAPI_Transform(g.laid, g.place, true).Shape();
      const BBox o = geom::boundingBox(other);
      if (o.min.x > box.max.x || box.min.x > o.max.x || o.min.y > box.max.y || box.min.y > o.max.y) continue;
      BRepAlgoAPI_Common both(moved, other);
      if (both.IsDone() && geom::area(both.Shape()) > 1e-4 * geom::area(moved)) return true;
    }
    return false;
  };
  // Grow each flat piece from its largest face, hinging the neighbours round their shared edges.
  std::vector<std::size_t> order(all.size());
  for (std::size_t i = 0; i < all.size(); ++i) order[i] = i;
  std::vector<double> size;
  for (auto& f : all) size.push_back(geom::area(f.laid));
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return size[a] > size[b]; });
  int pieces = 0;
  for (std::size_t start : order) {
    if (all[start].piece >= 0) continue;
    all[start].piece = pieces;
    std::vector<std::size_t> grown{start};
    for (std::size_t n = 0; n < grown.size(); ++n) {
      const Flat from = all[grown[n]];
      if (!from.map) continue;
      for (TopExp_Explorer x(from.face, TopAbs_EDGE); x.More(); x.Next()) {
        const TopoDS_Edge e = TopoDS::Edge(x.Current());
        if (BRep_Tool::Degenerated(e) || !of.Contains(e)) continue;
        for (TopTools_ListOfShape::Iterator it(of.FindFromKey(e)); it.More(); it.Next()) {
          const int j = index[std::size_t(faces.FindIndex(it.Value()))];
          if (j < 0 || all[std::size_t(j)].piece >= 0 || !all[std::size_t(j)].map) continue;
          Flat to = all[std::size_t(j)];
          gp_Pnt a0, a1, b0, b1;
          if (!onFlat(from, e, a0, a1) || !onFlat(to, e, b0, b1)) continue;
          if (a0.Distance(a1) < 1e-7 || b0.Distance(b1) < 1e-7) continue;   // a closed edge says nothing about the turn
          gp_Trsf turn;
          turn.SetRotation(gp_Ax1(b0, gp_Dir(0, 0, 1)), std::atan2(a1.Y() - a0.Y(), a1.X() - a0.X()) - std::atan2(b1.Y() - b0.Y(), b1.X() - b0.X()));
          gp_Trsf slide;
          slide.SetTranslation(b0, a0);
          to.place = slide * turn;
          to.piece = pieces;
          if (overlaps(to, BRepBuilderAPI_Transform(to.laid, to.place, true).Shape())) continue;
          all[std::size_t(j)] = to;
          grown.push_back(std::size_t(j));
        }
      }
    }
    ++pieces;
  }
  std::vector<TopoDS_Shape> out;
  for (int p = 0; p < pieces; ++p) {
    BRepBuilderAPI_Sewing sew(1e-4);
    std::vector<TopoDS_Shape> flat;
    for (auto& f : all)
      if (f.piece == p) flat.push_back(BRepBuilderAPI_Transform(f.laid, f.place, true).Shape()), sew.Add(flat.back());
    if (flat.size() == 1) {
      out.push_back(flat.front());
      continue;
    }
    sew.Perform();
    out.push_back(sew.SewedShape());
  }
  require(!out.empty(), "nothing here unrolls exactly (only flat, cylindrical and conical faces do)");
  if (carry) {
    const double near = 1e-6 * std::max(1.0, geom::boundingBox(shape).diagonal()) + 1e-4;
    for (auto& k : *carry) {
      k.flat.clear();
      std::size_t last = all.size();   // the face the point before lay on
      gp_Pnt2d before;                 // and where on it: round a full turn the seam is taken the near way
      for (const Vec3& p : k.along) {
        // The face it lies on; the one before first, so that a point on a shared edge stays with it.
        std::size_t on = all.size();
        gp_Pnt2d uv;
        auto lies = [&](std::size_t i) {
          if (!all[i].map) return false;
          TopLoc_Location loc;
          Handle(Geom_Surface) g = BRep_Tool::Surface(all[i].face, loc);
          const gp_Pnt q = P(p).Transformed(loc.Transformation().Inverted());
          GeomAPI_ProjectPointOnSurf proj(q, g);
          for (int s = 1; s <= proj.NbPoints(); ++s) {
            if (proj.Distance(s) > near) continue;
            double u, v;
            proj.Parameters(s, u, v);
            double u0, u1, v0, v1;
            BRepTools::UVBounds(all[i].face, u0, u1, v0, v1);
            if (g->IsUPeriodic()) {
              const double turn = g->UPeriod();
              while (u < u0 - 1e-6) u += turn;
              while (u > u1 + 1e-6) u -= turn;
              if (i == last)   // a point on the seam belongs to the side the curve is on
                for (double other : {u - turn, u + turn})
                  if (other > u0 - 1e-6 && other < u1 + 1e-6 && std::abs(other - before.X()) < std::abs(u - before.X())) u = other;
            }
            BRepClass_FaceClassifier in(all[i].face, gp_Pnt2d(u, v), 1e-6);
            if (in.State() != TopAbs_IN && in.State() != TopAbs_ON) continue;
            uv = gp_Pnt2d(u, v);
            return true;
          }
          return false;
        };
        if (last < all.size() && lies(last)) on = last;
        for (std::size_t i = 0; on == all.size() && i < all.size(); ++i)
          if (lies(i)) on = i;
        if (on == all.size()) {
          last = all.size();
          continue;
        }
        const auto& f = all[on];
        gp_Pnt flat = f.map(uv.X(), uv.Y());
        if (f.mirrored) flat.SetX(-flat.X());
        flat.Transform(f.place);
        // A new run where the pieces part, or a faces' hinge is not between them.
        bool fresh = k.flat.empty() || last == all.size() || k.flat.back().first != f.piece;
        if (!fresh && k.flat.back().second.size() > 1) {
          const auto& run = k.flat.back().second;
          fresh = (toVec(flat) - run.back()).length() > 4 * (run.back() - run[run.size() - 2]).length() + near;
        }
        if (fresh) k.flat.push_back({f.piece, {}});
        k.flat.back().second.push_back(toVec(flat));
        last = on, before = uv;
      }
    }
  }
  if (labels)
    for (auto& f : all) {
      if (!f.map) continue;
      for (TopExp_Explorer x(f.face, TopAbs_EDGE); x.More(); x.Next()) {
        const TopoDS_Edge e = TopoDS::Edge(x.Current());
        if (BRep_Tool::Degenerated(e)) continue;
        double first, last;
        Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(e, f.face, first, last);
        if (pc.IsNull()) continue;
        const gp_Pnt2d q = pc->Value((first + last) / 2);
        gp_Pnt flat = f.map(q.X(), q.Y());
        if (f.mirrored) flat.SetX(-flat.X());
        flat.Transform(f.place);
        const BRepAdaptor_Curve c(e);
        labels->push_back({e, toVec(c.Value((c.FirstParameter() + c.LastParameter()) / 2)), toVec(flat), f.piece});
      }
    }
  return out;
}

std::vector<std::pair<Vec3, Vec3>> curvatureComb(const TopoDS_Shape& curve, int samples, double scale) {
  std::vector<std::pair<Vec3, Vec3>> out;
  BRepAdaptor_CompCurve c(toWire(curve));
  double a = c.FirstParameter(), b = c.LastParameter();
  for (int i = 0; i <= samples; ++i) {
    double t = a + (b - a) * i / samples;
    gp_Pnt p;
    gp_Vec d1, d2;
    c.D2(t, p, d1, d2);
    double l = d1.Magnitude();
    if (l < 1e-12) continue;
    gp_Vec k = d1.Crossed(d2);
    double kappa = k.Magnitude() / (l * l * l);
    if (kappa < 1e-12) {
      out.push_back({toVec(p), toVec(p)});
      continue;
    }
    // Direction from the curve towards its centre of curvature, drawn outwards (away from the centre), as Rhino does.
    gp_Vec nrm = d1.Crossed(k);
    nrm.Normalize();
    out.push_back({toVec(p), toVec(p) + toVec(nrm) * (kappa * 1000.0 * scale)});
  }
  return out;
}

// ---------------------------------------------------------------- fourth set
TopoDS_Shape untrimAll(const TopoDS_Shape& s) {
  TopoDS_Compound c;
  BRep_Builder b;
  b.MakeCompound(c);
  int n = 0;
  for (TopExp_Explorer f(s, TopAbs_FACE); f.More(); f.Next(), ++n) b.Add(c, untrim(f.Current()));
  require(n > 0, "pick surfaces or polysurfaces");
  if (n == 1) return untrim(TopExp_Explorer(s, TopAbs_FACE).Current());
  // Faces that still meet are joined again.
  BRepBuilderAPI_Sewing sew(1e-6);
  for (TopExp_Explorer f(c, TopAbs_FACE); f.More(); f.Next()) sew.Add(f.Current());
  sew.Perform();
  return sew.SewedShape().IsNull() ? TopoDS_Shape(c) : sew.SewedShape();
}

TopoDS_Shape rebuildUV(const TopoDS_Shape& s, int uCount, int vCount, int degree) {
  require(uCount > degree && vCount > degree && degree >= 1 && degree <= 11, "point counts must be more than the degree");
  require(uCount <= 1000 && vCount <= 1000, "use at most 1000 points each way");
  const TopoDS_Face f = onlyFace(s);
  const Ground a = groundOf(f, degree);
  // Sample densely, then fit with exactly the requested number of control points each way.
  return onGround(f, a, evenSurface(a, gridOf(a, fitSamples(uCount), fitSamples(vCount)), uCount, vCount, degree));
}

TopoDS_Shape mergeAllEdges(const TopoDS_Shape& s) {
  ShapeUpgrade_UnifySameDomain u(s, Standard_True, Standard_False, Standard_True);
  u.Build();
  return u.Shape();
}

TopoDS_Shape rebuildEdges(const TopoDS_Shape& s) {
  TopoDS_Shape c = BRepBuilderAPI_Copy(s).Shape();
  BRepLib::BuildCurves3d(c);
  BRepLib::SameParameter(c, 1e-5, Standard_True);
  ShapeFix_Shape fix(c);
  fix.Perform();
  return fix.Shape();
}

namespace {
Handle(Geom2d_Curve) affineUV(const Handle(Geom2d_Curve)& pc, double first, double last, double a, double b, double c, double d);

// A surface's (u, v) area and how long it is each way, so that flat drawings of it come out at their real size.
struct UVSpace {
  double u0 = 0, u1 = 1, v0 = 0, v1 = 1, lu = 1, lv = 1;
};
UVSpace uvSpace(const TopoDS_Face& f) {
  const Handle(Geom_Surface) g = BRep_Tool::Surface(f);
  UVSpace s;
  g->Bounds(s.u0, s.u1, s.v0, s.v1);
  double a, b, c, d;
  BRepTools::UVBounds(f, a, b, c, d);
  if (Precision::IsInfinite(s.u0) || Precision::IsInfinite(s.u1)) s.u0 = a, s.u1 = b;
  if (Precision::IsInfinite(s.v0) || Precision::IsInfinite(s.v1)) s.v0 = c, s.v1 = d;
  auto length = [](const Handle(Geom_Curve)& iso, double from, double to) {
    GeomAdaptor_Curve curve(iso, from, to);
    return GCPnts_AbscissaPoint::Length(curve, 1e-7);
  };
  s.lu = length(g->VIso(0.5 * (s.v0 + s.v1)), s.u0, s.u1);
  s.lv = length(g->UIso(0.5 * (s.u0 + s.u1)), s.v0, s.v1);
  if (s.lu < 1e-9) s.lu = s.u1 - s.u0;
  if (s.lv < 1e-9) s.lv = s.v1 - s.v0;
  return s;
}
}  // namespace

std::vector<TopoDS_Shape> createUVCrv(const TopoDS_Shape& surface) {
  TopoDS_Face f = TopoDS::Face(firstFace(surface).Oriented(TopAbs_FORWARD));
  std::vector<TopoDS_Shape> out;
  Handle(Geom_Plane) xy = new Geom_Plane(gp::XOY());
  const UVSpace s = uvSpace(f);
  const double ku = s.lu / (s.u1 - s.u0), kv = s.lv / (s.v1 - s.v0);
  for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) {
    BRepBuilderAPI_MakeWire mw;
    for (BRepTools_WireExplorer we(TopoDS::Wire(w.Current()), f); we.More(); we.Next()) {
      double a, b;
      Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(we.Current(), f, a, b);
      if (pc.IsNull()) continue;
      const Handle(Geom2d_Curve) flat = affineUV(pc, a, b, ku, -s.u0 * ku, kv, -s.v0 * kv);
      TopoDS_Edge e = BRepBuilderAPI_MakeEdge(flat, xy, flat->FirstParameter(), flat->LastParameter()).Edge();
      BRepLib::BuildCurves3d(e);
      if (we.Current().Orientation() == TopAbs_REVERSED) e.Reverse();
      mw.Add(e);
    }
    if (mw.IsDone()) out.push_back(mw.Wire());
  }
  require(!out.empty(), "this surface has no trim curves");
  return out;
}

std::pair<double, double> evaluateUV(const TopoDS_Shape& surface, const Vec3& p) {
  TopoDS_Face f = nearestFace(surface, p);
  ShapeAnalysis_Surface sas(BRep_Tool::Surface(f));
  gp_Pnt2d uv = sas.ValueOfUV(P(p), 1e-7);
  return {uv.X(), uv.Y()};
}

namespace {
// A cubic surface through rows of points: it passes point (i, j) at the parameters u[i], v[j].
Handle(Geom_BSplineSurface) throughGrid(const TColgp_Array2OfPnt& g, const std::vector<double>& u, const std::vector<double>& v) {
  const int nu = int(u.size()), nv = int(v.size()), qu = std::min(3, nu - 1), qv = std::min(3, nv - 1);
  const auto ku = nurbs::throughKnots(qu, u), kv = nurbs::throughKnots(qv, v);
  const auto mu = nurbs::toPoints(qu, ku, u), mv = nurbs::toPoints(qv, kv, v);
  std::vector<std::vector<Vec3>> half(u.size(), std::vector<Vec3>(v.size()));
  for (int i = 0; i < nu; ++i)
    for (int j = 0; j < nv; ++j)
      for (int k = 0; k < nu; ++k) half[std::size_t(i)][std::size_t(j)] += occ::toVec(g.Value(g.LowerRow() + k, g.LowerCol() + j)) * mu[std::size_t(i)][std::size_t(k)];
  TColgp_Array2OfPnt poles(1, nu, 1, nv);
  for (int i = 0; i < nu; ++i)
    for (int j = 0; j < nv; ++j) {
      Vec3 p;
      for (int k = 0; k < nv; ++k) p += half[std::size_t(i)][std::size_t(k)] * mv[std::size_t(j)][std::size_t(k)];
      poles.SetValue(i + 1, j + 1, P(p));
    }
  auto split = [](const std::vector<double>& t, std::vector<double>& k, std::vector<int>& m) {
    for (double x : t)
      if (k.empty() || x > k.back() + 1e-12) k.push_back(x), m.push_back(1);
      else ++m.back();
  };
  std::vector<double> a, b;
  std::vector<int> am, bm;
  split(ku, a, am), split(kv, b, bm);
  TColStd_Array1OfReal uk(1, int(a.size())), vk(1, int(b.size()));
  TColStd_Array1OfInteger um(1, int(a.size())), vm(1, int(b.size()));
  for (std::size_t i = 0; i < a.size(); ++i) uk.SetValue(int(i) + 1, a[i]), um.SetValue(int(i) + 1, am[i]);
  for (std::size_t i = 0; i < b.size(); ++i) vk.SetValue(int(i) + 1, b[i]), vm.SetValue(int(i) + 1, bm[i]);
  return new Geom_BSplineSurface(poles, uk, vk, um, vm, qu, qv);
}
std::vector<double> evenly(int n) {
  std::vector<double> t;
  for (int i = 0; i < n; ++i) t.push_back(double(i) / (n - 1));
  return t;
}
}  // namespace

TopoDS_Shape srfPtGrid(const std::vector<Vec3>& points, int rows) {
  require(rows >= 2, "the grid needs two or more rows");
  require(points.size() % std::size_t(rows) == 0, "the number of points must be a multiple of the rows");
  int cols = int(points.size()) / rows;
  require(cols >= 2, "the grid needs two or more points in each row");
  TColgp_Array2OfPnt grid(1, rows, 1, cols);
  for (int r = 0; r < rows; ++r)
    for (int c = 0; c < cols; ++c) grid.SetValue(r + 1, c + 1, P(points[std::size_t(r * cols + c)]));
  // Parameters by the mean distance between neighbours.
  auto by = [&](int n, int m, auto at) {
    std::vector<double> t{0};
    for (int i = 1; i < n; ++i) {
      double d = 0;
      for (int j = 0; j < m; ++j) d += (at(i, j) - at(i - 1, j)).length();
      t.push_back(t.back() + d);
    }
    require(t.back() > 0, "the points lie on each other");
    for (double& x : t) x /= t.back();
    for (int i = 1; i < n; ++i) require(t[std::size_t(i)] > t[std::size_t(i - 1)] + 1e-9, "two rows of points lie on each other");
    return t;
  };
  const auto u = by(rows, cols, [&](int i, int j) { return points[std::size_t(i * cols + j)]; });
  const auto v = by(cols, rows, [&](int j, int i) { return points[std::size_t(i * cols + j)]; });
  return BRepBuilderAPI_MakeFace(throughGrid(grid, u, v), Precision::Confusion()).Face();
}

namespace {
// A clamped, uniform B-spline surface whose control points are the grid (degree capped by the point count).
Handle(Geom_BSplineSurface) polesSurface(const TColgp_Array2OfPnt& grid, int degU, int degV) {
  int nu = grid.ColLength(), nv = grid.RowLength();
  int du = std::max(1, std::min(degU, nu - 1)), dv = std::max(1, std::min(degV, nv - 1));
  auto knots = [](int count, int degree, TColStd_Array1OfReal& k, TColStd_Array1OfInteger& m) {
    int distinct = count - degree + 1;
    k.Resize(1, distinct, false);
    m.Resize(1, distinct, false);
    for (int i = 1; i <= distinct; ++i) {
      k.SetValue(i, double(i - 1) / (distinct - 1));
      m.SetValue(i, (i == 1 || i == distinct) ? degree + 1 : 1);
    }
  };
  TColStd_Array1OfReal uk(1, 2), vk(1, 2);
  TColStd_Array1OfInteger um(1, 2), vm(1, 2);
  knots(nu, du, uk, um);
  knots(nv, dv, vk, vm);
  return new Geom_BSplineSurface(grid, uk, vk, um, vm, du, dv);
}
}  // namespace

TopoDS_Shape heightfield(const std::string& imagePath, const Plane& on, double width, double depth, double height,
                         int samplesU, int samplesV) {
  require(samplesU >= 2 && samplesV >= 2 && samplesU <= 400 && samplesV <= 400, "use 2 to 400 samples each way");
  int w = 0, h = 0, n = 0;
  unsigned char* px = stbi_load(imagePath.c_str(), &w, &h, &n, 1);
  require(px != nullptr, "could not read that image (PNG, JPG, BMP or TGA)");
  auto grey = [&](double fx, double fy) {
    // Bilinear brightness 0..1; image row 0 is the top, which goes to the far (+y) side.
    double x = std::clamp(fx, 0.0, 1.0) * (w - 1), y = (1.0 - std::clamp(fy, 0.0, 1.0)) * (h - 1);
    int x0 = int(x), y0 = int(y), x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    double tx = x - x0, ty = y - y0;
    auto at = [&](int xx, int yy) { return px[std::size_t(yy) * w + xx] / 255.0; };
    return (at(x0, y0) * (1 - tx) + at(x1, y0) * tx) * (1 - ty) + (at(x0, y1) * (1 - tx) + at(x1, y1) * tx) * ty;
  };
  TColgp_Array2OfPnt grid(1, samplesU, 1, samplesV);
  for (int i = 0; i < samplesU; ++i)
    for (int j = 0; j < samplesV; ++j) {
      double fx = double(i) / (samplesU - 1), fy = double(j) / (samplesV - 1);
      grid.SetValue(i + 1, j + 1, P(on.toWorld(fx * width, fy * depth) + on.normal() * (grey(fx, fy) * height)));
    }
  stbi_image_free(px);
  // As in other modellers, the samples become the surface's control points rather than points to pass
  // through: a fit through a sharp image overshoots wildly, while a control net stays inside 0..height.
  Handle(Geom_BSplineSurface) bs = polesSurface(grid, 3, 3);
  return BRepBuilderAPI_MakeFace(bs, Precision::Confusion()).Face();
}


// ---------------------------------------------------------------- fifth set
TopoDS_Shape srfControlPtGrid(const std::vector<Vec3>& points, int rows, int degree) {
  require(rows >= 2, "use at least 2 rows");
  require(points.size() % rows == 0, "the point count must be a whole number of rows");
  int cols = int(points.size()) / rows;
  require(cols >= 2, "each row needs at least 2 points");
  TColgp_Array2OfPnt grid(1, cols, 1, rows);
  for (int r = 0; r < rows; ++r)
    for (int c = 0; c < cols; ++c) grid.SetValue(c + 1, r + 1, P(points[r * cols + c]));
  return BRepBuilderAPI_MakeFace(polesSurface(grid, degree, degree), Precision::Confusion()).Face();
}

double naturalLength(const TopoDS_Shape& s, bool vDirection) {
  TopoDS_Edge e;
  if (singleEdge(s, e)) return geom::length(e);
  TopoDS_Face f = firstFace(s);
  double u0, u1, v0, v1;
  BRepTools::UVBounds(f, u0, u1, v0, v1);
  Handle(Geom_Surface) g = BRep_Tool::Surface(f);
  Handle(Geom_Curve) iso = vDirection ? g->UIso(0.5 * (u0 + u1)) : g->VIso(0.5 * (v0 + v1));
  GeomAdaptor_Curve ac(iso, vDirection ? v0 : u0, vDirection ? v1 : u1);
  return GCPnts_AbscissaPoint::Length(ac, 1e-7);
}

namespace {
// u' = a u + b, v' = c v + d on a 2D curve, exactly, by moving its control points.
Handle(Geom2d_Curve) affineUV(const Handle(Geom2d_Curve)& pc, double first, double last, double a, double b, double c,
                              double d) {
  Handle(Geom2d_BSplineCurve) bs = Geom2dConvert::CurveToBSplineCurve(new Geom2d_TrimmedCurve(pc, first, last));
  for (int i = 1; i <= bs->NbPoles(); ++i) {
    gp_Pnt2d q = bs->Pole(i);
    bs->SetPole(i, gp_Pnt2d(a * q.X() + b, c * q.Y() + d));
  }
  return bs;
}

// The same trims on a new surface whose (u, v) are an affine map of the old ones.
TopoDS_Face retrimOn(const TopoDS_Face& f, const Handle(Geom_Surface)& ns, double a, double b, double c, double d) {
  TopoDS_Face fwd = TopoDS::Face(f.Oriented(TopAbs_FORWARD));
  TopoDS_Wire outer = ShapeAnalysis::OuterWire(fwd);
  auto rebuildWire = [&](const TopoDS_Wire& w) {
    BRepBuilderAPI_MakeWire mw;
    for (BRepTools_WireExplorer we(w, fwd); we.More(); we.Next()) {
      double p0, p1;
      Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(we.Current(), fwd, p0, p1);
      require(!pc.IsNull(), "a trim edge has no curve on the surface");
      Handle(Geom2d_Curve) npc = affineUV(pc, p0, p1, a, b, c, d);
      TopoDS_Edge ne = BRepBuilderAPI_MakeEdge(npc, ns, npc->FirstParameter(), npc->LastParameter()).Edge();
      if (we.Current().Orientation() == TopAbs_REVERSED) ne.Reverse();
      mw.Add(ne);
    }
    require(mw.IsDone(), "could not rebuild a trim loop");
    return mw.Wire();
  };
  BRepBuilderAPI_MakeFace mf(ns, rebuildWire(outer));
  for (TopExp_Explorer w(fwd, TopAbs_WIRE); w.More(); w.Next())
    if (!w.Current().IsSame(outer)) mf.Add(rebuildWire(TopoDS::Wire(w.Current())));
  require(mf.IsDone(), "could not rebuild the trimmed surface");
  TopoDS_Face nf = mf.Face();
  BRepLib::BuildCurves3d(nf);
  ShapeFix_Face fix(nf);
  fix.Perform();
  nf = fix.Face();
  if (f.Orientation() == TopAbs_REVERSED) nf.Reverse();
  return nf;
}

void rescaleKnots(TColStd_Array1OfReal& k, double lo, double hi) {
  double a = k(k.Lower()), b = k(k.Upper());
  for (int i = k.Lower(); i <= k.Upper(); ++i) k(i) = lo + (k(i) - a) * (hi - lo) / (b - a);
}
}  // namespace

TopoDS_Shape reparameterize(const TopoDS_Shape& s, double u0, double u1, double v0, double v1) {
  require(u1 > u0 && v1 > v0, "the end of each domain must be greater than its start");
  TopoDS_Edge e;
  if (singleEdge(s, e)) {
    auto bs = edgeNurbs(e);
    require(!bs.IsNull(), "this curve has no NURBS form");
    TColStd_Array1OfReal k(1, bs->NbKnots());
    bs->Knots(k);
    rescaleKnots(k, u0, u1);
    bs->SetKnots(k);
    return BRepBuilderAPI_MakeEdge(bs).Edge();
  }
  TopoDS_Face f;
  require(singleFace(s, f), "reparameterize one curve or one surface at a time");
  auto bs = faceNurbs(f);
  require(!bs.IsNull(), "this surface has no NURBS form");
  double a0, a1, b0, b1;
  bs->Bounds(a0, a1, b0, b1);
  TColStd_Array1OfReal uk(1, bs->NbUKnots()), vk(1, bs->NbVKnots());
  bs->UKnots(uk);
  bs->VKnots(vk);
  rescaleKnots(uk, u0, u1);
  rescaleKnots(vk, v0, v1);
  bs->SetUKnots(uk);
  bs->SetVKnots(vk);
  double a = (u1 - u0) / (a1 - a0), c = (v1 - v0) / (b1 - b0);
  return retrimOn(f, bs, a, u0 - a * a0, c, v0 - c * b0);
}

TopoDS_Shape applyCrv(const TopoDS_Shape& curve, const TopoDS_Shape& surface) {
  TopoDS_Face f = firstFace(surface);
  Handle(Geom_Surface) g = BRep_Tool::Surface(f);
  const UVSpace s = uvSpace(f);
  // Piece by piece, so that corners stay sharp.
  auto wrapped = [&](const TopoDS_Shape& piece) {
    const int N = 80;
    auto pts = sample(piece, N);
    TColgp_Array1OfPnt2d uv(1, N);
    for (int i = 0; i < N; ++i) {
      const double x = pts[i].x, y = pts[i].y;
      require(x >= -1e-6 * (1 + s.lu) && x <= s.lu * (1 + 1e-6) + 1e-6 && y >= -1e-6 * (1 + s.lv) && y <= s.lv * (1 + 1e-6) + 1e-6,
              "the curve leaves the surface's area; CreateUVCrv shows that area");
      uv.SetValue(i + 1, gp_Pnt2d(s.u0 + x * (s.u1 - s.u0) / s.lu, s.v0 + y * (s.v1 - s.v0) / s.lv));
    }
    Geom2dAPI_PointsToBSpline fit(uv, 3, 8, GeomAbs_C2, 1e-6);
    require(fit.IsDone(), "could not fit the curve on the surface");
    TopoDS_Edge ed = BRepBuilderAPI_MakeEdge(fit.Curve(), g).Edge();
    BRepLib::BuildCurves3d(ed);
    return ed;
  };
  std::vector<TopoDS_Shape> pieces;
  for (TopExp_Explorer e(curve, TopAbs_EDGE); e.More(); e.Next()) pieces.push_back(e.Current());
  require(!pieces.empty(), "pick curves");
  if (pieces.size() == 1) return wrapped(curve);
  Handle(TopTools_HSequenceOfShape) edges = new TopTools_HSequenceOfShape, wires;
  for (auto& p : pieces) edges->Append(wrapped(p));
  ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1e-6 * std::max(1.0, diag(surface)), false, wires);
  require(wires->Length() == 1, "the pieces of the curve do not meet on the surface");
  return wires->Value(1);
}

TopoDS_Shape curveThroughSrfControlPt(const TopoDS_Shape& surface, const Vec3& near, bool vDirection) {
  TopoDS_Face f = nearestFace(surface, near);
  auto bs = faceNurbs(f);
  require(!bs.IsNull(), "this surface has no control points");
  int bi = 1, bj = 1;
  double bd = 1e300;
  for (int i = 1; i <= bs->NbUPoles(); ++i)
    for (int j = 1; j <= bs->NbVPoles(); ++j) {
      double d = (toVec(bs->Pole(i, j)) - near).length();
      if (d < bd) bd = d, bi = i, bj = j;
    }
  int n = vDirection ? bs->NbVPoles() : bs->NbUPoles();
  Handle(TColgp_HArray1OfPnt) pts = new TColgp_HArray1OfPnt(1, n);
  for (int k = 1; k <= n; ++k) pts->SetValue(k, vDirection ? bs->Pole(bi, k) : bs->Pole(k, bj));
  GeomAPI_Interpolate it(pts, false, 1e-7);
  it.Perform();
  require(it.IsDone(), "could not make a curve through those control points");
  return BRepBuilderAPI_MakeEdge(it.Curve()).Edge();
}

TopoDS_Shape shrinkTrimmedSrfToEdge(const TopoDS_Shape& s) {
  // As ShrinkTrimmedSrf, but planes, cylinders and other analytic surfaces are cut down too.
  TopTools_IndexedMapOfShape all;
  TopExp::MapShapes(s, TopAbs_FACE, all);
  if (all.Extent() > 1) {
    // A polysurface is shrunk where it stands, so every face keeps its edges and stays joined.
    const TopoDS_Shape copy = BRepBuilderAPI_Copy(s).Shape();
    const TopoDS_Shape made = BRepBuilderAPI_NurbsConvert(copy, true).Shape();
    // Faces may lie on one surface (a split face): it is cut to what all of them need together.
    std::vector<std::pair<Handle(Geom_BSplineSurface), std::array<double, 4>>> need;
    for (TopExp_Explorer e(made, TopAbs_FACE); e.More(); e.Next()) {
      const TopoDS_Face f = TopoDS::Face(e.Current());
      TopLoc_Location loc;
      Handle(Geom_BSplineSurface) bs = Handle(Geom_BSplineSurface)::DownCast(BRep_Tool::Surface(f, loc));
      if (bs.IsNull()) continue;
      std::array<double, 4> b{};
      BRepTools::UVBounds(f, b[0], b[1], b[2], b[3]);
      auto it = std::find_if(need.begin(), need.end(), [&](auto& n) { return n.first == bs; });
      if (it == need.end()) need.push_back({bs, b});
      else
        it->second = {std::min(it->second[0], b[0]), std::max(it->second[1], b[1]), std::min(it->second[2], b[2]),
                      std::max(it->second[3], b[3])};
    }
    for (auto& [bs, b] : need) {
      auto [u0, u1, v0, v1] = b;
      double a0, a1, b0, b1;
      bs->Bounds(a0, a1, b0, b1);
      if (bs->IsUPeriodic()) u1 = std::min(u1, u0 + bs->UPeriod());
      else u0 = std::max(u0, a0), u1 = std::min(u1, a1);
      if (bs->IsVPeriodic()) v1 = std::min(v1, v0 + bs->VPeriod());
      else v0 = std::max(v0, b0), v1 = std::min(v1, b1);
      bs->Segment(u0, u1, v0, v1);
    }
    return made;
  }
  TopoDS_Face f = firstFace(s);
  auto bs = faceNurbs(f);
  require(!bs.IsNull(), "this surface has no NURBS form");
  double u0, u1, v0, v1;
  BRepTools::UVBounds(f, u0, u1, v0, v1);
  double a0, a1, b0, b1;
  bs->Bounds(a0, a1, b0, b1);
  u0 = std::max(u0, a0), u1 = std::min(u1, a1), v0 = std::max(v0, b0), v1 = std::min(v1, b1);
  bs->Segment(u0, u1, v0, v1);
  return retrimOn(f, bs, 1, 0, 1, 0);
}

TopoDS_Shape splitFace(const TopoDS_Shape& owner, const TopoDS_Shape& face, const std::vector<TopoDS_Shape>& curves,
                       const Vec3& direction) {
  require(!curves.empty(), "pick cutting curves");
  TopoDS_Face target = TopoDS::Face(face);
  Bnd_Box box;
  BRepBndLib::Add(owner, box);
  double size = std::sqrt(box.SquareExtent()) + 1;
  Vec3 dir = direction.normalized();
  BRepFeat_SplitShape split(owner);
  int added = 0;
  for (auto& c : curves) {
    // A cutting sheet: the curve pushed through the whole object along the direction.
    gp_Trsf back;
    back.SetTranslation(gp_Vec(P(dir * -size).XYZ()));
    TopoDS_Shape start = BRepBuilderAPI_Transform(c, back, true).Shape();
    TopoDS_Shape sheet = BRepPrimAPI_MakePrism(start, gp_Vec(P(dir * (2 * size)).XYZ())).Shape();
    BRepAlgoAPI_Section sec(target, sheet, false);
    sec.ComputePCurveOn1(true);
    sec.Approximation(true);
    sec.Build();
    require(sec.IsDone(), "could not cut that face");
    for (TopExp_Explorer e(sec.Shape(), TopAbs_EDGE); e.More(); e.Next()) {
      split.Add(TopoDS::Edge(e.Current()), target);
      ++added;
    }
  }
  require(added > 0, "the curves don't cross that face along the view direction");
  split.Build();
  require(split.IsDone(), "could not split that face");
  return split.Shape();
}

TopoDS_Shape splitFaceAtIsocurves(const TopoDS_Shape& owner, const TopoDS_Shape& face, const std::vector<Vec3>& at, const std::string& direction) {
  require(!at.empty(), "pick a point on the face");
  TopTools_ListOfShape args, tools;
  args.Append(owner);
  for (auto& p : at)
    for (auto& e : extractIsocurve(face, p, direction, false, false)) tools.Append(e);
  require(!tools.IsEmpty(), "no line of the face runs through that point");
  BRepAlgoAPI_Splitter split;
  split.SetArguments(args);
  split.SetTools(tools);
  split.Build();
  require(split.IsDone() && !split.Shape().IsNull(), "could not split that face");
  TopoDS_Shape r = split.Shape();
  if (r.ShapeType() == TopAbs_COMPOUND)
    if (TopoDS_Iterator it(r); it.More()) {
      const TopoDS_Shape only = it.Value();
      it.Next();
      if (!it.More()) r = only;
    }
  TopTools_IndexedMapOfShape before, after;
  TopExp::MapShapes(owner, TopAbs_FACE, before);
  TopExp::MapShapes(r, TopAbs_FACE, after);
  require(after.Extent() > before.Extent(), "that line does not cut the face");
  return r;
}

TopoDS_Shape splitEdge(const TopoDS_Shape& owner, const TopoDS_Shape& edge, const Vec3& at) {
  TopoDS_Edge e = TopoDS::Edge(edge);
  BRepAdaptor_Curve c(e);
  double t0 = c.FirstParameter(), t1 = c.LastParameter();
  Extrema_ExtPC ext(P(at), c);
  require(ext.IsDone() && ext.NbExt() > 0, "pick a point on the edge");
  int best = 1;
  for (int i = 2; i <= ext.NbExt(); ++i)
    if (ext.SquareDistance(i) < ext.SquareDistance(best)) best = i;
  double t = ext.Point(best).Parameter();
  require(t > t0 + 1e-6 * (t1 - t0) && t < t1 - 1e-6 * (t1 - t0), "pick a point inside the edge, not at its end");
  TopoDS_Vertex v = BRepBuilderAPI_MakeVertex(c.Value(t)).Vertex();
  LocOpe_SplitShape sp(owner);
  sp.Add(v, t, e);
  BRepTools_ReShape rs;
  for (TopExp_Explorer x(owner, TopAbs_FACE); x.More(); x.Next()) {
    const auto& d = sp.DescendantShapes(x.Current());
    if (d.Extent() == 1 && !d.First().IsSame(x.Current())) rs.Replace(x.Current(), d.First());
  }
  for (TopExp_Explorer x(owner, TopAbs_EDGE, TopAbs_FACE); x.More(); x.Next()) {
    // a bare curve: replace the edge by its pieces
    const auto& d = sp.DescendantShapes(x.Current());
    if (d.Extent() > 1) {
      BRep_Builder b;
      TopoDS_Wire w;
      b.MakeWire(w);
      for (const auto& piece : d) b.Add(w, piece);
      rs.Replace(x.Current(), w);
    }
  }
  return rs.Apply(owner);
}

TopoDS_Shape mergeEdge(const TopoDS_Shape& owner) {
  ShapeUpgrade_UnifySameDomain u(owner, true, false, true);
  u.Build();
  return u.Shape();
}

TopoDS_Shape mergeEdge(const TopoDS_Shape& owner, const TopoDS_Shape& picked) {
  ShapeUpgrade_UnifySameDomain u(owner, true, false, true);
  TopTools_IndexedMapOfShape ends, all;
  TopExp::MapShapes(picked, TopAbs_VERTEX, ends);
  TopExp::MapShapes(owner, TopAbs_VERTEX, all);
  for (int i = 1; i <= all.Extent(); ++i)
    if (!ends.Contains(all(i))) u.KeepShape(all(i));
  u.Build();
  return u.Shape();
}

TopoDS_Shape deformInside(const TopoDS_Shape& s, const std::function<Vec3(const Vec3&)>& f, int refine) {
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(s, TopAbs_FACE, faces);
  if (faces.Extent() != 1) return {};
  const TopoDS_Face face = TopoDS::Face(faces(1));
  if (!fullRectangle(face)) return {};
  double u0, u1, v0, v1;
  BRepTools::UVBounds(face, u0, u1, v0, v1);
  Handle(Geom_BSplineSurface) b = GeomConvert::SurfaceToBSplineSurface(new Geom_RectangularTrimmedSurface(BRep_Tool::Surface(face), u0, u1, v0, v1));
  if (b->IsUPeriodic()) b->SetUNotPeriodic();
  if (b->IsVPeriodic()) b->SetVNotPeriodic();
  // Enough control points to follow the pull, at least a cubic each way.
  if (b->UDegree() < 3) b->IncreaseDegree(3, b->VDegree());
  if (b->VDegree() < 3) b->IncreaseDegree(b->UDegree(), 3);
  double a0, a1, c0, c1;
  b->Bounds(a0, a1, c0, c1);
  for (int i = 1; i < refine; ++i) {
    b->InsertUKnot(a0 + (a1 - a0) * i / refine, 1, (a1 - a0) * 1e-6, Standard_False);
    b->InsertVKnot(c0 + (c1 - c0) * i / refine, 1, (c1 - c0) * 1e-6, Standard_False);
  }
  const bool closedU = b->IsUClosed(), closedV = b->IsVClosed();
  const int n = b->NbUPoles(), m = b->NbVPoles();
  for (int i = 1; i <= n; ++i)
    for (int j = 1; j <= m; ++j) {
      if (!closedU && (i == 1 || i == n)) continue;
      if (!closedV && (j == 1 || j == m)) continue;
      b->SetPole(i, j, P(f(toVec(b->Pole(i, j)))));
    }
  return BRepBuilderAPI_MakeFace(Handle(Geom_Surface)(b), Precision::Confusion()).Face().Oriented(face.Orientation());
}

TopoDS_Shape drape(const std::vector<TopoDS_Shape>& targets, const Vec3& corner0, const Vec3& corner1, const Vec3& down,
                   int samplesU, int samplesV) {
  require(samplesU >= 2 && samplesV >= 2 && samplesU <= 300 && samplesV <= 300, "use 2 to 300 samples each way");
  require(!targets.empty(), "pick objects to drape over");
  Vec3 d = down.normalized();
  // Plane of the rectangle: perpendicular to the drape direction, through corner0.
  Vec3 ref = std::abs(d.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
  Vec3 ax = d.cross(ref).normalized(), ay = d.cross(ax).normalized();
  Vec3 diag = corner1 - corner0;
  double w = diag.dot(ax), h = diag.dot(ay);
  require(std::abs(w) > 1e-6 && std::abs(h) > 1e-6, "the two corners must span a rectangle");
  BRep_Builder b;
  TopoDS_Compound all;
  b.MakeCompound(all);
  for (auto& t : targets) b.Add(all, t);
  Bnd_Box box;
  BRepBndLib::Add(all, box);
  double size = std::sqrt(box.SquareExtent()) + 1;
  // Start rays above everything, then take the first hit; misses fall to the lowest hit level.
  Vec3 start0 = corner0 - d * size;
  TColgp_Array2OfPnt grid(1, samplesU, 1, samplesV);
  std::vector<std::vector<double>> depth(samplesU, std::vector<double>(samplesV, -1));
  double lowest = 0;
  bool anyHit = false;
  IntCurvesFace_ShapeIntersector inter;  // loaded once: it is the slow part
  inter.Load(all, 1e-6);
  std::vector<std::shared_ptr<const Mesh>> meshes;
  for (auto& t : targets)
    if (mesh::isMesh(t)) meshes.push_back(mesh::of(t));
  std::vector<std::array<Vec3, 3>> tris;
  for (auto& m : meshes)
    for (auto& t : mesh::triangles(*m)) tris.push_back({m->v[std::size_t(t[0])], m->v[std::size_t(t[1])], m->v[std::size_t(t[2])]});
  for (int i = 0; i < samplesU; ++i)
    for (int j = 0; j < samplesV; ++j) {
      work::check();
      Vec3 o = start0 + ax * (w * i / (samplesU - 1)) + ay * (h * j / (samplesV - 1));
      inter.Perform(gp_Lin(P(o), gp_Dir(d.x, d.y, d.z)), 0, 4 * size);
      double best = 1e300;
      if (inter.IsDone())
        for (int k = 1; k <= inter.NbPnt(); ++k) best = std::min(best, inter.WParameter(k));
      for (auto& t : tris) {  // Moller-Trumbore
        const Vec3 u = t[1] - t[0], v = t[2] - t[0], p = d.cross(v);
        const double det = u.dot(p);
        if (std::abs(det) < 1e-12) continue;
        const Vec3 s = o - t[0], q = s.cross(u);
        const double bu = s.dot(p) / det, bv = d.dot(q) / det, along = v.dot(q) / det;
        if (bu >= -1e-9 && bv >= -1e-9 && bu + bv <= 1 + 1e-9 && along > 0) best = std::min(best, along);
      }
      if (best < 1e300) {
        depth[i][j] = best;
        lowest = std::max(lowest, best);
        anyHit = true;
      }
    }
  require(anyHit, "nothing lies under that rectangle in the drape direction");
  // Misses hang down to the bottom of the objects, like a sheet reaching the floor.
  {
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    for (double x : {x0, x1})
      for (double y : {y0, y1})
        for (double z : {z0, z1}) lowest = std::max(lowest, (Vec3{x, y, z} - start0).dot(d));
  }
  for (int i = 0; i < samplesU; ++i)
    for (int j = 0; j < samplesV; ++j) {
      Vec3 o = start0 + ax * (w * i / (samplesU - 1)) + ay * (h * j / (samplesV - 1));
      grid.SetValue(i + 1, j + 1, P(o + d * (depth[i][j] < 0 ? lowest : depth[i][j])));
    }
  // The samples become control points, so the sheet never swings past the objects at a sudden drop.
  return BRepBuilderAPI_MakeFace(polesSurface(grid, 3, 3), Precision::Confusion()).Face();
}

TopoDS_Shape fitSrf(const TopoDS_Shape& s, int degree, double tolerance) {
  require(degree >= 1 && degree <= 11, "degree 1 to 11");
  require(tolerance > 0, "the tolerance must be more than zero");
  const TopoDS_Face f = onlyFace(s);
  const Ground a = groundOf(f, degree);
  const int M = 161, most = 80;
  const std::vector<Num> grid = gridOf(a, M, M);
  auto more = [](int n) { return std::max(n + 1, n * 5 / 4); };
  // The fewest control points that do along one direction, looking at that direction alone.
  auto enough = [&](const std::vector<Num>& rows, bool round) {
    for (int n = degree + 1; n <= most; n = more(n)) {
      const nurbs::Spline fit = evenFit(degree, n, round, rows);
      double worst = 0;
      for (int i = 0; i < M; ++i) {
        const Num x = fit.eval(evenPlace(round, i, M));
        const Num& y = rows[std::size_t(i)];
        for (std::size_t c = 0; c + 2 < x.size(); c += 3)
          worst = std::max(worst, Vec3{x[c] - y[c], x[c + 1] - y[c + 1], x[c + 2] - y[c + 2]}.length());
      }
      if (worst <= 0.5 * tolerance) return n;
    }
    return most + 1;
  };
  int nu = enough(grid, a.round[0]), nv = enough(transposed(grid), a.round[1]);
  // Then both together, measured between the places that were fitted.
  for (; nu <= most && nv <= most; nu = more(nu), nv = more(nv)) {
    const Handle(Geom_BSplineSurface) fit = evenSurface(a, grid, nu, nv, degree);
    double worst = 0;
    const int C = 90;
    for (int i = 0; i < C && worst <= tolerance; ++i)
      for (int j = 0; j < C; ++j) {
        const double u = a.u((i + 0.37) / C), v = a.v((j + 0.37) / C);
        worst = std::max(worst, fit->Value(u, v).Distance(a.g->Value(u, v)));
      }
    if (worst <= tolerance) return onGround(f, a, fit);
  }
  throw GeometryError("this surface has more detail than a fit of this degree can follow within that tolerance; allow more, or use another degree");
}

namespace {
SurfaceFrame frameOn(const TopoDS_Face& f, double u, double v) {
  Handle(Geom_Surface) g = BRep_Tool::Surface(f);
  gp_Pnt p;
  gp_Vec du, dv;
  g->D1(u, v, p, du, dv);
  require(du.Magnitude() > 1e-12 && dv.Magnitude() > 1e-12, "the surface has no direction there");
  gp_Vec n = du.Crossed(dv);
  if (f.Orientation() == TopAbs_REVERSED) n.Reverse();
  n.Normalize();
  gp_Vec x = du.Normalized();
  gp_Vec y = n.Crossed(x);
  return {toVec(p), toVec(gp_Pnt(x.XYZ())), toVec(gp_Pnt(y.XYZ())), toVec(gp_Pnt(n.XYZ()))};
}
}  // namespace

SurfaceFrame frameAt(const TopoDS_Shape& surface, const Vec3& near) {
  TopoDS_Face f = nearestFace(surface, near);
  ShapeAnalysis_Surface sas(BRep_Tool::Surface(f));
  gp_Pnt2d uv = sas.ValueOfUV(P(near), 1e-7);
  return frameOn(f, uv.X(), uv.Y());
}

std::vector<SurfaceFrame> frameGrid(const TopoDS_Shape& surface, int uCount, int vCount) {
  require(uCount >= 1 && vCount >= 1, "use at least one in each direction");
  TopoDS_Face f = firstFace(surface);
  Range r{};
  BRepTools::UVBounds(f, r[0], r[1], r[2], r[3]);
  Handle(Geom_Surface) g = BRep_Tool::Surface(f);
  // All the way round, the last place would be the first again: spread them over the whole way instead.
  const bool roundU = closedAcross(g, r, true, false), roundV = closedAcross(g, r, false, false);
  auto place = [](double a, double b, int i, int n, bool round) {
    return n == 1 ? 0.5 * (a + b) : a + (b - a) * i / (round ? n : n - 1);
  };
  std::vector<SurfaceFrame> out;
  for (int i = 0; i < uCount; ++i)
    for (int j = 0; j < vCount; ++j) {
      double u = place(r[0], r[1], i, uCount, roundU), v = place(r[2], r[3], j, vCount, roundV);
      gp_Pnt p;
      gp_Vec du, dv;
      g->D1(u, v, p, du, dv);
      const bool poleU = du.Magnitude() < 1e-9, poleV = dv.Magnitude() < 1e-9;
      if (poleU != poleV) {  // a whole side of the surface is this one point: one copy there, not a stack
        if (poleU ? i > 0 : j > 0) continue;
        if (poleU) v += (v < 0.5 * (r[2] + r[3]) ? 1e-6 : -1e-6) * (r[3] - r[2]);
        else u += (u < 0.5 * (r[0] + r[1]) ? 1e-6 : -1e-6) * (r[1] - r[0]);
      }
      SurfaceFrame at = frameOn(f, u, v);
      at.origin = toVec(p);
      out.push_back(at);
    }
  return out;
}



// ---------------------------------------------------------------- sixth set
namespace {
// Where the faces' normals make `level` with the way to the viewer; `edges`: with the creased and open
// edges that close the outline.
std::vector<TopoDS_Shape> turning(const TopoDS_Shape& shape, const Vec3& viewDirection, double level, bool edges) {
  Vec3 d = viewDirection.normalized();
  require(d.length() > 0.5, "the view direction is missing");
  gp_Vec dv(d.x, d.y, d.z);
  std::vector<TopoDS_Shape> out;
  auto facing = [&](const TopoDS_Face& f, double u, double v) {
    Handle(Geom_Surface) g = BRep_Tool::Surface(f);
    gp_Pnt p;
    gp_Vec du, dvv;
    g->D1(u, v, p, du, dvv);
    gp_Vec n = du.Crossed(dvv);
    if (n.Magnitude() < 1e-14) return 0.0;
    n.Normalize();
    if (f.Orientation() == TopAbs_REVERSED) n.Reverse();
    return -n.Dot(dv) - level;  // > 0 where the face looks back at the viewer by more than the level
  };
  // 1. Smooth outlines inside faces: where the normal turns side-on (marching squares on n . d = 0).
  const int M = 96;
  for (TopExp_Explorer e(shape, TopAbs_FACE); e.More(); e.Next()) {
    TopoDS_Face f = TopoDS::Face(e.Current());
    Handle(Geom_Surface) g = BRep_Tool::Surface(f);
    double u0, u1, v0, v1;
    BRepTools::UVBounds(f, u0, u1, v0, v1);
    std::vector<double> val((M + 1) * (M + 1));
    double big = 0;
    auto U = [&](int i) { return u0 + (u1 - u0) * i / M; };
    auto V = [&](int j) { return v0 + (v1 - v0) * j / M; };
    for (int i = 0; i <= M; ++i)
      for (int j = 0; j <= M; ++j) {
        double x = facing(f, U(i), V(j));
        val[i * (M + 1) + j] = x;
        big = std::max(big, std::abs(x));
      }
    if (big < 1e-6) continue;  // seen exactly side-on everywhere (a wall in plan): its edges carry the outline
    auto at = [&](int i, int j) { return val[i * (M + 1) + j]; };
    // Crossing points live on grid edges; key: 2 * (i * (M + 1) + j) + (0 along u, 1 along v).
    std::map<long, gp_Pnt2d> pts;
    std::map<long, std::vector<long>> adj;
    auto cross = [&](int i, int j, bool alongV) -> long {
      int i2 = alongV ? i : i + 1, j2 = alongV ? j + 1 : j;
      double a = at(i, j), b = at(i2, j2);
      if ((a > 0) == (b > 0)) return -1;
      double t = a / (a - b);
      long key = 2L * (i * (M + 1) + j) + (alongV ? 1 : 0);
      pts[key] = gp_Pnt2d(U(i) + (U(i2) - U(i)) * t, V(j) + (V(j2) - V(j)) * t);
      return key;
    };
    for (int i = 0; i < M; ++i)
      for (int j = 0; j < M; ++j) {
        long k[4] = {cross(i, j, false), cross(i + 1, j, true), cross(i, j + 1, false), cross(i, j, true)};
        std::vector<long> hit;
        for (long x : k)
          if (x >= 0) hit.push_back(x);
        if (hit.size() == 2) {
          adj[hit[0]].push_back(hit[1]);
          adj[hit[1]].push_back(hit[0]);
        } else if (hit.size() == 4) {  // saddle: pair up by the cell centre's sign
          bool c = (at(i, j) + at(i + 1, j) + at(i, j + 1) + at(i + 1, j + 1)) > 0;
          long a0 = c ? k[0] : k[0], a1 = c ? k[1] : k[3], b0 = c ? k[2] : k[2], b1 = c ? k[3] : k[1];
          adj[a0].push_back(a1), adj[a1].push_back(a0), adj[b0].push_back(b1), adj[b1].push_back(b0);
        }
      }
    BRepTopAdaptor_FClass2d inside(f, 1e-7);
    std::set<long> used;
    for (auto& [start, nb] : adj) {
      if (used.count(start)) continue;
      // walk from an end if the chain is open
      long s0 = start;
      {
        std::set<long> seen{start};
        long prev = -1, cur = start;
        while (true) {
          auto& n = adj[cur];
          long next = -1;
          for (long x : n)
            if (x != prev && !seen.count(x)) next = x;
          if (n.size() < 2 || next < 0) break;
          prev = cur, cur = next, seen.insert(cur);
        }
        if (adj[cur].size() < 2) s0 = cur;
      }
      std::vector<gp_Pnt> chain;
      long prev = -1, cur = s0;
      while (cur >= 0 && !used.count(cur)) {
        used.insert(cur);
        gp_Pnt2d q = pts[cur];
        if (inside.Perform(q) != TopAbs_OUT) chain.push_back(g->Value(q.X(), q.Y()));
        else if (chain.size() >= 2) {
          // leaving the trimmed face: close this piece
          break;
        }
        long next = -1;
        for (long x : adj[cur])
          if (x != prev && !used.count(x)) next = x;
        prev = cur, cur = next;
      }
      if (chain.size() < 2) continue;
      TColgp_Array1OfPnt arr(1, int(chain.size()));
      for (std::size_t i = 0; i < chain.size(); ++i) arr.SetValue(int(i) + 1, chain[i]);
      if (chain.size() >= 4) {
        GeomAPI_PointsToBSpline fit(arr, 3, 8, GeomAbs_C2, 1e-3);
        if (fit.IsDone()) {
          out.push_back(BRepBuilderAPI_MakeEdge(fit.Curve()).Edge());
          continue;
        }
      }
      BRepBuilderAPI_MakePolygon poly;
      for (auto& q : chain) poly.Add(q);
      if (poly.IsDone()) out.push_back(poly.Wire());
    }
  }
  if (!edges) return out;
  // 2. Creased outlines: edges between a face turned towards the viewer and one that isn't, and open edges.
  TopTools_IndexedDataMapOfShapeListOfShape map;
  TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, map);
  for (int i = 1; i <= map.Extent(); ++i) {
    TopoDS_Edge ed = TopoDS::Edge(map.FindKey(i));
    if (BRep_Tool::Degenerated(ed)) continue;
    const auto& faces = map(i);
    BRepAdaptor_Curve c(ed);
    gp_Pnt mid = c.Value(0.5 * (c.FirstParameter() + c.LastParameter()));
    auto facingAt = [&](const TopoDS_Face& f) {
      ShapeAnalysis_Surface sas(BRep_Tool::Surface(f));
      gp_Pnt2d uv = sas.ValueOfUV(mid, 1e-7);
      return facing(f, uv.X(), uv.Y());
    };
    if (faces.Extent() == 1) {
      out.push_back(ed);
    } else if (faces.Extent() == 2 && !faces.First().IsSame(faces.Last())) {
      double a = facingAt(TopoDS::Face(faces.First())), b = facingAt(TopoDS::Face(faces.Last()));
      if ((a > 1e-6) != (b > 1e-6)) out.push_back(ed);
    }
  }
  return out;
}

}  // namespace

std::vector<TopoDS_Shape> silhouette(const TopoDS_Shape& shape, const Vec3& viewDirection) {
  return turning(shape, viewDirection, 0, true);
}

std::vector<TopoDS_Shape> draftCurves(const TopoDS_Shape& shape, const Vec3& pull, double degrees) {
  require(std::abs(degrees) < 89.9, "a draft angle is between -89 and 89 degrees");
  auto out = turning(shape, pull * -1.0, std::sin(degrees * 3.14159265358979323846 / 180), false);
  require(!out.empty(), "no face turns through that draft angle");
  return out;
}

TopoDS_Shape extrudeToBoundary(const TopoDS_Shape& profile, const Vec3& direction, const TopoDS_Shape& boundary, bool cap) {
  Vec3 way = direction.normalized();
  require(way.length() > 0.5, "the direction is missing");
  const BBox from = geom::boundingBox(profile), to = geom::boundingBox(boundary);
  if ((to.center() - from.center()).dot(way) < 0) way = way * -1.0;
  BBox both = from;
  both.add(to.min), both.add(to.max);
  const double far = 2 * both.diagonal() + 1;
  const bool surface = TopExp_Explorer(profile, TopAbs_FACE).More();
  const TopoDS_Shape whole = surface ? extrudeSrf(profile, way * far) : geom::extrude({profile, {}}, way * far, cap).shape;
  BRepAlgoAPI_Splitter split;
  TopTools_ListOfShape arguments, tools;
  arguments.Append(whole), tools.Append(boundary);
  split.SetArguments(arguments), split.SetTools(tools);
  split.Build();
  require(split.IsDone(), "the extrusion could not be cut by that surface");
  const bool solid = TopExp_Explorer(whole, TopAbs_SOLID).More();
  // What still stands on the profile is kept.
  std::vector<TopoDS_Shape> kept;
  for (TopExp_Explorer x(split.Shape(), solid ? TopAbs_SOLID : TopAbs_FACE); x.More(); x.Next()) {
    BRepExtrema_DistShapeShape d(x.Current(), profile);
    if (d.IsDone() && d.Value() < 1e-6) kept.push_back(x.Current());
  }
  require(!kept.empty(), "nothing of the extrusion is left");
  for (auto& k : kept) {
    const BBox b = geom::boundingBox(k);
    const double reach = std::max((b.max - from.center()).dot(way), (b.min - from.center()).dot(way));
    require(reach < 0.75 * far, "the extrusion does not meet that surface all the way round");
  }
  if (kept.size() == 1) return kept[0];
  if (solid) {
    BRep_Builder add;
    TopoDS_Compound all;
    add.MakeCompound(all);
    for (auto& k : kept) add.Add(all, k);
    return all;
  }
  BRepBuilderAPI_Sewing sew(1e-6);
  for (auto& k : kept) sew.Add(k);
  sew.Perform();
  return sew.SewedShape();
}

TopoDS_Shape connectSrf(const TopoDS_Shape& a, const Vec3& nearEdgeA, const TopoDS_Shape& b, const Vec3& nearEdgeB,
                        TopoDS_Shape& bOut) {
  Bnd_Box box;
  BRepBndLib::Add(a, box);
  BRepBndLib::Add(b, box);
  double L = std::sqrt(box.SquareExtent());
  // Of a polysurface only the face that was clicked takes part; the others stay as they are.
  firstFace(a), firstFace(b);
  const TopoDS_Face fa = nearestFace(a, nearEdgeA), fb = nearestFace(b, nearEdgeB);
  require(!fa.IsSame(fb), "pick two different surfaces");
  auto middle = [](const TopoDS_Face& f) {
    double u0, u1, v0, v1;
    BRepTools::UVBounds(f, u0, u1, v0, v1);
    return toVec(BRep_Tool::Surface(f)->Value(0.5 * (u0 + u1), 0.5 * (v0 + v1)));
  };
  Vec3 ma = middle(fa), mb = middle(fb);
  TopoDS_Shape ea = extendSrf(fa, nearEdgeA, L), eb = extendSrf(fb, nearEdgeB, L);
  auto keep = [](const std::vector<TopoDS_Shape>& pieces, const Vec3& m) {
    TopoDS_Shape best;
    double bd = 1e300;
    TopoDS_Shape v = BRepBuilderAPI_MakeVertex(P(m)).Vertex();
    for (auto& pc : pieces) {
      BRepExtrema_DistShapeShape dd(pc, v);
      if (dd.IsDone() && dd.Value() < bd) bd = dd.Value(), best = pc;
    }
    return best;
  };
  auto pa = splitSurface(ea, {eb}, {0, 0, 1});
  auto pb = splitSurface(eb, {ea}, {0, 0, 1});
  require(pa.size() >= 2 && pb.size() >= 2, "the extended surfaces don't cross; pick the edges that face each other");
  const TopoDS_Shape newA = keep(pa, ma), newB = keep(pb, mb);
  if (a.IsSame(b)) return bOut = withFaces(a, {{fa, newA}, {fb, newB}});  // two faces of one object
  bOut = withFaces(b, {{fb, newB}});
  return withFaces(a, {{fa, newA}});
}

TopoDS_Shape devLoft(const TopoDS_Shape& rail1, const TopoDS_Shape& rail2, int rulings, std::string* note) {
  require(rulings >= 3 && rulings <= 200, "use 3 to 200 rulings");
  BRepAdaptor_CompCurve c1(toWire(rail1)), c2(toWire(rail2));
  double a0 = c1.FirstParameter(), a1 = c1.LastParameter(), b0 = c2.FirstParameter(), b1 = c2.LastParameter();
  // Point each rail the same way.
  if (c1.Value(a0).Distance(c2.Value(b0)) + c1.Value(a1).Distance(c2.Value(b1)) >
      c1.Value(a0).Distance(c2.Value(b1)) + c1.Value(a1).Distance(c2.Value(b0))) {
    TopoDS_Shape r = rail2.Reversed();
    return devLoft(rail1, BRepBuilderAPI_MakeWire(toWire(r)).Wire().Reversed(), rulings, note);
  }
  // A ruling p1-p2 is developable when the two rail tangents and the ruling lie in one plane.
  auto f = [&](double t, double s) {
    gp_Pnt p1, p2;
    gp_Vec d1, d2;
    c1.D1(t, p1, d1);
    c2.D1(s, p2, d2);
    return gp_Vec(p1, p2).Crossed(d1).Dot(d2);
  };
  double prevS = b0;
  std::vector<gp_Pnt> q1, q2;
  for (int i = 0; i < rulings; ++i) {
    double frac = double(i) / (rulings - 1);
    double t = a0 + (a1 - a0) * frac;
    double guess = b0 + (b1 - b0) * frac;
    double s = guess;
    {
      // Every ruling, the end ones too, goes where it is developable; like other modellers' DevLoft, the
      // surface may then use only part of a rail.
      const int K = 400;
      double best = 1e300;
      double fa = f(t, b0);
      for (int k = 1; k <= K; ++k) {
        double sa = b0 + (b1 - b0) * (k - 1) / K, sb = b0 + (b1 - b0) * k / K;
        double fb = f(t, sb);
        if ((fa > 0) != (fb > 0)) {
          double lo = sa, hi = sb, flo = fa;
          for (int it = 0; it < 40; ++it) {
            double m = 0.5 * (lo + hi), fm = f(t, m);
            if ((fm > 0) == (flo > 0)) lo = m, flo = fm;
            else hi = m;
          }
          double root = 0.5 * (lo + hi);
          // follow on from the last ruling: the nearest root ahead of it keeps the rulings from crossing
          if (root >= prevS && root - prevS < best) best = root - prevS, s = root;
        }
        fa = fb;
      }
    }
    s = std::max(s, prevS);
    prevS = s;
    if (note) {   // how far the two edges' directions at this ruling's ends are from lying in one plane with it
      gp_Pnt p1, p2;
      gp_Vec d1, d2;
      c1.D1(t, p1, d1);
      c2.D1(s, p2, d2);
      const gp_Vec r(p1, p2);
      const double size = r.Magnitude() * d1.Magnitude() * d2.Magnitude();
      if (size > 1e-12 && std::abs(r.Crossed(d1).Dot(d2)) / size > 0.02)
        *note = "No exact developable surface joins these rails: this one twists in places and will not unroll truly";
    }
    q1.push_back(c1.Value(t));
    q2.push_back(c2.Value(s));
  }
  // Two curves through the ruling ends with the same parameters, joined by straight lines between them.
  int n = int(q1.size());
  Handle(TColgp_HArray1OfPnt) h1 = new TColgp_HArray1OfPnt(1, n), h2 = new TColgp_HArray1OfPnt(1, n);
  Handle(TColStd_HArray1OfReal) par = new TColStd_HArray1OfReal(1, n);
  for (int i = 0; i < n; ++i) h1->SetValue(i + 1, q1[i]), h2->SetValue(i + 1, q2[i]), par->SetValue(i + 1, double(i) / (n - 1));
  GeomAPI_Interpolate i1(h1, par, false, 1e-7), i2(h2, par, false, 1e-7);
  i1.Perform();
  i2.Perform();
  require(i1.IsDone() && i2.IsDone(), "could not make the developable surface");
  TopoDS_Edge e1 = BRepBuilderAPI_MakeEdge(i1.Curve()).Edge(), e2 = BRepBuilderAPI_MakeEdge(i2.Curve()).Edge();
  TopoDS_Face face = BRepFill::Face(e1, e2);
  require(!face.IsNull(), "could not make the developable surface");
  return face;
}

TopoDS_Shape fitCurveToSurface(const TopoDS_Shape& curve, const TopoDS_Shape& surface) {
  auto pulled = pull({curve}, surface);
  require(!pulled.empty(), "the curve could not be fitted to the surface");
  if (pulled.size() == 1) return pulled[0];
  BRep_Builder b;
  TopoDS_Compound c;
  b.MakeCompound(c);
  for (auto& x : pulled) b.Add(c, x);
  return c;
}

TopoDS_Shape setSurfaceTangent(const TopoDS_Shape& surface, const TopoDS_Shape& edge, const Vec3& direction) {
  // The face the edge belongs to, not simply the first one.
  TopoDS_Face f;
  TopTools_IndexedDataMapOfShapeListOfShape owners;
  TopExp::MapShapesAndAncestors(surface, TopAbs_EDGE, TopAbs_FACE, owners);
  if (owners.Contains(edge)) {
    for (const auto& x : owners.FindFromKey(edge)) {
      require(f.IsNull() || f.IsSame(x), "that edge joins two faces; ExtractSrf the face you mean first");
      f = TopoDS::Face(x);
    }
  }
  if (f.IsNull()) {
    TopTools_IndexedMapOfShape all;
    TopExp::MapShapes(surface, TopAbs_FACE, all);
    require(all.Extent() == 1, "pick an edge of the surface");
    f = firstFace(surface);
  }
  auto bs = faceNurbs(f);
  require(!bs.IsNull(), "this surface has no control points");
  double a0, a1, b0, b1, u0, u1, v0, v1;
  bs->Bounds(a0, a1, b0, b1);
  BRepTools::UVBounds(f, u0, u1, v0, v1);
  double tol = 1e-6 * std::max(a1 - a0, b1 - b0);
  require(std::abs(u0 - a0) < tol && std::abs(u1 - a1) < tol && std::abs(v0 - b0) < tol && std::abs(v1 - b1) < tol,
          "use an untrimmed surface (Untrim or ShrinkTrimmedSrf first)");
  BRepAdaptor_Curve c(TopoDS::Edge(edge));
  gp_Pnt mid = c.Value(0.5 * (c.FirstParameter() + c.LastParameter()));
  ShapeAnalysis_Surface sas(bs);
  gp_Pnt2d uv = sas.ValueOfUV(mid, 1e-7);
  double du0 = std::abs(uv.X() - a0), du1 = std::abs(uv.X() - a1), dv0 = std::abs(uv.Y() - b0), dv1 = std::abs(uv.Y() - b1);
  double m = std::min({du0, du1, dv0, dv1});
  Vec3 dir = direction.normalized();
  require(dir.length() > 0.5, "give a direction");
  int nu = bs->NbUPoles(), nv = bs->NbVPoles();
  auto setRow = [&](bool alongU, int edgeIdx, int nextIdx) {
    int count = alongU ? nv : nu;
    // keep the side the surface runs to
    Vec3 avg{};
    for (int k = 1; k <= count; ++k)
      avg = avg + (alongU ? toVec(bs->Pole(nextIdx, k)) - toVec(bs->Pole(edgeIdx, k))
                          : toVec(bs->Pole(k, nextIdx)) - toVec(bs->Pole(k, edgeIdx)));
    Vec3 dd = avg.dot(dir) < 0 ? dir * -1.0 : dir;
    for (int k = 1; k <= count; ++k) {
      Vec3 p0 = alongU ? toVec(bs->Pole(edgeIdx, k)) : toVec(bs->Pole(k, edgeIdx));
      Vec3 p1 = alongU ? toVec(bs->Pole(nextIdx, k)) : toVec(bs->Pole(k, nextIdx));
      Vec3 np = p0 + dd * (p1 - p0).length();
      if (alongU) bs->SetPole(nextIdx, k, P(np));
      else bs->SetPole(k, nextIdx, P(np));
    }
  };
  require((m == du0 || m == du1 ? nu : nv) >= 3, "the surface needs at least 3 control points across that edge");
  if (m == du0) setRow(true, 1, 2);
  else if (m == du1) setRow(true, nu, nu - 1);
  else if (m == dv0) setRow(false, 1, 2);
  else setRow(false, nv, nv - 1);
  TopoDS_Face nf = BRepBuilderAPI_MakeFace(bs, Precision::Confusion()).Face();
  if (f.Orientation() == TopAbs_REVERSED) nf.Reverse();
  return withFaces(surface, {{f, nf}});
}

int openEdges(const TopoDS_Shape& s) {
  TopTools_IndexedDataMapOfShapeListOfShape owners;
  TopExp::MapShapesAndAncestors(s, TopAbs_EDGE, TopAbs_FACE, owners);
  int n = 0;
  for (int i = 1; i <= owners.Extent(); ++i)
    if (owners(i).Extent() == 1 && !BRep_Tool::Degenerated(TopoDS::Edge(owners.FindKey(i)))) ++n;
  return n;
}

FlatResult flatten(const TopoDS_Shape& surface, bool relax) {
  TopoDS_Face f = TopoDS::Face(firstFace(surface).Oriented(TopAbs_FORWARD));
  Handle(Geom_Surface) g = BRep_Tool::Surface(f);
  Bnd_Box box;
  BRepBndLib::Add(f, box);
  double size = std::sqrt(box.SquareExtent());
  TopoDS_Face mf = TopoDS::Face(BRepBuilderAPI_Copy(f).Shape());
  BRepTools::Clean(mf);
  BRepMesh_IncrementalMesh mesher(mf, size / 120.0, false, 0.25);
  TopLoc_Location loc;
  Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(mf, loc);
  require(!tri.IsNull() && tri->NbTriangles() > 0 && tri->HasUVNodes(), "could not mesh the surface to flatten it");
  int nn = tri->NbNodes(), nt = tri->NbTriangles();
  std::vector<gp_Pnt> p3(nn + 1);
  std::vector<gp_Pnt2d> uv(nn + 1);
  for (int i = 1; i <= nn; ++i) p3[i] = tri->Node(i).Transformed(loc.Transformation()), uv[i] = tri->UVNode(i);
  std::vector<std::array<int, 3>> tris(nt);
  for (int t = 1; t <= nt; ++t) {
    int a, b, c;
    tri->Triangle(t).Get(a, b, c);
    tris[t - 1] = {a, b, c};
  }
  // Start: (u, v) stretched by the surface's length in each direction.
  double u0, u1, v0, v1;
  BRepTools::UVBounds(f, u0, u1, v0, v1);
  auto isoLen = [&](bool alongU) {
    Handle(Geom_Curve) iso = alongU ? g->VIso(0.5 * (v0 + v1)) : g->UIso(0.5 * (u0 + u1));
    GeomAdaptor_Curve ac(iso, alongU ? u0 : v0, alongU ? u1 : v1);
    return GCPnts_AbscissaPoint::Length(ac, 1e-6);
  };
  double sx = isoLen(true) / (u1 - u0), sy = isoLen(false) / (v1 - v0);
  std::vector<double> x(nn + 1), y(nn + 1);
  for (int i = 1; i <= nn; ++i) x[i] = (uv[i].X() - u0) * sx, y[i] = (uv[i].Y() - v0) * sy;
  // Mesh edges with their 3D lengths.
  std::set<std::pair<int, int>> eset;
  for (auto& t : tris)
    for (int k = 0; k < 3; ++k) {
      int a = t[k], b = t[(k + 1) % 3];
      eset.insert({std::min(a, b), std::max(a, b)});
    }
  std::vector<std::array<double, 3>> edges;  // a, b, rest length
  for (auto& [a, b] : eset) edges.push_back({double(a), double(b), p3[a].Distance(p3[b])});
  auto uvSign = [&](int a, int b, int c) {
    return ((uv[b].X() - uv[a].X()) * (uv[c].Y() - uv[a].Y()) - (uv[c].X() - uv[a].X()) * (uv[b].Y() - uv[a].Y())) >= 0;
  };
  if (relax) {
    // Unfold triangle by triangle from the first one, each placed with its true side lengths on the far side
    // of a shared edge. Exact for developable surfaces; the relaxation below spreads what's left.
    std::map<std::pair<int, int>, std::vector<int>> edgeTris;
    for (int t = 0; t < nt; ++t)
      for (int k = 0; k < 3; ++k) {
        int a = tris[t][k], b = tris[t][(k + 1) % 3];
        edgeTris[{std::min(a, b), std::max(a, b)}].push_back(t);
      }
    std::vector<char> placed(nn + 1, 0), done(nt, 0);
    auto place = [&](int a, int b, int c) {
      // c from a and b with |ac| and |bc| as in 3D, on the side that keeps the (u, v) orientation
      double ra = p3[a].Distance(p3[c]), rb = p3[b].Distance(p3[c]);
      double ex = x[b] - x[a], ey = y[b] - y[a], dab = std::hypot(ex, ey);
      if (dab < 1e-12) { x[c] = x[a], y[c] = y[a]; return; }
      double along = std::clamp((ra * ra - rb * rb + dab * dab) / (2 * dab), -ra, ra);  // tiny or bent sides
      double h = std::sqrt(std::max(0.0, ra * ra - along * along));
      double ux = ex / dab, uy = ey / dab;
      double sgn = uvSign(a, b, c) ? 1.0 : -1.0;
      x[c] = x[a] + ux * along - uy * h * sgn;
      y[c] = y[a] + uy * along + ux * h * sgn;
    };
    for (int start = 0; start < nt; ++start) {
      if (done[start]) continue;
      auto& t0 = tris[start];
      if (!placed[t0[0]] && !placed[t0[1]]) {
        double l = p3[t0[0]].Distance(p3[t0[1]]);
        x[t0[1]] = x[t0[0]] + l, y[t0[1]] = y[t0[0]];
        placed[t0[0]] = placed[t0[1]] = 1;
      }
      std::vector<int> queue{start};
      done[start] = 1;
      for (std::size_t qi = 0; qi < queue.size(); ++qi) {
        auto& t = tris[queue[qi]];
        // place whatever corner of this triangle is still loose
        for (int k = 0; k < 3; ++k) {
          int a = t[k], b = t[(k + 1) % 3], c = t[(k + 2) % 3];
          if (placed[a] && placed[b] && !placed[c]) place(a, b, c), placed[c] = 1;
        }
        for (int k = 0; k < 3; ++k) {
          int a = t[k], b = t[(k + 1) % 3];
          for (int nb : edgeTris[{std::min(a, b), std::max(a, b)}])
            if (!done[nb]) done[nb] = 1, queue.push_back(nb);
        }
      }
    }
  }
  if (relax) {
    // Relaxation, triangle by triangle: each triangle's true (3D) shape is turned to best fit where its
    // corners are now and the corners are pulled towards it. Turning only, never mirroring, so nothing folds over.
    std::vector<std::array<double, 6>> rest(nt);
    for (int t = 0; t < nt; ++t) {
      int a = tris[t][0], b = tris[t][1], c = tris[t][2];
      double lab = p3[a].Distance(p3[b]), lac = p3[a].Distance(p3[c]), lbc = p3[b].Distance(p3[c]);
      double cx = lab > 1e-12 ? (lac * lac - lbc * lbc + lab * lab) / (2 * lab) : 0;
      double cy = std::sqrt(std::max(0.0, lac * lac - cx * cx)) * (uvSign(a, b, c) ? 1.0 : -1.0);
      double mx = (lab + cx) / 3, my = cy / 3;
      rest[t] = {-mx, -my, lab - mx, -my, cx - mx, cy - my};
    }
    for (int it = 0; it < 600; ++it) {
      double moved = 0;
      for (int t = 0; t < nt; ++t) {
        int id[3] = {tris[t][0], tris[t][1], tris[t][2]};
        double gx = (x[id[0]] + x[id[1]] + x[id[2]]) / 3, gy = (y[id[0]] + y[id[1]] + y[id[2]]) / 3;
        double sc = 0, ss = 0;
        for (int k = 0; k < 3; ++k) {
          double rx = rest[t][2 * k], ry = rest[t][2 * k + 1], px = x[id[k]] - gx, py = y[id[k]] - gy;
          sc += rx * px + ry * py, ss += rx * py - ry * px;
        }
        double th = std::atan2(ss, sc), cs = std::cos(th), sn = std::sin(th);
        for (int k = 0; k < 3; ++k) {
          double rx = rest[t][2 * k], ry = rest[t][2 * k + 1];
          double tx = gx + cs * rx - sn * ry, ty = gy + sn * rx + cs * ry;
          double mx = 0.5 * (tx - x[id[k]]), my = 0.5 * (ty - y[id[k]]);
          x[id[k]] += mx, y[id[k]] += my;
          moved = std::max(moved, std::abs(mx) + std::abs(my));
        }
      }
      if (moved < size * 1e-9) break;
    }
  }
  FlatResult res;
  for (auto& e : edges) {
    int a = int(e[0]), b = int(e[1]);
    double len = std::hypot(x[b] - x[a], y[b] - y[a]);
    if (e[2] > size * 1e-3) res.worstStretch = std::max(res.worstStretch, std::abs(len - e[2]) / e[2]);
  }
  // Any (u, v) point -> flat point, through the triangle that holds it.
  auto toFlat = [&](const gp_Pnt2d& q) {
    double bestOut = 1e300;
    gp_Pnt best;
    for (auto& t : tris) {
      const gp_Pnt2d &A = uv[t[0]], &B = uv[t[1]], &C = uv[t[2]];
      double det = (B.X() - A.X()) * (C.Y() - A.Y()) - (C.X() - A.X()) * (B.Y() - A.Y());
      if (std::abs(det) < 1e-18) continue;
      double l1 = ((q.X() - A.X()) * (C.Y() - A.Y()) - (C.X() - A.X()) * (q.Y() - A.Y())) / det;
      double l2 = ((B.X() - A.X()) * (q.Y() - A.Y()) - (q.X() - A.X()) * (B.Y() - A.Y())) / det;
      double l0 = 1 - l1 - l2;
      double outside = std::max({0.0, -l0, -l1, -l2});
      if (outside < bestOut) {
        bestOut = outside;
        best = gp_Pnt(l0 * x[t[0]] + l1 * x[t[1]] + l2 * x[t[2]], l0 * y[t[0]] + l1 * y[t[1]] + l2 * y[t[2]], 0);
        if (outside == 0) break;
      }
    }
    return best;
  };
  // Flat images of the face's edges, loop by loop.
  TopoDS_Wire outer = ShapeAnalysis::OuterWire(f);
  std::vector<TopoDS_Wire> loops;
  double minx = 1e300, miny = 1e300;
  std::vector<std::vector<std::vector<gp_Pnt>>> loopPts;
  std::vector<TopoDS_Wire> wires{outer};
  for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next())
    if (!w.Current().IsSame(outer)) wires.push_back(TopoDS::Wire(w.Current()));
  for (auto& w : wires) {
    std::vector<std::vector<gp_Pnt>> edgesPts;
    for (BRepTools_WireExplorer we(w, f); we.More(); we.Next()) {
      double p0, p1;
      Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(we.Current(), f, p0, p1);
      if (pc.IsNull() || BRep_Tool::Degenerated(we.Current())) continue;
      const int N = 30;
      std::vector<gp_Pnt> pts;
      for (int k = 0; k <= N; ++k) {
        double t = p0 + (p1 - p0) * k / N;
        if (we.Current().Orientation() == TopAbs_REVERSED) t = p1 - (p1 - p0) * k / N;
        gp_Pnt q = toFlat(pc->Value(t));
        minx = std::min(minx, q.X()), miny = std::min(miny, q.Y());
        pts.push_back(q);
      }
      edgesPts.push_back(pts);
    }
    loopPts.push_back(edgesPts);
  }
  gp_Vec shift(-minx, -miny, 0);
  for (int i = 1; i <= nn; ++i) res.from.push_back(toVec(p3[i])), res.laid.push_back({x[i] - minx, y[i] - miny, 0});
  for (auto& t : tris) res.tris.push_back({t[0] - 1, t[1] - 1, t[2] - 1});
  for (std::size_t li = 0; li < loopPts.size(); ++li) {
    BRepBuilderAPI_MakeWire mw;
    for (std::size_t ei = 0; ei < loopPts[li].size(); ++ei) {
      auto& pts = loopPts[li][ei];
      // join ends exactly to the next edge's start
      auto& next = loopPts[li][(ei + 1) % loopPts[li].size()];
      pts.back() = next.front();
      std::vector<Vec3> vp;
      for (auto& q : pts) {
        Vec3 v = toVec(q.Translated(shift));
        if (vp.empty() || (v - vp.back()).length() > size * 1e-7) vp.push_back(v);
      }
      if (vp.size() < 2) continue;
      TopoDS_Edge e = vp.size() == 2 ? BRepBuilderAPI_MakeEdge(P(vp[0]), P(vp[1])).Edge()
                                     : TopoDS::Edge(TopExp_Explorer(geom::interpCurve(vp, false).shape, TopAbs_EDGE).Current());
      res.outline.push_back(e);
      mw.Add(e);
    }
    if (mw.IsDone()) loops.push_back(mw.Wire());
  }
  require(!loops.empty(), "could not lay out the surface's edges");
  std::vector<TopoDS_Shape> loopShapes(loops.begin(), loops.end());
  try {
    res.flat = geom::planarSurface(loopShapes).shape;
  } catch (const std::exception&) {
    res.flat = loops[0];  // the outline crosses itself: give back the outline alone
  }
  return res;
}


// ---------------------------------------------------------------- fillets to curves and rails, trim refits
namespace {
TopoDS_Shape loftArcs(const std::vector<TopoDS_Wire>& arcs) {
  require(arcs.size() >= 2, "the fillet needs more room");
  BRepOffsetAPI_ThruSections loft(false, false);
  for (auto& a : arcs) loft.AddWire(a);
  loft.Build();
  require(loft.IsDone(), "could not make the fillet surface");
  return firstFace(loft.Shape());
}
TopoDS_Wire arcThrough(const gp_Pnt& from, const gp_Pnt& to, const gp_Pnt& center, double r) {
  gp_Vec a(center, from), b(center, to);
  gp_Vec m = a.Normalized() + b.Normalized();
  require(m.Magnitude() > 1e-9, "the fillet arc is a half circle; use a smaller radius");
  gp_Pnt mid = center.Translated(m.Normalized() * r);
  GC_MakeArcOfCircle arc(from, mid, to);
  require(arc.IsDone(), "could not make a fillet arc");
  return BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(arc.Value()).Edge()).Wire();
}
// Nearest point on a shape and the surface normal there (oriented by the face), for one face.
bool footOn(const TopoDS_Face& f, const gp_Pnt& p, gp_Pnt& foot, gp_Vec& normal) {
  Handle(Geom_Surface) g = BRep_Tool::Surface(f);
  GeomAPI_ProjectPointOnSurf pr(p, g);
  if (!pr.IsDone() || pr.NbPoints() == 0) return false;
  double u, v;
  pr.LowerDistanceParameters(u, v);
  gp_Vec du, dv;
  g->D1(u, v, foot, du, dv);
  normal = du.Crossed(dv);
  if (normal.Magnitude() < 1e-12) return false;
  normal.Normalize();
  if (f.Orientation() == TopAbs_REVERSED) normal.Reverse();
  return true;
}
}  // namespace

TopoDS_Shape filletSrfCrv(const TopoDS_Shape& surface, const TopoDS_Shape& curve, double radius) {
  require(radius > 0, "the radius must be more than zero");
  TopoDS_Face f = firstFace(surface);
  const int N = 30;
  auto pts = sample(curve, N);
  std::vector<TopoDS_Wire> arcs;
  for (std::size_t k = 0; k < pts.size(); ++k) {
    const Vec3& q3 = pts[k];
    Vec3 tan3 = pts[std::min(k + 1, pts.size() - 1)] - pts[k > 0 ? k - 1 : 0];
    gp_Pnt q = P(q3), foot;
    gp_Vec n;
    require(footOn(f, q, foot, n), "the curve is off the surface");
    // The ball sits on the surface's side where the curve is, touching the surface and passing through the curve.
    if (gp_Vec(foot, q).Dot(n) < 0) n.Reverse();
    gp_Vec w(foot, q);
    gp_Vec along = w - n * w.Dot(n);  // sideways from the foot towards the curve
    double h = w.Dot(n), d = along.Magnitude();
    require(h < 2 * radius, "the curve is too far from the surface for that radius");
    gp_Vec side = d > 1e-6 ? along / d : gp_Vec(0, 0, 0);
    if (d <= 1e-6) {
      // straight above the surface: roll the ball off to one side, across the curve
      gp_Vec t(tan3.x, tan3.y, tan3.z);
      side = n.Crossed(t);
      require(side.Magnitude() > 1e-9, "the curve runs straight into the surface");
      side.Normalize();
    }
    // centre c = foot' + r n, with |c - q| = r: slide the contact point along `side` to fit
    double dx2 = radius * radius - (radius - h) * (radius - h);
    require(dx2 >= 0, "the curve is too far from the surface for that radius");
    double off = d - std::sqrt(dx2);  // contact point lies this far from the foot towards the curve
    gp_Pnt contact = foot.Translated(side * off);
    gp_Pnt c = contact.Translated(n * radius);
    arcs.push_back(arcThrough(contact, q, c, radius));
  }
  return loftArcs(arcs);
}

TopoDS_Shape filletSrfToRail(const TopoDS_Shape& rail, const TopoDS_Shape& surfaceA, const TopoDS_Shape& surfaceB) {
  TopoDS_Face fa = firstFace(surfaceA);
  const int N = 30;
  auto pts = sample(rail, N);
  std::vector<TopoDS_Wire> arcs;
  for (auto& p3 : pts) {
    gp_Pnt p = P(p3), foot;
    gp_Vec n;
    require(footOn(fa, p, foot, n), "the rail must lie on the first surface");
    // Turn the normal towards surface B.
    BRepExtrema_DistShapeShape d0(surfaceB, BRepBuilderAPI_MakeVertex(foot).Vertex());
    require(d0.IsDone() && d0.NbSolution() > 0, "could not reach the second surface");
    if (gp_Vec(foot, d0.PointOnShape1(1)).Dot(n) < 0) n.Reverse();
    // Radius where a ball on the normal at the rail just touches B: g(r) = dist(c(r), B) - r = 0.
    auto g = [&](double r) {
      gp_Pnt c = foot.Translated(n * r);
      BRepExtrema_DistShapeShape dd(surfaceB, BRepBuilderAPI_MakeVertex(c).Vertex());
      return dd.Value() - r;
    };
    double lo = 1e-6, hi = d0.Value() + 1;
    double glo = g(lo), ghi = g(hi);
    int grow = 0;
    while ((glo > 0) == (ghi > 0) && grow++ < 20) hi *= 2, ghi = g(hi);
    require((glo > 0) != (ghi > 0), "no fillet fits between the rail and the second surface");
    for (int it = 0; it < 50; ++it) {
      double m = 0.5 * (lo + hi), gm = g(m);
      if ((gm > 0) == (glo > 0)) lo = m, glo = gm;
      else hi = m;
    }
    double r = 0.5 * (lo + hi);
    gp_Pnt c = foot.Translated(n * r);
    BRepExtrema_DistShapeShape db(surfaceB, BRepBuilderAPI_MakeVertex(c).Vertex());
    arcs.push_back(arcThrough(foot, db.PointOnShape1(1), c, r));
  }
  return loftArcs(arcs);
}

// A trimmed face whose outline runs any way (a corner cut, a triangle, a disk): the surface is
// drawn again with four stretches of the outline as its own four edges.
TopoDS_Shape refitOutline(const TopoDS_Shape& owner, const TopoDS_Face& face, const TopoDS_Edge& picked, double& deviation) {
  const TopoDS_Face f = TopoDS::Face(face.Oriented(TopAbs_FORWARD));
  const TopoDS_Wire outer = BRepTools::OuterWire(f);
  int wires = 0;
  for (TopExp_Explorer x(f, TopAbs_WIRE); x.More(); x.Next()) ++wires;
  require(!outer.IsNull() && wires == 1, "that surface has holes; take them away first (UntrimHoles), then refit");
  Handle(Geom_Surface) g = BRep_Tool::Surface(f);
  // The outline in the surface's own coordinates, in order round the face, and where its edges meet.
  struct Point {
    gp_Pnt2d uv;
    gp_Pnt at;
  };
  std::vector<Point> loop;
  std::vector<std::size_t> joins;
  bool mine = false;
  for (BRepTools_WireExplorer x(outer, f); x.More(); x.Next()) {
    const TopoDS_Edge e = x.Current();
    mine = mine || e.IsSame(picked);
    double a, b;
    Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(e, f, a, b);
    require(!pc.IsNull(), "that surface has an edge with no trim curve");
    const bool back = e.Orientation() == TopAbs_REVERSED;
    joins.push_back(loop.size());
    constexpr int kSteps = 64;
    for (int i = 0; i < kSteps; ++i) {
      const double t = back ? b - (b - a) * i / kSteps : a + (b - a) * i / kSteps;
      const gp_Pnt2d q = pc->Value(t);
      loop.push_back({q, g->Value(q.X(), q.Y())});
    }
  }
  require(mine, "pick an edge of the surface's outline");
  require(loop.size() >= 8, "that outline is too small to refit");
  double turn2d = 0;
  for (std::size_t i = 0; i < loop.size(); ++i) {
    const gp_Pnt2d &p = loop[i].uv, &q = loop[(i + 1) % loop.size()].uv;
    turn2d += p.X() * q.Y() - q.X() * p.Y();
  }
  const std::size_t n = loop.size();
  std::vector<double> along(n + 1, 0);
  for (std::size_t i = 0; i < n; ++i) along[i + 1] = along[i] + loop[i].at.Distance(loop[(i + 1) % n].at);
  const double total = along[n];
  require(total > 0, "that outline has no length");
  // Corners: the sharpest places where two edges meet.
  std::vector<std::pair<double, std::size_t>> sharp;
  for (std::size_t j : joins) {
    const gp_Vec in(loop[(j + n - 1) % n].at, loop[j].at), out(loop[j].at, loop[(j + 1) % n].at);
    if (in.Magnitude() < 1e-12 || out.Magnitude() < 1e-12) continue;
    const double angle = in.Angle(out);
    if (angle > 0.5) sharp.push_back({angle, j});
  }
  std::sort(sharp.rbegin(), sharp.rend());
  std::vector<double> at;  // corners, as distances round the outline
  for (std::size_t i = 0; i < sharp.size() && at.size() < 4; ++i) at.push_back(along[sharp[i].second]);
  std::sort(at.begin(), at.end());
  if (at.size() < 2) {
    // A smooth outline: four places a quarter apart, turned to sit where a rectangle's corners would.
    double start = at.empty() ? 0 : at[0];
    if (at.empty()) {
      std::size_t low = 0;
      for (std::size_t i = 1; i < n; ++i)
        if (loop[i].uv.X() + loop[i].uv.Y() < loop[low].uv.X() + loop[low].uv.Y()) low = i;
      start = along[low];
    }
    at.clear();
    for (int k = 0; k < 4; ++k) at.push_back(std::fmod(start + total * k / 4, total));
    std::sort(at.begin(), at.end());
  }
  while (at.size() < 4) {  // two or three corners: the longest stretch is shared out
    std::size_t best = 0;
    double longest = -1, mid = 0;
    for (std::size_t i = 0; i < at.size(); ++i) {
      double len = at[(i + 1) % at.size()] - at[i];
      if (len <= 0) len += total;
      if (len > longest) longest = len, best = i, mid = std::fmod(at[i] + len / 2, total);
    }
    at.insert(at.begin() + std::ptrdiff_t(best) + 1, mid);
    std::sort(at.begin(), at.end());
  }
  if (turn2d < 0) {  // make the outline run anticlockwise in the surface's coordinates
    std::reverse(loop.begin(), loop.end());
    for (std::size_t i = 0; i < n; ++i) along[i + 1] = along[i] + loop[i].at.Distance(loop[(i + 1) % n].at);
    for (double& d : at) d = std::fmod(total - d, total);
    std::sort(at.begin(), at.end());
    // Distances are measured from the new first point.
    const double shift = loop[0].at.Distance(loop[n - 1].at);
    for (double& d : at) d = std::fmod(d - shift + total, total);
    std::sort(at.begin(), at.end());
  }
  auto uvAt = [&](double d) {
    d = std::fmod(d + total, total);
    const std::size_t i = std::size_t(std::upper_bound(along.begin(), along.end(), d) - along.begin());
    const std::size_t k = std::min(i ? i - 1 : 0, n - 1);
    const double len = along[k + 1] - along[k], t = len > 0 ? (d - along[k]) / len : 0;
    const gp_Pnt2d &p = loop[k].uv, &q = loop[(k + 1) % n].uv;
    return gp_XY(p.X() + (q.X() - p.X()) * t, p.Y() + (q.Y() - p.Y()) * t);
  };
  // Side k runs from corner k to corner k+1; t from 0 to 1.
  auto side = [&](int k, double t) {
    double a = at[std::size_t(k)], b = at[std::size_t((k + 1) % 4)];
    if (b <= a) b += total;
    return uvAt(a + (b - a) * t);
  };
  const int NA = 40, NB = 40;
  const gp_XY p00 = side(0, 0), p10 = side(1, 0), p11 = side(2, 0), p01 = side(3, 0);
  TColgp_Array2OfPnt grid(1, NA, 1, NB);
  for (int i = 0; i < NA; ++i)
    for (int j = 0; j < NB; ++j) {
      const double u = double(i) / (NA - 1), v = double(j) / (NB - 1);
      const gp_XY q = side(0, u) * (1 - v) + side(2, 1 - u) * v + side(3, 1 - v) * (1 - u) + side(1, v) * u -
                      (p00 * ((1 - u) * (1 - v)) + p10 * (u * (1 - v)) + p01 * ((1 - u) * v) + p11 * (u * v));
      grid.SetValue(i + 1, j + 1, g->Value(q.X(), q.Y()));
    }
  const Handle(Geom_BSplineSurface) fit = throughGrid(grid, evenly(NA), evenly(NB));
  TopoDS_Face nf = BRepBuilderAPI_MakeFace(fit, Precision::Confusion()).Face();
  GProp_GProps was, now;
  BRepGProp::SurfaceProperties(f, was);
  BRepGProp::SurfaceProperties(nf, now);
  require(std::abs(std::abs(now.Mass()) - std::abs(was.Mass())) < 0.02 * std::abs(was.Mass()),
          "that outline folds too much to become four edges; split the surface first");
  if (face.Orientation() == TopAbs_REVERSED) nf.Reverse();
  // How far the picked edge ended up from the new outline.
  BRep_Builder bb;
  TopoDS_Compound sides;
  bb.MakeCompound(sides);
  for (TopExp_Explorer x(nf, TopAbs_EDGE); x.More(); x.Next()) bb.Add(sides, x.Current());
  deviation = 0;
  for (auto& q : sample(picked, 40)) {
    BRepExtrema_DistShapeShape dd(sides, BRepBuilderAPI_MakeVertex(P(q)).Vertex());
    if (dd.IsDone()) deviation = std::max(deviation, dd.Value());
  }
  BRepTools_ReShape rs;
  rs.Replace(face, nf);
  return rs.Apply(owner);
}

TopoDS_Shape refitTrim(const TopoDS_Shape& owner, const TopoDS_Shape& edge, double& deviation) {
  TopoDS_Edge e = TopoDS::Edge(edge);
  TopTools_IndexedDataMapOfShapeListOfShape map;
  TopExp::MapShapesAndAncestors(owner, TopAbs_EDGE, TopAbs_FACE, map);
  require(map.Contains(e), "pick an edge of a surface");
  TopoDS_Face f = TopoDS::Face(map.FindFromKey(e).First());
  Handle(Geom_Surface) g = BRep_Tool::Surface(f);
  double u0, u1, v0, v1, a, b;
  g->Bounds(u0, u1, v0, v1);
  if (Precision::IsInfinite(u0) || Precision::IsInfinite(u1) || Precision::IsInfinite(v0) || Precision::IsInfinite(v1))
    BRepTools::UVBounds(f, u0, u1, v0, v1);
  double fu0, fu1, fv0, fv1;
  BRepTools::UVBounds(f, fu0, fu1, fv0, fv1);
  Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(e, f, a, b);
  require(!pc.IsNull(), "that edge has no trim curve");
  gp_Pnt2d s0 = pc->Value(a), s1 = pc->Value(b);
  bool spansU = std::abs(std::abs(s1.X() - s0.X()) - (fu1 - fu0)) < 1e-6 * (fu1 - fu0) + 1e-9;
  bool spansV = std::abs(std::abs(s1.Y() - s0.Y()) - (fv1 - fv0)) < 1e-6 * (fv1 - fv0) + 1e-9;
  if (!spansU && !spansV) return refitOutline(owner, f, e, deviation);
  // Sample the trim along the direction it spans; the face lies between it and the far side.
  const int NA = 30, NB = 16;
  auto trimAt = [&](double w) {
    // the trim curve's other coordinate where its spanning coordinate equals w
    double lo = a, hi = b;
    double flo = (spansU ? pc->Value(lo).X() : pc->Value(lo).Y()) - w;
    for (int it = 0; it < 60; ++it) {
      double m = 0.5 * (lo + hi);
      double fm = (spansU ? pc->Value(m).X() : pc->Value(m).Y()) - w;
      if ((fm > 0) == (flo > 0)) lo = m, flo = fm;
      else hi = m;
    }
    gp_Pnt2d q = pc->Value(0.5 * (lo + hi));
    return spansU ? q.Y() : q.X();
  };
  double w0 = spansU ? fu0 : fv0, w1 = spansU ? fu1 : fv1;
  double mid = 0.5 * (w0 + w1), tm = trimAt(mid);
  double sideLo = spansU ? fv0 : fu0, sideHi = spansU ? fv1 : fu1;
  BRepTopAdaptor_FClass2d cls(f, 1e-7);
  double probe = tm + 0.01 * (sideHi - tm);
  bool towardsHi = cls.Perform(spansU ? gp_Pnt2d(mid, probe) : gp_Pnt2d(probe, mid)) == TopAbs_IN;
  double far = towardsHi ? sideHi : sideLo;
  TColgp_Array2OfPnt grid(1, NA, 1, NB);
  for (int i = 0; i < NA; ++i) {
    double w = w0 + (w1 - w0) * i / (NA - 1), t = trimAt(w);
    for (int j = 0; j < NB; ++j) {
      double o = t + (far - t) * j / (NB - 1);
      grid.SetValue(i + 1, j + 1, spansU ? g->Value(w, o) : g->Value(o, w));
    }
  }
  const Handle(Geom_BSplineSurface) fit = throughGrid(grid, evenly(NA), evenly(NB));
  TopoDS_Face nf = BRepBuilderAPI_MakeFace(fit, Precision::Confusion()).Face();
  // Right only when the rest of the outline lies on the surface's own sides; else go round it all.
  GProp_GProps was, now;
  BRepGProp::SurfaceProperties(f, was);
  BRepGProp::SurfaceProperties(nf, now);
  if (std::abs(std::abs(now.Mass()) - std::abs(was.Mass())) > 0.02 * std::abs(was.Mass())) return refitOutline(owner, f, e, deviation);
  if (f.Orientation() == TopAbs_REVERSED) nf.Reverse();
  // Deviation between the old trim edge and the new natural edge.
  Handle(Geom_Curve) iso = fit->VIso(fit->VKnot(1));
  TopoDS_Edge ne = BRepBuilderAPI_MakeEdge(iso).Edge();
  deviation = 0;
  for (auto& q : sample(e, 40)) {
    BRepExtrema_DistShapeShape dd(ne, BRepBuilderAPI_MakeVertex(P(q)).Vertex());
    if (dd.IsDone()) deviation = std::max(deviation, dd.Value());
  }
  BRepTools_ReShape rs;
  rs.Replace(f, nf);
  return rs.Apply(owner);
}

TopoDS_Shape replaceEdge(const TopoDS_Shape& owner, const TopoDS_Shape& edge) {
  TopoDS_Shape copy = BRepBuilderAPI_Copy(owner).Shape();
  // find the copied edge
  TopTools_IndexedMapOfShape oe, ce;
  TopExp::MapShapes(owner, TopAbs_EDGE, oe);
  TopExp::MapShapes(copy, TopAbs_EDGE, ce);
  int idx = oe.FindIndex(edge);
  require(idx > 0, "pick an edge of a surface");
  TopoDS_Edge e = TopoDS::Edge(ce(idx));
  TopTools_IndexedDataMapOfShapeListOfShape map;
  TopExp::MapShapesAndAncestors(copy, TopAbs_EDGE, TopAbs_FACE, map);
  BRep_Builder b;
  for (const auto& fs : map.FindFromKey(e)) {
    TopoDS_Face f = TopoDS::Face(fs);
    // drop the old trim curve and project the 3D edge onto the surface again
    b.UpdateEdge(e, Handle(Geom2d_Curve)(), f, BRep_Tool::Tolerance(e));
    ShapeFix_Edge sfe;
    sfe.FixAddPCurve(e, f, false, 1e-6);
  }
  ShapeFix_Shape fix(copy);
  fix.Perform();
  return fix.Shape();
}

// ---------------------------------------------------------------- space warps
namespace {
// Raise to degree 3 and split long spans so control points follow a warp closely.
void refineSurface(Handle(Geom_BSplineSurface)& bs, int minSpans) {
  if (bs->UDegree() < 3) bs->IncreaseDegree(3, bs->VDegree());
  if (bs->VDegree() < 3) bs->IncreaseDegree(bs->UDegree(), 3);
  auto refine = [&](bool u) {
    int spans = (u ? bs->NbUKnots() : bs->NbVKnots()) - 1;
    if (spans >= minSpans) return;
    TColStd_Array1OfReal k(1, u ? bs->NbUKnots() : bs->NbVKnots());
    if (u) bs->UKnots(k);
    else bs->VKnots(k);
    int per = (minSpans + spans - 1) / spans;  // new knots per existing span
    std::vector<double> add;
    for (int i = k.Lower(); i < k.Upper(); ++i)
      for (int j = 1; j < per; ++j) add.push_back(k(i) + (k(i + 1) - k(i)) * j / per);
    if (add.empty()) return;
    TColStd_Array1OfReal nk(1, int(add.size()));
    TColStd_Array1OfInteger nm(1, int(add.size()));
    for (std::size_t i = 0; i < add.size(); ++i) nk(int(i) + 1) = add[i], nm(int(i) + 1) = 1;
    if (u) bs->InsertUKnots(nk, nm);
    else bs->InsertVKnots(nk, nm);
  };
  refine(true);
  refine(false);
}
void refineCurve(Handle(Geom_BSplineCurve)& bc, int minSpans) {
  if (bc->Degree() < 3) bc->IncreaseDegree(3);
  int spans = bc->NbKnots() - 1;
  if (spans >= minSpans) return;
  TColStd_Array1OfReal k(1, bc->NbKnots());
  bc->Knots(k);
  int per = (minSpans + spans - 1) / spans;
  std::vector<double> add;
  for (int i = k.Lower(); i < k.Upper(); ++i)
    for (int j = 1; j < per; ++j) add.push_back(k(i) + (k(i + 1) - k(i)) * j / per);
  if (add.empty()) return;
  TColStd_Array1OfReal nk(1, int(add.size()));
  TColStd_Array1OfInteger nm(1, int(add.size()));
  for (std::size_t i = 0; i < add.size(); ++i) nk(int(i) + 1) = add[i], nm(int(i) + 1) = 1;
  bc->InsertKnots(nk, nm);
}
// The B-spline basis functions that are not zero at u: the first one's index (from 0) and their values.
int basisAt(const TColStd_Array1OfReal& k, int degree, int poles, double u, double* N) {
  int lo = degree, hi = poles;   // the span: k[lo] <= u < k[lo + 1]
  while (hi - lo > 1) {
    const int mid = (lo + hi) / 2;
    (u < k(k.Lower() + mid) ? hi : lo) = mid;
  }
  double left[32], right[32];
  N[0] = 1;
  for (int j = 1; j <= degree; ++j) {
    left[j] = u - k(k.Lower() + lo + 1 - j), right[j] = k(k.Lower() + lo + j) - u;
    double saved = 0;
    for (int r = 0; r < j; ++r) {
      const double t = N[r] / (right[r + 1] + left[j - r]);
      N[r] = saved + right[r + 1] * t;
      saved = left[j - r] * t;
    }
    N[j] = saved;
  }
  return lo - degree;
}
// Where each pole has its say: the knot averages.
std::vector<double> greville(const TColStd_Array1OfReal& k, int degree, int poles) {
  std::vector<double> u(static_cast<std::size_t>(poles), 0.0);
  for (int i = 0; i < poles; ++i) {
    for (int j = 1; j <= degree; ++j) u[std::size_t(i)] += k(k.Lower() + i + j);
    u[std::size_t(i)] /= degree;
  }
  return u;
}
// The poles that make a curve with these knots and weights go through the points at u. Each row of
// `through` is one point; it is overwritten by the poles. False when the system has no answer.
bool solvePoles(const TColStd_Array1OfReal& k, int degree, const std::vector<double>& w, const std::vector<double>& u,
                std::vector<std::vector<Vec3>>& through) {
  const int n = int(w.size());
  std::vector<std::vector<double>> a(static_cast<std::size_t>(n), std::vector<double>(std::size_t(n), 0.0));
  for (int r = 0; r < n; ++r) {
    double N[32];
    const int first = basisAt(k, degree, n, u[std::size_t(r)], N);
    double sum = 0;
    for (int j = 0; j <= degree; ++j) sum += N[j] * w[std::size_t(first + j)];
    for (int j = 0; j <= degree; ++j) a[std::size_t(r)][std::size_t(first + j)] = N[j] * w[std::size_t(first + j)] / sum;
  }
  // The matrix is banded and totally positive, so elimination needs no pivoting.
  for (int c = 0; c < n; ++c) {
    const double d = a[std::size_t(c)][std::size_t(c)];
    if (std::abs(d) < 1e-12) return false;
    for (int r = c + 1; r < std::min(n, c + degree + 1); ++r) {
      const double f = a[std::size_t(r)][std::size_t(c)] / d;
      if (f == 0) continue;
      for (int j = c; j < std::min(n, c + degree + 1); ++j) a[std::size_t(r)][std::size_t(j)] -= f * a[std::size_t(c)][std::size_t(j)];
      for (std::size_t m = 0; m < through[std::size_t(r)].size(); ++m)
        through[std::size_t(r)][m] = through[std::size_t(r)][m] - through[std::size_t(c)][m] * f;
    }
  }
  for (int r = n - 1; r >= 0; --r)
    for (std::size_t m = 0; m < through[std::size_t(r)].size(); ++m) {
      Vec3 v = through[std::size_t(r)][m];
      for (int j = r + 1; j < std::min(n, r + degree + 1); ++j) v = v - through[std::size_t(j)][m] * a[std::size_t(r)][std::size_t(j)];
      through[std::size_t(r)][m] = v * (1.0 / a[std::size_t(r)][std::size_t(r)]);
    }
  return true;
}
// Places to measure at: two in each span.
std::vector<double> between(const TColStd_Array1OfReal& knots) {
  std::vector<double> u;
  for (int i = knots.Lower(); i < knots.Upper(); ++i)
    for (double f : {0.3, 0.75}) u.push_back(knots(i) + (knots(i + 1) - knots(i)) * f);
  return u;
}

// Bend a curve: its poles moved, or poles that pass through the bent points, whichever is closer to
// the true shape (returned). Sharp changes in the warp favour the first, smooth ones the second.
double warpSpline(Handle(Geom_BSplineCurve)& bc, const Warp& warp) {
  if (bc->IsPeriodic()) bc->SetNotPeriodic();
  const int n = bc->NbPoles(), degree = bc->Degree();
  TColStd_Array1OfReal knots(1, bc->NbKnots()), flat(1, n + degree + 1);
  bc->Knots(knots);
  bc->KnotSequence(flat);
  const auto at = between(knots);
  auto error = [&](const Handle(Geom_BSplineCurve)& c) {
    double e = 0;
    for (double u : at) e = std::max(e, (toVec(c->Value(u)) - warp(toVec(bc->Value(u)))).length());
    return e;
  };
  Handle(Geom_BSplineCurve) moved = Handle(Geom_BSplineCurve)::DownCast(bc->Copy());
  for (int i = 1; i <= n; ++i) moved->SetPole(i, P(warp(toVec(bc->Pole(i)))));
  double best = error(moved);
  std::vector<double> w(static_cast<std::size_t>(n)), u = greville(flat, degree, n);
  std::vector<std::vector<Vec3>> d(static_cast<std::size_t>(n));
  for (int i = 0; i < n; ++i) w[std::size_t(i)] = bc->Weight(i + 1), d[std::size_t(i)] = {warp(toVec(bc->Value(u[std::size_t(i)])))};
  if (solvePoles(flat, degree, w, u, d)) {
    Handle(Geom_BSplineCurve) through = Handle(Geom_BSplineCurve)::DownCast(bc->Copy());
    for (int i = 0; i < n; ++i) through->SetPole(i + 1, P(d[std::size_t(i)][0]));
    if (const double e = error(through); e < best) best = e, moved = through;
  }
  bc = moved;
  return best;
}

double warpSpline(Handle(Geom_BSplineSurface)& bs, const Warp& warp) {
  if (bs->IsUPeriodic()) bs->SetUNotPeriodic();
  if (bs->IsVPeriodic()) bs->SetVNotPeriodic();
  const int nu = bs->NbUPoles(), nv = bs->NbVPoles(), du = bs->UDegree(), dv = bs->VDegree();
  TColStd_Array1OfReal uk(1, bs->NbUKnots()), vk(1, bs->NbVKnots()), uf(1, nu + du + 1), vf(1, nv + dv + 1);
  bs->UKnots(uk), bs->VKnots(vk), bs->UKnotSequence(uf), bs->VKnotSequence(vf);
  const auto au = between(uk), av = between(vk);
  std::vector<Vec3> truth;
  for (double u : au)
    for (double v : av) truth.push_back(warp(toVec(bs->Value(u, v))));
  auto error = [&](const Handle(Geom_BSplineSurface)& s) {
    double e = 0;
    std::size_t k = 0;
    for (double u : au)
      for (double v : av) e = std::max(e, (toVec(s->Value(u, v)) - truth[k++]).length());
    return e;
  };
  Handle(Geom_BSplineSurface) moved = Handle(Geom_BSplineSurface)::DownCast(bs->Copy());
  for (int i = 1; i <= nu; ++i)
    for (int j = 1; j <= nv; ++j) moved->SetPole(i, j, P(warp(toVec(bs->Pole(i, j)))));
  double best = error(moved);
  // Through the points: one direction at a time, which holds when the weights are a product.
  std::vector<double> wu(static_cast<std::size_t>(nu)), wv(static_cast<std::size_t>(nv));
  for (int i = 0; i < nu; ++i) wu[std::size_t(i)] = bs->Weight(i + 1, 1);
  for (int j = 0; j < nv; ++j) wv[std::size_t(j)] = bs->Weight(1, j + 1) / bs->Weight(1, 1);
  bool product = true;
  for (int i = 0; i < nu && product; ++i)
    for (int j = 0; j < nv; ++j)
      product = product && std::abs(bs->Weight(i + 1, j + 1) - wu[std::size_t(i)] * wv[std::size_t(j)]) < 1e-9;
  if (product) {
    const auto u = greville(uf, du, nu), v = greville(vf, dv, nv);
    std::vector<std::vector<Vec3>> d(static_cast<std::size_t>(nu), std::vector<Vec3>(static_cast<std::size_t>(nv)));
    for (int i = 0; i < nu; ++i)
      for (int j = 0; j < nv; ++j) d[std::size_t(i)][std::size_t(j)] = warp(toVec(bs->Value(u[std::size_t(i)], v[std::size_t(j)])));
    bool ok = solvePoles(uf, du, wu, u, d);
    std::vector<std::vector<Vec3>> t(static_cast<std::size_t>(nv), std::vector<Vec3>(static_cast<std::size_t>(nu)));
    for (int i = 0; i < nu; ++i)
      for (int j = 0; j < nv; ++j) t[std::size_t(j)][std::size_t(i)] = d[std::size_t(i)][std::size_t(j)];
    ok = ok && solvePoles(vf, dv, wv, v, t);
    if (ok) {
      Handle(Geom_BSplineSurface) through = Handle(Geom_BSplineSurface)::DownCast(bs->Copy());
      for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) through->SetPole(i + 1, j + 1, P(t[std::size_t(j)][std::size_t(i)]));
      if (const double e = error(through); e < best) best = e, moved = through;
    }
  }
  bs = moved;
  return best;
}
}  // namespace

TopoDS_Shape deform(const TopoDS_Shape& s, const Warp& warp, int minSpans) {
  if (!mesh::mixed(s).empty()) throw GeometryError("blocks and mixed objects cannot be bent; explode them first");
  require(!s.IsNull(), "nothing to deform");
  if (auto m = mesh::of(s)) return mesh::toShape(mesh::mapped(*m, warp));
  // Points move with the rest (Flow, Twist, Bend ... on a point object or a set of them).
  if (!TopExp_Explorer(s, TopAbs_EDGE).More()) {
    std::vector<TopoDS_Vertex> points;
    for (TopExp_Explorer e(s, TopAbs_VERTEX); e.More(); e.Next())
      points.push_back(BRepBuilderAPI_MakeVertex(P(warp(toVec(BRep_Tool::Pnt(TopoDS::Vertex(e.Current())))))).Vertex());
    require(!points.empty(), "nothing to deform");
    if (points.size() == 1) return points[0];
    BRep_Builder b;
    TopoDS_Compound comp;
    b.MakeCompound(comp);
    for (auto& v : points) b.Add(comp, v);
    return comp;
  }
  // NURBS-convert the whole shape so every face's trims stay consistent with its new surface.
  BRepBuilderAPI_NurbsConvert nc(s, true);
  TopoDS_Shape ns = nc.Shape();
  Bnd_Box box;
  BRepBndLib::Add(s, box);
  const double size = std::sqrt(box.SquareExtent()), close = std::max(1e-3, size * 2e-5);
  // Curves on their own: one stays one, curves that meet end to end become one wire.
  auto curves = [&](const TopoDS_Shape& part) -> TopoDS_Shape {
    if (part.ShapeType() == TopAbs_VERTEX)
      return BRepBuilderAPI_MakeVertex(P(warp(toVec(BRep_Tool::Pnt(TopoDS::Vertex(part)))))).Vertex();
    BRepBuilderAPI_MakeWire mw;
    std::vector<TopoDS_Edge> edges;
    for (TopExp_Explorer e(part, TopAbs_EDGE); e.More(); e.Next()) {
      TopoDS_Edge ed = TopoDS::Edge(e.Current());
      const auto whole = edgeNurbs(ed);
      if (whole.IsNull()) continue;
      // More knots until the bent curve is as close as the object's size asks.
      Handle(Geom_BSplineCurve) bc;
      for (int spans = 2 * minSpans;; spans *= 2) {
        bc = Handle(Geom_BSplineCurve)::DownCast(whole->Copy());
        refineCurve(bc, spans);
        if (warpSpline(bc, warp) <= close || spans >= 8 * minSpans) break;
      }
      TopoDS_Edge ne = BRepBuilderAPI_MakeEdge(bc).Edge();
      if (ed.Orientation() == TopAbs_REVERSED) ne.Reverse();
      edges.push_back(ne);
    }
    require(!edges.empty(), "nothing to deform");
    if (edges.size() == 1) return edges[0];
    for (auto& e : edges) mw.Add(e);
    if (mw.IsDone()) return mw.Wire();
    BRep_Builder b;
    TopoDS_Compound comp;
    b.MakeCompound(comp);
    for (auto& e : edges) b.Add(comp, e);
    return comp;
  };
  if (!TopExp_Explorer(ns, TopAbs_FACE).More()) return curves(ns);
  Remake remake;
  remake.tol = std::max(1e-4, size * 1e-5);
  remake.loose = curves;
  remake.mustClose = true;  // faces that no longer meet are not passed off as a solid
  remake.face = [&](const TopoDS_Face& f) -> TopoDS_Shape {
    TopLoc_Location loc;
    Handle(Geom_BSplineSurface) bs = Handle(Geom_BSplineSurface)::DownCast(BRep_Tool::Surface(f, loc));
    require(!bs.IsNull(), "a face could not be turned into NURBS");
    bs = Handle(Geom_BSplineSurface)::DownCast(bs->Copy());
    if (!loc.IsIdentity()) bs->Transform(loc.Transformation());
    Handle(Geom_BSplineSurface) bent;
    for (int spans = minSpans;; spans *= 2) {
      bent = Handle(Geom_BSplineSurface)::DownCast(bs->Copy());
      refineSurface(bent, spans);
      if (warpSpline(bent, warp) <= close || spans >= 4 * minSpans) break;
    }
    return retrimOn(f, bent, 1, 0, 1, 0);
  };
  return remake(ns);
}

Warp twistWarp(const Vec3& a, const Vec3& b, double degrees, bool infinite) {
  Vec3 axis = b - a;
  double len = axis.length();
  require(len > 1e-9, "the twist axis needs two different points");
  Vec3 d = axis / len;
  double rad = degrees * kPi / 180.0;
  return [=](const Vec3& p) {
    const double along = (p - a).dot(d) / len, t = infinite ? along : std::clamp(along, 0.0, 1.0);
    gp_Trsf r;
    r.SetRotation(gp_Ax1(P(a), gp_Dir(d.x, d.y, d.z)), rad * t);
    return toVec(P(p).Transformed(r));
  };
}

Warp taperWarp(const Vec3& a, const Vec3& b, double endScale, const Vec3& flat, bool infinite) {
  Vec3 axis = b - a;
  double len = axis.length();
  require(len > 1e-9, "the taper axis needs two different points");
  require(endScale >= 0, "the end scale can't be negative");
  Vec3 d = axis / len;
  return [=](const Vec3& p) {
    double along = (p - a).dot(d);
    double t = infinite ? along / len : std::clamp(along / len, 0.0, 1.0);
    Vec3 c = a + d * along;
    const double k = std::max(0.0, 1.0 + (endScale - 1.0) * t);
    Vec3 off = p - c;
    if (flat.length() < 1e-9) return c + off * k;
    const Vec3 keep = flat.normalized() * off.dot(flat.normalized());
    return c + keep + (off - keep) * k;
  };
}

Warp bendWarp(const Vec3& a, const Vec3& b, const Vec3& planeNormal, double degrees, bool symmetric, bool limit) {
  // The spine a-b bends into an arc of the given angle, curling towards +side in the bend plane.
  Vec3 axis = b - a;
  double len = axis.length();
  require(len > 1e-9, "the spine needs two different points");
  require(std::abs(degrees) > 1e-6 && std::abs(degrees) < 360, "bend between 0 and 360 degrees");
  Vec3 d = axis / len;
  Vec3 side = planeNormal.cross(d).normalized();
  if (side.length() < 0.5) side = d.cross(Vec3{0, 0, 1}).normalized();
  double ang = degrees * kPi / 180.0;
  double R = len / ang;  // signed radius
  return [=](const Vec3& p) {
    double s = (p - a).dot(d), w = (p - a).dot(side);
    Vec3 rest = (p - a) - d * s - side * w;
    const double way = symmetric && s < 0 ? -1 : 1;  // behind the start: the mirror image
    s *= way;
    double sc = limit ? std::clamp(s, 0.0, len) : std::max(s, 0.0);
    double th = sc / R;
    double r = R - w;
    Vec3 q = a + d * (r * std::sin(th)) + side * (R - r * std::cos(th));
    // Beyond the spine ends the shape carries on straight along the tangent.
    if (s != sc) {
      Vec3 tangent = d * std::cos(th) + side * std::sin(th);
      q = q + tangent * (s - sc);
    }
    if (way < 0) q = q - d * (2 * (q - a).dot(d));
    return q + rest;
  };
}

}  // namespace ak::srf
