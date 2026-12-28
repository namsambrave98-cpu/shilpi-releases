// Trim and Extend as Rhino runs them: cutting or boundary objects, Enter, one click for each part
// until Enter. Each click acts at once; Enter with nothing picked means every object.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include <string>

#include <doctest.h>

using namespace ak;

namespace {
using Status = CommandSession::Status;
std::string ref(ObjectId id) { return "#" + std::to_string(id); }
ObjectId make(Document& d, const std::string& line) {
  auto ids = CommandSession::runLine(d, line);
  REQUIRE(!ids.empty());
  return ids.front();
}
double len(const Document& d, ObjectId id) { return geom::length(d.get(id)->shape); }
double total(const Document& d) {
  double t = 0;
  for (auto id : d.objectIds()) t += len(d, id);
  return t;
}
// A level line crossed by two upright ones at x = 30 and x = 70.
struct Fence {
  Document d;
  ObjectId line, a, b;
  Fence() {
    line = make(d, "Line 0,0 100,0");
    a = make(d, "Line 30,-10 30,10");
    b = make(d, "Line 70,-10 70,10");
    d.clearSelection();
  }
};
}  // namespace

TEST_CASE("Trim cuts at each click, Undo takes one back, and the run is one undo step") {
  Fence f;
  CommandSession s(f.d);
  s.start("Trim");
  s.feedObjects({f.a, f.b});
  CHECK(s.status() == Status::Collecting);
  s.enter();
  s.feedPick(f.line, {10, 0, 0});
  CHECK(len(f.d, f.line) == doctest::Approx(70));   // at once, with the command still running
  s.feedPick(f.line, {90, 0, 0});
  CHECK(len(f.d, f.line) == doctest::Approx(40));
  CHECK(s.applied() == 2);
  CHECK(s.takeBack());
  CHECK(len(f.d, f.line) == doctest::Approx(70));
  s.feedPick(f.line, {90, 0, 0});
  s.enter();
  CHECK(s.status() == Status::Done);
  REQUIRE(f.d.undo());
  CHECK(len(f.d, f.line) == doctest::Approx(100));
  REQUIRE(f.d.redo());
  CHECK(len(f.d, f.line) == doctest::Approx(40));
}

TEST_CASE("Trim: Enter with nothing picked makes every visible object a cutter, and Esc keeps the cuts") {
  Fence f;
  CommandSession s(f.d);
  s.start("Trim");
  s.enter();
  REQUIRE(s.currentInput());
  REQUIRE(s.currentInput()->onPick);
  s.feedPick(f.line, {50, 0, 0});
  CHECK(total(f.d) == doctest::Approx(100));   // the two ends of the line (60) and the two uprights (40)
  CHECK(f.d.objectCount() == 4);
  s.cancel();
  CHECK(total(f.d) == doctest::Approx(100));
  REQUIRE(f.d.undo());
  CHECK(total(f.d) == doctest::Approx(140));
}

TEST_CASE("Trim: a double-click at the cutter prompt trims straight away") {
  Fence f;
  CommandSession s(f.d);
  s.start("Trim");
  s.pickObjects({f.line});   // the first click of the double-click
  REQUIRE(s.quickPick(f.line, {50, 0, 0}));
  CHECK(total(f.d) == doctest::Approx(100));
  CHECK(s.status() == Status::Collecting);
  s.enter();
  CHECK(s.status() == Status::Done);
}

TEST_CASE("Trim: Shift+click carries a curve on to the cutting objects") {
  Document d;
  const auto line = make(d, "Line 0,0 40,0"), wall = make(d, "Line 60,-10 60,10");
  d.clearSelection();
  CommandSession s(d);
  s.start("Trim");
  s.feedObjects({wall});
  s.enter();
  s.setShift(true);
  s.feedPick(line, {39, 0, 0});
  s.enter();
  CHECK(len(d, line) == doctest::Approx(60));
}

TEST_CASE("Trim with ApparentIntersections cuts what only crosses in the view") {
  Document d;
  const auto line = make(d, "Line 0,0,0 100,0,0"), over = make(d, "Line 50,-10,20 50,10,20");
  CHECK_THROWS(CommandSession::runLine(d, "Trim " + ref(over) + " enter 80,0 enter"));
  CommandSession::runLine(d, "Trim " + ref(over) + " enter ApparentIntersections=Yes 80,0 enter");
  CHECK(len(d, line) == doctest::Approx(50));
}

TEST_CASE("Extend: boundaries, Enter, then one click for each end") {
  Document d;
  const auto line = make(d, "Line 40,0 60,0"), left = make(d, "Line 0,-10 0,10"), right = make(d, "Line 100,-10 100,10");
  d.clearSelection();
  CommandSession s(d);
  s.start("Extend");
  s.feedObjects({left, right});
  s.enter();
  s.feedPick(line, {59, 0, 0});
  CHECK(len(d, line) == doctest::Approx(60));   // at once
  s.feedPick(line, {41, 0, 0});
  CHECK(len(d, line) == doctest::Approx(100));
  s.takeBack();
  CHECK(len(d, line) == doctest::Approx(60));
  s.enter();
  CHECK(s.status() == Status::Done);
}

TEST_CASE("Extend: Enter for every object, Shift+click to trim, and a typed length") {
  Fence f;
  const auto stub = make(f.d, "Line 80,5 90,5"), wall = make(f.d, "Line 98,0 98,20");
  f.d.clearSelection();
  CommandSession s(f.d);
  s.start("Extend");
  s.enter();
  s.feedPick(stub, {89, 5, 0});
  CHECK(len(f.d, stub) == doctest::Approx(18));
  s.setShift(true);
  s.feedPick(f.line, {99, 0, 0});
  s.setShift(false);
  CHECK(len(f.d, f.line) == doctest::Approx(98));   // trimmed back to the nearest object, the wall
  s.enter();
  CommandSession t(f.d);
  f.d.clearSelection();
  t.start("Extend");
  t.feedText("5");
  REQUIRE(t.currentInput());
  REQUIRE(t.currentInput()->onPick);
  t.feedPick(wall, {98, 19, 0});
  t.feedPick(wall, {98, 24, 0});
  t.enter();
  CHECK(len(f.d, wall) == doctest::Approx(30));
}
