// Editing curves and surfaces as NURBS, matching, merging and joining: every check measures the
// result against what it should be, in mm and degrees.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/nurbs.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <GeomLProp_CLProps.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_SurfaceOfRevolution.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <doctest.h>
#include "test_tmp.hpp"

using namespace ak;

namespace {

std::string ref(ObjectId id) { return "#" + std::to_string(id); }
std::vector<ObjectId> run(Document& d, const std::string& l, std::string* said = nullptr) {
  return CommandSession::runLine(d, l, Plane::worldXY(), [&](const std::string& m) {
    if (said) *said += m + "\n";
  });
}
ObjectId one(Document& d, const std::string& l) {
  auto r = run(d, l);
  REQUIRE(!r.empty());
  return r[0];
}
TopoDS_Shape shape(Document& d, ObjectId id) { return d.get(id)->shape; }
int count(const TopoDS_Shape& s, TopAbs_ShapeEnum t) {
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(s, t, m);
  return m.Extent();
}
TopoDS_Face faceOf(const TopoDS_Shape& s) { return TopoDS::Face(TopExp_Explorer(s, TopAbs_FACE).Current()); }
Handle(Geom_BSplineSurface) srfOf(const TopoDS_Shape& s) { return Handle(Geom_BSplineSurface)::DownCast(BRep_Tool::Surface(faceOf(s))); }
Handle(Geom_BSplineCurve) crvOf(const TopoDS_Shape& s) {
  double a, b;
  return Handle(Geom_BSplineCurve)::DownCast(BRep_Tool::Curve(TopoDS::Edge(TopExp_Explorer(s, TopAbs_EDGE).Current()), a, b));
}
bool valid(const TopoDS_Shape& s) { return BRepCheck_Analyzer(s).IsValid(); }

// Largest distance from points of surface a to surface b, looked up at the nearest place.
double offSurface(const TopoDS_Shape& a, const TopoDS_Shape& b, int n = 15) {
  Handle(Geom_Surface) sa = BRep_Tool::Surface(faceOf(a));
  ShapeAnalysis_Surface sb(BRep_Tool::Surface(faceOf(b)));
  double u0, u1, v0, v1, g = 0;
  BRepTools::UVBounds(faceOf(a), u0, u1, v0, v1);
  for (int i = 0; i <= n; ++i)
    for (int j = 0; j <= n; ++j) {
      const gp_Pnt p = sa->Value(u0 + (u1 - u0) * i / n, v0 + (v1 - v0) * j / n);
      g = std::max(g, sb.Value(sb.ValueOfUV(p, 1e-9)).Distance(p));
    }
  return g;
}
// Largest distance between two curves run through at the same pace, from `from` of the way on.
double curveGap(const TopoDS_Shape& a, const TopoDS_Shape& b) {
  BRepAdaptor_Curve x(TopoDS::Edge(TopExp_Explorer(a, TopAbs_EDGE).Current())), y(TopoDS::Edge(TopExp_Explorer(b, TopAbs_EDGE).Current()));
  double g = 0;
  for (int i = 0; i <= 200; ++i)
    g = std::max(g, x.Value(x.FirstParameter() + (x.LastParameter() - x.FirstParameter()) * i / 200)
                        .Distance(y.Value(y.FirstParameter() + (y.LastParameter() - y.FirstParameter()) * i / 200)));
  return g;
}
// Largest distance from points of curve a to curve b.
double offCurve(const TopoDS_Shape& a, const TopoDS_Shape& b) {
  BRepAdaptor_Curve x(TopoDS::Edge(TopExp_Explorer(a, TopAbs_EDGE).Current()));
  double g = 0;
  for (int i = 0; i <= 60; ++i) {
    const gp_Pnt p = x.Value(x.FirstParameter() + (x.LastParameter() - x.FirstParameter()) * i / 60);
    g = std::max(g, geom::distance(b, geom::point({p.X(), p.Y(), p.Z()}).shape));
  }
  return g;
}
// "#5.e3": the edge that passes nearest a point.
std::string edgeNear(Document& d, ObjectId id, const Vec3& p) {
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(shape(d, id), TopAbs_EDGE, m);
  int best = 0;
  double g = 1e300;
  for (int i = 1; i <= m.Extent(); ++i) {
    if (BRep_Tool::Degenerated(TopoDS::Edge(m(i)))) continue;
    if (const double x = geom::distance(m(i), geom::point(p).shape); x < g) g = x, best = i;
  }
  return ref(id) + ".e" + std::to_string(best);
}
struct Edge {
  TopoDS_Shape e, f;
};
Edge edgeAt(Document& d, const std::string& r) {
  const auto dot = r.find(".e");
  const ObjectId id = ObjectId(std::stoi(r.substr(1, dot - 1)));
  Edge x;
  x.e = shapeOfRef(d, edgeRef(id, std::stoi(r.substr(dot + 2))));
  TopTools_IndexedDataMapOfShapeListOfShape m;
  TopExp::MapShapesAndAncestors(shape(d, id), TopAbs_EDGE, TopAbs_FACE, m);
  x.f = m.FindFromKey(x.e).First();
  return x;
}
// How the edge of one object meets another object's nearest edge.
nurbs::Continuity meets(Document& d, const Edge& fixed, ObjectId moved, const Vec3& nearTo) {
  const Edge b = edgeAt(d, edgeNear(d, moved, nearTo));
  return nurbs::edgeContinuity(fixed.e, fixed.f, b.e, b.f);
}
Vec3 middleOf(const TopoDS_Shape& edge) {
  BRepAdaptor_Curve c(TopoDS::Edge(edge));
  const gp_Pnt p = c.Value(0.5 * (c.FirstParameter() + c.LastParameter()));
  return {p.X(), p.Y(), p.Z()};
}

const char* kA = "Curve 0,0,0 30,10,40 60,-10,30 100,0,10 enter";
const char* kB = "Curve 0,60,10 30,70,30 60,50,20 100,60,0 enter";
const char* kC = "Curve 0,100,9 30,110,38 60,95,33 100,105,6 enter";
const char* kD = "Curve 0,150,30 30,155,50 60,140,45 100,150,20 enter";
ObjectId loft(Document& d, const char* a, const char* b) {
  const auto x = one(d, a), y = one(d, b);
  return one(d, "Loft " + ref(x) + " " + ref(y) + " enter No Smooth");
}
// Cuts surface s with another object and keeps the piece that `keep` picks.
ObjectId cut(Document& d, ObjectId s, ObjectId with, const std::function<bool(const TopoDS_Shape&)>& keep) {
  const auto pieces = run(d, "Split " + ref(s) + " enter " + ref(with) + " enter");
  run(d, "Delete " + ref(with) + " enter");
  ObjectId r = 0;
  for (auto id : pieces) {
    if (r == 0 && keep(shape(d, id))) r = id;
    else run(d, "Delete " + ref(id) + " enter");
  }
  REQUIRE(r != 0);
  return r;
}
// A curved surface with a round hole.
ObjectId holed(Document& d) {
  const auto s = loft(d, kA, kB);
  return cut(d, s, one(d, "Cylinder 50,30,-50 10 200"), [](const TopoDS_Shape& x) { return count(x, TopAbs_WIRE) == 2; });
}

}  // namespace

TEST_CASE("Options of the NURBS commands: typed beside any prompt or after the last answer") {
  Document d;
  const auto s = loft(d, kA, kB);
  CommandSession c(d);
  c.start("InsertKnot " + ref(s));
  REQUIRE(c.status() == CommandSession::Status::Collecting);
  auto direction = [&] {
    for (auto& o : c.options())
      if (o.name == "Direction") return o.value;
    return std::string();
  };
  CHECK(direction() == "U");
  c.feedText("direction=v");
  CHECK(direction() == "V");
  c.feedText("Direction Both");
  CHECK(direction() == "Both");
  CHECK(c.options().size() == 4);   // Direction, Symmetrical, Midpoints, Several
  const auto was = nurbs::controlPoints(shape(d, s));
  c.feedText("50,30,20");
  CHECK(c.status() == CommandSession::Status::Done);  // nothing more is asked
  const auto now = nurbs::controlPoints(shape(d, s));
  CHECK(now.uCount == was.uCount + 1);
  CHECK(now.vCount == was.vCount + 1);
  run(d, "InsertKnot " + ref(s) + " 50,10,20 Direction=V");
  CHECK(nurbs::controlPoints(shape(d, s)).uCount == now.uCount);
  CHECK(nurbs::controlPoints(shape(d, s)).vCount == now.vCount + 1);
}

TEST_CASE("Knots go into curves and trimmed surfaces without moving them") {
  Document d;
  const auto s = holed(d);
  const TopoDS_Shape was = shape(d, s);
  REQUIRE(count(was, TopAbs_WIRE) == 2);
  for (std::string cmd : {"InsertKnot # 20,30,20 Direction=Both", "InsertKnot # 20,30,20 Symmetrical=Yes", "InsertKnot # 20,30,20 Midpoints=Yes Direction=Both",
                          "ChangeDegree # enter 5", "ChangeDegree # enter 4 VDegree=2"}) {
    CAPTURE(cmd);
    const auto n = nurbs::controlPoints(shape(d, s)).at.size();
    std::string l = cmd;
    run(d, l.replace(l.find('#'), 1, ref(s)));
    if (cmd.find("Degree=2") == std::string::npos) CHECK(nurbs::controlPoints(shape(d, s)).at.size() > n);
    CHECK(count(shape(d, s), TopAbs_WIRE) == 2);
    CHECK(valid(shape(d, s)));
    if (cmd.find("VDegree=2") == std::string::npos) CHECK(offSurface(was, shape(d, s)) < 1e-11);
  }
  const auto c = one(d, kA);
  const TopoDS_Shape c0 = shape(d, c);
  run(d, "InsertKnot " + ref(c) + " 50,0,30 Symmetrical=Yes");
  run(d, "ChangeDegree " + ref(c) + " enter 7");
  CHECK(crvOf(shape(d, c))->Degree() == 7);
  CHECK(curveGap(c0, shape(d, c)) < 1e-11);
  // Down again with nothing lost: the curve still is a cubic.
  run(d, "RemoveMultiKnot " + ref(c) + " enter Yes");
  CHECK(offCurve(c0, shape(d, c)) < 1e-9);
}

TEST_CASE("Raising the degree of rational shapes is exact") {
  Document d;
  const auto s = one(d, "Sphere 10,20,30 40");
  run(d, "ChangeDegree " + ref(s) + " enter 5");
  auto b = srfOf(shape(d, s));
  REQUIRE(!b.IsNull());
  CHECK(b->UDegree() == 5);
  double u0, u1, v0, v1, off = 0;
  b->Bounds(u0, u1, v0, v1);
  for (int i = 0; i <= 40; ++i)
    for (int j = 0; j <= 40; ++j)
      off = std::max(off, std::abs(b->Value(u0 + (u1 - u0) * i / 40, v0 + (v1 - v0) * j / 40).Distance(gp_Pnt(10, 20, 30)) - 40));
  CHECK(off < 1e-11);
}

TEST_CASE("Control points: put in, taken out, weighed and moved on a trimmed surface") {
  Document d;
  const auto s = holed(d);
  const auto before = nurbs::controlPoints(shape(d, s));
  SUBCASE("InsertControlPoint leaves the other rows in place") {
    run(d, "InsertControlPoint " + ref(s) + " 50,30,20");
    const auto now = nurbs::controlPoints(shape(d, s));
    CHECK(now.uCount == before.uCount + 1);
    int kept = 0;
    for (auto& p : before.at)
      for (auto& q : now.at)
        if ((p - q).length() < 1e-9) {
          ++kept;
          break;
        }
    CHECK(kept == int(before.at.size()));
    run(d, "RemoveControlPoint " + ref(s) + " 50,30,20");
    CHECK(nurbs::controlPoints(shape(d, s)).uCount == before.uCount);
  }
  SUBCASE("Weight") {
    const Vec3 p = before.at[5];
    char b[120];
    std::snprintf(b, sizeof b, "Weight %s %.9g,%.9g,%.9g 3", ref(s).c_str(), p.x, p.y, p.z);
    run(d, b);
    const auto now = nurbs::controlPoints(shape(d, s));
    CHECK(now.weight[5] / now.weight[0] == doctest::Approx(3).epsilon(1e-12));
    for (std::size_t i = 0; i < before.at.size(); ++i) CHECK((before.at[i] - now.at[i]).length() < 1e-9);
  }
  SUBCASE("MoveUVN moves along the normal") {
    const Vec3 p = before.at[2];
    char b[120];
    std::snprintf(b, sizeof b, "MoveUVN %s %.9g,%.9g,%.9g enter 0 0 7", ref(s).c_str(), p.x, p.y, p.z);
    run(d, b);
    CHECK((nurbs::controlPoints(shape(d, s)).at[2] - p).length() == doctest::Approx(7).epsilon(1e-12));
  }
  SUBCASE("Smooth keeps the border") {
    run(d, "Smooth " + ref(s) + " enter 0.5 3");
    const auto now = nurbs::controlPoints(shape(d, s));
    for (int i : {0, before.vCount - 1, (before.uCount - 1) * before.vCount}) CHECK((before.at[std::size_t(i)] - now.at[std::size_t(i)]).length() < 1e-12);
  }
  CHECK(count(shape(d, s), TopAbs_WIRE) == 2);
  CHECK(valid(shape(d, s)));
}

TEST_CASE("Edit points move with the curve through them") {
  Document d;
  const auto c = one(d, "Curve 0,0 10,20 30,25 50,0 70,10 enter");
  const auto p = nurbs::editPoints(shape(d, c));
  REQUIRE(p.size() == 5);
  const TopoDS_Shape moved = nurbs::moveEditPoint(shape(d, c), 2, p[2] + Vec3{0, 5, 3});
  const auto q = nurbs::editPoints(moved);
  CHECK((q[2] - (p[2] + Vec3{0, 5, 3})).length() < 1e-10);
  for (std::size_t i : {0u, 1u, 3u, 4u}) CHECK((q[i] - p[i]).length() < 1e-10);
}

TEST_CASE("Closed curves and surfaces made periodic") {
  Document d;
  SUBCASE("a curve with a corner at its start keeps its control points and becomes smooth") {
    const auto c = one(d, "Curve 0,0 40,-10 60,30 30,60 -10,40 0,0 enter");
    const auto was = crvOf(shape(d, c));
    run(d, "MakePeriodic " + ref(c) + " enter");
    const auto now = crvOf(shape(d, c));
    REQUIRE(now->IsPeriodic());
    CHECK(now->NbPoles() == was->NbPoles() - 1);
    for (int i = 1; i <= now->NbPoles(); ++i) {
      double g = 1e300;
      for (int j = 1; j <= was->NbPoles(); ++j) g = std::min(g, now->Pole(i).Distance(was->Pole(j)));
      CHECK(g < 1e-12);
    }
    GeomLProp_CLProps a(now, now->FirstParameter(), 2, 1e-12), b(now, now->LastParameter(), 2, 1e-12);
    gp_Dir ta, tb;
    a.Tangent(ta), b.Tangent(tb);
    CHECK(ta.Angle(tb) < 1e-12);
    CHECK(std::abs(a.Curvature() - b.Curvature()) < 1e-12);
    // And back: the shape stays.
    const TopoDS_Shape p = shape(d, c);
    run(d, "MakeNonPeriodic " + ref(c) + " enter");
    CHECK(!crvOf(shape(d, c))->IsPeriodic());
    CHECK(curveGap(p, shape(d, c)) < 1e-11);
    run(d, "MakePeriodic " + ref(c) + " enter");
    CHECK(crvOf(shape(d, c))->NbPoles() == now->NbPoles());
    CHECK(curveGap(p, shape(d, c)) < 1e-9);
  }
  SUBCASE("a circle stays a circle") {
    const auto c = one(d, "Circle 5,5 30");
    run(d, "MakeNonPeriodic " + ref(c) + " enter");
    run(d, "MakePeriodic " + ref(c) + " enter");
    CHECK(crvOf(shape(d, c))->IsPeriodic());
    CHECK(geom::length(shape(d, c)) == doctest::Approx(2 * 3.14159265358979 * 30).epsilon(1e-9));
  }
  SUBCASE("a closed surface") {
    const auto a = one(d, "Curve 0,0 40,-10 60,30 30,60 -10,40 0,0 enter"), b = one(d, "Curve 0,0,50 45,-5,50 60,30,50 30,60,50 -10,40,50 0,0,50 enter");
    const auto s = one(d, "Loft " + ref(a) + " " + ref(b) + " enter No Smooth");
    run(d, "MakePeriodic " + ref(s) + " enter");
    const auto p = nurbs::controlPoints(shape(d, s));
    CHECK((p.closedU || p.closedV));
    CHECK(valid(shape(d, s)));
    const auto f = srfOf(shape(d, s));
    CHECK((f->IsUPeriodic() || f->IsVPeriodic()));
    // Moving a control point next to the seam leaves no corner there.
    const TopoDS_Shape bent = nurbs::setControlPoints(shape(d, s), {0}, {p.at[0] + Vec3{8, 3, 5}});
    TopTools_IndexedDataMapOfShapeListOfShape m;
    TopExp::MapShapesAndAncestors(bent, TopAbs_EDGE, TopAbs_FACE, m);
    const auto g = srfOf(bent);
    double u0, u1, v0, v1;
    g->Bounds(u0, u1, v0, v1);
    for (int i = 1; i < 10; ++i) {
      gp_Pnt q0, q1;
      gp_Vec du0, dv0, du1, dv1;
      if (p.closedU) g->D1(u0, v0 + (v1 - v0) * i / 10, q0, du0, dv0), g->D1(u1, v0 + (v1 - v0) * i / 10, q1, du1, dv1);
      else g->D1(u0 + (u1 - u0) * i / 10, v0, q0, du0, dv0), g->D1(u0 + (u1 - u0) * i / 10, v1, q1, du1, dv1);
      CHECK(q0.Distance(q1) < 1e-11);
      CHECK(du0.Crossed(dv0).Angle(du1.Crossed(dv1)) < 1e-9);
    }
    SUBCASE("comes back from .3dm periodic") {
      const std::string path = AKRITI_TEST_TMP + "/periodic_srf.3dm";
      io::export3dm(d, path, {});
      Document back;
      io::import3dm(back, path);
      for (auto id : back.objectIds())
        if (back.get(id)->kind() == GeomKind::Surface) {
          const auto r = nurbs::controlPoints(shape(back, id));
          CHECK((r.closedU || r.closedV));
          CHECK(r.at.size() == p.at.size());
          CHECK(offSurface(shape(d, s), shape(back, id)) < 1e-9);
        }
    }
  }
}

TEST_CASE("CrvSeam and SrfSeam move the start and keep the shape") {
  Document d;
  const auto c = one(d, "Circle 0,0 50");
  run(d, "CrvSeam " + ref(c) + " 0,50");
  const auto b = crvOf(shape(d, c));
  REQUIRE(!b.IsNull());
  CHECK(b->Value(b->FirstParameter()).Distance(gp_Pnt(0, 50, 0)) < 1e-9);
  CHECK(geom::length(shape(d, c)) == doctest::Approx(2 * 3.14159265358979 * 50).epsilon(1e-9));
  const auto k = one(d, "Curve 100,0 140,-10 160,30 130,60 90,40 100,0 enter");
  const auto s = one(d, "ExtrudeCrv " + ref(k) + " enter 40 No");
  const TopoDS_Shape was = shape(d, s);
  run(d, "SrfSeam " + ref(s) + " 147,30,20");
  CHECK(offSurface(was, shape(d, s)) < 1e-9);
  CHECK(offSurface(shape(d, s), was) < 1e-9);
  CHECK(valid(shape(d, s)));
}

TEST_CASE("Match joins curve ends in position, tangency and curvature") {
  const char* a = "Curve 0,0,0 10,20,0 30,30,5 45,20,15 enter";
  const char* b = "Curve 60,30,10 80,20,0 90,0,0 110,-10,5 enter";
  for (std::string k : {"Position", "Tangency", "Curvature"})
    for (std::string opt : {"", " Average=Yes", " PreserveOtherEnd=No"}) {
      CAPTURE(k);
      CAPTURE(opt);
      Document d;
      const auto x = one(d, a), y = one(d, b);
      const auto was = crvOf(shape(d, x));
      const TopoDS_Shape other = shape(d, y);
      run(d, "Match " + ref(x) + " " + ref(y) + " " + k + opt);
      const auto now = crvOf(shape(d, x));
      const auto m = nurbs::curveContinuity(shape(d, x), {45, 20, 15}, shape(d, y), {60, 30, 10});
      CHECK(m.distance < 1e-11);
      if (k != "Position") CHECK(m.angle < 1e-9);
      if (k == "Curvature") CHECK(m.curvature < 1e-12);
      CHECK(now->StartPoint().Distance(was->StartPoint()) < 1e-12);  // the other end stays
      if (opt.empty()) {
        CHECK(curveGap(other, shape(d, y)) == 0);
        gp_Pnt p;
        gp_Vec d0, d1, e0, e1;
        was->D2(was->FirstParameter(), p, d0, e0), now->D2(now->FirstParameter(), p, d1, e1);
        CHECK((d0 - d1).Magnitude() < 1e-9);  // and so do its tangent and curvature
        CHECK((e0 - e1).Magnitude() < 1e-8);
      }
    }
  Document d;
  const auto x = one(d, a), y = one(d, b);
  run(d, "Match " + ref(x) + " " + ref(y) + " Curvature Join=Yes");
  CHECK(d.get(y) == nullptr);
  CHECK(count(shape(d, x), TopAbs_EDGE) == 2);
  std::string said;
  const auto p = one(d, a), q = one(d, b);
  run(d, "GCon " + ref(p) + " " + ref(q), &said);
  CHECK(said.find("not touching") != std::string::npos);
}

TEST_CASE("EndBulge changes how strongly a curve leaves its end and nothing else there") {
  Document d;
  const auto c = one(d, "Curve 0,0,0 10,20,0 30,30,5 45,20,15 60,0,0 enter");
  const TopoDS_Shape was = shape(d, c);
  run(d, "EndBulge " + ref(c) + " 60,0,0 2");
  const auto b0 = crvOf(was), b1 = crvOf(shape(d, c));
  GeomLProp_CLProps p0(b0, b0->LastParameter(), 2, 1e-12), p1(b1, b1->LastParameter(), 2, 1e-12), q0(b0, b0->FirstParameter(), 2, 1e-12),
      q1(b1, b1->FirstParameter(), 2, 1e-12);
  CHECK(p0.Value().Distance(p1.Value()) < 1e-12);
  CHECK(p1.D1().Magnitude() / p0.D1().Magnitude() == doctest::Approx(2).epsilon(1e-12));
  CHECK(p0.D1().Angle(p1.D1()) < 1e-12);
  CHECK(p0.Curvature() == doctest::Approx(p1.Curvature()).epsilon(1e-10));
  CHECK((q0.D1() - q1.D1()).Magnitude() < 1e-10);
  CHECK((q0.D2() - q1.D2()).Magnitude() < 1e-9);
}

TEST_CASE("MatchSrf meets another surface exactly and moves only the rows next to the edge") {
  for (std::string k : {"Position", "Tangency", "Curvature"}) {
    CAPTURE(k);
    Document d;
    const auto fixed = loft(d, kA, kB), moved = loft(d, kC, kD);
    const TopoDS_Shape other = shape(d, one(d, kD));
    const std::string e1 = edgeNear(d, fixed, {47, 58, 22}), e2 = edgeNear(d, moved, {47, 101, 28});
    const Edge target = edgeAt(d, e1);
    run(d, "MatchSrf " + e2 + " " + e1 + " " + k);
    const auto c = meets(d, target, moved, middleOf(target.e));
    CHECK(c.distance < 1e-11);
    if (k != "Position") CHECK(c.angle < 1e-9);
    if (k == "Curvature") CHECK(c.curvature < 1e-11);
    CHECK(offCurve(other, shape(d, moved)) < 1e-9);
    CHECK(valid(shape(d, moved)));
    CHECK(srfOf(shape(d, moved))->NbUPoles() * srfOf(shape(d, moved))->NbVPoles() <= 30);  // still light to edit
  }
}

TEST_CASE("MatchSrf: hole in the changed surface, trimmed and rational targets, closed edges") {
  Document d;
  SUBCASE("the changed surface keeps its hole") {
    const auto s = holed(d), t = loft(d, kC, kD);
    const std::string e = edgeNear(d, t, {47, 101, 28});
    const Edge target = edgeAt(d, e);
    run(d, "MatchSrf " + edgeNear(d, s, {47, 58, 22}) + " " + e + " Curvature");
    const auto c = meets(d, target, s, middleOf(target.e));
    CHECK(c.distance < 1e-11);
    CHECK(c.angle < 1e-9);
    CHECK(c.curvature < 1e-11);
    CHECK(count(shape(d, s), TopAbs_WIRE) == 2);
    CHECK(valid(shape(d, s)));
  }
  SUBCASE("onto a trimmed edge") {
    const auto wall = one(d, "ExtrudeCrv " + ref(one(d, "Line -20,30,0 120,45,0")) + " enter 80 No");
    const auto trimmed = cut(d, loft(d, kA, kB), wall, [](const TopoDS_Shape& x) { return geom::centroid(x).y < 30; });
    const auto s = loft(d, kC, kD);
    const std::string e = edgeNear(d, trimmed, {50, 37, 27});
    const Edge target = edgeAt(d, e);
    REQUIRE(geom::distance(target.e, geom::point({50, 37.5, 27}).shape) < 5);
    run(d, "MatchSrf " + edgeNear(d, s, {47, 101, 28}) + " " + e + " Curvature");
    const auto c = meets(d, target, s, middleOf(target.e));
    CHECK(c.distance < 1e-5);
    CHECK(c.angle < 1e-3);
    CHECK(c.curvature < 1e-5);
  }
  SUBCASE("onto a cylinder, both closed") {
    const auto cyl = one(d, "ExtrudeCrv " + ref(one(d, "Circle 0,0,0 20")) + " enter 30 No");
    const auto a = one(d, "Circle 0,0,50 25"), b = one(d, "Circle 5,0,90 35");
    const auto s = one(d, "Loft " + ref(a) + " " + ref(b) + " enter No Smooth");
    const std::string e = edgeNear(d, cyl, {0, 20, 30});
    const Edge target = edgeAt(d, e);
    run(d, "MatchSrf " + edgeNear(d, s, {0, 25, 50}) + " " + e + " Curvature");
    const auto c = meets(d, target, s, middleOf(target.e));
    CHECK(c.distance < 1e-6);
    CHECK(c.angle < 1e-4);
    CHECK(c.curvature < 1e-6);
    CHECK(valid(shape(d, s)));
  }
  SUBCASE("an open edge cannot meet a closed one, and a trimmed edge cannot be changed") {
    const auto s = loft(d, kA, kB);
    const auto cyl = one(d, "ExtrudeCrv " + ref(one(d, "Circle 0,0,0 20")) + " enter 30 No");
    CHECK_THROWS(run(d, "MatchSrf " + edgeNear(d, s, {47, 58, 22}) + " " + edgeNear(d, cyl, {0, 20, 30}) + " Position"));
    const auto h = holed(d), t = loft(d, kC, kD);
    CHECK_THROWS(run(d, "MatchSrf " + edgeNear(d, h, {60, 30, 25}) + " " + edgeNear(d, t, {47, 101, 28}) + " Position"));
  }
}

TEST_CASE("BlendSrf: Enter after the first edge, as Rhino asks for it, does not end the command") {
  Document d;
  const auto a = loft(d, kA, kB), b = loft(d, kC, kD);
  const std::string e1 = edgeNear(d, a, {47, 58, 22}), e2 = edgeNear(d, b, {47, 101, 28});
  auto given = [](const std::string& e) {
    const auto dot = e.find(".e");
    return edgeRef(ObjectId(std::stoull(e.substr(1, dot - 1))), std::stoi(e.substr(dot + 2)));
  };
  CommandSession s(d);
  s.start("BlendSrf");
  s.pickObjects({given(e1)});
  CHECK(s.enter() == CommandSession::Status::Collecting);
  s.pickObjects({given(e2)});
  CHECK(s.currentInput() != nullptr);  // at the shaping prompt
  CHECK(s.enter() == CommandSession::Status::Done);
  // A second Enter with nothing picked still ends it.
  s.start("BlendSrf");
  s.pickObjects({given(e1)});
  s.enter();
  CHECK(s.enter() == CommandSession::Status::Cancelled);
}

TEST_CASE("BlendSrf meets both sides to the continuity asked for") {
  for (std::string k : {"Position", "Tangency", "Curvature"}) {
    CAPTURE(k);
    Document d;
    const auto a = loft(d, kA, kB), b = loft(d, kC, kD);
    const std::string e1 = edgeNear(d, a, {47, 58, 22}), e2 = edgeNear(d, b, {47, 101, 28});
    const Edge t1 = edgeAt(d, e1), t2 = edgeAt(d, e2);
    const auto s = one(d, "BlendSrf " + e1 + " " + e2 + " 1 Continuity1=" + k);
    const auto c1 = meets(d, t1, s, middleOf(t1.e)), c2 = meets(d, t2, s, middleOf(t2.e));
    CHECK(c1.distance < 1e-11);
    if (k != "Position") CHECK(c1.angle < 1e-6);
    if (k == "Curvature") CHECK(c1.curvature < 1e-9);
    CHECK(c2.distance < 1e-11);
    CHECK(c2.angle < 1e-6);
    CHECK(c2.curvature < 1e-9);
  }
  // Two round openings of different size.
  Document d;
  const auto c1 = one(d, "ExtrudeCrv " + ref(one(d, "Circle 0,0,0 20")) + " enter 30 No");
  const auto c2 = one(d, "ExtrudeCrv " + ref(one(d, "Circle 10,0,80 35")) + " enter 30 No");
  const std::string e1 = edgeNear(d, c1, {0, 20, 30}), e2 = edgeNear(d, c2, {10, 35, 80});
  const Edge t1 = edgeAt(d, e1), t2 = edgeAt(d, e2);
  const auto s = one(d, "BlendSrf " + e1 + " " + e2 + " 1");
  const auto k1 = meets(d, t1, s, middleOf(t1.e)), k2 = meets(d, t2, s, middleOf(t2.e));
  CHECK(std::max(k1.distance, k2.distance) < 1e-6);
  CHECK(std::max(k1.angle, k2.angle) < 1e-4);
  CHECK(std::max(k1.curvature, k2.curvature) < 1e-6);
  const auto j = run(d, "Join " + ref(c1) + " " + ref(s) + " " + ref(c2) + " enter");
  REQUIRE(j.size() == 1);
  CHECK(nurbs::countEdges(shape(d, j[0])).naked == 2);  // only the two outer rims stay open
}

TEST_CASE("MergeSrf puts a surface cut in two back together as it was") {
  Document d;
  const auto s = loft(d, kA, kD);
  const TopoDS_Shape was = shape(d, s);
  auto b = srfOf(was);
  double u0, u1, v0, v1;
  b->Bounds(u0, u1, v0, v1);
  auto l = Handle(Geom_BSplineSurface)::DownCast(b->Copy()), r = Handle(Geom_BSplineSurface)::DownCast(b->Copy());
  const double m = 0.3 * u0 + 0.7 * u1;
  l->Segment(u0, m, v0, v1), r->Segment(m, u1, v0, v1);
  const auto i = d.addShape(BRepBuilderAPI_MakeFace(l, 1e-7).Face()), j = d.addShape(BRepBuilderAPI_MakeFace(r, 1e-7).Face());
  run(d, "MergeSrf " + ref(i) + " " + ref(j));
  CHECK(d.get(j) == nullptr);
  CHECK(offSurface(was, shape(d, i)) < 1e-10);
  CHECK(srfOf(shape(d, i))->NbUPoles() == b->NbUPoles());
  // With a crease kept, both sides stay.
  const auto p = one(d, "SrfPt 0,0 100,0 100,100,20 0,100,20"), q = one(d, "SrfPt 100,0 200,0,-10 200,100,30 100,100,20");
  const TopoDS_Shape pw = shape(d, p), qw = shape(d, q);
  run(d, "MergeSrf " + ref(p) + " " + ref(q) + " Smooth=No");
  CHECK(offSurface(pw, shape(d, p)) < 1e-10);
  CHECK(offSurface(qw, shape(d, p)) < 1e-10);
}

TEST_CASE("Join follows the tolerance, counts edges and keeps apart what does not touch") {
  Document d;
  const double tol = d.state().absoluteTolerance;
  auto plane = [&](double gap) {
    char b[120];
    std::snprintf(b, sizeof b, "SrfPt %.9g,0 200,0 200,100 %.9g,100", 100 + gap, 100 + gap);
    return one(d, b);
  };
  const auto a = one(d, "SrfPt 0,0 100,0 100,100 0,100");
  SUBCASE("within twice the tolerance") {
    const auto b = plane(1.9 * tol);
    std::string said;
    run(d, "Join " + ref(a) + " " + ref(b) + " enter", &said);
    CHECK(d.get(b) == nullptr);
    const auto n = nurbs::countEdges(shape(d, a));
    CHECK(n.joined == 1);
    CHECK(n.naked == 6);
    CHECK(said.find("1 edge joined, 6 naked edges") != std::string::npos);
  }
  SUBCASE("further apart nothing is joined, and JoinEdge closes it") {
    const auto b = plane(2.5 * tol);
    CHECK_THROWS(run(d, "Join " + ref(a) + " " + ref(b) + " enter"));
    REQUIRE(d.get(b));
    run(d, "JoinEdge " + ref(a) + " " + ref(b) + " enter 0.1");
    CHECK(nurbs::countEdges(shape(d, a)).joined == 1);
    // The surfaces themselves do not move.
    CHECK(geom::area(shape(d, a)) == doctest::Approx(20000 - 100 * 2.5 * tol).epsilon(1e-9));
  }
  SUBCASE("two groups give two objects") {
    const auto b = plane(0), c = one(d, "SrfPt 0,500 100,500 100,600 0,600"), e = one(d, "SrfPt 100,500 200,500 200,600 100,600");
    const auto out = run(d, "Join " + ref(a) + " " + ref(b) + " " + ref(c) + " " + ref(e) + " enter");
    REQUIRE(out.size() == 2);
    for (auto id : out) CHECK(count(shape(d, id), TopAbs_FACE) == 2);
  }
  SUBCASE("a third surface on an edge") {
    const auto b = plane(0), c = one(d, "SrfPt 100,0 100,100 100,100,50 100,0,50");
    const std::string all = ref(a) + " " + ref(b) + " " + ref(c) + " enter";
    const auto out = run(d, "Join " + all);
    int most = 0;
    for (auto id : out) most = std::max(most, nurbs::countEdges(shape(d, id)).nonManifold);
    CHECK(most == 0);
    CHECK(out.size() == 2);
    d.undo();
    REQUIRE(d.get(c));
    const auto t = one(d, "NonmanifoldMerge " + all);
    const auto n = nurbs::countEdges(shape(d, t));
    CHECK(n.nonManifold == 1);
    CHECK(n.naked == 9);
    CHECK(nurbs::edgesOf(shape(d, t), nurbs::EdgeKind::NonManifold).size() == 1);
    // Through .3dm: still one object with one edge shared by three.
    const std::string path = AKRITI_TEST_TMP + "/nonmanifold.3dm";
    io::export3dm(d, path, {});
    Document back;
    io::import3dm(back, path);
    int found = 0;
    for (auto id : back.objectIds()) found += nurbs::countEdges(shape(back, id)).nonManifold;
    CHECK(found == 1);
  }
}

TEST_CASE("Six faces join to a closed solid; UnjoinEdge opens it again") {
  Document d;
  const auto b = one(d, "Box 0,0 40,30 20");
  const auto faces = run(d, "Explode " + ref(b) + " enter");
  REQUIRE(faces.size() == 6);
  std::string l = "Join";
  for (auto f : faces) l += " " + ref(f);
  const auto s = run(d, l + " enter");
  REQUIRE(s.size() == 1);
  CHECK(d.get(s[0])->kind() == GeomKind::Solid);
  CHECK(geom::volume(shape(d, s[0])) == doctest::Approx(24000).epsilon(1e-12));
  CHECK(nurbs::countEdges(shape(d, s[0])).naked == 0);
  // One edge let go: two naked edges, still one object.
  run(d, "UnjoinEdge " + edgeNear(d, s[0], {20, 0, 20}) + " enter");
  CHECK(nurbs::countEdges(shape(d, s[0])).naked == 2);
  CHECK(d.get(s[0])->kind() == GeomKind::PolySurface);
  CHECK(geom::area(shape(d, s[0])) == doctest::Approx(2 * (1200 + 800 + 600)).epsilon(1e-12));
  // The other three edges of the top: it comes off.
  const std::string e = edgeNear(d, s[0], {0, 15, 20}) + " " + edgeNear(d, s[0], {40, 15, 20}) + " " + edgeNear(d, s[0], {20, 30, 20});
  const auto two = run(d, "UnjoinEdge " + e + " enter");
  REQUIRE(two.size() == 2);
  CHECK(count(shape(d, two[0]), TopAbs_FACE) + count(shape(d, two[1]), TopAbs_FACE) == 6);
  for (auto id : two) CHECK(valid(shape(d, id)));
  // The seam of a cylinder is not a join.
  const auto cyl = one(d, "ExtrudeCrv " + ref(one(d, "Circle 200,0,0 20")) + " enter 30 No");
  CHECK(nurbs::countEdges(shape(d, cyl)).seams == 1);
  CHECK_THROWS(run(d, "UnjoinEdge " + edgeNear(d, cyl, {220, 0, 15}) + " enter"));
}

TEST_CASE("Curves join into separate polycurves") {
  Document d;
  const auto a = one(d, "Line 0,0 10,0"), b = one(d, "Line 10,0 10,10"), c = one(d, "Line 50,0 60,0"), e = one(d, "Line 60,0 60,10");
  const auto out = run(d, "Join " + ref(a) + " " + ref(b) + " " + ref(c) + " " + ref(e) + " enter");
  CHECK(out.size() == 2);
  const auto f = one(d, "Line 100,0 110,0"), g = one(d, "Line 120,0 130,0");
  CHECK_THROWS(run(d, "Join " + ref(f) + " " + ref(g) + " enter"));
  CHECK(d.get(g));
}

TEST_CASE(".3dm keeps the kind of surface, the trims and the joins") {
  Document d;
  const auto profile = one(d, "Curve 30,0,0 60,0,10 20,0,30 45,0,60 30,0,80 enter");
  const auto rev = one(d, "Revolve " + ref(profile) + " enter 0,0,0 0,0,1 360");
  const auto cyl = one(d, "Cylinder 200,0,0 20 50");
  const auto s = holed(d);
  const double area[] = {geom::area(shape(d, rev)), geom::area(shape(d, cyl)), geom::area(shape(d, s))};
  const std::string path = AKRITI_TEST_TMP + "/kinds.3dm";
  io::export3dm(d, path, {});
  Document back;
  io::import3dm(back, path);
  int revolved = 0, cylinders = 0, holes = 0;
  for (auto id : back.objectIds()) {
    const TopoDS_Shape x = shape(back, id);
    if (!TopExp_Explorer(x, TopAbs_FACE).More()) continue;
    CHECK(valid(x));
    for (TopExp_Explorer f(x, TopAbs_FACE); f.More(); f.Next()) {
      const auto g = BRep_Tool::Surface(TopoDS::Face(f.Current()));
      if (!Handle(Geom_SurfaceOfRevolution)::DownCast(g).IsNull()) {
        ++revolved;
        CHECK(geom::area(x) == doctest::Approx(area[0]).epsilon(1e-9));
      }
      if (!Handle(Geom_CylindricalSurface)::DownCast(g).IsNull()) {
        ++cylinders;
        CHECK(back.get(id)->kind() == GeomKind::Solid);
        CHECK(geom::area(x) == doctest::Approx(area[1]).epsilon(1e-9));
      }
      if (count(f.Current(), TopAbs_WIRE) == 2) {
        ++holes;
        CHECK(geom::area(x) == doctest::Approx(area[2]).epsilon(1e-9));
      }
    }
  }
  CHECK(revolved == 1);
  CHECK(cylinders == 1);
  CHECK(holes == 1);
}

TEST_CASE("NetworkSrf holds every curve") {
  Document d;
  std::vector<std::string> lines;
  SUBCASE("three by three, crossing at uneven places") {
    // Curves cut out of one bumpy surface at uneven places, so they cross exactly.
    const auto s = loft(d, kA, kD);
    run(d, "SelNone");
    run(d, "SelCrv");
    run(d, "Delete");
    run(d, "MoveUVN " + ref(s) + " 60,60,25 enter 0 0 12");
    for (const char* p : {"0,0", "20,20,20", "70,90,30", "100,150,20"})
      for (const char* dir : {"U", "V"}) run(d, "ExtractIsocurve " + ref(s) + " " + p + " " + dir);
    run(d, "Delete " + ref(s) + " enter");
  }
  SUBCASE("two by two lines and arcs") {
    run(d, "Line 0,0 100,0");
    run(d, "Line 0,80,10 100,80,20");
    run(d, "Curve 0,0 -10,40,20 0,80,10 enter");
    run(d, "Curve 100,0 105,40,-20 100,80,20 enter");
  }
  std::string l = "NetworkSrf";
  std::vector<TopoDS_Shape> c;
  for (auto id : d.objectIds())
    if (d.get(id)->kind() == GeomKind::Curve && d.get(id)->name.empty()) l += " " + ref(id), c.push_back(shape(d, id));
  REQUIRE(c.size() >= 4);
  const auto s = one(d, l + " enter");
  CHECK(d.get(s)->kind() == GeomKind::Surface);
  for (auto& x : c) CHECK(offCurve(x, shape(d, s)) < 1e-4);
  const auto b = srfOf(shape(d, s));
  CHECK(b->UDegree() <= 3);
  CHECK(b->NbUPoles() * b->NbVPoles() < 700);
}

TEST_CASE("NetworkSrf sorts curves that meet at a pole") {
  // A quarter dome: two quarter meridians meet at the top, three rings cross them. The meridian
  // picked first touches the other meridian of its own direction there.
  Document d;
  const double k = std::sqrt(0.5);
  auto arc = [&](const Vec3& a, const Vec3& m, const Vec3& b) {
    auto p = [](const Vec3& v) { return std::to_string(v.x) + "," + std::to_string(v.y) + "," + std::to_string(v.z); };
    return one(d, "Arc StartPoint " + p(a) + " " + p(b) + " " + p(m));
  };
  std::vector<ObjectId> ids{arc({100, 0, 0}, {100 * k, 0, 100 * k}, {0, 0, 100}), arc({0, 100, 0}, {0, 100 * k, 100 * k}, {0, 0, 100})};
  for (double z : {0.0, 40.0, 75.0}) {
    const double r = std::sqrt(100 * 100 - z * z);
    ids.push_back(arc({r, 0, z}, {r * k, r * k, z}, {0, r, z}));
  }
  std::string l = "NetworkSrf";
  for (auto id : ids) l += " " + ref(id);
  const auto s = one(d, l + " enter");
  CHECK(d.get(s)->kind() == GeomKind::Surface);
  for (std::size_t i = 2; i < ids.size(); ++i) CHECK(offCurve(shape(d, ids[i]), shape(d, s)) < 0.5);
  // The meridians run on to the pole past the last ring; between the rings they are held.
  const double r40 = std::sqrt(100 * 100 - 40.0 * 40.0);
  for (const Vec3& p : {Vec3{r40, 0, 40}, Vec3{0, r40, 40}}) CHECK(geom::distance(shape(d, s), geom::point(p).shape) < 0.5);
}

TEST_CASE("Whatever makes a surface, .3dm takes it out and back in") {
  for (std::string l : {"SrfPt 0,0 50,5 60,40,10 0,40", "OffsetSrf # 5", "Patch #c #k enter 10", "Pipe #c 4", "TruncatedCone 0,0 20 40 5", "Torus 0,0 40 10", "Sphere 0,0,0 20",
                        "ExtrudeCrvToPoint #c enter 20,0,50 No", "EdgeSrf #c #k enter"}) {
    CAPTURE(l);
    Document d;
    const auto c = one(d, kA), k = one(d, kB);
    const auto s = one(d, "Loft " + ref(c) + " " + ref(k) + " enter No Smooth");
    for (const auto& [mark, id] : {std::pair<std::string, ObjectId>{"#c", c}, {"#k", k}, {"# ", s}})
      if (const auto at = l.find(mark); at != std::string::npos) l.replace(at, mark.size(), ref(id) + (mark == "# " ? " " : ""));
    std::vector<ObjectId> made;
    std::string why;
    try {
      made = run(d, l);
    } catch (const std::exception& e) {
      why = e.what();
    }
    CAPTURE(why);
    REQUIRE(!made.empty());
    double area = 0, back = 0;
    int faces = 0, facesBack = 0;
    for (auto id : d.objectIds())
      if (TopExp_Explorer(shape(d, id), TopAbs_FACE).More()) area += geom::area(shape(d, id)), faces += count(shape(d, id), TopAbs_FACE);
    const std::string path = AKRITI_TEST_TMP + "/made.3dm";
    io::export3dm(d, path, {});
    Document b;
    io::import3dm(b, path);
    for (auto id : b.objectIds())
      if (TopExp_Explorer(shape(b, id), TopAbs_FACE).More()) {
        back += geom::area(shape(b, id)), facesBack += count(shape(b, id), TopAbs_FACE);
        CHECK(valid(shape(b, id)));
      }
    CHECK(facesBack == faces);
    // An offset surface has no exact NURBS form; it is fitted, as in Rhino.
    CHECK(back == doctest::Approx(area).epsilon(l[0] == 'O' ? 1e-5 : 1e-8));
  }
}

namespace {
// Two lofted surfaces with a gap, the edges on both sides of it, and a blend set up between them.
struct Gap {
  Document d;
  ObjectId a, b;
  std::string e1, e2;
  Edge t1, t2;
  Gap() {
    a = loft(d, kA, kB), b = loft(d, kC, kD);
    e1 = edgeNear(d, a, {47, 58, 22}), e2 = edgeNear(d, b, {47, 101, 28});
    t1 = edgeAt(d, e1), t2 = edgeAt(d, e2);
  }
  nurbs::Blend blend(const nurbs::BlendOptions& o) const { return nurbs::Blend({{t1.e, t1.f}}, {{t2.e, t2.f}}, o); }
};
// The worst of how a surface meets two edges.
nurbs::Continuity meetsBoth(const Edge& x, const Edge& y, const TopoDS_Shape& s) {
  nurbs::Continuity r;
  for (const Edge* e : {&x, &y}) {
    TopoDS_Shape best;
    double g = 1e300;
    for (TopExp_Explorer i(s, TopAbs_EDGE); i.More(); i.Next())
      if (const double k = geom::distance(i.Current(), geom::point(middleOf(e->e)).shape); k < g) g = k, best = i.Current();
    const auto c = nurbs::edgeContinuity(e->e, e->f, best, faceOf(s));
    r.distance = std::max(r.distance, c.distance), r.angle = std::max(r.angle, c.angle), r.curvature = std::max(r.curvature, c.curvature);
  }
  return r;
}
void smoothJoint(const nurbs::Continuity& c) {
  CHECK(c.distance < 1e-5);
  CHECK(c.angle < 1e-3);
  CHECK(c.curvature < 1e-5);
}
}  // namespace

TEST_CASE("BlendSrf: handles go where they are put and the blend stays smooth at both edges") {
  Gap g;
  nurbs::BlendOptions o;
  const auto plain = g.blend(o);
  smoothJoint(meetsBoth(g.t1, g.t2, plain.surface()));
  const auto h = plain.handles();
  REQUIRE(h.size() == 8);  // two shapes, two sides, two handles each
  for (bool symmetric : {false, true})
    for (std::size_t i = 0; i < h.size(); ++i) {
      CAPTURE(i);
      CAPTURE(symmetric);
      o.shapes = plain.moved(int(i), h[i].at + h[i].axis * 6, symmetric, false);
      const auto b = g.blend(o);
      CHECK((b.handles()[i].at - (h[i].at + h[i].axis * 6)).length() < 1e-6);
      const auto s = b.surface();
      smoothJoint(meetsBoth(g.t1, g.t2, s));
      CHECK(valid(s));
      const auto n = nurbs::controlPoints(s);
      CHECK(std::min(n.uCount, n.vCount) == 6);
      CHECK(std::max(n.uCount, n.vCount) < 80);
    }
  // Turned sideways: the handle keeps to the tangent plane.
  o.shapes = plain.moved(0, h[0].at + Vec3{8, 0, 0}, false, true);
  auto b = g.blend(o);
  const Vec3 off = b.handles()[0].at - h[0].at;
  CHECK(off.length() > 4);
  CHECK(std::abs(off.dot(h[0].normal)) < 1e-9);
  smoothJoint(meetsBoth(g.t1, g.t2, b.surface()));
  // A shape in the middle changes nothing until it is moved, and then only what is near stays put at the ends.
  o.shapes = plain.added(0.4);
  REQUIRE(o.shapes.size() == 3);
  CHECK(offSurface(g.blend(o).surface(), plain.surface()) < 1e-9);
  b = g.blend(o);
  o.shapes = b.moved(4, b.handles()[4].at + b.handles()[4].axis * 10, true, false);
  b = g.blend(o);
  smoothJoint(meetsBoth(g.t1, g.t2, b.surface()));
  CHECK((b.section(0)[1] - plain.section(0)[1]).length() < 1e-6);
  CHECK((b.section(0.4)[1] - plain.section(0.4)[1]).length() > 9);
  CHECK(b.removed(1).size() == 2);
}

TEST_CASE("BlendSrf: planar sections, same height, trimmed and rational edges") {
  Gap g;
  nurbs::BlendOptions o;
  o.planar = true, o.planeNormal = {1, 0, 0};
  const auto p = g.blend(o);
  smoothJoint(meetsBoth(g.t1, g.t2, p.surface()));
  for (double t : {0.0, 0.3, 0.71, 1.0}) {
    CAPTURE(t);
    const auto s = p.section(t);
    for (auto& q : s) CHECK(std::abs(q.x - s[0].x) < 1e-6);
  }
  // Across the finished surface too: each line across keeps to its plane.
  const auto srf = srfOf(p.surface());
  double u0, u1, v0, v1;
  srf->Bounds(u0, u1, v0, v1);
  for (int j = 0; j <= 10; ++j)
    for (int i = 0; i <= 10; ++i)
      CHECK(std::abs(srf->Value(u0 + (u1 - u0) * i / 10, v0 + (v1 - v0) * j / 10).X() - srf->Value(u0, v0 + (v1 - v0) * j / 10).X()) < 1e-4);
  CHECK_THROWS(g.blend([] { nurbs::BlendOptions x; x.planar = true, x.planeNormal = {0, 1, 0}; return x; }()));
  o = {}, o.sameHeight = true;
  const auto e = g.blend(o);
  smoothJoint(meetsBoth(g.t1, g.t2, e.surface()));
  const auto x = e.section(0), y = e.section(1);
  CHECK((x[1] - x[0]).length() == doctest::Approx((y[1] - y[0]).length()).epsilon(1e-6));

  Document d;  // a trimmed edge to an untrimmed one, with a handle moved
  const auto wall = one(d, "ExtrudeCrv " + ref(one(d, "Line -20,30,0 120,45,0")) + " enter 80 No");
  const auto trimmed = cut(d, loft(d, kA, kB), wall, [](const TopoDS_Shape& s) { return geom::centroid(s).y < 30; });
  const auto s = loft(d, kC, kD);
  const Edge t1 = edgeAt(d, edgeNear(d, trimmed, {50, 37, 27})), t2 = edgeAt(d, edgeNear(d, s, {47, 101, 28}));
  o = {};
  const nurbs::Blend b({{t1.e, t1.f}}, {{t2.e, t2.f}}, o);
  smoothJoint(meetsBoth(t1, t2, b.surface()));
  o.shapes = b.moved(0, b.handles()[0].at + b.handles()[0].axis * 5, true, false);
  smoothJoint(meetsBoth(t1, t2, nurbs::Blend({{t1.e, t1.f}}, {{t2.e, t2.f}}, o).surface()));
}

TEST_CASE("BlendSrf: closed edges whose seams lie on different sides do not twist") {
  Document d;
  const auto c1 = one(d, "ExtrudeCrv " + ref(one(d, "Circle 0,0,0 20")) + " enter 30 No");
  const auto c = one(d, "Circle 10,0,80 35");
  run(d, "CrvSeam " + ref(c) + " 10,-35,80");
  const auto c2 = one(d, "ExtrudeCrv " + ref(c) + " enter 30 No");
  const Edge t1 = edgeAt(d, edgeNear(d, c1, {0, 20, 30})), t2 = edgeAt(d, edgeNear(d, c2, {10, 35, 80}));
  nurbs::BlendOptions o;
  const nurbs::Blend b({{t1.e, t1.f}}, {{t2.e, t2.f}}, o);
  smoothJoint(meetsBoth(t1, t2, b.surface()));
  for (double t : {0.0, 0.25, 0.6}) {
    const auto s = b.section(t);  // straight up, not round the side
    CHECK((s.back() - s.front()).length() < 60);
  }
  o.shapes = b.moved(0, b.handles()[0].at + b.handles()[0].axis * 4, true, false);
  o.shapes = nurbs::Blend({{t1.e, t1.f}}, {{t2.e, t2.f}}, o).added(0.5);
  const nurbs::Blend n({{t1.e, t1.f}}, {{t2.e, t2.f}}, o);
  o.shapes = n.moved(4, n.handles()[4].at + n.handles()[4].axis * 8, false, false);
  const auto s = nurbs::Blend({{t1.e, t1.f}}, {{t2.e, t2.f}}, o).surface();
  smoothJoint(meetsBoth(t1, t2, s));
  CHECK(valid(s));
}

TEST_CASE("BlendSrf at the command line: handles, shapes and options, and history makes it again") {
  Gap g;
  Document& d = g.d;
  const auto h = g.blend({}).handles();
  auto at = [](const Vec3& p) {
    char t[120];
    std::snprintf(t, sizeof t, "%.12g,%.12g,%.12g", p.x, p.y, p.z);
    return std::string(t);
  };
  run(d, "History Yes Yes");
  CommandSession c(d);
  c.start("BlendSrf " + g.e1 + " " + g.e2);
  REQUIRE(c.status() == CommandSession::Status::Collecting);
  CHECK(c.preview(std::nullopt)->shapes.size() == 1);
  CHECK((c.heldPoint(h[2].at + Vec3{1, 1, 0}) - h[2].at).length() < 1e-9);  // the cursor rides on the handles
  c.feedText("Symmetric=Yes");
  c.feedText(at(h[0].at));
  CHECK(c.prompt() == "New place for the handle");
  const Vec3 to = h[0].at + h[0].axis * 5;
  CHECK((c.heldPoint(to + h[0].normal * 3) - to).length() < 1e-9);  // and then along the handle's line
  c.feedText(at(to));
  c.feedText("Handles=AddShape");
  c.feedText("50,60,25");
  c.feedText("Handles=Move");
  REQUIRE(c.status() == CommandSession::Status::Collecting);
  c.feedText("1.2");
  c.enter();
  REQUIRE(c.status() == CommandSession::Status::Done);
  const auto s = c.lastCreated().at(0);
  smoothJoint(meetsBoth(g.t1, g.t2, shape(d, s)));
  CHECK(offSurface(shape(d, s), g.blend({}).surface()) > 0.5);
  // The input moves; the blend follows with its shapes.
  const TopoDS_Shape was = shape(d, s);
  run(d, "Move " + ref(g.b) + " enter 0,0,0 0,10,5");
  CHECK(offSurface(shape(d, s), was) > 2);
  smoothJoint(meetsBoth(edgeAt(d, g.e1), edgeAt(d, g.e2), shape(d, s)));
  run(d, "History No Yes");
}

TEST_CASE("Chains of edges: MatchSrf and BlendSrf along several surfaces at once") {
  Document d;
  // A curved strip cut in three; its pieces are separate surfaces.
  const auto strip = loft(d, kA, kB);
  const auto w1 = one(d, "ExtrudeCrv " + ref(one(d, "Line 30,-20,-50 33,90,-50")) + " enter 200 No");
  const auto w2 = one(d, "ExtrudeCrv " + ref(one(d, "Line 70,-20,-50 64,90,-50")) + " enter 200 No");
  const auto pieces = run(d, "Split " + ref(strip) + " enter " + ref(w1) + " " + ref(w2) + " enter");
  run(d, "Delete " + ref(w1) + " " + ref(w2) + " enter");
  REQUIRE(pieces.size() == 3);
  std::vector<Edge> all;
  for (const Vec3 p : {Vec3{10, 64, 16}, Vec3{47, 58, 22}, Vec3{90, 58, 6}}) {
    double g = 1e300;
    std::string best;
    for (auto id : pieces) {
      const auto e = edgeNear(d, id, p);
      if (const double x = geom::distance(edgeAt(d, e).e, geom::point(p).shape); x < g) g = x, best = e;
    }
    all.push_back(edgeAt(d, best));
  }
  const auto other = loft(d, kC, kD);
  const std::string from = edgeNear(d, other, {47, 101, 28}), to = [&] {
    for (auto id : pieces)
      if (const auto e = edgeNear(d, id, {47, 58, 22}); edgeAt(d, e).e.IsSame(all[1].e)) return e;
    return std::string();
  }();
  REQUIRE(!to.empty());
  const Edge mine = edgeAt(d, from);
  const auto s = one(d, "BlendSrf " + to + " " + from + " 1 ChainEdges=Yes");
  for (auto& e : all) smoothJoint(meetsBoth(e, mine, shape(d, s)));
  const auto n = nurbs::controlPoints(shape(d, s));
  CHECK(n.uCount * n.vCount < 500);
  CHECK(valid(shape(d, s)));
  std::string said;
  run(d, "MatchSrf " + from + " " + to + " Curvature ChainEdges=Yes", &said);
  CHECK(said.find("Matched to 3 edges. G2") != std::string::npos);
  for (auto& e : all) {
    const auto c = meets(d, e, other, middleOf(e.e));
    smoothJoint(c);
  }
  CHECK(valid(shape(d, other)));
}

TEST_CASE("MatchSrf Average: both surfaces meet halfway") {
  for (std::string k : {"Position", "Tangency", "Curvature"}) {
    CAPTURE(k);
    Gap g;
    Document& d = g.d;
    const TopoDS_Shape far1 = shape(d, one(d, kA)), far2 = shape(d, one(d, kD));
    std::string said;
    run(d, "MatchSrf " + g.e2 + " " + g.e1 + " " + k + " Average=Yes", &said);
    const Vec3 mid = (middleOf(g.t1.e) + middleOf(g.t2.e)) * 0.5;
    const Edge x = edgeAt(d, edgeNear(d, g.a, mid)), y = edgeAt(d, edgeNear(d, g.b, mid));
    const auto c = nurbs::edgeContinuity(x.e, x.f, y.e, y.f);
    CHECK(c.distance < 1e-10);
    if (k != "Position") CHECK(c.angle < 1e-7);
    if (k == "Curvature") CHECK(c.curvature < 1e-10);
    CHECK(geom::distance(x.e, geom::point(mid).shape) < 2);  // the edges run differently, so nearly the middle
    CHECK(offCurve(far1, shape(d, g.a)) < 1e-9);
    CHECK(offCurve(far2, shape(d, g.b)) < 1e-9);
    CHECK(valid(shape(d, g.a)));
    CHECK(valid(shape(d, g.b)));
  }
}

TEST_CASE("MatchSrf: isocurve direction and closest points") {
  for (std::string iso : {"Automatic", "Preserve", "Perpendicular"}) {
    CAPTURE(iso);
    Gap g;
    run(g.d, "MatchSrf " + g.e2 + " " + g.e1 + " Curvature Isocurves=" + iso);
    smoothJoint(meets(g.d, g.t1, g.b, middleOf(g.t1.e)));
    CHECK(valid(shape(g.d, g.b)));
  }
  // A short edge onto part of a long one.
  Document d;
  const auto a = loft(d, kA, kB);
  const auto s = loft(d, "Curve 30,90,20 45,95,24 60,90,20 enter", "Curve 30,120,20 45,125,30 60,120,20 enter");
  const Edge t = edgeAt(d, edgeNear(d, a, {47, 58, 22}));
  run(d, "MatchSrf " + edgeNear(d, s, {45, 94, 23}) + " " + edgeNear(d, a, {47, 58, 22}) + " Curvature ClosestPoints=Yes");
  const Edge mine = edgeAt(d, edgeNear(d, s, {47, 58, 22}));
  const auto c = nurbs::edgeContinuity(mine.e, mine.f, t.e, t.f);
  smoothJoint(c);
  CHECK(geom::length(mine.e) < 45);
}

TEST_CASE("Sweep2 keeps to rails and sections with few control points") {
  struct Case {
    std::string what;
    std::vector<std::string> rails, sections;
    int most;     // control points allowed
    int faces;
    double off;   // how far curves may be from the surface
    const char* height;
  };
  const std::vector<Case> cases{
      {"straight rails, an arc", {"Line 0,0 0,200", "Line 100,0 100,200"}, {"Arc ThroughPoint 0,0 50,0,30 100,0"}, 12, 1, 1e-9, "No"},
      {"curved rails, one section", {kA, kB}, {"Curve 0,0,0 -5,20,30 5,40,25 0,60,10 enter"}, 130, 1, 1e-3, "No"},
      {"curved rails, the same height", {kA, kB}, {"Curve 0,0,0 -5,20,30 5,40,25 0,60,10 enter"}, 130, 1, 1e-3, "Yes"},
      {"three sections of different build", {"Curve 0,0,0 50,10,0 100,0,0 enter", "Curve 0,60,0 50,40,0 100,60,0 enter"},
       {"Line 0,0,0 0,60,0", "Arc ThroughPoint 100,0,0 100,30,20 100,60,0", "Curve 50,5,0 50,15,20 50,35,25 50,50,0 enter"}, 400, 1, 1e-3, "No"},
      {"rails that touch at the end", {"Curve 0,0,0 50,-20,0 100,30,0 enter", "Curve 0,60,0 50,70,0 100,30,0 enter"}, {"Arc ThroughPoint 0,0,0 0,30,25 0,60,0"}, 200, 1, 1e-3, "No"},
      {"a section with corners", {"Line 0,0,0 100,0,0", "Line 0,60,0 100,60,0"}, {"Polyline 0,0,0 0,10,20 0,50,20 0,60,0 enter"}, 60, 3, 1e-9, "No"},
      {"round rails", {"Circle 0,0,0 50", "Circle 0,0,40 30"}, {"Curve 50,0,0 60,0,20 30,0,40 enter"}, 200, 1, 1e-3, "No"},
      {"rails of different pace", {"Curve 0,0,0 10,5,0 20,5,0 100,0,0 enter", "Curve 0,60,0 80,60,10 95,60,10 100,60,0 enter"}, {"Line 0,0,0 0,60,0"}, 90, 1, 1e-3, "No"},
  };
  for (auto& c : cases) {
    CAPTURE(c.what);
    Document d;
    std::vector<ObjectId> r, s;
    for (auto& l : c.rails) r.push_back(one(d, l));
    std::string line = "Sweep2 " + ref(r[0]) + " " + ref(r[1]);
    for (auto& l : c.sections) s.push_back(one(d, l)), line += " " + ref(s.back());
    const auto made = one(d, line + " enter " + c.height);
    const TopoDS_Shape x = shape(d, made);
    CHECK(valid(x));
    CHECK(count(x, TopAbs_FACE) == c.faces);
    int n = 0;
    for (TopExp_Explorer f(x, TopAbs_FACE); f.More(); f.Next()) n += int(nurbs::controlPoints(f.Current()).at.size());
    CHECK(n <= c.most);
    for (auto& all : {r, s})
      for (auto id : all) {
        const TopoDS_Shape k = shape(d, id);
        for (TopExp_Explorer e(k, TopAbs_EDGE); e.More(); e.Next()) CHECK(offCurve(e.Current(), x) < c.off);
      }
  }
}

TEST_CASE("NetworkSrf through closed curves is smooth all the way round") {
  Document d;
  std::vector<std::string> curves;
  int ways = 1;
  const double off = 5e-4;  // half the document's tolerance
  SUBCASE("rings along four profiles, seams on different sides") {
    curves = {"Circle 0,0,0 20", "Circle 0,0,30 30", "Circle 0,0,70 15"};
    for (const char* k : {"1,0", "0,1", "-1,0", "0,-1"}) {
      double x, y;
      std::sscanf(k, "%lf,%lf", &x, &y);
      char l[200];
      std::snprintf(l, sizeof l, "InterpCrv %g,%g,0 %g,%g,30 %g,%g,70 enter", 20 * x, 20 * y, 30 * x, 30 * y, 15 * x, 15 * y);
      curves.push_back(l);
    }
  }
  SUBCASE("two profiles and long rings") {
    curves = {"Ellipse 0,0,0 30 20", "Ellipse 0,0,50 35 25", "InterpCrv 30,0,0 40,0,20 35,0,50 enter", "InterpCrv -30,0,0 -45,0,30 -35,0,50 enter"};
  }
  SUBCASE("rings with a corner where they start keep it") {
    curves = {"InterpCrv 30,0,0 0,20,0 -20,0,0 0,-25,0 30,0,0 enter", "InterpCrv 35,0,50 0,25,50 -35,0,50 0,-20,50 35,0,50 enter", "InterpCrv 30,0,0 40,0,20 35,0,50 enter", "InterpCrv -20,0,0 -40,0,30 -35,0,50 enter"};
    ways = 0;
  }
  SUBCASE("closed both ways") {
    ways = 2;
    curves = {"Circle 0,0,0 50", "Circle 0,0,0 70", "Circle 0,0,10 60", "Circle 0,0,-10 60"};
  }
  std::vector<ObjectId> c;
  for (auto& l : curves) c.push_back(one(d, l));
  if (ways == 2)
    for (int i = 0; i < 5; ++i) {
      const auto r = one(d, "Circle 60,0,0 10");
      run(d, "Rotate3D " + ref(r) + " enter 60,0,0 70,0,0 90");
      run(d, "Rotate " + ref(r) + " enter 0,0,0 " + std::to_string(i * 72));
      c.push_back(r);
    }
  if (ways) run(d, "CrvSeam " + ref(c[1]) + " 0,-30,30");
  std::string l = "NetworkSrf";
  for (auto id : c) l += " " + ref(id);
  const auto s = one(d, l + " enter");
  const TopoDS_Shape x = shape(d, s);
  REQUIRE(count(x, TopAbs_FACE) == 1);
  CHECK(valid(x));
  for (auto id : c) CHECK(offCurve(shape(d, id), x) < off);
  const auto b = srfOf(x);
  CHECK(int(b->IsUClosed()) + int(b->IsVClosed()) == std::max(1, ways));
  CHECK(b->NbUPoles() * b->NbVPoles() < 2600);
  if (ways == 0) return;
  // Across the seam: the same tangent plane and curvature on both sides.
  double u0, u1, v0, v1;
  b->Bounds(u0, u1, v0, v1);
  for (int dir = 0; dir < 2; ++dir) {
    if (!(dir == 0 ? b->IsUClosed() : b->IsVClosed())) continue;
    for (int i = 1; i < 10; ++i) {
      gp_Pnt p, q;
      gp_Vec a1, a2, a11, a22, a12, b1, b2, b11, b22, b12;
      const double u = u0 + (u1 - u0) * i / 10, v = v0 + (v1 - v0) * i / 10;
      b->D2(dir == 0 ? u0 : u, dir == 0 ? v : v0, p, a1, a2, a11, a22, a12);
      b->D2(dir == 0 ? u1 : u, dir == 0 ? v : v1, q, b1, b2, b11, b22, b12);
      CHECK(p.Distance(q) < 1e-9);
      CHECK((a1 - b1).Magnitude() + (a2 - b2).Magnitude() < 1e-6 * (a1.Magnitude() + a2.Magnitude()));
      CHECK((a11 - b11).Magnitude() + (a22 - b22).Magnitude() < 1e-5 * (a11.Magnitude() + a22.Magnitude()));
    }
  }
}

TEST_CASE("RemoveMicroEdges takes a sliver of a face out of a solid and leaves it closed") {
  Document d;
  const auto b = one(d, "Box 0,0,0 100,60,0 40");
  const auto l1 = one(d, "Line 40,0,40 40,60,40"), l2 = one(d, "Line 40.003,0,40 40.003,60,40");
  auto top = [&](double x) {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(shape(d, b), TopAbs_FACE, m);
    for (int i = 1; i <= m.Extent(); ++i)
      if (geom::distance(m(i), geom::point({x, 30, 40}).shape) < 1e-9) return ref(b) + ".f" + std::to_string(i);
    return std::string();
  };
  run(d, "SplitFace " + top(70) + " " + ref(l1) + " enter");
  run(d, "SplitFace " + top(70) + " " + ref(l2) + " enter");
  REQUIRE(count(shape(d, b), TopAbs_FACE) == 8);
  std::string said;
  run(d, "RemoveMicroEdges " + ref(b) + " enter 0.001", &said);
  CHECK(said.find("Nothing that small") != std::string::npos);
  run(d, "RemoveMicroEdges " + ref(b) + " enter 0.005", &said);
  const TopoDS_Shape s = shape(d, b);
  CHECK(count(s, TopAbs_FACE) == 7);
  CHECK(valid(s));
  CHECK(d.get(b)->kind() == GeomKind::Solid);
  CHECK(nurbs::countEdges(s).naked == 0);
  CHECK(geom::volume(s) == doctest::Approx(240000).epsilon(1e-4));
}

TEST_CASE("MatchSrf shows the matched surface before it is made") {
  Document d;
  CommandSession::runLine(d, "SrfPt 0,0,0 10,0,0 10,10,5 0,10,5");
  CommandSession::runLine(d, "SrfPt 0,20,0 10,20,0 10,30,0 0,30,0");
  CommandSession s(d);
  s.start("MatchSrf");
  int shown = 0;
  for (int i = 1; i <= 4; ++i) {   // the near edge of the flat one, and the far edge of the sloped one
    CommandSession t(d);
    t.start("MatchSrf");
    for (auto [ref, at] : {std::pair{ObjectId(2), Vec3{5, 20, 0}}, std::pair{ObjectId(1), Vec3{5, 10, 5}}}) {
      int best = 0;
      double near = 1e300;
      for (int e = 1; e <= 4; ++e)
        if (const double q = (geom::centroid(shapeOfRef(d, edgeRef(ref, e))) - at).length(); q < near) near = q, best = e;
      t.feedText("#" + std::to_string(ref) + ".e" + std::to_string(best));
    }
    if (const auto p = t.preview(std::nullopt)) shown = int(p->shapes.size());
  }
  CHECK(shown == 1);
}

TEST_CASE("Move, Scale and SetPt take control points") {
  Document d;
  CommandSession::runLine(d, "Curve 0,0,0 10,10,0 20,10,0 30,0,0 enter");
  auto points = [&] { return nurbs::controlPoints(d.get(1)->shape).at; };
  auto with = [&](const std::string& command, std::vector<int> which, const std::vector<std::string>& then) {
    d.clearSelection();
    CommandSession s(d);
    s.start(command);
    std::vector<ObjectId> refs;
    for (int i : which) refs.push_back(vertexRef(1, i));
    const auto before = s.answered();
    s.feedObjects(refs);
    if (s.answered() == before) s.enter();
    for (auto& t : then) s.feedText(t);
    s.finishWithDefaults();
  };
  with("Move", {2, 3}, {"0,0,0", "0,0,5"});
  auto p = points();
  REQUIRE(p.size() == 4);
  CHECK(p[1].z == doctest::Approx(5));
  CHECK(p[2].z == doctest::Approx(5));
  CHECK(p[0].z == doctest::Approx(0));
  with("SetPt", {2, 3, 4}, {"0,3,0"});   // Z only
  p = points();
  CHECK(p[1].z == doctest::Approx(0));
  CHECK(p[2].z == doctest::Approx(0));
  CHECK(p[1].y == doctest::Approx(10));
}
