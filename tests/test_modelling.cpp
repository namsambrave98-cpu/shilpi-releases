// The modelling set: curves, transforms and solids added after the surface set.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/modelling.hpp>

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <cmath>
#include <doctest.h>

using namespace ak;

namespace {
const double kPi = 3.14159265358979323846;
TopoDS_Shape shapeOf(Document& d, ObjectId id) { return d.get(id)->shape; }
std::vector<ObjectId> run(Document& d, const std::string& line) { return CommandSession::runLine(d, line); }
}  // namespace

TEST_CASE("Helix: length and end height") {
  Document d;
  auto ids = run(d, "Helix 0,0,0 0,0,100 10 5 Right");
  REQUIRE(ids.size() == 1);
  double expect = 5 * std::sqrt(std::pow(2 * kPi * 10, 2) + 20 * 20);
  CHECK(geom::length(shapeOf(d, ids[0])) == doctest::Approx(expect).epsilon(1e-4));
  BBox b = geom::boundingBox(shapeOf(d, ids[0]), true);
  CHECK(b.max.z == doctest::Approx(100).epsilon(1e-6));
  CHECK(b.max.x == doctest::Approx(10).epsilon(1e-3));
}

TEST_CASE("Spiral: flat spiral stays in the plane and grows") {
  Document d;
  auto ids = run(d, "Spiral 0,0,0 0,0,0 5 20 3");
  REQUIRE(ids.size() == 1);
  BBox b = geom::boundingBox(shapeOf(d, ids[0]), true);
  CHECK(std::abs(b.max.z) < 1e-6);
  CHECK(b.max.x == doctest::Approx(20).epsilon(2e-3));
}

TEST_CASE("Catenary: ends and lowest point") {
  Document d;
  auto ids = run(d, "Catenary 0,0,0 100,0,0 20");
  REQUIRE(ids.size() == 1);
  BBox b = geom::boundingBox(shapeOf(d, ids[0]), true);
  CHECK(b.min.z == doctest::Approx(-20).epsilon(1e-3));
  CHECK(b.min.x == doctest::Approx(0).epsilon(1e-6));
  CHECK(b.max.x == doctest::Approx(100).epsilon(1e-6));
}

TEST_CASE("Parabola, Hyperbola and Conic pass through their points") {
  Document d;
  auto p = run(d, "Parabola 0,0,0 5,0,0 20,20,0");
  REQUIRE(p.size() == 1);
  // y^2 = 4 f x with f = 5 -> at y = 20, x = 20
  CHECK(geom::distance(shapeOf(d, p[0]), geom::point({20, 20, 0}).shape) < 1e-6);
  auto h = run(d, "Hyperbola Vertex 0,0,0 10,0,0 20,15,0");
  REQUIRE(h.size() == 1);
  CHECK(geom::distance(shapeOf(d, h[0]), geom::point({20, 15, 0}).shape) < 1e-6);
  CHECK(geom::distance(shapeOf(d, h[0]), geom::point({10, 0, 0}).shape) < 1e-6);
  auto c = run(d, "Conic 0,0,0 20,0,0 10,10,0 0.5");
  REQUIRE(c.size() == 1);
  CHECK(geom::distance(shapeOf(d, c[0]), geom::point({10, 5, 0}).shape) < 1e-6);  // shoulder of a parabola
}

TEST_CASE("ArcBlend and BlendCrv join curve ends smoothly") {
  Document d;
  run(d, "Line 0,0,0 10,0,0");
  run(d, "Line 20,10,0 20,20,0");
  auto a = run(d, "ArcBlend #1 #2");
  REQUIRE(a.size() == 1);
  CHECK(geom::distance(shapeOf(d, a[0]), geom::point({10, 0, 0}).shape) < 1e-7);
  CHECK(geom::distance(shapeOf(d, a[0]), geom::point({20, 10, 0}).shape) < 1e-7);
  Vec3 s, e, ts, te;
  mdl::curveEnds(shapeOf(d, a[0]), s, e, ts, te);
  CHECK(std::abs(std::abs(ts.x) - 1) < 1e-6);  // leaves along the first line
  CHECK(std::abs(std::abs(te.y) - 1) < 1e-6);  // arrives along the second
  auto b = run(d, "BlendCrv #1 #2 Curvature 1");
  REQUIRE(b.size() == 1);
  mdl::curveEnds(shapeOf(d, b[0]), s, e, ts, te);
  CHECK(std::abs(ts.x - 1) < 1e-6);
  CHECK(std::abs(te.y - 1) < 1e-6);
}

TEST_CASE("CloseCrv, Divide, FitCrv, Dir and MatchCrvDir") {
  Document d;
  auto pl = run(d, "Polyline 0,0 10,0 10,10 enter No");
  run(d, "CloseCrv #" + std::to_string(pl[0]) + " enter Line");
  CHECK(geom::length(shapeOf(d, pl[0])) == doctest::Approx(20 + std::sqrt(200.0)));
  run(d, "Line 0,20,0 100,20,0");
  auto pts = run(d, "Divide #2 enter Number 4");
  CHECK(pts.size() == 5);
  auto c = run(d, "InterpCrv 0,40 10,45 20,40 30,45 enter No");
  run(d, "FitCrv #" + std::to_string(c[0]) + " enter 3 0.001 Yes");
  CHECK(d.get(c[0])->kind() == GeomKind::Curve);
  Vec3 s, e, ts, te;
  run(d, "Dir #2 enter Yes");
  mdl::curveEnds(shapeOf(d, 2), s, e, ts, te);
  CHECK(s.x == doctest::Approx(100));
  auto ref = run(d, "Line 0,60,0 100,60,0");
  run(d, "MatchCrvDir #" + std::to_string(ref[0]) + " #2 enter");
  mdl::curveEnds(shapeOf(d, 2), s, e, ts, te);
  CHECK(s.x == doctest::Approx(0));
}

TEST_CASE("OffsetCrvOnSrf keeps the distance across a cylinder") {
  Document d;
  auto cyl = run(d, "Cylinder 0,0,0 10 50");
  // A circle at height 20 on the cylinder, offset 5 along the surface: height 25.
  auto circ = run(d, "Circle 0,0,20 10");
  auto out = run(d, "OffsetCrvOnSrf #" + std::to_string(circ[0]) + " #" + std::to_string(cyl[0]) + " 5");
  REQUIRE(out.size() == 1);
  BBox b = geom::boundingBox(shapeOf(d, out[0]), true);
  CHECK(std::abs(std::abs(b.center().z - 20) - 5) < 1e-2);
}

TEST_CASE("OffsetCrvOnSrf keeps sharp corners") {
  Document d;
  auto plane = run(d, "Plane 0,0,0 100,100,0");
  auto rect = run(d, "Rectangle 20,20,0 60,50,0");
  for (double dist : {5.0, -5.0}) {
    auto out = run(d, "OffsetCrvOnSrf #" + std::to_string(rect[0]) + " #" + std::to_string(plane[0]) + " " + std::to_string(dist));
    REQUIRE(out.size() == 1);
    const TopoDS_Shape& s = shapeOf(d, out[0]);
    BBox b = geom::boundingBox(s, true);
    const bool grown = b.size().x > 40;
    CHECK(b.size().x == doctest::Approx(grown ? 50 : 30).epsilon(1e-3));
    CHECK(b.size().y == doctest::Approx(grown ? 40 : 20).epsilon(1e-3));
    CHECK(geom::length(s) == doctest::Approx(grown ? 180 : 100).epsilon(1e-3));
  }
}

TEST_CASE("Transforms: Rotate3D, Orient, Orient3Pt, Scale2D, ScaleNU, Align, ArrayCrv") {
  Document d;
  auto box = run(d, "Box 0,0 10,10 10");
  run(d, "Rotate3D #1 enter 0,0,0 10,0,0 90");
  BBox b = geom::boundingBox(shapeOf(d, box[0]), true);
  CHECK(b.min.z == doctest::Approx(0).epsilon(1e-6));
  CHECK(b.min.y == doctest::Approx(-10).epsilon(1e-6));
  run(d, "Orient #1 enter Scale=3D 0,0,0 10,0,0 100,0,0 100,20,0");
  CHECK(geom::volume(shapeOf(d, box[0])) == doctest::Approx(8000).epsilon(1e-6));  // scaled by 2
  auto b2 = run(d, "Box 0,0 10,10 10");
  run(d, "ScaleNU #" + std::to_string(b2[0]) + " enter 0,0,0 2 3 4");
  CHECK(geom::volume(shapeOf(d, b2[0])) == doctest::Approx(24000).epsilon(1e-6));
  auto b3 = run(d, "Box 0,0 10,10 10");
  run(d, "Scale2D #" + std::to_string(b3[0]) + " enter 0,0,0 3");
  CHECK(geom::volume(shapeOf(d, b3[0])) == doctest::Approx(9000).epsilon(1e-6));
  auto p1 = run(d, "Box 0,0 5,5 5");
  auto p2 = run(d, "Box 20,7 30,9 5");
  run(d, "Align #" + std::to_string(p1[0]) + " #" + std::to_string(p2[0]) + " enter Left");
  CHECK(geom::boundingBox(shapeOf(d, p2[0]), true).min.x == doctest::Approx(0).epsilon(1e-6));
  auto path = run(d, "Line 0,100,0 100,100,0");
  auto s = run(d, "Sphere 0,100,0 2");
  auto arr = run(d, "ArrayCrv #" + std::to_string(s[0]) + " enter #" + std::to_string(path[0]) + " Orientation=Freeform 5");
  CHECK(arr.size() == 4);
  auto o3 = run(d, "Box 0,0 1,1 1");
  run(d, "Orient3Pt #" + std::to_string(o3[0]) + " enter 0,0,0 1,0,0 0,1,0 50,50,0 50,51,0 49,50,0");
  CHECK(geom::boundingBox(shapeOf(d, o3[0]), true).max.x == doctest::Approx(50).epsilon(1e-6));
}

TEST_CASE("Ellipsoid, Pyramid, Boolean2Objects, BooleanSplit") {
  Document d;
  auto e = run(d, "Ellipsoid 0,0,0 20 10 5");
  REQUIRE(e.size() == 1);
  CHECK(geom::volume(shapeOf(d, e[0])) == doctest::Approx(4.0 / 3 * kPi * 1000).epsilon(1e-3));
  auto p = run(d, "Pyramid 0,0,0 10 4 15");
  REQUIRE(p.size() == 1);
  CHECK(geom::volume(shapeOf(d, p[0])) == doctest::Approx(200.0 * 15 / 3).epsilon(1e-6));
  Document d2;
  run(d2, "Box 0,0 10,10 10");
  run(d2, "Box 5,5 15,15 10");
  auto r = run(d2, "Boolean2Objects #1 #2 FirstMinusSecond");
  REQUIRE(r.size() == 1);
  CHECK(geom::volume(shapeOf(d2, r[0])) == doctest::Approx(750));
  Document d3;
  run(d3, "Box 0,0 10,10 10");
  run(d3, "Sphere 10,10,10 5");
  auto sp = run(d3, "BooleanSplit #1 enter #2 enter No");
  CHECK(sp.size() == 2);
  double sum = 0;
  for (auto id : sp) sum += geom::volume(shapeOf(d3, id));
  CHECK(sum == doctest::Approx(1000).epsilon(1e-6));
}

TEST_CASE("CreateSolid from crossing planes, CurveBoolean regions") {
  Document d;
  // Six planes larger than the box they enclose.
  run(d, "Plane -5,-5,0 15,15,0");
  run(d, "Plane -5,-5,10 15,15,10");
  CHECK_THROWS(run(d, "CreateSolid all enter Yes"));  // two planes enclose nothing
  CHECK(d.objectCount() == 2);
  Document d2;
  run(d2, "Box 0,0 10,10 10");
  run(d2, "Explode #1");
  auto s = run(d2, "CreateSolid all enter Yes");
  REQUIRE(s.size() == 1);
  CHECK(geom::volume(shapeOf(d2, s[0])) == doctest::Approx(1000).epsilon(1e-6));
  Document d3;
  run(d3, "Circle 0,0 10");
  run(d3, "Circle 10,0 10");
  auto lens = run(d3, "CurveBoolean all enter CombineRegions=No 5,0 enter");
  REQUIRE(lens.size() == 1);
  auto both = run(d3, "CurveBoolean all enter -5,0 5,0 enter");
  REQUIRE(both.size() == 1);
  CHECK(geom::length(shapeOf(d3, both[0])) > geom::length(shapeOf(d3, lens[0])));
}

TEST_CASE("MoveFace and BlendEdge on a box") {
  Document d;
  auto b = run(d, "Box 0,0 10,10 10");
  // The top face: find it by its centre.
  int top = 0, k = 0;
  for (TopExp_Explorer e(shapeOf(d, b[0]), TopAbs_FACE); e.More(); e.Next()) {
    ++k;
    if (std::abs(geom::centroid(e.Current()).z - 10) < 1e-6) top = k;
  }
  REQUIRE(top > 0);
  run(d, "MoveFace #" + std::to_string(b[0]) + ".f" + std::to_string(top) + " 5");
  CHECK(geom::volume(shapeOf(d, b[0])) == doctest::Approx(1500).epsilon(1e-6));
  Document d2;
  auto b2 = run(d2, "Box 0,0 10,10 10");
  int edge = 0;
  k = 0;
  for (TopExp_Explorer e(shapeOf(d2, b2[0]), TopAbs_EDGE); e.More(); e.Next()) {
    ++k;
    Vec3 c = geom::centroid(e.Current());
    if (std::abs(c.x - 10) < 1e-6 && std::abs(c.z - 10) < 1e-6) {
      edge = k;
      break;
    }
  }
  REQUIRE(edge > 0);
  auto out = run(d2, "BlendEdge #" + std::to_string(b2[0]) + ".e" + std::to_string(edge) + " enter 2");
  TopoDS_Shape s = shapeOf(d2, b2[0]);
  CHECK(BRepCheck_Analyzer(s).IsValid());
  double v = geom::volume(s);
  // A round fillet removes (4 - pi) r^2 L = 34.3; a curvature blend removes a bit less material shape-wise.
  CHECK(v < 1000);
  CHECK(v > 1000 - 4 * 10);
  int smooth = 0, total = 0;
  Document d3;
  auto b3 = run(d3, "Box 0,0 10,10 10");
  TopoDS_Shape bs = shapeOf(d3, b3[0]);
  TopoDS_Shape theEdge;
  k = 0;
  for (TopExp_Explorer e(bs, TopAbs_EDGE); e.More(); e.Next())
    if (++k == edge) theEdge = e.Current();
  mdl::blendEdge(bs, {theEdge}, 2, &smooth, &total);
  CHECK(total == 1);
  CHECK(smooth == 1);
}

TEST_CASE("Angle reports, Points and Lines place objects") {
  Document d;
  std::string msg;
  CommandSession::runLine(d, "Angle 0,0 10,0 0,0 10,10", Plane::worldXY(), [&](auto& m) { msg = m; });
  CHECK(msg.find("Angle = 45 degrees") != std::string::npos);
  CHECK(d.objectCount() == 0);
  auto pts = run(d, "Points 0,0 5,5 10,0 enter");
  CHECK(pts.size() == 3);
  auto ls = run(d, "Lines 0,0 5,5 10,0 enter");
  CHECK(ls.size() == 2);
}

TEST_CASE("Solids from two points at two heights, level diagonals and tilted bases") {
  Document d;
  auto ball = CommandSession::runLine(d, "Sphere 2Point 0,0,0 0,0,10")[0];
  CHECK(geom::boundingBox(d.get(ball)->shape).max.z == doctest::Approx(10).epsilon(1e-3));
  CHECK(geom::boundingBox(d.get(ball)->shape).max.x == doctest::Approx(5).epsilon(1e-3));
  auto ring = CommandSession::runLine(d, "Circle 2Point 0,0,0 6,0,8")[0];
  CHECK(geom::boundingBox(d.get(ring)->shape).max.z == doctest::Approx(8).epsilon(1e-3));
  auto box = CommandSession::runLine(d, "Box Diagonal 0,0,0 10,10,0 4")[0];
  CHECK(geom::volume(d.get(box)->shape) == doctest::Approx(400));
  // The second corner higher up does not lift the base: the height is counted from the first.
  auto step = CommandSession::runLine(d, "Box 0,0,0 10,10,3 0,0,5")[0];
  CHECK(geom::volume(d.get(step)->shape) == doctest::Approx(500));
  auto same = CommandSession::runLine(d, "TruncatedCone 0,0,0 5 10 5")[0];
  CHECK(geom::volume(d.get(same)->shape) == doctest::Approx(3.14159265 * 250).epsilon(1e-3));
}

TEST_CASE("A wrong size is asked for again, with the picks kept") {
  Document d;
  CommandSession s(d, [](const std::string&) {});
  s.start("Tube");
  s.feedText("0,0,0");
  s.feedText("10");
  s.feedText("10");  // no wall at all: the same size as the outer one
  CHECK(s.status() == CommandSession::Status::Collecting);
  s.feedText("8");
  s.feedText("5");
  CHECK(s.status() == CommandSession::Status::Done);
  CHECK(d.objectIds().size() == 1);
}
