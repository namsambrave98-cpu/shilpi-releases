// Faults found while comparing the surface tools with Rhino on 24 Dec 2026. Each test fails on the code before the fix.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/surfaces.hpp>

#include <TopExp_Explorer.hxx>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <doctest.h>

using namespace ak;

namespace {
constexpr double kPi = 3.14159265358979323846;

std::string ref(ObjectId id) { return "#" + std::to_string(id); }
ObjectId run1(Document& d, const std::string& line, const Plane& cp = Plane::worldXY()) {
  auto ids = CommandSession::runLine(d, line, cp);
  REQUIRE(!ids.empty());
  return ids.front();
}
int count(const TopoDS_Shape& s, TopAbs_ShapeEnum t) {
  int n = 0;
  for (TopExp_Explorer e(s, t); e.More(); e.Next()) ++n;
  return n;
}
TopoDS_Shape square(double a, double b) { return geom::polyline({{a, a, 0}, {b, a, 0}, {b, b, 0}, {a, b, 0}}, true).shape; }
// A flat square with a square hole.
TopoDS_Shape holed(double outer, double from, double to) { return geom::planarSurface({square(0, outer), square(from, to)}).shape; }
double away(const TopoDS_Shape& s, const Vec3& p) { return geom::distance(s, geom::point(p).shape); }
double frustum(double a, double b, double h) { return h / 3 * (a * a + b * b + a * b); }
}  // namespace

TEST_CASE("Rebuild gives exactly the number of control points asked for, and keeps the ends") {
  Document d;
  const auto c = run1(d, "InterpCrv 0,0 30,20 60,-10 100,0 enter");
  for (int n : {6, 9, 15}) {
    const TopoDS_Shape r = srf::rebuild(d.get(c)->shape, n, 3);
    CHECK(srf::controlPoints(r).points.size() == std::size_t(n));
    CHECK(away(r, {0, 0, 0}) < 1e-6);
    CHECK(away(r, {100, 0, 0}) < 1e-6);
  }
  CHECK(away(srf::rebuild(d.get(c)->shape, 15, 3), {30, 20, 0}) < 0.1);
  // A circle stays closed, and smooth where it closes.
  const TopoDS_Shape round = srf::rebuild(geom::circle(Plane::worldXY(), 50).shape, 10, 3);
  const auto net = srf::controlPoints(round);
  CHECK(net.points.size() == 10);
  CHECK(net.closedU);
  CHECK(geom::length(round) == doctest::Approx(2 * kPi * 50).epsilon(0.005));
  CHECK(away(round, {50, 0, 0}) < 0.2);
}

TEST_CASE("Rebuild and RebuildUV keep holes and the side a surface faces, with the counts asked for") {
  const TopoDS_Shape plate = holed(100, 30, 70);
  for (const TopoDS_Shape& s : {plate, srf::flip(plate)}) {
    const Vec3 was = srf::frameAt(s, {10, 10, 0}).normal;
    const TopoDS_Shape a = srf::rebuild(s, 7, 3), b = srf::rebuildUV(s, 6, 4, 3);
    CHECK(geom::area(a) == doctest::Approx(10000 - 1600).epsilon(1e-4));
    CHECK(geom::area(b) == doctest::Approx(10000 - 1600).epsilon(1e-4));
    CHECK(srf::frameAt(a, {10, 10, 0}).normal.dot(was) > 0.999);
    CHECK(srf::frameAt(b, {10, 10, 0}).normal.dot(was) > 0.999);
    CHECK(srf::controlPoints(a).uCount == 7);
    CHECK(srf::controlPoints(a).vCount == 7);
    CHECK(srf::controlPoints(b).uCount == 6);
    CHECK(srf::controlPoints(b).vCount == 4);
  }
  // An untrimmed one that is not flat.
  Document d;
  const auto w = run1(d, "SrfPtGrid 3 0,0,0 50,0,10 100,0,0 0,50,10 50,50,20 100,50,10 0,100,0 50,100,10 100,100,0 enter");
  CommandSession::runLine(d, "RebuildUV " + ref(w) + " enter 8 5 3");
  CHECK(srf::controlPoints(d.get(w)->shape).points.size() == 40);
  CHECK(away(d.get(w)->shape, {50, 50, 20}) < 0.01);
}

TEST_CASE("FitSrf keeps holes and leaves polysurfaces whole") {
  const TopoDS_Shape plate = holed(100, 30, 70);
  const TopoDS_Shape s = srf::fitSrf(plate, 3, 0.01);
  CHECK(geom::area(s) == doctest::Approx(10000 - 1600).epsilon(1e-4));
  CHECK(srf::controlPoints(s).points.size() == 16);
  Document d;
  const auto box = run1(d, "Box 0,0,0 10,10 10");
  CHECK_THROWS_AS(srf::fitSrf(d.get(box)->shape, 3, 0.01), GeometryError);
  try {
    CommandSession::runLine(d, "FitSrf " + ref(box) + " enter 3 0.01");
  } catch (const std::exception&) {  // refusing it is right; losing five faces is not
  }
  CHECK(count(d.get(box)->shape, TopAbs_FACE) == 6);
}

TEST_CASE("ExtrudeCrv goes square to the curve's own plane, in the preview too") {
  Document d;
  const auto c = run1(d, "Circle 0,0,0 10", Plane::worldXZ());  // upright, as drawn in Front
  const auto s = run1(d, "ExtrudeCrv " + ref(c) + " enter 20 Yes");  // with Top active
  CHECK(geom::volume(d.get(s)->shape) == doctest::Approx(kPi * 100 * 20).epsilon(1e-6));
  const BBox b = geom::boundingBox(d.get(s)->shape, true);
  CHECK(b.size().y == doctest::Approx(20).epsilon(1e-4));
  CHECK(b.size().z == doctest::Approx(20).epsilon(1e-4));
  CommandSession session(d, [](const std::string&) {});
  session.start("ExtrudeCrv " + ref(c) + " enter Solid=Yes");
  const auto shown = session.preview(Vec3{3, -6, 2});
  REQUIRE(shown);
  REQUIRE(shown->shapes.size() == 1);
  CHECK(geom::volume(shown->shapes[0]) == doctest::Approx(kPi * 100 * 6).epsilon(1e-6));
  // Leaning: positive still goes up. A line has no plane and goes along the construction plane normal.
  const TopoDS_Shape leaning = geom::polyline({{0, 0, 0}, {10, 0, 0}, {10, 10, 10}, {0, 10, 10}}, true).shape;
  const Vec3 n = srf::extrudeDirection(leaning, {0, 0, 1});
  CHECK(n.z == doctest::Approx(std::sqrt(0.5)));
  CHECK(n.y == doctest::Approx(-std::sqrt(0.5)));
  CHECK(srf::extrudeDirection(geom::line({0, 0, 0}, {5, 3, 1}).shape, {0, 0, 1}) == Vec3{0, 0, 1});
}

TEST_CASE("Tapered extrusions follow the curve's plane, and narrow in both directions") {
  const double tip = 100 - 2 * 50 * std::tan(10 * kPi / 180), want = frustum(100, tip, 50);
  const TopoDS_Shape up = srf::extrudeCrvTapered(square(0, 100), {0, 0, 1}, 50, 10);
  const TopoDS_Shape down = srf::extrudeCrvTapered(square(0, 100), {0, 0, 1}, -50, 10);
  CHECK(geom::volume(up) == doctest::Approx(want).epsilon(1e-6));
  CHECK(geom::volume(down) == doctest::Approx(want).epsilon(1e-6));
  CHECK(geom::boundingBox(down, true).min.z == doctest::Approx(-50).epsilon(1e-4));
  const TopoDS_Shape upright = geom::polyline({{0, 0, 0}, {100, 0, 0}, {100, 0, 100}, {0, 0, 100}}, true).shape;
  CHECK(geom::volume(srf::extrudeCrvTapered(upright, {0, 0, 1}, 50, 10)) == doctest::Approx(want).epsilon(1e-6));
}

TEST_CASE("ExtrudeSrfTapered keeps holes and refuses what it cannot do whole") {
  const double lean = 2 * 20 * std::tan(5 * kPi / 180);
  const TopoDS_Shape s = srf::extrudeSrfTapered(holed(100, 30, 70), {0, 0, 1}, 20, 5);
  CHECK(count(s, TopAbs_SOLID) == 1);
  CHECK(geom::volume(s) == doctest::Approx(frustum(100, 100 - lean, 20) - frustum(40, 40 + lean, 20)).epsilon(1e-5));
  Document d;
  const auto box = run1(d, "Box 0,0,0 10,10 10");
  CHECK_THROWS_AS(srf::extrudeSrfTapered(d.get(box)->shape, {0, 0, 1}, 20, 5), GeometryError);
}

TEST_CASE("ExtrudeSrfToPoint keeps holes and takes every face") {
  const TopoDS_Shape s = srf::extrudeSrfToPoint(holed(10, 3, 7), {5, 5, 30});
  CHECK(count(s, TopAbs_SOLID) == 1);
  CHECK(geom::volume(s) == doctest::Approx((100 - 16) * 30 / 3.0).epsilon(1e-5));
  // A box without its lid, drawn to a point above the opening.
  Document d;
  const auto box = run1(d, "Box 0,0,0 10,10 10");
  std::vector<TopoDS_Shape> lid;
  for (TopExp_Explorer f(d.get(box)->shape, TopAbs_FACE); f.More(); f.Next())
    if (geom::centroid(f.Current()).z > 9.99) lid.push_back(f.Current());
  REQUIRE(lid.size() == 1);
  const TopoDS_Shape house = srf::extrudeSrfToPoint(srf::extractFaces(d.get(box)->shape, lid).first, {5, 5, 25});
  CHECK(geom::volume(house) == doctest::Approx(1000 + 100 * 15 / 3.0).epsilon(1e-5));
}

TEST_CASE("ExtrudeCrvToPoint refuses a solid with no volume") {
  const TopoDS_Shape c = geom::circle(Plane::worldXY(), 10).shape;
  CHECK_THROWS_AS(srf::extrudeCrvToPoint(c, {2, 1, 0}, true), GeometryError);
  CHECK_THROWS_AS(srf::extrudeCrvToPoint(c, {40, 0, 0}, true), GeometryError);
  CHECK(geom::volume(srf::extrudeCrvToPoint(c, {40, 0, 30}, true)) == doctest::Approx(kPi * 100 * 10).epsilon(0.001));
}

TEST_CASE("RailRevolve keeps corners of the profile") {
  const TopoDS_Shape profile = geom::polyline({{50, 0, 0}, {50, 0, 20}, {30, 0, 20}}, false).shape;
  const TopoDS_Shape s = srf::railRevolve(profile, geom::circle(Plane::worldXY(), 50).shape, {0, 0, 0}, {0, 0, 1});
  CHECK(count(s, TopAbs_FACE) == 2);
  for (double t : {0.0, 0.7, 2.0, 4.5}) CHECK(away(s, {50 * std::cos(t), 50 * std::sin(t), 20}) < 1e-5);
  CHECK(geom::area(s) == doctest::Approx(2 * kPi * 50 * 20 + kPi * (2500 - 900)).epsilon(1e-5));
}

TEST_CASE("RailRevolve follows the height of the rail") {
  Document d;
  const auto rail = run1(d, "InterpCrv 50,0,0 0,60,20 -50,0,40 enter");
  const auto profile = run1(d, "Line 50,0,0 50,0,10");
  const auto s = run1(d, "RailRevolve " + ref(profile) + " " + ref(rail) + " 0,0,0 0,0,1");
  for (const Vec3& p : {Vec3{50, 0, 0}, Vec3{0, 60, 20}, Vec3{-50, 0, 40}, Vec3{50, 0, 10}, Vec3{0, 60, 30}, Vec3{-50, 0, 50}})
    CHECK(away(d.get(s)->shape, p) < 1e-4);
}

TEST_CASE("ArraySrf puts no two copies on the seam of a closed surface") {
  Document d;
  const auto pipe = run1(d, "ExtrudeCrv " + ref(run1(d, "Circle 0,0,0 50")) + " enter 100 No");
  auto nearest = [](const std::vector<srf::SurfaceFrame>& at) {
    double r = 1e300;
    for (std::size_t i = 0; i < at.size(); ++i)
      for (std::size_t j = 0; j < i; ++j) r = std::min(r, (at[i].origin - at[j].origin).length());
    return r;
  };
  const auto round = srf::frameGrid(d.get(pipe)->shape, 4, 4);
  CHECK(round.size() == 16);
  CHECK(nearest(round) > 30);  // rows 33.3 apart, quarters 70.7
  // A sphere: one copy at each pole and a ring of four between them.
  const auto ball = run1(d, "Sphere 300,0,0 50");
  const auto over = srf::frameGrid(d.get(ball)->shape, 4, 3);
  CHECK(over.size() == 6);
  CHECK(nearest(over) > 60);
}
