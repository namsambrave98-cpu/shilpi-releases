// Editing commands that the handover list marked High: Trim, Split, BooleanDifference, Revolve, Untrim.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include <doctest.h>

#include <TopAbs.hxx>
#include <TopExp_Explorer.hxx>

#include <string>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) {
  d.clearSelection();
  return CommandSession::runLine(d, l);
}
std::string ref(ObjectId i) { return "#" + std::to_string(i); }
int wires(Document& d, ObjectId id) {
  int n = 0;
  for (TopExp_Explorer w(d.get(id)->shape, TopAbs_WIRE); w.More(); w.Next()) ++n;
  return n;
}
}  // namespace

TEST_CASE("Trim and Split go on past a thing that is not crossed") {
  Document d;
  auto cut = run(d, "Line 0,-10 0,10")[0];
  auto crossed = run(d, "Line -10,0 10,0")[0];
  auto apart = run(d, "Line 20,0 30,0")[0];
  run(d, "Trim " + ref(cut) + " enter 25,0 5,0 enter");
  CHECK(geom::length(d.get(crossed)->shape) == doctest::Approx(10));
  CHECK(geom::length(d.get(apart)->shape) == doctest::Approx(10));
  Document e;
  cut = run(e, "Line 0,-10 0,10")[0];
  crossed = run(e, "Line -10,0 10,0")[0];
  apart = run(e, "Line 20,0 30,0")[0];
  run(e, "Split " + ref(apart) + " " + ref(crossed) + " enter " + ref(cut) + " enter");
  CHECK(e.objectCount() == 4);
}

TEST_CASE("BooleanDifference gives separate pieces, and DeleteInput=No keeps the originals") {
  Document d;
  auto bar = run(d, "Box 0,0 100,10 10")[0];
  auto cutter = run(d, "Box 40,-5 60,15 20")[0];
  run(d, "BooleanDifference " + ref(bar) + " enter " + ref(cutter) + " enter Yes");
  CHECK(d.objectCount() == 2);
  for (auto id : d.objectIds()) CHECK(geom::volume(d.get(id)->shape) == doctest::Approx(4000));
  Document e;
  auto box = run(e, "Box 0,0 10,10 10")[0];
  auto tool = run(e, "Box 5,-5 15,15 20")[0];
  CommandSession s(e);
  e.clearSelection();
  s.start("BooleanDifference " + ref(box) + " enter " + ref(tool) + " enter DeleteInput=No enter");
  REQUIRE(s.status() == CommandSession::Status::Done);
  CHECK(e.objectCount() == 3);
  CHECK(geom::volume(e.get(box)->shape) == doctest::Approx(1000));
}

TEST_CASE("Revolve: Enter at the end of the axis is straight up, and a start angle") {
  Document d;
  auto line = run(d, "Line 10,0,0 10,0,5")[0];
  auto full = run(d, "Revolve " + ref(line) + " 0,0 enter 360")[0];
  CHECK(geom::area(d.get(full)->shape) == doctest::Approx(2 * 3.14159265358979 * 10 * 5));
  auto quarter = run(d, "Revolve " + ref(line) + " 0,0 enter StartAngle 90 90")[0];
  const auto box = geom::boundingBox(d.get(quarter)->shape);
  CHECK(box.max.x == doctest::Approx(0).epsilon(1e-3));   // from +Y round to -X
  CHECK(box.max.y == doctest::Approx(10).epsilon(1e-3));
  CHECK(box.min.x == doctest::Approx(-10).epsilon(1e-3));
}

TEST_CASE("Untrim takes away the trim that is picked and leaves the rest") {
  Document d;
  auto srf = run(d, "Plane 0,0 100,100")[0];
  auto a = run(d, "Circle 30,30 10")[0];
  auto b = run(d, "Circle 70,70 5")[0];
  run(d, "Trim " + ref(a) + " " + ref(b) + " enter 30,30 70,70 enter");
  REQUIRE(wires(d, srf) == 3);
  const double full = 10000, pi = 3.14159265358979;
  // Pick the edge of the small hole.
  int small = -1, n = 0;
  for (TopExp_Explorer e(d.get(srf)->shape, TopAbs_EDGE); e.More(); e.Next(), ++n)
    if (std::abs(geom::length(e.Current()) - 2 * pi * 5) < 0.1) small = n + 1;
  REQUIRE(small > 0);
  run(d, "Untrim " + ref(srf) + ".e" + std::to_string(small) + " enter");
  CHECK(wires(d, srf) == 2);
  CHECK(geom::area(d.get(srf)->shape) == doctest::Approx(full - pi * 100).epsilon(1e-3));
  run(d, "Untrim " + ref(srf) + " enter");
  CHECK(wires(d, srf) == 1);
  CHECK(geom::area(d.get(srf)->shape) == doctest::Approx(full));
  // The trim can be kept as a curve.
  Document e;
  auto plane = run(e, "Plane 0,0 100,100")[0];
  auto ring = run(e, "Circle 30,30 10")[0];
  run(e, "Trim " + ref(ring) + " enter 30,30 enter");
  run(e, "Delete " + ref(ring));
  const auto before = e.objectCount();
  CommandSession s(e);
  e.clearSelection();
  s.start("Untrim KeepTrimObjects=Yes " + ref(plane) + " enter");
  REQUIRE(s.status() == CommandSession::Status::Done);
  CHECK(e.objectCount() > before);
}
