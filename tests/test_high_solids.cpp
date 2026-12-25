// Solid commands that the handover list marked High.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include <doctest.h>

#include <string>

using namespace ak;

namespace {
const double kPi = 3.14159265358979323846;
ObjectId one(Document& d, const std::string& l) {
  d.clearSelection();
  return CommandSession::runLine(d, l).at(0);
}
double volume(Document& d, const std::string& l) { return geom::volume(d.get(one(d, l))->shape); }
Vec3 size(Document& d, const std::string& l) { return geom::boundingBox(d.get(one(d, l))->shape).size(); }
}  // namespace

TEST_CASE("Box: Enter for the height takes the width; Vertical, EdgeMidpoint and Cube") {
  Document d;
  CHECK(volume(d, "Box 0,0 30,20 enter") == doctest::Approx(30 * 20 * 20));
  CHECK(volume(d, "Box 0,0 30,20 50") == doctest::Approx(30 * 20 * 50));
  CHECK(volume(d, "Box 0,0 30,20 enter") == doctest::Approx(30 * 20 * 20));   // not the 50 before
  CHECK(volume(d, "Box 0,0 40 enter 5") == doctest::Approx(40 * 40 * 5));     // Enter at Width: the length
  // Upright: a 10 long edge, 4 high, 3 thick.
  CHECK((size(d, "Box Vertical 0,0 10,0 4 3") - Vec3{10, 3, 4}).length() < 1e-6);
  CHECK((size(d, "Box Vertical 0,0 10,0 4 enter") - Vec3{10, 4, 4}).length() < 1e-6);
  // The middle of the first edge and one end of it: the edge is twice as long.
  CHECK((size(d, "Box EdgeMidpoint 0,0 5,0 6 2") - Vec3{10, 6, 2}).length() < 1e-6);
  CHECK((size(d, "Box Cube 0,0 7,3") - Vec3{7, 7, 7}).length() < 1e-6);
  CHECK((size(d, "Box Diagonal Cube 0,0,0 2,3,9") - Vec3{9, 9, 9}).length() < 1e-6);
}

TEST_CASE("Box shows its base while the height is still to come") {
  Document d;
  CommandSession s(d);
  s.start("Box"), s.feedText("0,0"), s.feedText("30,20");
  auto p = s.preview(std::nullopt);
  REQUIRE(p);
  REQUIRE(p->shapes.size() == 1);
  s.cancel();
  s.start("Cylinder"), s.feedText("0,0");
  p = s.preview(Vec3{5, 0, 0});
  REQUIRE(p);
  REQUIRE(p->shapes.size() == 1);
  CHECK(geom::length(p->shapes[0]) == doctest::Approx(2 * kPi * 5).epsilon(1e-6));
  s.cancel();
}

TEST_CASE("Round solids can stand upright or go around a curve") {
  Document d;
  // Upright: the axis lies level.
  CHECK((size(d, "Cylinder Vertical 0,0,0 5 20") - Vec3{10, 20, 10}).length() < 1e-3);
  CHECK((size(d, "Cylinder Vertical 0,0,0 0,5,0 20") - Vec3{20, 10, 10}).length() < 1e-3);
  one(d, "Line 0,0,50 30,0,50");
  CHECK((size(d, "Cylinder AroundCurve 10,0,50 4 25") - Vec3{25, 8, 8}).length() < 1e-3);
  CHECK(volume(d, "Torus Vertical 0,0 10 2") == doctest::Approx(2 * kPi * kPi * 10 * 4).epsilon(1e-6));
}

TEST_CASE("TruncatedCone asks the height before the top radius, as Rhino does") {
  Document d;
  CHECK(volume(d, "TruncatedCone 0,0,0 10 12 5") == doctest::Approx(kPi * 12 / 3 * (100 + 50 + 25)).epsilon(1e-6));
  CHECK(volume(d, "TruncatedCone 0,0,0 10 12 TopDiameter 10") == doctest::Approx(kPi * 12 / 3 * (100 + 50 + 25)).epsilon(1e-6));
}

TEST_CASE("Tube: a second wall outside the first, its diameter, or a wall thickness") {
  Document d;
  CHECK(volume(d, "Tube 0,0 10 12 5") == doctest::Approx(kPi * (144 - 100) * 5).epsilon(1e-6));
  CHECK(volume(d, "Tube 0,0 10 SecondDiameter 16 5") == doctest::Approx(kPi * (100 - 64) * 5).epsilon(1e-6));
  CHECK(volume(d, "Tube 0,0 10 WallThickness 3 5") == doctest::Approx(kPi * (100 - 49) * 5).epsilon(1e-6));
}
