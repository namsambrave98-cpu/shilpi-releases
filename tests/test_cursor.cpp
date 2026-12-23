#include <akriti/commands.hpp>
#include <akriti/cursor.hpp>
#include <doctest.h>

using namespace ak;
using cursor::Aids;

namespace {
bool near(const Vec3& a, const Vec3& b) { return (a - b).length() < 1e-6; }
// Straight down onto (x, y).
cursor::Track down(double x, double y, std::optional<Vec3> base, const Aids& a, std::optional<Vec3> osnap = {}) {
  return cursor::track({x, y, 100}, {0, 0, -1}, Plane::worldXY(), base, osnap, a);
}
}  // namespace

TEST_CASE("cursor: free point, grid snap and planar") {
  Aids a;
  CHECK(near(down(3.3, 4.6, {}, a).point, {3.3, 4.6, 0}));
  a.grid = true;
  CHECK(near(down(3.3, 4.6, {}, a).point, {3, 5, 0}));
  CHECK(near(down(3.3, 4.6, {}, a, Vec3{3.25, 4.5, 2}).point, {3.25, 4.5, 2}));  // an object snap wins
  Aids p;
  p.planar = true;
  CHECK(near(down(3, 4, Vec3{0, 0, 7}, p).point, {3, 4, 7}));
}

TEST_CASE("cursor: ortho holds to its angle and gives way to object snaps") {
  Aids a;
  a.ortho = true;
  CHECK(near(down(10, 3, Vec3{0, 0, 0}, a).point, {10, 0, 0}));
  CHECK(near(down(-2, 9, Vec3{0, 0, 0}, a).point, {0, 9, 0}));
  CHECK(near(down(10, 3, {}, a).point, {10, 3, 0}));  // no last point: nothing to hold to
  CHECK(near(down(10, 3, Vec3{0, 0, 0}, a, Vec3{10, 3, 0}).point, {10, 3, 0}));
  a.orthoAngle = 45;
  CHECK(near(down(10, 8, Vec3{0, 0, 0}, a).point, {9, 9, 0}));
}

TEST_CASE("cursor: typed distance and angle") {
  Aids a;
  Vec3 out;
  std::optional<Vec3> base = Vec3{0, 0, 0};
  CHECK(cursor::typed("50", base, a, out) == cursor::Typed::Constraint);
  CHECK(near(down(3, 4, base, a).point, {30, 40, 0}));
  CHECK(cursor::typed("<30", base, a, out) == cursor::Typed::Constraint);
  auto t = down(100, 50, base, a);
  CHECK(near(t.point, {50 * std::sqrt(3.0) / 2, 25, 0}));
  a.clearOnce();
  CHECK(cursor::typed("-5", base, a, out) == cursor::Typed::Constraint);
  CHECK(near(down(13.5, 0, base, a).point, {15, 0, 0}));  // multiples of 5
  a.clearOnce();
  CHECK(cursor::typed("10,5", base, a, out) == cursor::Typed::No);
  CHECK(cursor::typed("50", {}, a, out) == cursor::Typed::No);  // nothing to measure from
}

TEST_CASE("cursor: Tab locks the line, then a circle, then lets go") {
  Aids a;
  std::optional<Vec3> base = Vec3{0, 0, 0};
  a.pressTab({10, 10, 0});
  CHECK(near(down(20, 0, base, a).point, {10, 10, 0}));
  CHECK(near(down(-20, 0, base, a).point, {-10, -10, 0}));               // both ways along the line
  CHECK(near(down(0, 0, base, a, Vec3{40, 0, 0}).point, {20, 20, 0}));   // measured from an object snap
  a.distance = 50;
  CHECK(near(down(1, 1, base, a).point, Vec3{1, 1, 0}.normalized() * 50));
  a.distance.reset();
  a.grid = true;
  CHECK(near(down(7.2, 7.4, base, a).point, {7, 7, 0}));  // where the line crosses the grid
  a.grid = false;
  a.pressTab({3, 3, 0});
  CHECK(a.lock == Aids::Lock::Circle);
  CHECK(near(down(5, 0, base, a).point, {std::sqrt(200.0), 0, 0}));
  a.pressTab({3, 3, 0});
  CHECK(a.lock == Aids::Lock::None);
}

TEST_CASE("cursor: elevator mode") {
  Aids a;
  a.elevator = Vec3{10, 0, 0};
  // Looking level along +y at height 6: the line x=10 is met at z=6.
  auto t = cursor::track({10, -100, 6}, {0, 1, 0}, Plane::worldXY(), Vec3{0, 0, 0}, {}, a);
  CHECK(near(t.point, {10, 0, 6}));
  Vec3 out;
  CHECK(cursor::typed("-12.5", Vec3{0, 0, 0}, a, out) == cursor::Typed::Point);
  CHECK(near(out, {10, 0, -12.5}));
  a.angle = 45;
  t = cursor::track({10, -100, 8}, {0, 1, 0}, Plane::worldXY(), Vec3{0, 0, 0}, {}, a);
  CHECK(near(t.point, {10, 0, 10}));
}

TEST_CASE("points typed the Rhino way: r, w and 0") {
  Plane cp{{100, 0, 0}, {1, 0, 0}, {0, 1, 0}};
  std::optional<Vec3> last = Vec3{5, 5, 0};
  CHECK(near(*parsePoint("r10,2", cp, last), {15, 7, 0}));
  CHECK(near(*parsePoint("@10,2", cp, last), {15, 7, 0}));
  CHECK(near(*parsePoint("w10,2", cp, last), {10, 2, 0}));
  CHECK(near(*parsePoint("0", cp, last), {100, 0, 0}));
  CHECK(near(*parsePoint("r10<90,3", cp, last), {5, 15, 3}));
  CHECK(!parsePoint("row", cp, last));
}

TEST_CASE("angle and scale by clicking reference points") {
  Document d;
  CommandSession::runLine(d, "Line 10,0,0 20,0,0");
  CommandSession s(d);
  d.clearSelection();
  s.start("Rotate #1");
  s.enter();
  s.feedPoint({0, 0, 0});
  s.feedPoint({5, 0, 0});
  CHECK(s.status() == CommandSession::Status::Collecting);
  s.feedPoint({0, 5, 0});
  REQUIRE(s.status() == CommandSession::Status::Done);
  BBox b = d.boundingBox();
  CHECK(b.max.y == doctest::Approx(20).epsilon(1e-3));
  CHECK(std::abs(b.max.x) < 1e-3);
  s.start("Scale #1");
  s.enter();
  s.feedPoint({0, 0, 0});
  s.feedPoint({0, 10, 0});
  s.feedPoint({30, 0, 0});
  REQUIRE(s.status() == CommandSession::Status::Done);
  CHECK(d.boundingBox().max.y == doctest::Approx(60).epsilon(1e-3));
}

#include <akriti/geometry.hpp>
#include <akriti/snapgeom.hpp>

TEST_CASE("object snap geometry on true curves") {
  using namespace snapgeom;
  auto e = [](const NamedShape& s) { return edgeOf(s.shape, 1); };
  auto line = e(geom::line({0, 0, 0}, {10, 0, 0})), circle = e(geom::circle(Plane::worldXY(), 5));
  CHECK(near(*nearest(line, {3, 4, 0}), {3, 0, 0}));
  CHECK(near(*nearest(circle, {30, 40, 0}), {3, 4, 0}));
  CHECK(near(perpendicular(line, {7, 9, 0}).at(0), {7, 0, 0}));
  CHECK(perpendicular(circle, {13, 0, 0}).size() == 2);  // the near and the far side
  auto t = tangent(circle, {13, 0, 0}, Plane::worldXY());
  REQUIRE(t.size() == 2);
  for (auto& p : t) CHECK(std::abs(p.x - 25.0 / 13) < 1e-6);
  auto q = quadrants(circle, Plane::worldXY());
  CHECK(q.size() == 4);
  for (auto& p : q) CHECK((std::abs(std::abs(p.x) - 5) < 1e-6 || std::abs(std::abs(p.y) - 5) < 1e-6));
  CHECK(quadrants(line, Plane::worldXY()).empty());
  CHECK(near(*centre(circle), {0, 0, 0}));
  CHECK(!centre(line));
  CHECK(near(*middle(line), {5, 0, 0}));
  auto diag = e(geom::line({-10, -10, 0}, {10, 10, 0}));
  auto x = intersection(circle, diag, {3, 3, 0});
  REQUIRE(x);
  CHECK(near(*x, Vec3{1, 1, 0}.normalized() * 5));
  auto above = e(geom::line({-10, -10, 1}, {10, 10, 1}));
  CHECK(!intersection(circle, above, {3, 3, 0}));  // they only look as if they cross
}
