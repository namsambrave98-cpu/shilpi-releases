// Everyday commands: measuring (AreaCentroid, VolumeMoments, Radius, Curvature,
// ClosestPt, CrvDeviation, EvaluatePt ...), more solids (TruncatedCone, Tube,
// Paraboloid ...), curves through points, curve pieces and Shear.
#include <GeomAdaptor_Curve.hxx>
#include <akriti/commands.hpp>
#include <akriti/modelling.hpp>
#include <akriti/surfaces.hpp>

#include "command_helpers.hpp"
#include "curve_chain.hpp"
#include <akriti/mesh.hpp>
#include <akriti/nurbs.hpp>

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_GTransform.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GProp_GProps.hxx>
#include <GProp_PrincipalProps.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <GeomConvert.hxx>
#include <GeomConvert_ApproxCurve.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_Parabola.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <gp_GTrsf.hxx>

#include <algorithm>
#include <cmath>

#include <TopTools_IndexedMapOfShape.hxx>
#include <TopExp.hxx>

namespace ak {

using namespace cmdutil;

namespace {

NamedShape freshNS(const TopoDS_Shape& s, const char* tag) { return {s, nameFresh(s, nextTag(tag))}; }

std::string ptStr(const Vec3& p) { return fmt(p.x) + ", " + fmt(p.y) + ", " + fmt(p.z); }

// The curve as one NURBS curve (several pieces are joined into one, within 1e-6).
Handle(Geom_BSplineCurve) asOneCurve(const TopoDS_Shape& s) {
  int edges = 0;
  TopoDS_Edge only;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) ++edges, only = TopoDS::Edge(e.Current());
  if (edges == 0) throw GeometryError("pick a curve");
  if (edges == 1) {
    double f, l;
    Handle(Geom_Curve) c = BRep_Tool::Curve(only, f, l);
    Handle(Geom_BSplineCurve) b = GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(c, f, l));
    if (only.Orientation() == TopAbs_REVERSED) b->Reverse();
    return b;
  }
  TopoDS_Wire w;
  if (s.ShapeType() == TopAbs_WIRE) w = TopoDS::Wire(s);
  else {
    BRepBuilderAPI_MakeWire mk;
    for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) mk.Add(TopoDS::Edge(e.Current()));
    w = mk.Wire();
  }
  Handle(BRepAdaptor_CompCurve) hc = new BRepAdaptor_CompCurve(w);
  GeomConvert_ApproxCurve ap(hc, 1e-6, GeomAbs_C0, 1000, 5);
  if (!ap.HasResult()) throw GeometryError("could not join the curve's pieces into one");
  return ap.Curve();
}

double paramAt(const Handle(Geom_BSplineCurve)& c, const Vec3& p) {
  GeomAPI_ProjectPointOnCurve pr(occ::P(p), c);
  if (pr.NbPoints() == 0) {
    // ends are not always found by the projection
    double d0 = c->StartPoint().Distance(occ::P(p)), d1 = c->EndPoint().Distance(occ::P(p));
    return d0 < d1 ? c->FirstParameter() : c->LastParameter();
  }
  return pr.LowerDistanceParameter();
}

TopoDS_Shape piece(const Handle(Geom_BSplineCurve)& c, double a, double b) {
  if (b - a < 1e-12) throw GeometryError("the two points are at the same place on the curve");
  Handle(Geom_BSplineCurve) cp = Handle(Geom_BSplineCurve)::DownCast(c->Copy());
  cp->Segment(a, b);
  return BRepBuilderAPI_MakeEdge(cp).Edge();
}

// The piece of a curve from one place to another, keeping its lines and arcs. On a closed curve it runs the way
// the curve runs, from the first place to the second, also across the join.
TopoDS_Shape between(const TopoDS_Shape& curve, const Vec3& from, const Vec3& to) {
  const Chain k(curve);
  double s = k.nearest(from), t = k.nearest(to);
  if (std::abs(s - t) < 1e-9) throw GeometryError("the two points are at the same place on the curve");
  if (!k.closed() && s > t) std::swap(s, t);
  return k.part(s, t).shape();
}

// Least-squares line or plane through points: centroid and the principal directions.
void fitPoints(const std::vector<Vec3>& pts, Vec3& centre, Vec3 axes[3]) {
  centre = {};
  for (auto& p : pts) centre += p;
  centre = centre / double(pts.size());
  double m[3][3] = {};
  for (auto& p : pts) {
    Vec3 d = p - centre;
    double v[3] = {d.x, d.y, d.z};
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) m[i][j] += v[i] * v[j];
  }
  // Jacobi eigen-decomposition of the 3x3 covariance.
  double V[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  for (int sweep = 0; sweep < 50; ++sweep) {
    for (int p = 0; p < 2; ++p)
      for (int q = p + 1; q < 3; ++q) {
        if (std::abs(m[p][q]) < 1e-18) continue;
        double th = 0.5 * std::atan2(2 * m[p][q], m[q][q] - m[p][p]);
        double c = std::cos(th), s = std::sin(th);
        for (int k = 0; k < 3; ++k) {
          double mkp = m[k][p], mkq = m[k][q];
          m[k][p] = c * mkp - s * mkq;
          m[k][q] = s * mkp + c * mkq;
        }
        for (int k = 0; k < 3; ++k) {
          double mpk = m[p][k], mqk = m[q][k];
          m[p][k] = c * mpk - s * mqk;
          m[q][k] = s * mpk + c * mqk;
        }
        for (int k = 0; k < 3; ++k) {
          double vkp = V[k][p], vkq = V[k][q];
          V[k][p] = c * vkp - s * vkq;
          V[k][q] = s * vkp + c * vkq;
        }
      }
  }
  int idx[3] = {0, 1, 2};
  std::sort(idx, idx + 3, [&](int a, int b) { return m[a][a] > m[b][b]; });
  for (int k = 0; k < 3; ++k) axes[k] = Vec3{V[0][idx[k]], V[1][idx[k]], V[2][idx[k]]}.normalized();
}

// Points on top of the one before are passed over: a curve cannot go through the same place twice running.
std::vector<Vec3> noRepeats(const std::vector<Vec3>& points, double tolerance) {
  std::vector<Vec3> out;
  for (const Vec3& p : points)
    if (out.empty() || (p - out.back()).length() > tolerance) out.push_back(p);
  if (out.size() > 2 && (out.front() - out.back()).length() <= tolerance) out.pop_back();
  return out;
}

std::vector<Vec3> pointObjects(CommandContext& c, std::size_t input) {
  std::vector<Vec3> pts;
  for (auto id : c.objects(input)) {
    auto o = c.doc().get(id);
    for (TopExp_Explorer v(o->shape, TopAbs_VERTEX); v.More(); v.Next())
      pts.push_back(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(v.Current()))));
  }
  return pts;
}

bool isPointObject(const Object& o) { return o.kind() == GeomKind::Point; }

// The edge of a shape nearest a point, and the parameter on it.
bool nearestOnEdges(const TopoDS_Shape& s, const Vec3& p, TopoDS_Edge& edge, double& t) {
  double best = 1e300;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
    const TopoDS_Edge& ed = TopoDS::Edge(e.Current());
    if (BRep_Tool::Degenerated(ed)) continue;
    double f, l;
    Handle(Geom_Curve) cu = BRep_Tool::Curve(ed, f, l);
    if (cu.IsNull()) continue;
    GeomAPI_ProjectPointOnCurve pr(occ::P(p), cu, f, l);
    double d = 1e300, u = f;
    if (pr.NbPoints() > 0) d = pr.LowerDistance(), u = pr.LowerDistanceParameter();
    for (double end : {f, l})
      if (cu->Value(end).Distance(occ::P(p)) < d) d = cu->Value(end).Distance(occ::P(p)), u = end;
    if (d < best) best = d, edge = ed, t = u;
  }
  return best < 1e300;
}

}  // namespace

TopoDS_Shape curvePiece(const TopoDS_Shape& curve, const Vec3& from, const Vec3& to) { return between(curve, from, to); }

void registerEverydayCommands(CommandRegistry& r) {
  // ---------------------------------------------------------------- measuring
  add(r, {"AreaCentroid", {}, "Mark the area centroid of surfaces or closed flat curves with a point", "Analyze",
          Persona::All, {objs("Surfaces, polysurfaces or closed flat curves")},
          [](CommandContext& c) {
            Vec3 sum;
            double whole = 0;
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              TopoDS_Shape s = o->shape;
              if (o->kind() == GeomKind::Curve) s = geom::planarSurface({s}).shape;
              GProp_GProps g = geom::massProperties(s, false);
              if (g.Mass() <= 0) throw GeometryError("#" + std::to_string(id) + " has no area");
              Vec3 p = occ::toVec(g.CentreOfMass());
              c.addResult(geom::point(p));
              c.print("Area centroid = " + ptStr(p) + "  (area " + fmt(g.Mass(), 4) + ")");
              sum = sum + p * g.Mass(), whole += g.Mass();
            }
            if (c.objects(0).size() > 1) c.print("All together: centroid = " + ptStr(sum / whole) + "  (area " + fmt(whole, 4) + ")");
          }});
  add(r, {"VolumeCentroid", {}, "Mark the volume centroid of closed solids with a point", "Analyze", Persona::All,
          {objs("Closed solids or meshes", [](const Object& o) { return isSolid(o) || o.kind() == GeomKind::Mesh; })},
          [](CommandContext& c) {
            Vec3 sum;
            double whole = 0;
            for (auto id : c.objects(0)) {
              GProp_GProps g = geom::massProperties(c.doc().get(id)->shape, true);
              Vec3 p = occ::toVec(g.CentreOfMass());
              c.addResult(geom::point(p));
              c.print("Volume centroid = " + ptStr(p) + "  (volume " + fmt(g.Mass(), 4) + ")");
              sum = sum + p * g.Mass(), whole += g.Mass();
            }
            if (c.objects(0).size() > 1 && whole > 0) c.print("All together: centroid = " + ptStr(sum / whole) + "  (volume " + fmt(whole, 4) + ")");
          }});
  auto moments = [](CommandContext& c, bool volume) {
    GProp_GProps all(gp_Pnt(0, 0, 0));   // every object together
    int counted = 0;
    for (auto id : c.objects(0)) {
      auto o = c.doc().get(id);
      TopoDS_Shape sh = o->shape;
      if (!volume && o->kind() == GeomKind::Curve) sh = geom::planarSurface({sh}).shape;  // closed flat curve
      GProp_GProps g = geom::massProperties(sh, volume);
      gp_Mat in = g.MatrixOfInertia();
      GProp_PrincipalProps pp = g.PrincipalProperties();
      double i1, i2, i3;
      pp.Moments(i1, i2, i3);
      c.print("#" + std::to_string(id) + (volume ? " volume " : " area ") + fmt(g.Mass(), 4) + ", centroid " +
              ptStr(occ::toVec(g.CentreOfMass())));
      c.print("  inertia about the centroid: Ixx " + fmt(in(1, 1), 4) + ", Iyy " + fmt(in(2, 2), 4) + ", Izz " +
              fmt(in(3, 3), 4) + ", Ixy " + fmt(in(1, 2), 4) + ", Ixz " + fmt(in(1, 3), 4) + ", Iyz " + fmt(in(2, 3), 4));
      c.print("  principal moments: " + fmt(i1, 4) + ", " + fmt(i2, 4) + ", " + fmt(i3, 4));
      const double m = g.Mass();
      const gp_Pnt at = g.CentreOfMass();
      c.print("  about the world axes: Ixx " + fmt(in(1, 1) + m * (at.Y() * at.Y() + at.Z() * at.Z()), 4) + ", Iyy " +
              fmt(in(2, 2) + m * (at.X() * at.X() + at.Z() * at.Z()), 4) + ", Izz " + fmt(in(3, 3) + m * (at.X() * at.X() + at.Y() * at.Y()), 4));
      all.Add(g), ++counted;
      if (m > 0)
        c.print("  radii of gyration: " + fmt(std::sqrt(i1 / m), 4) + ", " + fmt(std::sqrt(i2 / m), 4) + ", " +
                fmt(std::sqrt(i3 / m), 4));
    }
    if (counted > 1) {
      const gp_Mat in = all.MatrixOfInertia();
      c.print("All " + std::to_string(counted) + " together: " + (volume ? "volume " : "area ") + fmt(all.Mass(), 4) + ", centroid " +
              ptStr(occ::toVec(all.CentreOfMass())));
      c.print("  inertia about the centroid: Ixx " + fmt(in(1, 1), 4) + ", Iyy " + fmt(in(2, 2), 4) + ", Izz " + fmt(in(3, 3), 4));
    }
  };
  add(r, {"AreaMoments", {}, "Report area, centroid, moments of inertia and radii of gyration", "Analyze",
          Persona::All, {objs("Surfaces, polysurfaces or closed flat curves")}, [moments](CommandContext& c) { moments(c, false); },
          false});
  add(r, {"VolumeMoments", {}, "Report volume, centroid, moments of inertia and radii of gyration", "Analyze",
          Persona::All, {objs("Closed solids or meshes", [](const Object& o) { return isSolid(o) || o.kind() == GeomKind::Mesh; })}, [moments](CommandContext& c) { moments(c, true); }, false});
  auto radius = [](CommandContext& c, bool diameter) {
    Vec3 p = c.point(1);
    auto s = c.shapes(0)[0];
    TopoDS_Edge ed;
    double t = 0;
    if (!nearestOnEdges(s, p, ed, t)) throw GeometryError("could not find the curve near that point");
    BRepAdaptor_Curve cu(ed);
    if (cu.GetType() == GeomAbs_Circle) {
      double rr = cu.Circle().Radius();
      c.resultMessage = diameter ? "Diameter = " + fmt(2 * rr, 4) : "Radius = " + fmt(rr, 4);
    } else {
      gp_Pnt q;
      gp_Vec d1, d2;
      cu.D2(t, q, d1, d2);
      double k = d1.Crossed(d2).Magnitude() / std::pow(d1.Magnitude(), 3);
      if (k < 1e-12) c.resultMessage = "The curve is straight there";
      else c.resultMessage = std::string(diameter ? "Diameter of curvature = " + fmt(2 / k, 4) : "Radius of curvature = " + fmt(1 / k, 4)) + " (not a circle)";
    }
  };
  {
    InputSpec crvE = objs("Curve or edge", isCurve, 1, false);
    crvE.acceptEdges = true;
    InputSpec on = onPicked(pt("Point on the curve"));
    on.fromPick = true;  // one click on the curve names it and the place, as in Rhino
    add(r, {"Radius", {}, "Report the radius of a circle or arc, or the radius of curvature at a point", "Analyze",
            Persona::All, {crvE, on}, [radius](CommandContext& c) { radius(c, false); }, false});
    add(r, {"Diameter", {}, "Report the diameter of a circle or arc", "Analyze", Persona::All,
            {crvE, on}, [radius](CommandContext& c) { radius(c, true); }, false});
  }
  InputSpec bent = onPicked(pt("Point on it"));
  bent.options = {OptionSpec::toggle("MarkCurvature", false, false)};
  add(r, {"Curvature", {}, "Report the curvature of a curve or surface at a point; MarkCurvature=Yes draws the circle of a curve's bend", "Analyze", Persona::All,
          {obj1("Curve or surface", notMesh), bent},
          [](CommandContext& c) {
            auto o = c.doc().get(c.object(0));
            Vec3 p = c.point(1);
            if (o->kind() == GeomKind::Curve) {
              TopoDS_Edge ed;
              double t = 0;
              if (!nearestOnEdges(o->shape, p, ed, t)) throw GeometryError("no curve near that point");
              BRepAdaptor_Curve cu(ed);
              gp_Pnt q;
              gp_Vec d1, d2;
              cu.D2(t, q, d1, d2);
              Vec3 v1 = occ::toVec(d1), v2 = occ::toVec(d2);
              double k = v1.cross(v2).length() / std::pow(v1.length(), 3);
              if (k < 1e-12) {
                c.print("Straight at " + ptStr(occ::toVec(q)));
              } else {
                Vec3 tt = v1.normalized();
                Vec3 nrm = (v2 - tt * v2.dot(tt)).normalized();
                c.print("Radius of curvature " + fmt(1 / k, 4) + ", centre " + ptStr(occ::toVec(q) + nrm * (1 / k)));
                if (c.a().on("MarkCurvature")) {
                  Plane at;
                  at.origin = occ::toVec(q) + nrm * (1 / k), at.xAxis = nrm * -1.0, at.yAxis = tt;
                  c.addResult(geom::circle(at, 1 / k));
                  c.addResult(geom::point(at.origin));
                }
              }
            } else {
              double best = 1e300;
              for (TopExp_Explorer f(o->shape, TopAbs_FACE); f.More(); f.Next()) {
                TopoDS_Face face = TopoDS::Face(f.Current());
                ShapeAnalysis_Surface sa(BRep_Tool::Surface(face));
                gp_Pnt2d uv = sa.ValueOfUV(occ::P(p), 1e-7);
                if (sa.Gap() > best) continue;
                best = sa.Gap();
                BRepAdaptor_Surface as(face);
                BRepLProp_SLProps pr(as, uv.X(), uv.Y(), 2, 1e-9);
                if (!pr.IsCurvatureDefined()) continue;
                // Positive where the surface bends away from its outward side (a sphere is positive).
                double sg = face.Orientation() == TopAbs_REVERSED ? 1 : -1;
                double k1 = sg * pr.MaxCurvature(), k2 = sg * pr.MinCurvature();
                if (k1 < k2) std::swap(k1, k2);
                c.resultMessage = "Principal curvatures " + fmt(k1, 6) + " and " + fmt(k2, 6) + " (radii " +
                                  (std::abs(k1) > 1e-12 ? fmt(1 / k1, 4) : std::string("flat")) + " and " +
                                  (std::abs(k2) > 1e-12 ? fmt(1 / k2, 4) : std::string("flat")) + "), Gaussian " +
                                  fmt(pr.GaussianCurvature(), 6) + ", mean " + fmt(sg * pr.MeanCurvature(), 6);
              }
            }
          },
          false});
  add(r, {"ClosestPt", {}, "Mark the point on objects nearest to a picked point", "Analyze", Persona::All,
          {objs("Objects"), pt("Point to measure from")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              BRepExtrema_DistShapeShape ex(c.doc().get(id)->shape, geom::point(c.point(1)).shape);
              if (!ex.IsDone() || ex.NbSolution() == 0) continue;
              Vec3 q = occ::toVec(ex.PointOnShape1(1));
              c.addResult(geom::point(q));
              c.print("Closest point on #" + std::to_string(id) + " = " + ptStr(q) + ", distance " + fmt(ex.Value(), 4));
            }
          }});
  {
    InputSpec a = objs("First curve", isCurve, 1, false), b = objs("Second curve", isCurve, 1, false);
    a.acceptEdges = b.acceptEdges = true;
    add(r, {"CrvDeviation", {}, "Report how far apart two curves are: largest and smallest gaps", "Analyze",
            Persona::All, {a, b},
            [](CommandContext& c) {
              auto ca = c.shapes(0)[0], cb = c.shapes(1)[0];
              BRepBuilderAPI_MakeWire mw;
              for (TopExp_Explorer e(ca, TopAbs_EDGE); e.More(); e.Next()) mw.Add(TopoDS::Edge(e.Current()));
              if (!mw.IsDone()) throw GeometryError("the first curve's pieces do not join");
              BRepAdaptor_CompCurve aa(mw.Wire());
              double mx = 0, mn = 1e300;
              Vec3 at;
              const int n = 200;
              for (int i = 0; i <= n; ++i) {
                double u = aa.FirstParameter() + (aa.LastParameter() - aa.FirstParameter()) * i / n;
                Vec3 p = occ::toVec(aa.Value(u));
                double d = geom::distance(cb, geom::point(p).shape);
                if (d > mx) mx = d, at = p;
                mn = std::min(mn, d);
              }
              c.resultMessage = "Largest gap " + fmt(mx, 5) + " (at " + ptStr(at) + "), smallest gap " + fmt(mn, 5);
            },
            false});
  }
  add(r, {"EvaluatePt", {}, "Report the coordinates of a point in world and construction plane terms", "Analyze",
          Persona::All, {pt("Point")},
          [](CommandContext& c) {
            Vec3 p = c.point(0);
            const Plane& cp = c.cplane();
            Vec3 d = p - cp.origin;
            c.resultMessage = "World " + ptStr(p) + "; construction plane " + fmt(d.dot(cp.xAxis)) + ", " +
                              fmt(d.dot(cp.yAxis)) + ", " + fmt(d.dot(cp.normal()));
          },
          false});

  // ---------------------------------------------------------------- solids
  add(r, {"TruncatedPyramid", {}, "Pyramid with a flat top on a regular polygon base", "Solids", Persona::Model,
          {pt("Centre of base"), num("Radius of base corners", "10"), num("Radius of top corners", "5"),
           num("Number of sides", "4"), num("Height", "10")},
          [](CommandContext& c) {
            Plane base = planeAt(c.cplane(), c.point(0));
            if (c.number(2) <= 0) throw GeometryError("the top radius must be more than zero (use Pyramid for a point)");
            Plane top = base;
            top.origin = base.origin + base.normal() * c.number(4);
            auto b = geom::polygon(base, c.number(1), c.integer(3));
            auto t = geom::polygon(top, c.number(2), c.integer(3));
            c.addResult(geom::loft({b, t}, true, true));
          }});
  InputSpec dishVertex = pt("Vertex");
  dishVertex.options = {OptionSpec::toggle("MarkFocus", false, false)};
  add(r, {"Paraboloid", {}, "Paraboloid dish by vertex, focus distance and depth (MarkFocus)", "Solids", Persona::Model,
          {dishVertex, num("Focal length", "10"), num("Depth", "20"), choice("Solid", {"Yes", "No"}, "Yes")},
          [](CommandContext& c) {
            double f = c.number(1), h = c.number(2);
            if (f <= 0 || h <= 0) throw GeometryError("the focal length and depth must be more than zero");
            const Plane& cp = c.cplane();
            Vec3 v = c.point(0), n = cp.normal(), x = cp.xAxis;
            double rEnd = std::sqrt(4 * f * h);
            // Half profile from the vertex out to the rim: P(u) = v + n u^2/4f + x u, revolved about n.
            Handle(Geom_Parabola) par = new Geom_Parabola(gp_Ax2(occ::P(v), occ::D(n.cross(x)), occ::D(n)), f);
            TopoDS_Edge prof = BRepBuilderAPI_MakeEdge(new Geom_TrimmedCurve(par, 0, rEnd)).Edge();
            NamedShape dish = geom::revolve({prof, {}}, v, n, 360);
            if (c.text(3) == "Yes") {
              auto capped = geom::cap(dish);
              c.addResult(capped);
            } else {
              c.addResult(dish);
            }
            if (c.a().on("MarkFocus")) c.addResult(geom::point(v + n * f));
          }});

  // ---------------------------------------------------------------- curves
  {
    InputSpec through = objs("Point objects, in order", isPointObject, 2);
    through.options = {OptionSpec::list("CurveType", {"Interpolated", "ControlPoint"}, "Interpolated"),
                       OptionSpec::number("Degree", "3", false).as("Degree of a ControlPoint curve")};
    add(r, {"CurveThroughPt", {}, "Smooth curve through point objects, in the order picked; CurveType=ControlPoint takes them as control points (Degree)",
            "Curves", Persona::All, {through, choice("Closed", {"No", "Yes"}, "No")},
            [](CommandContext& c) {
              const auto pts = noRepeats(pointObjects(c, 0), c.doc().state().absoluteTolerance);
              const bool closed = c.text(1) == "Yes";
              if (c.a().opt("CurveType") == "ControlPoint")
                c.addResult(geom::controlPointCurve(pts, std::clamp(int(c.a().num("Degree", 3)), 1, 11), closed));
              else
                c.addResult(geom::interpCurve(pts, closed));
            }});
  }
  InputSpec polylines = objs("Polylines", isCurve);
  polylines.options = {OptionSpec::list("CurveType", {"Interpolated", "ControlPoint"}, "Interpolated"),
                       OptionSpec::number("Degree", "3", false).as("Degree of a ControlPoint curve")};
  add(r, {"CurveThroughPolyline", {}, "Smooth curve through the corners of polylines; CurveType=ControlPoint takes them as control points (Degree)",
          "Curves", Persona::All, {polylines},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              std::vector<Vec3> pts;
              TopoDS_Wire w;
              if (o->shape.ShapeType() == TopAbs_WIRE) w = TopoDS::Wire(o->shape);
              else w = BRepBuilderAPI_MakeWire(TopoDS::Edge(TopExp_Explorer(o->shape, TopAbs_EDGE).Current())).Wire();
              for (BRepTools_WireExplorer x(w); x.More(); x.Next()) pts.push_back(occ::toVec(BRep_Tool::Pnt(x.CurrentVertex())));
              Vec3 s, e, ts, te;
              mdl::curveEnds(w, s, e, ts, te);
              bool closed = (s - e).length() < 1e-9;
              if (!closed) pts.push_back(e);
              pts = noRepeats(pts, c.doc().state().absoluteTolerance);
              if (c.a().opt("CurveType") == "ControlPoint")
                c.addResult(geom::controlPointCurve(pts, std::clamp(int(c.a().num("Degree", 3)), 1, 11), closed));
              else
                c.addResult(geom::interpCurve(pts, closed));
            }
          }});
  add(r, {"LineThroughPt", {}, "Best-fit line through point objects", "Curves", Persona::All,
          {objs("Point objects", isPointObject, 2)},
          [](CommandContext& c) {
            auto pts = pointObjects(c, 0);
            Vec3 ctr, ax[3];
            fitPoints(pts, ctr, ax);
            double lo = 1e300, hi = -1e300;
            for (auto& p : pts) lo = std::min(lo, (p - ctr).dot(ax[0])), hi = std::max(hi, (p - ctr).dot(ax[0]));
            c.addResult(geom::line(ctr + ax[0] * lo, ctr + ax[0] * hi));
          }});
  add(r, {"PlaneThroughPt", {}, "Best-fit flat surface through point objects", "Surfaces", Persona::All,
          {objs("Point objects", isPointObject, 3)},
          [](CommandContext& c) {
            auto pts = pointObjects(c, 0);
            Vec3 ctr, ax[3];
            fitPoints(pts, ctr, ax);
            double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
            for (auto& p : pts) {
              Vec3 d = p - ctr;
              u0 = std::min(u0, d.dot(ax[0])), u1 = std::max(u1, d.dot(ax[0]));
              v0 = std::min(v0, d.dot(ax[1])), v1 = std::max(v1, d.dot(ax[1]));
            }
            Plane pl{ctr + ax[0] * u0 + ax[1] * v0, ax[0], ax[1]};
            c.addResult(geom::planeSurface(pl, std::max(1e-6, u1 - u0), std::max(1e-6, v1 - v0)));
          }});
  add(r, {"PointGrid", {}, "Grid of point objects on the construction plane", "Curves", Persona::All,
          {pt("Corner of grid"), num("Points in x", "5"), num("Points in y", "5"), num("Spacing in x", "10"),
           num("Spacing in y", "10")},
          [](CommandContext& c) {
            const Plane& cp = c.cplane();
            for (int i = 0; i < c.integer(1); ++i)
              for (int j = 0; j < c.integer(2); ++j)
                c.addResult(geom::point(c.point(0) + cp.xAxis * (i * c.number(3)) + cp.yAxis * (j * c.number(4))));
          }});
  {
    InputSpec cv = objs("Curve", isCurve, 1, false);
    cv.options = {OptionSpec::toggle("FromMidpoint", false, false), OptionSpec::toggle("MarkEnds", false, false)};
    InputSpec shorten = cv;
    shorten.options.push_back(OptionSpec::toggle("Copy", false, false));
    // The end of the piece may be typed as a length from its start (negative: towards the curve's start).
    InputSpec finish = pt("End of piece (or its length)");
    finish.orNumber = true;
    auto asked = [](InputSpec first, InputSpec last) {
      std::vector<InputSpec> in{std::move(first), pt("Start of piece"), std::move(last)};
      const char* keys[] = {"curve", "from", "to"};
      for (std::size_t i = 0; i < 3; ++i) in[i].key = keys[i];
      return in;
    };
    auto taken = [](CommandContext& c) {
      const Answers a = c.a();
      const TopoDS_Shape curve = c.doc().get(refObject(a.object("curve")))->shape;
      if (a.on("FromMidpoint")) {
        // "from" is the middle; the end, or a typed length, is how far the piece reaches each way along the curve.
        const auto b = asOneCurve(curve);
        const double mid = paramAt(b, a.point("from"));
        GeomAdaptor_Curve along(b);
        const double reach = a.isNumber("to") ? std::abs(a.number("to"))
                                              : std::abs(GCPnts_AbscissaPoint::Length(along, mid, paramAt(b, a.point("to"))));
        if (reach < 1e-9) throw GeometryError("the piece needs a length");
        const GCPnts_AbscissaPoint down(1e-7, along, -reach, mid), up(1e-7, along, reach, mid);
        const double slack = 1e-6 * (b->LastParameter() - b->FirstParameter());
        if (!down.IsDone() || !up.IsDone() || down.Parameter() < b->FirstParameter() - slack || up.Parameter() > b->LastParameter() + slack)
          throw GeometryError("the curve ends before the piece reaches that far from the middle");
        return piece(b, std::max(down.Parameter(), b->FirstParameter()), std::min(up.Parameter(), b->LastParameter()));
      }
      if (!a.isNumber("to")) return between(curve, a.point("from"), a.point("to"));
      const double length = a.number("to");
      if (std::abs(length) < 1e-9) throw GeometryError("the piece needs a length");
      const auto b = asOneCurve(curve);
      const double a0 = paramAt(b, a.point("from"));
      GeomAdaptor_Curve along(b);
      const GCPnts_AbscissaPoint at(1e-7, along, length, a0);
      double a1 = at.IsDone() ? at.Parameter() : (length > 0 ? b->LastParameter() : b->FirstParameter());
      a1 = std::clamp(a1, b->FirstParameter(), b->LastParameter());
      if (std::abs(a1 - a0) < 1e-9) throw GeometryError("there is no curve that way from that point");
      return piece(b, std::min(a0, a1), std::max(a0, a1));
    };
    auto markEnds = [](CommandContext& c, const TopoDS_Shape& part) {
      Vec3 s, e, ts, te;
      mdl::curveEnds(part, s, e, ts, te);
      c.addResult(geom::point(s));
      c.addResult(geom::point(e));
    };
    auto stepped = [](CommandDef d) {
      d.next = [in = d.inputs](const Answers& a) -> std::optional<InputSpec> {
        for (auto& s : in)
          if (!a.has(s.key)) return s;
        return std::nullopt;
      };
      return d;
    };
    add(r, stepped({"SubCrv", {}, "Shorten a curve to the piece between two points on it, or a start and a length (Copy keeps the whole one too)",
                    "Curves", Persona::All, asked(shorten, finish), [taken, markEnds](CommandContext& c) {
              const TopoDS_Shape part = taken(c);
              const ObjectId id = refObject(c.a().object("curve"));
              if (c.a().on("Copy"))
                c.addResult(freshNS(part, "subcrv"));
              else {
                c.doc().replaceShape(id, part, {});
                c.created.push_back(id);
              }
              if (c.a().on("MarkEnds")) markEnds(c, part);
            }}));
    add(r, stepped({"ExtractSubCrv", {}, "Copy the piece of a curve between two points, or from a point for a length, as a new curve", "Curves",
                    Persona::All, asked(cv, finish), [taken, markEnds](CommandContext& c) {
              const TopoDS_Shape part = taken(c);
              c.addResult(freshNS(part, "subcrv"));
              if (c.a().on("MarkEnds")) markEnds(c, part);
            }}));
    add(r, {"DeleteSubCrv", {}, "Remove the piece of a curve between two points, leaving the rest", "Curves",
            Persona::All, {cv, pt("Start of piece to remove"), pt("End of piece to remove")},
            [](CommandContext& c) {
              ObjectId id = c.object(0);
              auto b = asOneCurve(c.doc().get(id)->shape);
              double a0 = paramAt(b, c.point(1)), a1 = paramAt(b, c.point(2));
              if (a0 > a1) std::swap(a0, a1);
              std::vector<TopoDS_Shape> keep;
              if (a0 - b->FirstParameter() > 1e-9) keep.push_back(piece(b, b->FirstParameter(), a0));
              if (b->LastParameter() - a1 > 1e-9) keep.push_back(piece(b, a1, b->LastParameter()));
              if (keep.empty()) throw GeometryError("that would remove the whole curve");
              replaceByPieces(c, id, keep);
            }});
  }
  add(r, {"ExtractPt", {}, "Place point objects at the corners (vertices) of curves, surfaces and solids", "Curves",
          Persona::All, {objs("Objects")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              const TopoDS_Shape shape = c.doc().get(id)->shape;
              std::vector<Vec3> at;
              auto corners = [&] {
                TopTools_IndexedMapOfShape vs;
                TopExp::MapShapes(shape, TopAbs_VERTEX, vs);
                for (int i = 1; i <= vs.Extent(); ++i) at.push_back(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(vs(i)))));
              };
              // Control points, of each face or of the curve; meshes and anything without them give their vertices.
              try {
                if (mesh::isMesh(shape)) {
                  at = mesh::of(shape)->v;
                } else if (TopExp_Explorer f(shape, TopAbs_FACE); f.More()) {
                  for (; f.More(); f.Next()) {
                    TopLoc_Location loc;
                    if (auto m = mesh::of(f.Current())) {  // a mesh inside a block
                      at.insert(at.end(), m->v.begin(), m->v.end());
                    } else if (!BRep_Tool::Surface(TopoDS::Face(f.Current()), loc).IsNull()) {
                      for (auto& p : nurbs::controlPoints(f.Current()).at) at.push_back(p);
                    }
                  }
                } else if (TopExp_Explorer(shape, TopAbs_EDGE).More()) {
                  at = nurbs::controlPoints(shape).at;
                } else {
                  corners();
                }
              } catch (const GeometryError&) {
                at.clear();
                corners();
              }
              std::vector<Vec3> done;  // faces share the points along their edges
              for (auto& p : at) {
                if (std::any_of(done.begin(), done.end(), [&](const Vec3& q) { return (q - p).length() < 1e-7; })) continue;
                if (done.size() >= 20000) throw GeometryError("that would make more than 20,000 points");
                done.push_back(p);
                c.addResult(geom::point(p));
              }
            }
          }});

  // ---------------------------------------------------------------- transforms
}

}  // namespace ak
