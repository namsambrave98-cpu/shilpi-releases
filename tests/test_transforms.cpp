// The Transform group: options, prompts that depend on the answers, previews and results.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/history.hpp>
#include <akriti/surfaces.hpp>

#include <doctest.h>

#include <TopExp_Explorer.hxx>

#include <cmath>

using namespace ak;

namespace {
using St = CommandSession::Status;
std::string ref(ObjectId id) { return "#" + std::to_string(id); }
std::vector<ObjectId> run(Document& d, const std::string& line, const Plane& cp = Plane::worldXY()) {
  d.clearSelection();
  return CommandSession::runLine(d, line, cp);
}
ObjectId run1(Document& d, const std::string& line) {
  auto v = run(d, line);
  REQUIRE(!v.empty());
  return v.back();
}
BBox box(const Document& d, ObjectId id) { return geom::boundingBox(d.get(id)->shape, true); }
void near(const Vec3& a, const Vec3& b, double tol = 1e-4) {
  CHECK_MESSAGE((a - b).length() < tol, a.x << "," << a.y << "," << a.z << " should be " << b.x << "," << b.y << "," << b.z);
}
}  // namespace

TEST_CASE("Options at a prompt: name=value, a bare name flips or asks, unique starts, and no carry-over in scripts") {
  Document d;
  auto b = run1(d, "Box 0,0 10,10 10");
  CommandSession s(d);
  s.start("Scale " + ref(b) + " enter");
  REQUIRE(s.status() == St::Collecting);
  auto o = s.options();
  REQUIRE(o.size() == 2);
  CHECK(o[0].name == "Copy");
  CHECK(o[0].value == "No");
  s.feedText("Copy");
  CHECK(s.options()[0].value == "Yes");
  s.feedText("_Copy=_No");
  CHECK(s.options()[0].value == "No");
  s.feedText("c");
  CHECK(s.options()[0].value == "Yes");
  CHECK(s.pressOption("Rigid"));
  CHECK(s.options()[1].value == "Yes");
  s.feedText("rigid=no");
  s.feedText("0,0,0");
  s.feedText("2");
  REQUIRE(s.status() == St::Done);
  REQUIRE(s.lastCreated().size() == 1);
  CHECK(s.lastCreated()[0] != b);
  near(box(d, s.lastCreated()[0]).max, {20, 20, 20});
  near(box(d, b).max, {10, 10, 10});
  // A scripted line starts from the defaults.
  run(d, "Scale " + ref(b) + " enter 0,0,0 3");
  CHECK(d.objectCount() == 2);
  near(box(d, b).max, {30, 30, 30});
  // Number options ask for their value when only named.
  s.start("ArrayLinear " + ref(b) + " enter 3 0,0,0 50,0,0");
  REQUIRE(s.status() == St::Collecting);
  s.feedText("Number");
  CHECK(s.prompt().find("Number") != std::string::npos);
  s.feedText("5");
  CHECK(s.options()[0].value == "5");
  s.enter();
  REQUIRE(s.status() == St::Done);
  CHECK(s.lastCreated().size() == 4);
}

TEST_CASE("Typed distance and angle hold the next point") {
  Document d;
  auto p = run1(d, "Point 0,0,0");
  CommandSession s(d);
  s.start("Move " + ref(p) + " enter 0,0,0");
  s.feedText("50");
  REQUIRE(s.status() == St::Collecting);
  near(s.heldPoint({3, 4, 0}), {30, 40, 0});
  s.feedPoint({0, 7, 0});
  REQUIRE(s.status() == St::Done);
  near(box(d, p).center(), {0, 50, 0});
  s.start("Move " + ref(p) + " enter 0,50,0");
  s.feedText("<45");
  s.feedText("10");
  s.feedPoint({9, 60, 0});
  near(box(d, p).center(), {10 / std::sqrt(2), 50 + 10 / std::sqrt(2), 0});
}

TEST_CASE("Move: Enter takes the centre, Vertical and Normal hold the direction") {
  Document d;
  auto b = run1(d, "Box 0,0 10,10 10");
  run(d, "Move " + ref(b) + " enter enter 100,0,0");
  near(box(d, b).center(), {100, 0, 0});
  CommandSession s(d);
  s.start("Move " + ref(b) + " enter Vertical=Yes 0,0,0");
  s.feedPoint({40, 30, 25});
  near(box(d, b).center(), {100, 0, 25});
  auto cyl = run1(d, "Cylinder 0,0,0 50 100");
  auto p = run1(d, "Point 50,0,20");
  s.start("Move " + ref(p) + " enter Normal " + ref(cyl) + " 60,0,20");
  s.feedText("15");
  s.feedPoint({200, 80, 0});
  REQUIRE(s.status() == St::Done);
  near(box(d, p).center(), {65, 0, 20}, 1e-3);
}

TEST_CASE("Copy: several places in one go, in place, last distance and direction, groups stay apart") {
  Document d;
  auto a = run1(d, "Box 0,0 10,10 10"), b = run1(d, "Box 20,0 30,10 10");
  run(d, "Group " + ref(a) + " " + ref(b) + " enter");
  auto out = run(d, "Copy " + ref(a) + " " + ref(b) + " enter 0,0,0 0,100,0 0,200,0 enter");
  REQUIRE(out.size() == 4);
  near(box(d, out[2]).min, {0, 200, 0});
  auto g0 = d.get(a)->groups.back(), g1 = d.get(out[0])->groups.back(), g2 = d.get(out[2])->groups.back();
  CHECK(g0 != g1);
  CHECK(g1 != g2);
  CHECK(d.get(out[1])->groups.back() == g1);
  CHECK(run(d, "Copy " + ref(a) + " enter InPlace").size() == 1);
  CommandSession s(d);
  s.start("Copy " + ref(a) + " enter 0,0,0 FromLastPoint=Yes 30,40,0 UseLastDistance=Yes");
  s.feedPoint({30, 1000, 0});
  s.feedText("UseLastDistance=No");
  s.feedText("UseLastDirection=Yes");
  s.feedPoint({500, 190, 0});
  s.enter();
  REQUIRE(s.status() == St::Done);
  REQUIRE(s.lastCreated().size() == 3);
  near(box(d, s.lastCreated()[1]).min, {30, 90, 0});
  near(box(d, s.lastCreated()[2]).min, {30, 190, 0});
  // Undo takes back the last place.
  s.start("Copy " + ref(a) + " enter 0,0,0 1,0,0 2,0,0");
  CHECK(s.pressOption("Undo"));
  s.enter();
  CHECK(s.lastCreated().size() == 1);
}

TEST_CASE("Rotate and Rotate3D: by number, by two points, with a copy, about a surface normal") {
  Document d;
  auto l = run1(d, "Line 0,0,0 10,0,0");
  run(d, "Rotate " + ref(l) + " enter 0,0,0 90");
  near(box(d, l).max, {0, 10, 0});
  run(d, "Rotate " + ref(l) + " enter 0,0,0 0,5,0 5,0,0");
  near(box(d, l).max, {10, 0, 0});
  CHECK(run(d, "Rotate " + ref(l) + " enter Copy=Yes 0,0,0 180").front() != l);
  run(d, "Rotate3D " + ref(l) + " enter 0,0,0 0,1,0 90");
  near(box(d, l).min, {0, 0, -10});
  auto cyl = run1(d, "Cylinder 0,0,0 50 100");
  auto p = run1(d, "Point 50,10,0");
  run(d, "Rotate3D " + ref(p) + " enter SurfaceNormal " + ref(cyl) + " 50,0,0 90");
  auto c = box(d, p).center();
  CHECK(c.x == doctest::Approx(50));
  CHECK(std::abs(c.z) == doctest::Approx(10));
}

TEST_CASE("Scale 1D, 2D, 3D: factor, reference points, a typed length, any direction, Rigid and flattening") {
  Document d;
  auto fresh = [&] { return run1(d, "Box 0,0 10,10 10"); };
  auto b = fresh();
  run(d, "Scale " + ref(b) + " enter 0,0,0 10,0,0 25,0,0");
  near(box(d, b).max, {25, 25, 25});
  b = fresh();
  run(d, "Scale " + ref(b) + " enter 0,0,0 10,0,0 40");  // make this length 40
  near(box(d, b).max, {40, 40, 40});
  b = fresh();
  run(d, "Scale2D " + ref(b) + " enter 0,0,0 10,0,0 30,0,0");
  near(box(d, b).max, {30, 30, 10});
  b = fresh();
  run(d, "Scale1D " + ref(b) + " enter 0,0,0 3 0,1,0");
  near(box(d, b).max, {10, 30, 10});
  b = fresh();
  run(d, "Scale1D " + ref(b) + " enter 0,0,0 0,0,10 0,0,45");
  near(box(d, b).max, {10, 10, 45});
  b = fresh();
  run(d, "Scale1D " + ref(b) + " enter 0,0,0 2");  // Enter: the plane's x
  near(box(d, b).max, {20, 10, 10});
  // Along a slanted direction the length that way doubles and the volume with it.
  b = fresh();
  run(d, "Scale1D " + ref(b) + " enter 0,0,0 1,1,0 2,2,0");
  CHECK(geom::volume(d.get(b)->shape) == doctest::Approx(2000));
  near(box(d, b).max, {20, 20, 10});
  // Rigid keeps each object's size and spreads their centres.
  b = fresh();
  run(d, "Scale " + ref(b) + " enter Rigid=Yes 0,0,0 3");
  near(box(d, b).min, {10, 10, 10});
  near(box(d, b).size(), {10, 10, 10});
  // A factor of 0 flattens curves.
  auto c = run1(d, "Line 0,0,0 10,20,30");
  run(d, "Scale1D " + ref(c) + " enter 0,0,0 0 0,0,1");
  near(box(d, c).max, {10, 20, 0});
  b = fresh();
  CHECK_THROWS(run(d, "Scale1D " + ref(b) + " enter 0,0,0 0 0,0,1"));
}

TEST_CASE("ScaleNU, ScaleByPlane, ScalePositions") {
  Document d;
  auto b = run1(d, "Box 0,0 10,10 10");
  run(d, "ScaleNU " + ref(b) + " enter 0,0,0 2 enter 0,0,10 0,0,40");
  near(box(d, b).max, {20, 10, 40});
  Plane tilted{{0, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  b = run1(d, "Box 0,0 10,10 10");
  run(d, "ScaleNU " + ref(b) + " enter WorldCoordinates=Yes 0,0,0 3 1 1", tilted);
  near(box(d, b).max, {30, 10, 10});
  b = run1(d, "Box 0,0 10,10 10");
  run(d, "ScaleByPlane " + ref(b) + " enter Plane=WorldFront 0,0,0 10,0,10 20,0,50");
  near(box(d, b).max, {20, 10, 50});
  auto a = run1(d, "Box 100,0 110,10 10");
  run(d, "ScalePositions " + ref(a) + " enter Mode=1D 0,0,0 2 1,0,0");
  near(box(d, a).min, {205, 0, 0});
  near(box(d, a).size(), {10, 10, 10});
}

TEST_CASE("Mirror: line, axes, three points, a flat object, with and without a copy") {
  Document d;
  auto p = run1(d, "Box 10,5 20,15 10");
  auto m = run1(d, "Mirror " + ref(p) + " enter 0,0,0 0,10,0");
  near(box(d, m).min, {-20, 5, 0});
  m = run1(d, "Mirror " + ref(p) + " enter XAxis");
  near(box(d, m).min, {10, -15, 0});
  m = run1(d, "Mirror " + ref(p) + " enter YAxis");
  near(box(d, m).min, {-20, 5, 0});
  m = run1(d, "Mirror " + ref(p) + " enter ZAxis");
  near(box(d, m).min, {10, 5, -10});
  m = run1(d, "Mirror " + ref(p) + " enter 3Point 0,0,50 10,0,50 0,10,50");
  near(box(d, m).min, {10, 5, 90});
  auto wall = run1(d, "Box 100,0 110,10 10");
  int face = 0;
  for (int f = 1; f <= 6; ++f) {
    auto c = geom::boundingBox(shapeOfRef(d, faceRef(wall, f)));
    if (std::abs(c.min.x - 100) < 1e-3 && std::abs(c.max.x - 100) < 1e-3) face = f;
  }
  REQUIRE(face > 0);
  m = run1(d, "Mirror " + ref(p) + " enter Object " + ref(wall) + ".f" + std::to_string(face));
  near(box(d, m).min, {180, 5, 0});
  auto n = d.objectCount();
  run(d, "Mirror " + ref(p) + " enter Copy=No YAxis");
  CHECK(d.objectCount() == n);
  near(box(d, p).min, {-20, 5, 0});
  CHECK(geom::volume(d.get(p)->shape) == doctest::Approx(1000));
}

TEST_CASE("Shear tips the reference line over") {
  Document d;
  auto l = run1(d, "Line 0,0,0 0,10,0");
  run(d, "Shear " + ref(l) + " enter 0,0,0 0,10,0 -45");  // clockwise
  near(box(d, l).max, {10, 10, 0});
  l = run1(d, "Line 0,0,0 0,10,0");
  run(d, "Shear " + ref(l) + " enter 0,0,0 0,10,0 10,20,0");
  near(box(d, l).max, {5, 10, 0});
}

TEST_CASE("Orient with no, 1D and 3D scale; Orient3Pt with scale") {
  Document d;
  auto b = run1(d, "Box 0,0 10,10 10");
  auto out = run1(d, "Orient " + ref(b) + " enter Copy=Yes 0,0,0 10,0,0 100,0,0 100,30,0");
  near(box(d, out).size(), {10, 10, 10});
  out = run1(d, "Orient " + ref(b) + " enter Copy=Yes Scale=1D 0,0,0 10,0,0 100,0,0 100,30,0");
  near(box(d, out).size(), {10, 30, 10});
  out = run1(d, "Orient " + ref(b) + " enter Copy=Yes Scale=3D 0,0,0 10,0,0 100,0,0 100,30,0");
  near(box(d, out).size(), {30, 30, 30});
  out = run1(d, "Orient3Pt " + ref(b) + " enter Copy=Yes Scale=Yes 0,0,0 10,0,0 0,10,0 0,0,50 20,0,50 0,0,70");
  near(box(d, out).size(), {20, 20, 20});
  near(box(d, out).min, {0, -20, 50});
}

TEST_CASE("OrientOnCrv, OrientOnSrf, OrientCrvToEdge") {
  Document d;
  auto l = run1(d, "Line 0,0,0 10,0,0");
  auto path = run1(d, "Line 0,100,0 0,200,0");
  auto o = run1(d, "OrientOnCrv " + ref(l) + " enter Copy=Yes 0,0,0 " + ref(path) + " 0,150,0 enter");
  near(box(d, o).min, {0, 150, 0});
  near(box(d, o).max, {0, 160, 0});
  o = run1(d, "OrientOnCrv " + ref(l) + " enter Copy=Yes 0,0,0 " + ref(path) + " Perpendicular=Yes 0,150,0 enter");
  auto b = box(d, o);
  CHECK(b.size().y < 1e-4);  // square to the path
  auto disk = run1(d, "Circle 0,0 5");
  o = run1(d, "OrientOnCrv " + ref(disk) + " enter Copy=Yes 0,0,0 " + ref(path) + " Perpendicular=Yes 0,150,0 enter");
  CHECK(box(d, o).size().y < 1e-4);
  CHECK(box(d, o).size().z == doctest::Approx(10));
  auto cyl = run1(d, "Cylinder 300,0 50 100");
  auto stick = run1(d, "Line 0,0,0 0,0,20");
  o = run1(d, "OrientOnSrf " + ref(stick) + " enter 0,0,0 enter " + ref(cyl) + " ScaleBy=2 350,0,50 enter");
  CHECK(box(d, o).max.x == doctest::Approx(390).epsilon(1e-4));
  o = run1(d, "OrientOnSrf " + ref(stick) + " enter 0,0,0 enter " + ref(cyl) + " Flip=Yes 350,0,50 enter");
  CHECK(box(d, o).min.x == doctest::Approx(330).epsilon(1e-4));
  // Not rigid: a flat strip wraps round the cylinder instead of standing off it.
  auto strip = run1(d, "Line -40,0,0 40,0,0");
  o = run1(d, "OrientOnSrf " + ref(strip) + " enter 0,0,0 enter " + ref(cyl) + " Rigid=No 350,0,50 enter");
  auto mid = geom::closestPoint(d.get(o)->shape, {350, 0, 50});
  near(mid, {350, 0, 50}, 0.05);
  double worst = 0;
  auto sb = box(d, o);
  for (double t = 0; t <= 1; t += 0.05) {
    Vec3 q = geom::closestPoint(d.get(o)->shape, sb.min + (sb.max - sb.min) * t);
    worst = std::max(worst, std::abs(std::hypot(q.x - 300, q.y) - 50));
  }
  CHECK(worst < 0.2);
  auto srf = run1(d, "Plane 0,500 100,600");
  auto crv = run1(d, "Line 0,0,0 0,0,10");
  o = run1(d, "OrientCrvToEdge " + ref(crv) + " " + ref(srf) + ".e1 50,500,0 enter");
  auto eb = box(d, o);
  CHECK(eb.size().length() == doctest::Approx(10).epsilon(1e-4));
  CHECK(eb.size().z < 1e-6);  // it carries the flat surface on
}

TEST_CASE("RemapCPlane and ProjectToCPlane") {
  Document d;
  auto l = run1(d, "Line 0,0,0 10,20,0");
  run(d, "RemapCPlane " + ref(l) + " enter CPlane=Front");
  near(box(d, l).max, {10, 0, 20});
  // Interactive: the plane of the view that is clicked.
  CommandSession s(d);
  s.cplane = Plane::worldXZ();
  s.start("RemapCPlane " + ref(l) + " enter");
  s.cplane = Plane::worldYZ();
  s.feedPoint({0, 0, 0});
  REQUIRE(s.status() == St::Done);
  near(box(d, l).max, {0, 10, 20});
  auto c = run1(d, "Line 0,0,5 10,20,30");
  auto n = d.objectCount();
  run(d, "ProjectToCPlane " + ref(c) + " enter");
  CHECK(d.objectCount() == n);
  near(box(d, c).max, {10, 20, 0});
}

TEST_CASE("Align: edges, centres, a picked place, a line, a curve and a plane; groups move as one") {
  Document d;
  auto a = run1(d, "Box 0,0 10,10 10"), b = run1(d, "Box 30,20 50,60 10");
  auto both = "Align " + ref(a) + " " + ref(b) + " enter ";
  run(d, both + "Right");
  CHECK(box(d, a).max.x == doctest::Approx(50));
  run(d, both + "Bottom 0,100,0");
  CHECK(box(d, a).min.y == doctest::Approx(100));
  CHECK(box(d, b).min.y == doctest::Approx(100));
  run(d, both + "Concentric 0,0,0");
  near(box(d, a).center(), {0, 0, 5});
  near(box(d, b).center(), {0, 0, 5});
  run(d, "Move " + ref(b) + " enter 0,0,0 40,70,0");
  run(d, both + "ToLine 0,0,5 100,0,5");
  CHECK(box(d, b).center().y == doctest::Approx(0));
  CHECK(box(d, b).center().x == doctest::Approx(40));
  auto circle = run1(d, "Circle 0,0,5 100");
  run(d, both + "ToCurve " + ref(circle));
  near(box(d, b).center(), {100, 0, 5}, 1e-3);
  run(d, both + "ToPlane 0,300,0 10,300,0");
  CHECK(box(d, b).center().y == doctest::Approx(300));
  // A group keeps its shape.
  auto g1 = run1(d, "Box 200,0 210,10 10"), g2 = run1(d, "Box 230,0 240,10 10"), c = run1(d, "Box 500,0 510,10 10");
  run(d, "Group " + ref(g1) + " " + ref(g2) + " enter");
  run(d, "Align " + ref(g1) + " " + ref(g2) + " " + ref(c) + " enter Right");
  CHECK(box(d, g2).max.x == doctest::Approx(510));
  CHECK(box(d, g1).max.x == doctest::Approx(480));
  // Four points on a tilted plane plus noise: they end up in one plane.
  std::vector<ObjectId> pts;
  std::string sel;
  for (auto p : {"0,0,0", "10,0,1", "0,10,2", "10,10,3.4", "5,5,1.2"}) pts.push_back(run1(d, std::string("Point ") + p)), sel += ref(pts.back()) + " ";
  run(d, "Align " + sel + "enter ToFitPlane");
  Vec3 q[5];
  for (int i = 0; i < 5; ++i) q[i] = box(d, pts[i]).center();
  Vec3 n = (q[1] - q[0]).cross(q[2] - q[0]).normalized();
  CHECK(std::abs((q[3] - q[0]).dot(n)) < 1e-5);
  CHECK(std::abs((q[4] - q[0]).dot(n)) < 1e-5);
}

TEST_CASE("Distribute: equal gaps, equal centres, a set distance") {
  Document d;
  auto a = run1(d, "Box 0,0 10,10 10"), b = run1(d, "Box 15,0 45,10 10"), c = run1(d, "Box 90,0 100,10 10");
  auto cmd = "Distribute " + ref(a) + " " + ref(b) + " " + ref(c) + " enter ";
  run(d, cmd + "XAxis");
  CHECK(box(d, b).min.x == doctest::Approx(35));  // gaps of 25
  CHECK(box(d, c).min.x == doctest::Approx(90));
  run(d, "Move " + ref(b) + " enter 0,0,0 -7,0,0");
  run(d, cmd + "Mode=Center XAxis");
  CHECK(box(d, b).center().x == doctest::Approx(50));
  run(d, cmd + "Spacing=Distance Distance=4 XAxis");
  CHECK(box(d, b).min.x == doctest::Approx(14));
  CHECK(box(d, c).min.x == doctest::Approx(48));
  CHECK_THROWS(run(d, "Distribute " + ref(a) + " " + ref(b) + " enter XAxis"));
}

TEST_CASE("Array: unit cell, corners, fill, and numbers changed before accepting") {
  Document d;
  auto b = run1(d, "Box 0,0 10,10 10");
  auto out = run(d, "Array " + ref(b) + " enter 3 2 2 20 30 40");
  REQUIRE(out.size() == 11);
  near(box(d, out.back()).min, {40, 30, 40});
  out = run(d, "Array " + ref(b) + " enter 2 2 1 0,0,0 15,25,0");
  REQUIRE(out.size() == 3);
  near(box(d, out.back()).min, {15, 25, 0});
  out = run(d, "Array " + ref(b) + " enter 5 1 1 Mode=Fill 100");
  REQUIRE(out.size() == 4);
  CHECK(box(d, out.back()).max.x == doctest::Approx(100));  // the last one ends where the space does
  out = run(d, "Array " + ref(b) + " enter 3 1 1 20 XNumber=4 XSpacing=50 enter");
  REQUIRE(out.size() == 3);
  near(box(d, out.back()).min, {150, 0, 0});
  // On another construction plane the grid follows it.
  Plane front = Plane::worldXZ();
  out = run(d, "Array " + ref(b) + " enter 1 3 1 0 20", front);
  REQUIRE(out.size() == 2);
  near(box(d, out.back()).min, {0, 0, 40});
}

TEST_CASE("ArrayLinear and ArrayPolar") {
  Document d;
  auto b = run1(d, "Box 0,0 10,10 10");
  auto out = run(d, "ArrayLinear " + ref(b) + " enter 4 0,0,0 0,0,20");
  REQUIRE(out.size() == 3);
  near(box(d, out.back()).min, {0, 0, 60});
  out = run(d, "ArrayLinear " + ref(b) + " enter 5 Mode=Fill 0,0,0 100,0,0");
  near(box(d, out.back()).min, {100, 0, 0});
  auto p = run1(d, "Point 100,0,0");
  out = run(d, "ArrayPolar " + ref(p) + " enter 0,0,0 4 360");
  REQUIRE(out.size() == 3);
  near(box(d, out[0]).center(), {0, 100, 0});
  out = run(d, "ArrayPolar " + ref(p) + " enter 0,0,0 4 90 ZOffset=5 enter");
  near(box(d, out.back()).center(), {0, 100, 15});
  out = run(d, "ArrayPolar " + ref(p) + " enter 0,0,0 3 StepAngle 45");
  REQUIRE(out.size() == 2);
  near(box(d, out.back()).center(), {0, 100, 0});
  out = run(d, "ArrayPolar " + ref(p) + " enter Axis 0,0,0 0,10,0 2 180");
  near(box(d, out.back()).center(), {-100, 0, 0});
  auto l = run1(d, "Line 100,0,0 110,0,0");
  out = run(d, "ArrayPolar " + ref(l) + " enter 0,0,0 4 360 Rotate=No enter");
  CHECK(box(d, out[0]).size().x == doctest::Approx(10));  // still lying along x
  CHECK(box(d, out[0]).center().y == doctest::Approx(105));
}

TEST_CASE("ArrayCrv: by count, by distance, base point, orientations, closed paths") {
  Document d;
  auto path = run1(d, "Line 0,0,0 100,0,0");
  auto b = run1(d, "Box -1,-1 1,1 2");
  auto out = run(d, "ArrayCrv " + ref(b) + " enter " + ref(path) + " 5");
  REQUIRE(out.size() == 4);
  near(box(d, out.back()).center(), {100, 0, 1});
  out = run(d, "ArrayCrv " + ref(b) + " enter " + ref(path) + " Method=Distance 30");
  REQUIRE(out.size() == 3);
  near(box(d, out.back()).center(), {90, 0, 1});
  out = run(d, "ArrayCrv " + ref(b) + " enter " + ref(path) + " 5 Items=11 enter");
  CHECK(out.size() == 10);
  auto off = run1(d, "Box 500,500 510,510 10");
  out = run(d, "ArrayCrv " + ref(off) + " enter Basepoint 500,500,0 " + ref(path) + " 3");
  REQUIRE(out.size() == 3);
  near(box(d, out[1]).min, {50, 0, 0});
  auto circle = run1(d, "Circle 0,0,0 50");
  auto post = run1(d, "Line 50,0,0 60,0,0");
  out = run(d, "ArrayCrv " + ref(post) + " enter " + ref(circle) + " Orientation=Freeform 4");
  REQUIRE(out.size() == 3);
  near(box(d, out[0]).max, {0, 60, 0}, 1e-3);
  out = run(d, "ArrayCrv " + ref(post) + " enter " + ref(circle) + " Orientation=NoRotation 4");
  near(box(d, out[0]).max, {10, 50, 0}, 1e-3);
  // Stairlike climbs a slope without tilting.
  auto ramp = run1(d, "Line 0,0,0 100,0,100");
  auto tread = run1(d, "Box 0,-5 10,5 2");
  out = run(d, "ArrayCrv " + ref(tread) + " enter " + ref(ramp) + " Orientation=Stairlike 3");
  near(box(d, out.back()).size(), {10, 10, 2}, 1e-3);
  out = run(d, "ArrayCrv " + ref(tread) + " enter " + ref(ramp) + " Orientation=Freeform 3");
  near(box(d, out.back()).min, {100, -5, 100}, 1e-3);
}

TEST_CASE("ArrayCrvOnSrf stands copies on the surface") {
  Document d;
  auto cyl = run1(d, "Cylinder 0,0,0 50 100");
  auto line = run1(d, "Line 50,0,10 50,0,90");
  auto stick = run1(d, "Line 500,0,0 500,0,20");
  auto out = run(d, "ArrayCrvOnSrf " + ref(stick) + " enter 500,0,0 " + ref(line) + " " + ref(cyl) + " 3");
  REQUIRE(out.size() == 3);
  near(box(d, out[1]).max, {70, 0, 50}, 1e-3);
  out = run(d, "ArrayCrvOnSrf " + ref(stick) + " enter 500,0,0 " + ref(line) + " " + ref(cyl) + " Place=Multiple 40");
  CHECK(out.size() == 3);
}

TEST_CASE("SetPt flattens curves and moves solids; SoftMove falls off; BoxEdit sets numbers") {
  Document d;
  auto l = run1(d, "Line 0,0,5 10,20,30");
  run(d, "SetPt " + ref(l) + " enter Z=Yes 0,0,7");
  near(box(d, l).min, {0, 0, 7});
  near(box(d, l).max, {10, 20, 7});
  auto a = run1(d, "Point 0,0,0"), b = run1(d, "Point 50,0,0"), c = run1(d, "Point 200,0,0");
  run(d, "SoftMove " + ref(a) + " " + ref(b) + " " + ref(c) + " enter 0,0,0 100 0,0,40");
  CHECK(box(d, a).center().z == doctest::Approx(40));
  CHECK(box(d, b).center().z == doctest::Approx(20));
  CHECK(box(d, c).center().z == doctest::Approx(0));
  auto x = run1(d, "Box 0,0 10,20 30");
  run(d, "BoxEdit " + ref(x) + " enter SizeX=50 ScaleY=2 PivotX=Min PivotY=Min enter");
  near(box(d, x).max, {50, 40, 30});
  run(d, "BoxEdit " + ref(x) + " enter PositionZ=100 enter");
  CHECK(box(d, x).center().z == doctest::Approx(100));
  run(d, "BoxEdit " + ref(x) + " enter RotateZ=90 enter");
  near(box(d, x).size(), {40, 50, 30});
}

TEST_CASE("Stretch, Maelstrom, Splop") {
  Document d;
  auto l = run1(d, "Polyline 0,0,0 30,0,0 60,0,0 100,0,0 enter");
  run(d, "Stretch " + ref(l) + " enter 30,0,0 60,0,0 2");
  CHECK(box(d, l).max.x == doctest::Approx(130).epsilon(1e-3));
  CHECK(box(d, l).min.x == doctest::Approx(0));
  auto p = run1(d, "Point 100,0,0");
  run(d, "Maelstrom " + ref(p) + " enter 0,0,0 0 100 90");
  near(box(d, p).center(), {0, 100, 0}, 1e-3);
  auto plane = run1(d, "Plane 0,0 200,200");
  auto s = run1(d, "Circle 500,500 5");
  auto out = run1(d, "Splop " + ref(s) + " enter 500,500,0 5 " + ref(plane) + " 100,100,0 20");
  near(box(d, out).size(), {40, 40, 0}, 0.05);
  near(box(d, out).center(), {100, 100, 0}, 0.05);
}

TEST_CASE("Previews show where objects would land before the click") {
  Document d;
  auto b = run1(d, "Box 0,0 10,10 10");
  CommandSession s(d);
  s.start("Move " + ref(b) + " enter 0,0,0");
  auto pv = s.preview(Vec3{25, 0, 0});
  REQUIRE(pv);
  REQUIRE(pv->moved.size() == 1);
  near(pv->moved[0].second({1, 2, 3}), {26, 2, 3});
  s.start("Scale " + ref(b) + " enter 0,0,0 10,0,0");
  pv = s.preview(Vec3{30, 0, 0});
  REQUIRE(pv);
  near(pv->moved[0].second({1, 2, 3}), {3, 6, 9});
  CHECK(pv->label == "x 3");
  s.start("Array " + ref(b) + " enter 3 3 1 20 20");
  pv = s.preview(std::nullopt);
  REQUIRE(pv);
  CHECK(pv->moved.size() == 8);
  s.setOption("Preview", "No");
  pv = s.preview(std::nullopt);
  REQUIRE(pv);
  CHECK(pv->moved.empty());
  CHECK(d.objectCount() == 1);  // nothing was made
}

TEST_CASE("Copies made with history follow their source, options included") {
  Document d;
  history::setRecording(true);
  auto l = run1(d, "Line 0,0,0 10,0,0");
  auto out = run(d, "ArrayLinear " + ref(l) + " enter 3 0,0,0 0,20,0 Spacing=50 enter");
  auto m = run1(d, "Mirror " + ref(l) + " enter YAxis");
  history::setRecording(false);
  REQUIRE(out.size() == 2);
  run(d, "Move " + ref(l) + " enter 0,0,0 5,0,0");
  near(box(d, out[1]).min, {5, 100, 0});
  near(box(d, m).min, {-15, 0, 0});
}

TEST_CASE("Transforms keep dimensions and text true") {
  Document d;
  auto t = run1(d, "Text 10,0,0 Shelf 5");
  auto m = run1(d, "Mirror " + ref(t) + " enter YAxis");
  CHECK(d.get(m)->annotation->points[0].x == doctest::Approx(-10));
  auto dim = run1(d, "Dim 0,0 100,0 50,20 3.5");
  run(d, "Scale1D " + ref(dim) + " enter 0,0,0 2 1,0,0");
  CHECK(d.get(dim)->annotation->display == "200");
}
