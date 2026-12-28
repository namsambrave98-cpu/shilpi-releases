#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include <doctest.h>

using namespace ak;

TEST_CASE("point parsing") {
  Plane cp = Plane::worldXY();
  CHECK(*parsePoint("1,2,3", cp, std::nullopt) == Vec3{1, 2, 3});
  CHECK(*parsePoint("1,2", cp, std::nullopt) == Vec3{1, 2, 0});
  CHECK(*parsePoint("@10,0", cp, Vec3{5, 5, 0}) == Vec3{15, 5, 0});
  auto polar = *parsePoint("@10<90", cp, Vec3{0, 0, 0});
  CHECK(polar.x == doctest::Approx(0).epsilon(1e-9));
  CHECK(polar.y == doctest::Approx(10));
  CHECK_FALSE(parsePoint("abc", cp, std::nullopt).has_value());
}

TEST_CASE("a whole command line runs as one undo step") {
  Document d;
  auto ids = CommandSession::runLine(d, "Box 0,0 100,50 18");
  REQUIRE(ids.size() == 1);
  CHECK(geom::volume(d.get(ids[0])->shape) == doctest::Approx(100 * 50 * 18));
  CHECK(d.undoLabel() == "Box");
}

TEST_CASE("interactive session: prompts, points, Enter") {
  Document d;
  std::string last;
  CommandSession s(d, [&](const std::string& m) { last = m; });
  CHECK(s.start("Polyline") == CommandSession::Status::Collecting);
  CHECK(s.prompt().find("Next point") == 0);
  s.feedPoint({0, 0, 0});
  s.feedPoint({10, 0, 0});
  s.feedText("10,10");
  CHECK(s.enter() == CommandSession::Status::Done);         // one Enter: no closing question
  CHECK(d.objectCount() == 1);
  CHECK(geom::length(d.get(d.objectIds()[0])->shape) == doctest::Approx(20));
  // Enter on an empty line repeats the last command.
  CHECK(s.start("") == CommandSession::Status::Collecting);
  CHECK(s.command()->name == "Polyline");
  s.cancel();
}

TEST_CASE("selection before the command is used as its objects") {
  Document d;
  auto ids = CommandSession::runLine(d, "Circle 0,0 10");
  d.selectOnly(ids);
  auto out = CommandSession::runLine(d, "ExtrudeCrv 5");
  REQUIRE(out.size() == 1);
  CHECK(geom::volume(d.get(out[0])->shape) == doctest::Approx(M_PI * 100 * 5).epsilon(1e-6));
}

TEST_CASE("failed commands leave the document unchanged and report why") {
  Document d;
  std::string msg;
  CHECK_THROWS(CommandSession::runLine(d, "Sphere 0,0,0 -5", Plane::worldXY(), [&](auto& m) { msg = m; }));
  CHECK(d.objectCount() == 0);
  CHECK(msg.find("radius") != std::string::npos);
}

TEST_CASE("a cabinet carcass in typed commands") {
  Document d;
  // Two 18 mm sides, a top, a bottom and a back, then drill a 35 mm hinge cup in a side.
  CommandSession::runLine(d, "Box 0,0,0 18,560 720");
  CommandSession::runLine(d, "Box 582,0,0 600,560 720");
  CommandSession::runLine(d, "Box 18,0,0 582,560 18");
  CommandSession::runLine(d, "Box 18,0,702 582,560 18");
  CommandSession::runLine(d, "Box 18,552,18 582,560 684");
  CHECK(d.objectCount() == 5);
  auto cup = CommandSession::runLine(d, "Cylinder 18,100,100 17.5 -13");
  REQUIRE(cup.size() == 1);
  // Rotate the cup so it drills into the side from its inner face.
  CommandSession::runLine(d, "Rotate #" + std::to_string(cup[0]) + " 18,100,100 0");
  CHECK(d.objectCount() == 6);
  auto all = d.objectIds();
  CommandSession::runLine(d, "Volume all");
  CommandSession::runLine(d, "Schedule");
}

TEST_CASE("command completion") {
  auto& reg = CommandRegistry::instance();
  auto c = reg.complete("bool");
  CHECK(c.size() == 5);  // Union, Difference, Intersection, 2Objects, Split
  CHECK(reg.find("bd") != nullptr);
  CHECK(reg.find("BooleanDifference") == reg.find("difference"));
}

TEST_CASE("a new command starts with no rubber band from the last one") {
  Document d;
  CommandSession s(d, nullptr);
  s.start("Line");
  s.feedPoint({0, 0, 0});
  s.feedPoint({20, 10, 0});
  REQUIRE(s.status() == CommandSession::Status::Done);
  s.start("Line");
  CHECK_FALSE(s.lastPoint().has_value());  // nothing to draw a line from, nothing for ortho to lock to
  s.feedText("@5,0");                      // typed relative input still starts at the last point
  REQUIRE(s.lastPoint().has_value());
  CHECK(*s.lastPoint() == Vec3{25, 10, 0});
  s.cancel();
}

TEST_CASE("Rhino's prefixes before a command and its words") {
  Document d;
  CommandSession::runLine(d, "_Line 0,0 10,0");
  CommandSession::runLine(d, "! _-Line 0,5 10,5");
  CommandSession::runLine(d, "-Circle 0,0 5");
  CHECK(d.objectIds().size() == 3);
  CommandSession::runLine(d, "_Polyline 0,0 1,0 1,1 _Enter");
  CHECK(d.objectIds().size() == 4);
}

TEST_CASE("Pipe: the radius can be shown with a click, from the start of the curve") {
  Document d;
  auto line = CommandSession::runLine(d, "Line 100,50,0 100,50,300");
  CommandSession s(d, [](const std::string&) {});
  d.selectOnly(line);
  CHECK(s.start("Pipe") == CommandSession::Status::Collecting);
  CHECK(s.takesClick());  // no point has been picked, yet a click means something
  CHECK(s.measured({130, 90, 0}).value_or(0) == doctest::Approx(50));
  CHECK(s.preview(Vec3{130, 90, 0}).has_value());
  s.feedPoint({130, 90, 0});
  while (s.status() == CommandSession::Status::Collecting) s.enter();
  REQUIRE(d.lastCreated().size() == 1);
  CHECK(geom::volume(d.get(d.lastCreated()[0])->shape) == doctest::Approx(M_PI * 50 * 50 * 300).epsilon(1e-3));
}
