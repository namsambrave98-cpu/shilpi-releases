// Holes: drilled, cut from curves, placed, revolved; and existing holes moved, copied,
// rotated, mirrored and arrayed; UntrimHoles on a surface.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/modelling.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>

#include <cmath>
#include <doctest.h>

using namespace ak;

namespace {
const double kPi = 3.14159265358979323846;
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
double volume(Document& d, ObjectId id) {
  GProp_GProps g;
  BRepGProp::VolumeProperties(d.get(id)->shape, g);
  return g.Mass();
}
bool solidAt(Document& d, ObjectId id, const Vec3& p) {
  BRepClass3d_SolidClassifier c(d.get(id)->shape, gp_Pnt(p.x, p.y, p.z), 1e-6);
  return c.State() == TopAbs_IN;
}
// The rim edge (a circle) whose centre is at `centre`: "#id.eN".
std::string rim(Document& d, ObjectId id, const Vec3& centre) {
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(d.get(id)->shape, TopAbs_EDGE, m);
  for (int i = 1; i <= m.Extent(); ++i) {
    BRepAdaptor_Curve c(TopoDS::Edge(m(i)));
    if (c.GetType() != GeomAbs_Circle) continue;
    gp_Pnt o = c.Circle().Location();
    if (std::abs(o.X() - centre.x) < 1e-6 && std::abs(o.Y() - centre.y) < 1e-6 && std::abs(o.Z() - centre.z) < 1e-6)
      return "#" + std::to_string(id) + ".e" + std::to_string(i);
  }
  return "";
}
const double kCyl = kPi * 25 * 20;  // a 5 mm radius hole through a 20 mm plate
}  // namespace

TEST_CASE("RoundHole drills through or to a depth") {
  Document d;
  auto b = run(d, "Box 0,0,0 100,60,20 20")[0];
  run(d, "RoundHole #1 20,20,20 5 0");
  CHECK(volume(d, b) == doctest::Approx(120000 - kCyl).epsilon(1e-4));
  run(d, "RoundHole #1 60,30,20 5 8");
  CHECK(volume(d, b) == doctest::Approx(120000 - kCyl - kPi * 25 * 8).epsilon(1e-4));
  CHECK(!solidAt(d, b, {60, 30, 15}));
  CHECK(solidAt(d, b, {60, 30, 5}));
}

TEST_CASE("MakeHole, PlaceHole and RevolvedHole") {
  Document d;
  auto b = run(d, "Box 0,0,0 100,60,20 20")[0];
  run(d, "Rectangle 10,10,40 30,20,40");  // above the plate: cut straight down through it
  run(d, "MakeHole #2 enter #1 0");
  CHECK(volume(d, b) == doctest::Approx(120000 - 20 * 10 * 20).epsilon(1e-4));
  // A 10 x 10 square placed by its corner at 60,30 on the top face, 5 deep.
  run(d, "Rectangle 0,0,0 10,10,0");
  run(d, "PlaceHole #3 0,0,0 #1 60,30,20 5 0");
  CHECK(volume(d, b) == doctest::Approx(120000 - 4000 - 500).epsilon(1e-4));
  // A cone-tipped drill: profile from (r=4, 0) down to (0, 6), axis along +Z from 0 to 10.
  run(d, "Polyline 0,0,0 4,0,0 4,0,6 0,0,10");
  auto before = volume(d, b);
  run(d, "RevolvedHole #4 0,0,0 0,0,10 #1 85,45,20");
  double drill = kPi * 16 * 6 + kPi * 16 * 4 / 3;
  CHECK(before - volume(d, b) == doctest::Approx(drill).epsilon(0.02));
}

TEST_CASE("MoveHole, CopyHole, RotateHole, MirrorHole, ArrayHole and ArrayHolePolar") {
  Document d;
  auto b = run(d, "Box 0,0,0 100,60,20 20")[0];
  run(d, "RoundHole #1 20,20,20 5 0");
  run(d, "MoveHole " + rim(d, b, {20, 20, 20}) + " 20,20,20 60,30,20");
  CHECK(volume(d, b) == doctest::Approx(120000 - kCyl).epsilon(1e-4));
  CHECK(solidAt(d, b, {20, 20, 10}));
  CHECK(!solidAt(d, b, {60, 30, 10}));
  run(d, "CopyHole " + rim(d, b, {60, 30, 20}) + " 60,30,20 80,30,20 80,50,20");
  CHECK(volume(d, b) == doctest::Approx(120000 - 3 * kCyl).epsilon(1e-4));
  CHECK(!solidAt(d, b, {80, 50, 10}));
  // Anticlockwise by 90 lands on the hole at 60,30: nothing would change, so it is refused.
  CHECK_THROWS(run(d, "RotateHole " + rim(d, b, {80, 50, 20}) + " 80,30,20 90"));
  CHECK(!solidAt(d, b, {80, 50, 10}));
  run(d, "RotateHole " + rim(d, b, {80, 50, 20}) + " 80,30,20 180");
  CHECK(solidAt(d, b, {80, 50, 10}));
  CHECK(!solidAt(d, b, {80, 10, 10}));
  CHECK(!solidAt(d, b, {60, 30, 10}));  // the other holes stay
  CHECK(volume(d, b) == doctest::Approx(120000 - 3 * kCyl).epsilon(1e-4));
  run(d, "MirrorHole " + rim(d, b, {60, 30, 20}) + " 50,0,0 50,60,0");
  CHECK(!solidAt(d, b, {40, 30, 10}));
  CHECK(volume(d, b) == doctest::Approx(120000 - 4 * kCyl).epsilon(1e-4));

  Document e;
  auto p = run(e, "Box 0,0,0 100,60,10 10")[0];
  run(e, "RoundHole #1 10,10,10 3 0");
  run(e, "ArrayHole " + rim(e, p, {10, 10, 10}) + " 4 2 20 30");
  double h = kPi * 9 * 10;
  CHECK(volume(e, p) == doctest::Approx(60000 - 8 * h).epsilon(1e-4));
  CHECK(!solidAt(e, p, {70, 40, 5}));
  run(e, "RoundHole #1 50,30,10 3 0");
  run(e, "ArrayHolePolar " + rim(e, p, {50, 30, 10}) + " 50,25,10 4 360");
  CHECK(volume(e, p) == doctest::Approx(60000 - 12 * h).epsilon(1e-3));
  CHECK(!solidAt(e, p, {45, 25, 5}));
  CHECK(!solidAt(e, p, {50, 20, 5}));
}

TEST_CASE("UntrimHoles fills a surface's holes") {
  Document d;
  run(d, "Rectangle 0,0 50,50");
  run(d, "Circle 25,25 5");
  auto s = run(d, "PlanarSrf #1 #2 enter")[0];
  GProp_GProps g;
  BRepGProp::SurfaceProperties(d.get(s)->shape, g);
  CHECK(g.Mass() == doctest::Approx(2500 - kPi * 25).epsilon(1e-4));
  run(d, "UntrimHoles " + std::string("#") + std::to_string(s) + " enter");
  BRepGProp::SurfaceProperties(d.get(s)->shape, g);
  CHECK(g.Mass() == doctest::Approx(2500).epsilon(1e-6));
}

TEST_CASE("ArrayHole turns its rows by an angle") {
  Document d;
  auto p = run(d, "Box 0,0,0 100,100,10 10")[0];
  run(d, "RoundHole #1 10,10,10 3 0");
  run(d, "ArrayHole " + rim(d, p, {10, 10, 10}) + " Angle=90 3 1 20 30");
  CHECK(!solidAt(d, p, {10, 50, 5}));
  CHECK(solidAt(d, p, {50, 10, 5}));
}

TEST_CASE("UntrimHoles can take one hole, picked by its edge") {
  Document d;
  run(d, "Rectangle 0,0 50,50");
  run(d, "Circle 15,15 5");
  run(d, "Circle 35,35 5");
  auto s = run(d, "PlanarSrf #1 #2 #3 enter")[0];
  run(d, "UntrimHoles " + rim(d, s, {15, 15, 0}) + " enter");
  GProp_GProps g;
  BRepGProp::SurfaceProperties(d.get(s)->shape, g);
  CHECK(g.Mass() == doctest::Approx(2500 - kPi * 25).epsilon(1e-4));
}

TEST_CASE("ProjectToCPlane leaves a block as flat loose lines") {
  Document d;
  run(d, "Line 0,0,5 10,0,5");
  run(d, "Line 10,0,5 10,10,8");
  d.clearSelection();
  auto made = run(d, "Block #1 #2 enter 0,0,0 part");
  REQUIRE(made.size() == 1);
  REQUIRE(d.get(made[0])->block);
  d.clearSelection();
  run(d, "ProjectToCPlane #" + std::to_string(made[0]) + " enter Yes");
  const auto o = d.get(made[0]);
  REQUIRE(o);
  CHECK(!o->block);
  CHECK(geom::boundingBox(o->shape).max.z == doctest::Approx(0).epsilon(1e-6));
}

TEST_CASE("MakeHole can go the way two points do") {
  Document d;
  auto b = run(d, "Box 0,0,0 100,60,20 20")[0];
  run(d, "Rectangle 40,20,40 50,30,40");
  d.clearSelection();
  run(d, "MakeHole #2 enter #1 Direction=Points 0 0,0,0 1,0,-1");   // leaning: 45 degrees towards +X
  CHECK(solidAt(d, b, {45, 25, 1}));      // straight below the rectangle, at the bottom, there is still material
  CHECK(!solidAt(d, b, {75, 25, 10}));    // 30 further along where the cut has leant to
  CHECK(solidAt(d, b, {30, 25, 10}));
}

TEST_CASE("ArrayHole on a slant, and RoundHole along two points") {
  Document d;
  auto p = run(d, "Box 0,0,0 100,100,10 10")[0];
  run(d, "RoundHole #1 10,10,10 3 0 enter");
  run(d, "ArrayHole " + rim(d, p, {10, 10, 10}) + " GridAngle=60 2 2 40 40");
  CHECK(!solidAt(d, p, {30, 10 + 40 * std::sin(kPi / 3), 5}));
  CHECK(solidAt(d, p, {10, 50, 5}));
  // At 45 degrees the hole goes in at (60, 80) and comes out 10 further along X.
  run(d, "RoundHole #1 60,80,10 Direction=Points 3 0 enter 0,0,10 10,0,0");
  CHECK(!solidAt(d, p, {65, 80, 5}));
  CHECK(solidAt(d, p, {60, 80, 2}));
}
