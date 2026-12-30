// Curve drawing that the handover list marked High.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include <doctest.h>

#include <string>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
}  // namespace

TEST_CASE("Polyline asks no closing question, and takes Close, Undo and a trailing Yes") {
  Document d;
  auto open = run(d, "Polyline 0,0 10,0 10,10 enter")[0];
  CHECK(geom::length(d.get(open)->shape) == doctest::Approx(20));
  auto closed = run(d, "Polyline 0,0 10,0 10,10 Close")[0];
  CHECK(geom::length(d.get(closed)->shape) == doctest::Approx(20 + std::sqrt(200.0)));
  auto yes = run(d, "Polyline 0,0 10,0 10,10 enter Yes")[0];
  CHECK(geom::length(d.get(yes)->shape) == doctest::Approx(20 + std::sqrt(200.0)));
  auto yes2 = run(d, "Polyline 0,0 10,0 10,10 Yes")[0];
  CHECK(geom::length(d.get(yes2)->shape) == doctest::Approx(20 + std::sqrt(200.0)));
  auto back = run(d, "Polyline 0,0 10,0 50,50 Undo 10,10 enter")[0];
  CHECK(geom::length(d.get(back)->shape) == doctest::Approx(20));
}

TEST_CASE("Lines can close, and Esc keeps what was drawn") {
  Document d;
  CHECK(run(d, "Lines 0,0 10,0 10,10 Close").size() == 3);
  Document e;
  CommandSession s(e);
  s.start("Lines");
  s.feedPoint({0, 0, 0});
  s.feedPoint({10, 0, 0});
  s.feedPoint({10, 10, 0});
  s.cancel();
  CHECK(e.objectIds().size() == 2);
  // With one point there is nothing to keep.
  s.start("Lines");
  s.feedPoint({0, 0, 0});
  s.cancel();
  CHECK(e.objectIds().size() == 2);
}

TEST_CASE("Arc starts from the centre, as Rhino's does, and has its other ways") {
  Document d;
  const double pi = 3.141592653589793;
  auto len = [&](const std::string& line) { return geom::length(d.get(run(d, line)[0])->shape); };
  CHECK(len("Arc 0,0 10,0 0,10") == doctest::Approx(5 * pi));
  CHECK(len("Arc 0,0 10,0 270") == doctest::Approx(15 * pi));
  CHECK(len("Arc 0,0 10,0 Length 12") == doctest::Approx(12));
  CHECK(len("Arc 0,0 Midpoint 10,0 90") == doctest::Approx(5 * pi));
  auto a = run(d, "Arc 0,0 Midpoint 10,0 0,10")[0];  // a half turn: as far below the midpoint as above
  CHECK(geom::length(d.get(a)->shape) == doctest::Approx(10 * pi));
  CHECK(geom::boundingBox(d.get(a)->shape, true).min.y == doctest::Approx(-10));
  CHECK(len("Arc StartPoint 10,0 -10,0 0,10") == doctest::Approx(10 * pi));
  CHECK(len("Arc ThroughPoint 10,0 0,10 -10,0") == doctest::Approx(10 * pi));
  CHECK(len("Arc Center 0,0 10,0 0,10") == doctest::Approx(5 * pi));
}

TEST_CASE("Polygon takes the number of sides first, as an option, and still as the last word of a line") {
  Document d;
  auto sides = [&](const std::string& line) {
    const BBox b = geom::boundingBox(d.get(run(d, line)[0])->shape, true);
    return std::pair{geom::length(d.get(d.objectIds().back())->shape), b};
  };
  const double pi = 3.141592653589793;
  auto of = [&](int n) { return doctest::Approx(2 * n * 10 * std::sin(pi / n)); };
  CHECK(sides("Polygon 0,0 10 8").first == of(8));
  CHECK(sides("Polygon 0,0 10").first == of(6));
  CHECK(sides("Polygon NumSides=5 0,0 10").first == of(5));
  CHECK(sides("Polygon Edge 0,0 10,0 4").first == doctest::Approx(40));
  // Typed by a person: the number is kept for the next one.
  CommandSession s(d);
  s.start("Polygon");
  s.feedText("NumSides=7");
  s.feedText("0,0");
  s.feedText("10");
  CHECK(s.status() == CommandSession::Status::Done);
  CHECK(geom::length(d.get(d.objectIds().back())->shape) == of(7));
  s.start("Polygon");
  s.feedText("0,0");
  s.feedPoint({10, 0, 0});
  CHECK(s.status() == CommandSession::Status::Done);
  CHECK(geom::length(d.get(d.objectIds().back())->shape) == of(7));
}

TEST_CASE("Divide takes a number straight after the pick, and can split, group and leave the ends") {
  Document d;
  auto line = run(d, "Line 0,0 12,0")[0];
  const std::string it = "#" + std::to_string(line);
  CHECK(run(d, "Divide " + it + " enter 4").size() == 5);
  CHECK(run(d, "Divide " + it + " enter Number 3").size() == 4);
  CHECK(run(d, "Divide " + it + " enter Length 4").size() == 4);
  CHECK(run(d, "Divide " + it + " enter MarkEnds=No 4").size() == 3);
  auto grouped = run(d, "Divide " + it + " enter GroupOutput=Yes 2");
  REQUIRE(grouped.size() == 3);
  CHECK(!d.get(grouped[0])->groups.empty());
  CHECK(d.get(grouped[0])->groups == d.get(grouped[2])->groups);
  auto parts = run(d, "Divide " + it + " enter Split=Yes 3");
  REQUIRE(parts.size() == 3);
  for (auto p : parts) CHECK(geom::length(d.get(p)->shape) == doctest::Approx(4));
  CHECK(!d.get(line));
}

TEST_CASE("The number last typed at a prompt is offered the next time, but not to scripts") {
  Document d;
  CommandSession s(d);
  auto line = run(d, "Line 0,0 100,0")[0];
  d.clearSelection();
  s.start("Divide");
  s.feedText("#" + std::to_string(line));
  s.enter();
  s.feedText("7");
  CHECK(s.status() == CommandSession::Status::Done);
  d.clearSelection();
  s.start("Divide");
  s.feedText("#" + std::to_string(line));
  s.enter();
  CHECK(s.prompt().find("<7>") != std::string::npos);
  s.enter();
  CHECK(d.lastCreated().size() == 8);
  CHECK(run(d, "Divide #" + std::to_string(line) + " enter enter").size() == 11);
}

TEST_CASE("BooleanIntersection takes two sets") {
  Document d;
  auto a = run(d, "Box 0,0,0 10,10,0 10")[0], b = run(d, "Box 30,0,0 40,10,0 10")[0];
  auto across = run(d, "Box 5,0,0 35,10,0 10")[0];
  auto id = [](ObjectId i) { return "#" + std::to_string(i); };
  run(d, "BooleanIntersection " + id(a) + " " + id(b) + " enter " + id(across) + " enter");
  CHECK(geom::volume(d.get(a)->shape) == doctest::Approx(500));
  CHECK(geom::volume(d.get(b)->shape) == doctest::Approx(500));
  CHECK(!d.get(across));
  // The old way, two picked together, still works.
  auto x = run(d, "Box 0,20,0 10,30,0 10")[0], y = run(d, "Box 5,20,0 15,30,0 10")[0];
  run(d, "BooleanIntersection " + id(x) + " " + id(y));
  CHECK(geom::volume(d.get(x)->shape) == doctest::Approx(500));
  CHECK(!d.get(y));
}

TEST_CASE("Line from a curve or surface: Perpendicular, Tangent, Normal, FourPoint and Extension") {
  Document d;
  auto made = [&](const std::string& line) { return d.get(run(d, line)[0])->shape; };
  auto box = [&](const std::string& line) { return geom::boundingBox(made(line), true); };
  run(d, "Circle 0,0 10");
  BBox b = box("Line Perpendicular 10,0 20,0");
  CHECK(b.min.x == doctest::Approx(10));
  CHECK(b.max.x == doctest::Approx(20));
  auto t = made("Line Tangent 6,8 20,0");   // touches the circle where the radius is square to it
  CHECK(geom::length(t) == doctest::Approx(std::sqrt(300.0)).epsilon(1e-4));
  b = box("Line Normal 0,10 5");
  CHECK(b.size().y == doctest::Approx(5));
  CHECK(b.size().x < 1e-6);
  CHECK(geom::length(made("Line FourPoint 100,0 200,0 120,5 160,-9")) == doctest::Approx(40));
  run(d, "Line 0,50 10,50");
  b = box("Line Extension 10,50 4");
  CHECK(b.min.x == doctest::Approx(10));
  CHECK(b.max.x == doctest::Approx(14));
  run(d, "Plane 30,30 40,40");
  b = box("Line Normal 35,35,0 7");
  CHECK(b.size().z == doctest::Approx(7));
}

TEST_CASE("InterpCrv takes a degree and tangents at its ends") {
  Document d;
  auto crv = [&](const std::string& line) { return d.get(run(d, line)[0])->shape; };
  auto s = crv("InterpCrv Degree=1 0,0 10,0 10,10 enter");
  CHECK(geom::length(s) == doctest::Approx(20));
  // Degree 2 and 5 still pass through every point.
  for (const char* deg : {"2", "5"}) {
    auto c = crv(std::string("InterpCrv Degree=") + deg + " 0,0 10,5 20,0 30,5 40,0 50,5 enter");
    for (Vec3 p : {Vec3{0, 0, 0}, Vec3{10, 5, 0}, Vec3{20, 0, 0}, Vec3{30, 5, 0}, Vec3{50, 5, 0}})
      CHECK((geom::closestPoint(c, p) - p).length() < 1e-6);
  }
  auto plain = crv("InterpCrv 0,0 10,10 20,0 enter");
  auto held = crv("InterpCrv StartTangent=Yes EndTangent=Yes 0,0 10,10 20,0 enter 10,0 30,0");
  CHECK(geom::length(held) != doctest::Approx(geom::length(plain)));
  // Leaving along +X, the curve starts flat.
  const BBox b = geom::boundingBox(held, true);
  CHECK(b.min.y > -0.5);
  CHECK((geom::closestPoint(held, {1, 0, 0}) - Vec3{1, 0, 0}).length() < 0.4);
}

TEST_CASE("Conic, Hyperbola and Helix take their picks as Rhino does") {
  Document d;
  auto made = [&](const std::string& line) { return d.get(run(d, line)[0])->shape; };
  auto on = [](const TopoDS_Shape& s, Vec3 p) { return (geom::closestPoint(s, p) - p).length() < 1e-5; };
  CHECK(on(made("Conic 0,0 20,0 10,10 0.5"), {10, 5, 0}));
  CHECK(on(made("Conic Apex 0,0 10,10 20,0 0.5"), {10, 5, 0}));
  CHECK(on(made("Conic 0,0 20,0 10,10 10,7"), {10, 7, 0}));
  CHECK(on(made("Hyperbola 0,0 10,0 12,8"), {12, 8, 0}));
  CHECK(on(made("Hyperbola FromFoci -10,0 10,0 12,8"), {12, 8, 0}));
  auto h = made("Hyperbola FromVertex 6,0 10,0 12,12");
  CHECK(on(h, {12, 12, 0}));
  CHECK(on(h, {6, 0, 0}));
  CHECK_THROWS(run(d, "Hyperbola FromVertex 6,0 10,0 30,5"));
  auto helix = made("Helix 0,0,0 0,0,40 0,5,0 4");
  CHECK(on(helix, {0, 5, 0}));
  CHECK(on(helix, {0, 5, 10}));   // one turn in every 10
  CHECK(on(made("Helix Vertical=Yes 0,0,0 30 Mode=Pitch Pitch=15 5"), {5, 0, 15}));
}

TEST_CASE("Circle has Rhino's other ways: Vertical, AroundCurve, FitPoints, Area, Orientation and Tangent") {
  Document d;
  auto made = [&](const std::string& line) { return d.get(run(d, line)[0])->shape; };
  auto box = [&](const std::string& line) { return geom::boundingBox(made(line), true); };
  const double pi = 3.141592653589793;
  BBox b = box("Circle Vertical 0,0 10,0");
  CHECK(b.size().z == doctest::Approx(20));
  CHECK(b.size().y < 1e-5);
  CHECK(geom::length(made("Circle 0,0 Area 100")) == doctest::Approx(2 * pi * std::sqrt(100 / pi)));
  b = box("Circle 0,0 Orientation 5,0,0 4");
  CHECK(b.size().x < 1e-5);
  CHECK(b.size().z == doctest::Approx(8));
  run(d, "Line 50,0 90,0");
  b = box("Circle AroundCurve 60,0 3");
  CHECK(b.size().x < 1e-5);
  CHECK(b.size().y == doctest::Approx(6));
  std::string pts;
  for (auto p : {"100,10", "110,0", "100,-10", "90,0"}) pts += "#" + std::to_string(run(d, std::string("Point ") + p)[0]) + " ";
  b = box("Circle FitPoints " + pts + "enter");
  CHECK(b.size().x == doctest::Approx(20));
  CHECK(b.center().x == doctest::Approx(100));
  // Two lines at a right angle and a radius: the circle sits in the corner that was picked.
  run(d, "Line 200,0 300,0");
  run(d, "Line 200,0 200,100");
  b = box("Circle Tangent 230,0 200,30 10");
  CHECK(b.center().x == doctest::Approx(210));
  CHECK(b.center().y == doctest::Approx(10));
  // Touching the third side of the triangle too.
  run(d, "Line 300,0 200,100");
  b = box("Circle Tangent 230,0 200,30 250,50");
  CHECK(b.size().x / 2 == doctest::Approx(100 * 100 / (100 + 100 + 100 * std::sqrt(2.0))).epsilon(1e-4));
}

TEST_CASE("Arc Extension goes on from the end of a curve") {
  Document d;
  run(d, "Line 0,0 10,0");
  auto a = run(d, "Arc Extension 10,0 20,10")[0];
  const BBox b = geom::boundingBox(d.get(a)->shape, true);
  CHECK(b.min.x == doctest::Approx(10));
  CHECK(geom::length(d.get(a)->shape) == doctest::Approx(10 * 3.141592653589793 / 2));
  // From the other end it sets off the other way.
  auto other = run(d, "Arc Extension 0,0 -10,10")[0];
  CHECK(geom::boundingBox(d.get(other)->shape, true).max.x == doctest::Approx(0));
}

TEST_CASE("Conics mark their foci, a parabola can be half, a hyperbola both branches, a spiral goes by pitch") {
  Document d;
  CHECK(run(d, "Ellipse 0,0,0 10 6 MarkFoci=Yes").size() == 3);
  const auto whole = run(d, "Parabola 100,0,0 100,5,0 110,5,0 MarkFocus=Yes");
  CHECK(whole.size() == 2);
  d.clearSelection();
  const auto half = run(d, "Parabola 200,0,0 200,5,0 210,5,0 Half=Yes");
  CHECK(geom::length(d.get(half.at(0))->shape) == doctest::Approx(geom::length(d.get(whole.at(0))->shape) / 2).epsilon(0.001));
  CHECK(run(d, "Hyperbola 300,0,0 310,0,0 320,8,0 BothBranches=Yes MarkFoci=Yes").size() == 4);
  const auto pitched = run(d, "Spiral 0,0,0 0,0,30 5 5 1 Pitch=10");
  CHECK(geom::length(d.get(pitched.at(0))->shape) == doctest::Approx(3 * std::hypot(2 * 3.14159265 * 5, 10.0)).epsilon(0.01));
}

TEST_CASE("Length can measure the part of a curve between two points") {
  Document d;
  CommandRegistry r;
  registerBuiltinCommands(r);
  std::string said;
  CommandSession s(d, [&](const std::string& m) { said += m; });
  run(d, "Line 0,0 10,0");
  d.clearSelection();
  s.start("Length Part #1 enter 2,0 6,0");
  CHECK(said.find("between the two points: 4 mm") != std::string::npos);
}

TEST_CASE("Length of a part says no to what is not a curve") {
  for (const std::string make : {"MeshBox 0,0 30,30 20", "Box 0,0 40,30 20", "Sphere 0,0,0 12", "Text 10,10 hello", "Point 5,5,5", "Plane 0,0 50,40"}) {
    CAPTURE(make);
    Document d;
    run(d, make);
    d.clearSelection();
    std::string said;
    CommandSession s(d, [&](const std::string& m) { said += m; });
    s.start("Length Part #1 enter 0,0,0 20,10,0");
    CHECK(said.find("curve") != std::string::npos);
    CHECK(said.find("between the two points") == std::string::npos);
  }
}
