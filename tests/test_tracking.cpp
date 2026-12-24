// SmartTrack's points and lines, and the construction planes CPlane and Auto CPlane make.
#include <doctest.h>

#include <akriti/calc.hpp>
#include <akriti/commands.hpp>
#include <akriti/cplanes.hpp>
#include <akriti/tracking.hpp>

#include <cmath>

using namespace ak;

namespace {
// A top view: one model unit is one pixel.
const tracking::Project kTop = [](const Vec3& p, double& x, double& y) {
  x = p.x, y = -p.y;
  return true;
};
std::optional<tracking::Hold> holdAt(const std::vector<tracking::Line>& l, const std::vector<tracking::Point>& p,
                                     double x, double y) {
  return tracking::hold(l, p, {x, y, 1000}, {0, 0, -1}, x, -y, 8, kTop);
}
void near(const Vec3& a, const Vec3& b) { CHECK((a - b).length() < 1e-6); }
}  // namespace

TEST_CASE("SmartTrack keeps the newest points, up to its limit") {
  tracking::Points p;
  p.add({{0, 0, 0}, {}}, 2);
  p.add({{10, 0, 0}, {{1, 0, 0}}}, 2);
  p.add({{0, 0, 0}, {}}, 2);  // again: newest, not twice
  REQUIRE(p.all().size() == 2);
  near(p.all().back().at, {0, 0, 0});
  p.add({{20, 0, 0}, {}}, 2);
  REQUIRE(p.all().size() == 2);
  near(p.all().front().at, {0, 0, 0});
  CHECK(tracking::restingCaptures("End"));
  CHECK(tracking::restingCaptures("Cen"));
  CHECK_FALSE(tracking::restingCaptures("Near"));
}

TEST_CASE("SmartTrack lines follow the ortho angle, tangents and parallels") {
  tracking::Settings s;
  std::vector<tracking::Point> one{{{0, 0, 0}, {}}};
  CHECK(tracking::lines(one, Plane::worldXY(), 90, s).size() == 3);  // x, y, normal
  CHECK(tracking::lines(one, Plane::worldXY(), 45, s).size() == 5);
  std::vector<tracking::Point> two{{{0, 0, 0}, {Vec3{1, 1, 0}.normalized()}}, {{10, 0, 0}, {}}};
  CHECK(tracking::lines(two, Plane::worldXY(), 90, s).size() == 8);  // and its tangent and square
  s.parallels = true;
  CHECK(tracking::lines(two, Plane::worldXY(), 90, s).size() == 9);
  s.smartTangents = false;
  CHECK(tracking::lines(two, Plane::worldXY(), 90, s).size() == 6);
}

TEST_CASE("SmartTrack holds the cursor on a point, a crossing or a line") {
  tracking::Settings s;
  std::vector<tracking::Point> p{{{0, 0, 0}, {}}, {{100, 50, 0}, {}}};
  const auto l = tracking::lines(p, Plane::worldXY(), 90, s);
  auto h = holdAt(l, p, 2, 1);  // on the first point
  REQUIRE(h);
  CHECK(h->tracked == 0);
  h = holdAt(l, p, 40, 3);  // near its x line
  REQUIRE(h);
  near(h->point, {40, 0, 0});
  REQUIRE(h->lines.size() == 1);
  CHECK(l[std::size_t(h->lines[0])].point == 0);
  h = holdAt(l, p, 98, 2);  // where x of the first meets y of the second
  REQUIRE(h);
  near(h->point, {100, 0, 0});
  CHECK(h->lines.size() == 2);
  CHECK_FALSE(holdAt(l, p, 40, 25));
}

TEST_CASE("SmartTrack distances are measured along the line, towards the cursor") {
  const tracking::Line l{{10, 0, 0}, {1, 0, 0}, 0, tracking::Line::Kind::Ortho};
  near(tracking::along(l, {50, 0, 0}, 5), {15, 0, 0});
  near(tracking::along(l, {-50, 0, 0}, 5), {5, 0, 0});
  const auto [d, a] = tracking::polar({0, 0, 0}, {0, -10, 0}, Plane::worldXY());
  CHECK(d == doctest::Approx(10));
  CHECK(a == doctest::Approx(270));
}

TEST_CASE("construction planes from points, rotations and faces") {
  const auto top = Plane::worldXY();
  near(cplanes::standard("bottom")->normal(), {0, 0, -1});
  near(cplanes::standard("Back")->normal(), {0, 1, 0});
  near(cplanes::standard("Left")->normal(), {-1, 0, 0});
  CHECK_FALSE(cplanes::standard("sideways"));
  near(cplanes::elevated(top, 5).origin, {0, 0, 5});
  near(cplanes::through(top, {3, 4, 7}).origin, {0, 0, 7});
  const Plane r = cplanes::rotated(top, {0, 0, 0}, {1, 0, 0}, 90);
  near(r.normal(), {0, -1, 0});
  near(r.xAxis, {1, 0, 0});
  near(cplanes::flipped(top).normal(), {0, 0, -1});
  const auto v = cplanes::vertical(top, {1, 2, 0}, {11, 2, 5});
  REQUIRE(v);
  near(v->xAxis, {1, 0, 0});
  near(v->yAxis, {0, 0, 1});
  near(cplanes::zAxis({0, 0, 0}, {5, 0, 0})->normal(), {1, 0, 0});
  CHECK_FALSE(cplanes::zAxis({1, 1, 1}, {1, 1, 1}));
  // A wall: x level, y up.
  const Plane wall = cplanes::fromNormal({0, 0, 0}, {0, -1, 0});
  near(wall.xAxis, {1, 0, 0});
  near(wall.yAxis, {0, 0, 1});
}

TEST_CASE("Auto CPlane turns the axes by the object, the world or the view") {
  const Vec3 n{0, 0, 1}, own = Vec3{1, 1, 0}.normalized();
  near(cplanes::aligned({0, 0, 0}, n, cplanes::Align::Object, own, {0, 1, 0}).xAxis, own);
  near(cplanes::aligned({0, 0, 0}, n, cplanes::Align::World, own, {0, 1, 0}).xAxis, {1, 0, 0});
  near(cplanes::aligned({0, 0, 0}, n, cplanes::Align::View, own, {-1, 0, 0}).yAxis, {-1, 0, 0});
}

TEST_CASE("typed numbers may be formulas, with units") {
  auto len = [](const std::string& s) {
    double v = 0;
    CHECK_MESSAGE(parseLengthText(s, LengthUnit::Millimetre, v), s);
    return v;
  };
  CHECK(len("2*25") == doctest::Approx(50));
  CHECK(len("10*(3+4)/2") == doctest::Approx(35));
  CHECK(len("1-3/4") == doctest::Approx(1.75));
  CHECK(len("2m+5cm") == doctest::Approx(2050));
  CHECK(len("10*sin(30degrees)") == doctest::Approx(5));
  CHECK(len("10*cos(pi/3)") == doctest::Approx(5));
  CHECK(len("sqrt(pow(3,2)+pow(4,2))") == doctest::Approx(5));
  CHECK(len("-1.5e2") == doctest::Approx(-150));
  double v;
  for (const char* no : {"", "abc", "2*", "1/0", "sqrt(-1)", "between", "(1", "5x"})
    CHECK_MESSAGE(!parseLengthText(no, LengthUnit::Millimetre, v), no);
  CHECK(*calc::angle("30") == doctest::Approx(30));
  CHECK(*calc::angle("pi/2radians") == doctest::Approx(90));
  CHECK(*calc::angle("100gradians") == doctest::Approx(90));
  CHECK(*calc::angle("15d30'36\"") == doctest::Approx(15.51));
  CHECK(*calc::angle("asin(0.5)") == doctest::Approx(30));
}

TEST_CASE("polar, spherical and surveyor coordinates") {
  auto p = [](const std::string& s) {
    const auto v = parsePoint(s, Plane::worldXY(), Vec3{1, 1, 0});
    CHECK_MESSAGE(v.has_value(), s);
    return v.value_or(Vec3{});
  };
  near(p("10<90"), {0, 10, 0});
  near(p("@10<0,3"), {11, 1, 3});
  near(p("10<90<30"), {0, 10 * std::cos(3.14159265358979323846 / 6), 5});
  near(p("3,4<45"), {3, 4, 5});
  near(p("10<N90dE"), {10, 0, 0});
  near(p("10<N90dW"), {-10, 0, 0});
  near(p("2*5,atan2(1,1)*0"), {10, 0, 0});
}
