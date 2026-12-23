// audit_commands: measures how exact the curve and surface commands are. Each line runs a
// command the way a person would and measures the result against what it should be.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/surfaces.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRep_Tool.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <GeomLProp_CLProps.hxx>
#include <GeomLProp_SLProps.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Vec.hxx>

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

using namespace ak;

namespace {

std::string ref(ObjectId id) { return "#" + std::to_string(id); }
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
ObjectId one(Document& d, const std::string& l) {
  auto r = run(d, l);
  if (r.empty()) throw std::runtime_error("nothing made by " + l);
  return r[0];
}

std::vector<gp_Pnt> pointsOn(const TopoDS_Shape& curve, int n = 101) {
  std::vector<gp_Pnt> out;
  for (TopExp_Explorer e(curve, TopAbs_EDGE); e.More(); e.Next()) {
    if (BRep_Tool::Degenerated(TopoDS::Edge(e.Current()))) continue;
    BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
    for (int i = 0; i < n; ++i) out.push_back(c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * i / (n - 1)));
  }
  return out;
}

struct Srfs {
  std::vector<Handle(ShapeAnalysis_Surface)> s;
  explicit Srfs(const TopoDS_Shape& sh) {
    for (TopExp_Explorer e(sh, TopAbs_FACE); e.More(); e.Next()) s.push_back(new ShapeAnalysis_Surface(BRep_Tool::Surface(TopoDS::Face(e.Current()))));
  }
  double dist(const gp_Pnt& p, int* which = nullptr, gp_Pnt2d* at = nullptr) {
    double best = 1e300;
    for (std::size_t i = 0; i < s.size(); ++i) {
      gp_Pnt2d uv = s[i]->ValueOfUV(p, 1e-9);
      double d = s[i]->Value(uv).Distance(p);
      if (d < best) {
        best = d;
        if (which) *which = int(i);
        if (at) *at = uv;
      }
    }
    return best;
  }
};

double gapTo(const TopoDS_Shape& curve, const TopoDS_Shape& surf) {
  Srfs s(surf);
  double g = 0;
  for (auto& p : pointsOn(curve)) g = std::max(g, s.dist(p));
  return g;
}

// Position gap, angle between normals (degrees) and relative curvature difference across the
// curve, between two surfaces, at points along it.
struct Cont { double pos = 0, deg = 0, curv = 0; };
Cont across(const TopoDS_Shape& edge, const TopoDS_Shape& a, const TopoDS_Shape& b) {
  Srfs sa(a), sb(b);
  Cont r;
  auto pts = pointsOn(edge, 41);
  for (std::size_t i = 1; i + 1 < pts.size(); ++i) {
    gp_Pnt p = pts[i];
    int ia = 0, ib = 0;
    gp_Pnt2d ua, ub;
    r.pos = std::max(r.pos, sa.dist(p, &ia, &ua) + sb.dist(p, &ib, &ub));
    GeomLProp_SLProps pa(sa.s[ia]->Surface(), ua.X(), ua.Y(), 2, 1e-9), pb(sb.s[ib]->Surface(), ub.X(), ub.Y(), 2, 1e-9);
    if (!pa.IsNormalDefined() || !pb.IsNormalDefined()) continue;
    double ang = pa.Normal().Angle(pb.Normal()) * 180 / 3.14159265358979;
    bool opp = ang > 90;
    r.deg = std::max(r.deg, opp ? 180 - ang : ang);
    // Normal curvature across the edge.
    gp_Vec t(pts[i - 1], pts[i + 1]);
    auto kn = [&](GeomLProp_SLProps& q) {
      gp_Dir x = q.Normal().Crossed(gp_Dir(t));
      gp_Vec du = q.D1U(), dv = q.D1V();
      double E = du.Dot(du), F = du.Dot(dv), G = dv.Dot(dv), D = E * G - F * F;
      double xu = du.Dot(gp_Vec(x)), xv = dv.Dot(gp_Vec(x));
      double A = (G * xu - F * xv) / D, B = (E * xv - F * xu) / D;
      gp_Vec n(q.Normal());
      return q.D2U().Dot(n) * A * A + 2 * q.DUV().Dot(n) * A * B + q.D2V().Dot(n) * B * B;
    };
    double ka = kn(pa), kb = kn(pb) * (opp ? -1 : 1);
    r.curv = std::max(r.curv, std::abs(ka - kb));
  }
  return r;
}

std::string size(const TopoDS_Shape& s) {
  std::string out;
  int faces = 0;
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
    ++faces;
    auto b = Handle(Geom_BSplineSurface)::DownCast(BRep_Tool::Surface(TopoDS::Face(e.Current())));
    if (b.IsNull()) out += " " + std::string(BRep_Tool::Surface(TopoDS::Face(e.Current()))->DynamicType()->Name());
    else out += " " + std::to_string(b->NbUPoles()) + "x" + std::to_string(b->NbVPoles()) + " deg " + std::to_string(b->UDegree()) + "," + std::to_string(b->VDegree());
    if (faces >= 3) break;
  }
  if (!faces)
    for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
      double f, l;
      auto b = Handle(Geom_BSplineCurve)::DownCast(BRep_Tool::Curve(TopoDS::Edge(e.Current()), f, l));
      if (!b.IsNull()) out += " " + std::to_string(b->NbPoles()) + " pts deg " + std::to_string(b->Degree());
      break;
    }
  return out;
}

void check(const char* name, const std::function<std::string(Document&)>& f) {
  Document d;
  try {
    std::printf("%-34s %s\n", name, f(d).c_str());
  } catch (const std::exception& e) {
    std::printf("%-34s FAILED: %s\n", name, e.what());
  } catch (const Standard_Failure& e) {
    std::printf("%-34s FAILED: %s\n", name, e.GetMessageString());
  }
  std::fflush(stdout);
}

std::string fmt(const char* f, double a = 0, double b = 0, double c = 0) {
  char s[256];
  std::snprintf(s, sizeof s, f, a, b, c);
  return s;
}

// Edge (1-based map index) of an object nearest a point.
std::string edgeNear(Document& d, ObjectId id, gp_Pnt p) {
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(d.get(id)->shape, TopAbs_EDGE, m);
  int best = 1;
  double bd = 1e300;
  for (int i = 1; i <= m.Extent(); ++i) {
    if (BRep_Tool::Degenerated(TopoDS::Edge(m(i)))) continue;
    BRepAdaptor_Curve c(TopoDS::Edge(m(i)));
    double x = c.Value(0.5 * (c.FirstParameter() + c.LastParameter())).Distance(p);
    if (x < bd) bd = x, best = i;
  }
  return ref(id) + ".e" + std::to_string(best);
}
TopoDS_Shape edgeShape(Document& d, const std::string& r) {
  auto dot = r.find(".e");
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(d.get(ObjectId(std::stoi(r.substr(1, dot - 1))))->shape, TopAbs_EDGE, m);
  return m(std::stoi(r.substr(dot + 2)));
}

const char* kC1 = "Curve 0,0,0 20,10,15 45,-5,20 70,8,5 100,0,0 enter";
const char* kC2 = "Curve 0,60,5 30,70,30 60,50,25 100,60,0 enter";
const char* kC3 = "InterpCrv 0,120,0 40,130,20 100,120,10 enter";

}  // namespace

int main() {
  check("Loft (3 curves, 4-5 pts)", [](Document& d) {
    auto a = one(d, kC1), b = one(d, kC2), c = one(d, kC3);
    auto s = one(d, "Loft " + ref(a) + " " + ref(b) + " " + ref(c) + " enter No Smooth");
    double g = 0;
    for (auto x : {a, b, c}) g = std::max(g, gapTo(d.get(x)->shape, d.get(s)->shape));
    return fmt("curves off surface %.1e", g) + size(d.get(s)->shape);
  });
  check("Sweep1", [](Document& d) {
    auto rail = one(d, kC1);
    auto p = one(d, "Circle 0,0,0 5");
    auto s = one(d, "Sweep1 " + ref(rail) + " " + ref(p) + " No");
    return fmt("profile off surface %.1e", gapTo(d.get(p)->shape, d.get(s)->shape)) + size(d.get(s)->shape);
  });
  check("Sweep2", [](Document& d) {
    auto a = one(d, kC1), b = one(d, kC2);
    auto p = one(d, "InterpCrv 0,0,0 0,30,20 0,60,5 enter");
    auto s = one(d, "Sweep2 " + ref(a) + " " + ref(b) + " " + ref(p) + " enter No");
    auto sh = d.get(s)->shape;
    return fmt("rails off surface %.1e %.1e, section %.1e", gapTo(d.get(a)->shape, sh), gapTo(d.get(b)->shape, sh), gapTo(d.get(p)->shape, sh)) + size(sh);
  });
  check("EdgeSrf (4 curves)", [](Document& d) {
    auto a = one(d, kC1), b = one(d, kC2), l = one(d, "InterpCrv 0,0,0 -10,30,20 0,60,5 enter"), r = one(d, "Curve 100,0,0 110,20,10 105,40,-10 100,60,0 enter");
    auto s = one(d, "EdgeSrf " + ref(a) + " " + ref(b) + " " + ref(l) + " " + ref(r) + " enter");
    double g = 0;
    for (auto x : {a, b, l, r}) g = std::max(g, gapTo(d.get(x)->shape, d.get(s)->shape));
    return fmt("edges off surface %.1e", g) + size(d.get(s)->shape);
  });
  check("EdgeSrf (2 curves)", [](Document& d) {
    auto a = one(d, kC1), b = one(d, kC2);
    auto s = one(d, "EdgeSrf " + ref(a) + " " + ref(b) + " enter");
    return fmt("edges off surface %.1e", std::max(gapTo(d.get(a)->shape, d.get(s)->shape), gapTo(d.get(b)->shape, d.get(s)->shape))) + size(d.get(s)->shape);
  });
  check("NetworkSrf (3 x 3)", [](Document& d) {
    std::vector<ObjectId> c;
    auto z = [](double x, double y) { return 15 * std::sin(x / 30) * std::cos(y / 40); };
    for (int k = 0; k < 2; ++k)
      for (double s : {0.0, 45.0, 100.0}) {
        std::string l = "InterpCrv";
        for (double t : {0.0, 45.0, 100.0}) {
          double x = k ? s : t, y = k ? t : s;
          l += fmt(" %.10g,%.10g,%.10g", x, y, z(x, y));
        }
        c.push_back(one(d, l + " enter"));
      }
    std::string l = "NetworkSrf";
    for (auto i : c) l += " " + ref(i);
    auto s = one(d, l + " enter");
    double g = 0;
    for (auto i : c) g = std::max(g, gapTo(d.get(i)->shape, d.get(s)->shape));
    return fmt("curves off surface %.1e", g) + size(d.get(s)->shape);
  });
  check("InterpCrv", [](Document& d) {
    auto c = one(d, kC3);
    double g = 0;
    for (gp_Pnt p : {gp_Pnt(0, 120, 0), gp_Pnt(40, 130, 20), gp_Pnt(100, 120, 10)}) {
      double b = 1e300;
      for (auto& q : pointsOn(d.get(c)->shape, 20001)) b = std::min(b, q.Distance(p));
      g = std::max(g, b);
    }
    return fmt("points off curve %.1e (1e-3 is this check's own step)", g) + size(d.get(c)->shape);
  });
  check("Revolve (spline profile)", [](Document& d) {
    auto c = one(d, "Curve 30,0,0 60,0,10 20,0,30 45,0,60 30,0,80 enter");
    auto s = one(d, "Revolve " + ref(c) + " enter 0,0,0 0,0,1 360");
    double a = geom::area(d.get(s)->shape);
    return fmt("area %.6f, right answer 22386.324287, centroid height %.6f", a, geom::centroid(d.get(s)->shape).z) + size(d.get(s)->shape);
  });
  for (std::string cont : {"Position", "Tangency", "Curvature"})
    check(("MatchSrf " + cont).c_str(), [&](Document& d) {
      auto a = one(d, kC1), b = one(d, kC2), c = one(d, "Curve 0,64,9 30,75,38 60,55,33 100,65,6 enter"), e = one(d, "Curve 0,120,30 30,125,50 60,110,45 100,120,20 enter");
      auto s1 = one(d, "Loft " + ref(a) + " " + ref(b) + " enter No Smooth");
      auto s2 = one(d, "Loft " + ref(c) + " " + ref(e) + " enter No Smooth");
      TopoDS_Shape before = d.get(s2)->shape;
      std::string e2 = edgeNear(d, s2, gp_Pnt(47, 66, 28)), e1 = edgeNear(d, s1, gp_Pnt(47, 58, 22));
      TopoDS_Shape target = edgeShape(d, e1);
      run(d, "MatchSrf " + e2 + " " + e1 + " " + cont);
      TopoDS_Shape after = d.get(s2)->shape;
      Cont k = across(target, d.get(s1)->shape, after);
      // How far the far edge (which nothing asked to move) went.
      return fmt("gap %.1e mm, angle %.1e deg, curvature difference %.1e /mm", k.pos, k.deg, k.curv) +
             fmt("; far edge moved %.1e", gapTo(d.get(e)->shape, after)) + size(before) + " ->" + size(after);
    });
  check("BlendSrf", [](Document& d) {
    auto a = one(d, kC1), b = one(d, kC2), c = one(d, "Curve 0,100,9 30,110,38 60,95,33 100,105,6 enter"), e = one(d, "Curve 0,150,30 30,155,50 60,140,45 100,150,20 enter");
    auto s1 = one(d, "Loft " + ref(a) + " " + ref(b) + " enter No Smooth"), s2 = one(d, "Loft " + ref(c) + " " + ref(e) + " enter No Smooth");
    std::string e1 = edgeNear(d, s1, gp_Pnt(47, 58, 22)), e2 = edgeNear(d, s2, gp_Pnt(47, 101, 28));
    TopoDS_Shape t1 = edgeShape(d, e1), t2 = edgeShape(d, e2);
    auto s = one(d, "BlendSrf " + e1 + " " + e2 + " 1");
    Cont k1 = across(t1, d.get(s1)->shape, d.get(s)->shape), k2 = across(t2, d.get(s2)->shape, d.get(s)->shape);
    return fmt("gap %.1e mm, angle %.1e deg, curvature difference %.1e /mm", std::max(k1.pos, k2.pos), std::max(k1.deg, k2.deg), std::max(k1.curv, k2.curv)) + size(d.get(s)->shape);
  });
  check("MergeSrf (one surface split)", [](Document& d) {
    auto a = one(d, kC1), b = one(d, kC2);
    auto s = one(d, "Loft " + ref(a) + " " + ref(b) + " enter No Smooth");
    TopoDS_Shape orig = d.get(s)->shape;
    auto bs = Handle(Geom_BSplineSurface)::DownCast(BRep_Tool::Surface(TopoDS::Face(TopExp_Explorer(orig, TopAbs_FACE).Current())));
    double u0, u1, v0, v1;
    bs->Bounds(u0, u1, v0, v1);
    auto l = Handle(Geom_BSplineSurface)::DownCast(bs->Copy()), r = Handle(Geom_BSplineSurface)::DownCast(bs->Copy());
    l->Segment(u0, 0.4 * u0 + 0.6 * u1, v0, v1);
    r->Segment(0.4 * u0 + 0.6 * u1, u1, v0, v1);
    d.clear();
    auto i = d.addShape(BRepBuilderAPI_MakeFace(l, 1e-7).Face()), j = d.addShape(BRepBuilderAPI_MakeFace(r, 1e-7).Face());
    run(d, "MergeSrf " + ref(i) + " " + ref(j));
    Srfs m(d.get(i)->shape);
    double g = 0;
    for (int k = 0; k <= 20; ++k)
      for (int q = 0; q <= 20; ++q) g = std::max(g, m.dist(bs->Value(u0 + (u1 - u0) * k / 20, v0 + (v1 - v0) * q / 20)));
    return fmt("off the original %.1e", g) + size(orig) + " ->" + size(d.get(i)->shape);
  });
  check("MakePeriodic (kinked closed curve)", [](Document& d) {
    auto c = one(d, "Curve 0,0 40,-10 60,30 30,60 -10,40 0,0 enter");
    TopoDS_Shape before = d.get(c)->shape;
    run(d, "MakePeriodic " + ref(c) + " enter");
    double f, l;
    auto a = Handle(Geom_BSplineCurve)::DownCast(BRep_Tool::Curve(TopoDS::Edge(TopExp_Explorer(before, TopAbs_EDGE).Current()), f, l));
    auto b = Handle(Geom_BSplineCurve)::DownCast(BRep_Tool::Curve(TopoDS::Edge(TopExp_Explorer(d.get(c)->shape, TopAbs_EDGE).Current()), f, l));
    int kept = 0;
    for (int i = 1; i <= a->NbPoles(); ++i)
      for (int j = 1; j <= b->NbPoles(); ++j)
        if (a->Pole(i).Distance(b->Pole(j)) < 1e-9) { ++kept; break; }
    return fmt("%.0f of %.0f control points kept, %.0f now", kept, a->NbPoles(), b->NbPoles());
  });
  check("InsertControlPoint (curve)", [](Document& d) {
    auto c = one(d, kC1);
    TopoDS_Shape b = d.get(c)->shape;
    run(d, "InsertControlPoint " + ref(c) + " 50,0,15");
    return size(b) + " ->" + size(d.get(c)->shape) + " (Rhino moves the curve a little; InsertKnot does not)";
  });
  for (std::string cmd : {"InsertKnot # 50,30,15", "InsertControlPoint # 50,30,15", "RemoveKnot # 50,30,15", "RemoveControlPoint # 50,30,15", "ChangeDegree # enter 5", "ChangeDegree # enter 2", "MoveUVN # 50,30,15 enter 0 0 5", "Weight # 50,30,15 3", "MakeUniform # enter", "Smooth # enter"})
    check(("on a trimmed surface: " + cmd.substr(0, cmd.find(' '))).c_str(), [&](Document& d) {
      auto a = one(d, kC1), b = one(d, kC2), c = one(d, kC3);
      auto s = one(d, "Loft " + ref(a) + " " + ref(b) + " " + ref(c) + " enter No Smooth");
      auto k = one(d, "Cylinder 50,60,-50 15 200");
      auto t = run(d, "Trim " + ref(s) + " " + ref(k) + " enter 50,60,20");
      TopoDS_Shape before = d.get(s)->shape;
      auto wires = [](const TopoDS_Shape& x) { int n = 0; for (TopExp_Explorer e(x, TopAbs_WIRE); e.More(); e.Next()) ++n; return n; };
      std::string l = cmd;
      l.replace(l.find('#'), 1, ref(s));
      double area = geom::area(before);
      run(d, l);
      TopoDS_Shape after = d.get(s)->shape;
      return fmt("loops %.0f -> %.0f, area change %.1e", wires(before), wires(after), geom::area(after) - area) + size(before) + " ->" + size(after);
    });
  check("BlendCrv Curvature", [](Document& d) {
    auto a = one(d, "Curve 0,0,0 10,20,0 30,30,5 enter"), b = one(d, "Curve 60,30,10 80,20,0 90,0,0 enter");
    auto c = one(d, "BlendCrv " + ref(a) + " " + ref(b) + " Curvature 1");
    double f, l;
    auto ca = BRep_Tool::Curve(TopoDS::Edge(TopExp_Explorer(d.get(a)->shape, TopAbs_EDGE).Current()), f, l);
    GeomLProp_CLProps pa(ca, l, 2, 1e-12);
    auto cc = BRep_Tool::Curve(TopoDS::Edge(TopExp_Explorer(d.get(c)->shape, TopAbs_EDGE).Current()), f, l);
    GeomLProp_CLProps p0(cc, f, 2, 1e-12);
    gp_Dir t1, t2;
    pa.Tangent(t1), p0.Tangent(t2);
    return fmt("gap %.1e, angle %.1e deg, curvature difference %.1e", pa.Value().Distance(p0.Value()), t1.Angle(t2) * 57.29577951, std::abs(pa.Curvature() - p0.Curvature())) + size(d.get(c)->shape);
  });
}
