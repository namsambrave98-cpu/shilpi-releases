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
