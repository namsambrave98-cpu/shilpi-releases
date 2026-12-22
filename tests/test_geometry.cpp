#include <akriti/geometry.hpp>
#include <akriti/tessellate.hpp>

#include <doctest.h>

#include <cmath>

using namespace ak;

TEST_CASE("primitives have the right volumes") {
  CHECK(geom::volume(geom::box({0, 0, 0}, {10, 20, 30}).shape) == doctest::Approx(6000));
  CHECK(geom::volume(geom::sphere({0, 0, 0}, 10).shape) == doctest::Approx(4.0 / 3.0 * M_PI * 1000).epsilon(1e-6));
  CHECK(geom::volume(geom::cylinder(Plane::worldXY(), 5, 10).shape) == doctest::Approx(M_PI * 250).epsilon(1e-6));
  CHECK_THROWS_AS(geom::box({0, 0, 0}, {10, 0, 5}), GeometryError);
}

TEST_CASE("extrude a closed curve into a solid, an open one into a surface") {
  auto rect = geom::rectangle(Plane::worldXY(), {0, 0, 0}, {40, 20, 0});
  auto solid = geom::extrude(rect, {0, 0, 18}, true);
  CHECK(geom::volume(solid.shape) == doctest::Approx(40 * 20 * 18));
  auto line = geom::line({0, 0, 0}, {10, 0, 0});
  auto srf = geom::extrude(line, {0, 0, 5}, true);
  CHECK(geom::area(srf.shape) == doctest::Approx(50));
}

TEST_CASE("boolean difference drills a hole") {
  auto plate = geom::box({0, 0, 0}, {100, 100, 18});
  Plane p = Plane::worldXY();
  p.origin = {50, 50, -1};
  auto drill = geom::cylinder(p, 10, 20);
  auto res = geom::booleanDifference(plate, {drill});
  CHECK(geom::volume(res.shape) == doctest::Approx(100 * 100 * 18 - M_PI * 100 * 18).epsilon(1e-6));
  CHECK(geom::isValid(res.shape));
}

TEST_CASE("fillet rounds edges and keeps the solid valid") {
  auto b = geom::box({0, 0, 0}, {20, 20, 20});
  auto f = geom::fillet(b, 2.0);
  CHECK(geom::isValid(f.shape));
  CHECK(geom::volume(f.shape) < 8000);
  CHECK(geom::volume(f.shape) > 7800);
}

TEST_CASE("loft, revolve, sweep and pipe") {
  auto c1 = geom::circle(Plane::worldXY(), 10);
  Plane up = Plane::worldXY();
  up.origin = {0, 0, 30};
  auto c2 = geom::circle(up, 5);
  auto lofted = geom::loft({c1, c2}, true);
  // A loft between two circles is a cone frustum.
  CHECK(geom::volume(lofted.shape) == doctest::Approx(M_PI * 30 / 3 * (100 + 50 + 25)).epsilon(1e-4));

  auto prof = geom::rectangle(Plane::worldXZ(), {20, 0, 0}, {25, 0, 10});
  auto ring = geom::revolve(prof, {0, 0, 0}, {0, 0, 1}, 360);
  CHECK(geom::volume(ring.shape) == doctest::Approx(M_PI * (625 - 400) * 10).epsilon(1e-6));

  auto rail = geom::interpCurve({{0, 0, 0}, {50, 20, 0}, {100, 0, 10}});
  auto p = geom::pipe(rail, 2);
  CHECK(geom::volume(p.shape) > 0);
}

TEST_CASE("section and make2D give flat curves") {
  auto b = geom::box({0, 0, 0}, {10, 10, 10});
  Plane cut = Plane::worldXY();
  cut.origin = {0, 0, 5};
  auto sec = geom::section(b.shape, cut);
  CHECK(geom::length(sec.shape) == doctest::Approx(40));
  auto drawing = geom::make2D({b.shape}, {0, 0, -1}, {0, 1, 0});
  CHECK(geom::length(drawing.visible) == doctest::Approx(40));
}

TEST_CASE("flat profile lays the largest face on XY") {
  auto b = geom::rotate(geom::box({0, 0, 0}, {300, 200, 18}), {0, 0, 0}, {1, 0, 0}, 90);
  auto prof = geom::flatProfile(b.shape);
  auto bb = geom::boundingBox(prof.shape);
  CHECK(bb.size().z == doctest::Approx(0).epsilon(1e-6));
  CHECK(geom::area(prof.shape) == doctest::Approx(300 * 200));
}

TEST_CASE("large coordinates tessellate relative to a local origin") {
  // A 10 mm cube 120 km from the origin: floats alone would lose millimetres.
  auto b = geom::box({120000000, 0, 0}, {120000010, 10, 10});
  auto m = tessellate(b.shape);
  CHECK(m.origin.x == doctest::Approx(120000005));
  for (std::size_t i = 0; i < m.positions.size(); i += 3) CHECK(std::abs(m.positions[i]) <= 5.0001f);
  CHECK(m.triangleCount() == 12);
  CHECK(m.vertices.size() == 8);
}

TEST_CASE("jewellery-scale precision survives") {
  // A 0.8 mm prong with 0.001 mm features.
  auto c = geom::cylinder(Plane::worldXY(), 0.4, 0.8);
  auto f = geom::fillet(c, 0.05);
  CHECK(geom::isValid(f.shape));
  auto m = tessellate(f.shape);
  CHECK(m.triangleCount() > 50);
}
