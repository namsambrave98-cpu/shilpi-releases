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

TEST_CASE("Project: points, Loose, DeleteInput and OutputLayer") {
  Document d;
  auto srf = run(d, "Plane 0,0 100,100")[0];
  run(d, "Layer Marks");
  auto line = run(d, "Line 10,10,20 60,10,20")[0];
  auto point = run(d, "Point 50,50,30")[0];
  auto made = run(d, "Project " + ref(line) + " " + ref(point) + " enter " + ref(srf) + " enter");
  REQUIRE(made.size() == 2);
  for (auto id : made) CHECK(std::abs(geom::boundingBox(d.get(id)->shape).center().z) < 1e-6);
  CHECK(d.get(line));
  CommandSession s(d);
  d.clearSelection();
  s.start("Project " + ref(line) + " enter DeleteInput=Yes OutputLayer=Input Loose=Yes " + ref(srf) + " enter");
  REQUIRE(s.status() == CommandSession::Status::Done);
  CHECK_FALSE(d.get(line));
  REQUIRE(s.lastCreated().size() == 1);
  const auto o = d.get(s.lastCreated()[0]);
  CHECK(geom::length(o->shape) == doctest::Approx(50));
  CHECK(std::abs(geom::boundingBox(o->shape).center().z) < 1e-6);
}

TEST_CASE("Pull moves a point to the nearest place; Rebuild can keep the original") {
  Document d;
  auto ball = run(d, "Sphere 0,0,0 10")[0];
  auto point = run(d, "Point 30,0,0")[0];
  auto on = run(d, "Pull " + ref(point) + " enter " + ref(ball))[0];
  CHECK((geom::boundingBox(d.get(on)->shape).center() - Vec3{10, 0, 0}).length() < 1e-6);
  auto circle = run(d, "Circle 50,50 10")[0];
  std::string said;
  CommandSession s(d, [&](const std::string& m) { said += m + "\n"; });
  d.clearSelection();
  const auto before = d.objectCount();
  s.start("Rebuild " + ref(circle) + " enter DeleteInput=No 16 3");
  REQUIRE(s.status() == CommandSession::Status::Done);
  CHECK(d.objectCount() == before + 1);
  CHECK(said.find("Largest deviation 0.") != std::string::npos);
}

TEST_CASE("CrvSeam takes several curves; InterpCrvOnSrf can close") {
  Document d;
  auto a = run(d, "Circle 0,0 10")[0];
  auto b = run(d, "Circle 0,0,20 5")[0];
  d.selectOnly({a, b});
  CommandSession s(d);
  s.start("CrvSeam 0,30");
  REQUIRE(s.status() == CommandSession::Status::Done);
  CHECK(s.lastCreated().size() == 2);
  auto srf = run(d, "Plane 0,0 100,100")[0];
  CommandSession t(d);
  d.clearSelection();
  t.start("InterpCrvOnSrf " + ref(srf) + " Closed=Yes 20,20 60,20 40,60 enter");
  REQUIRE(t.status() == CommandSession::Status::Done);
  const auto curve = d.get(t.lastCreated().at(0))->shape;
  CHECK(geom::length(curve) > 120);
}

TEST_CASE("Mesh booleans take solids; Split at picked points; Taper Flat and Infinite") {
  Document d;
  auto a = run(d, "Box 0,0 10,10 10")[0];
  auto b = run(d, "Box 5,-5 15,15 20")[0];
  auto out = run(d, "MeshBooleanDifference " + ref(a) + " enter " + ref(b) + " enter");
  REQUIRE(out.size() == 1);
  CHECK(d.get(out[0])->kind() == GeomKind::Mesh);
  CHECK(geom::boundingBox(d.get(out[0])->shape).max.x == doctest::Approx(5));
  Document e;
  auto line = run(e, "Line 0,0 30,0")[0];
  CommandSession s(e);
  e.clearSelection();
  s.start("Split " + ref(line) + " enter Point 10,0 20,0 enter");
  REQUIRE(s.status() == CommandSession::Status::Done);
  CHECK(e.objectCount() == 3);
  for (auto id : e.objectIds()) CHECK(geom::length(e.get(id)->shape) == doctest::Approx(10));
  Document f;
  auto box = run(f, "Box -5,-5,0 5,5,0 10")[0];
  CommandSession t(f);
  f.clearSelection();
  t.start("Taper " + ref(box) + " enter 0,0,0 0,0,10 10 Flat=Yes 5 No");
  REQUIRE(t.status() == CommandSession::Status::Done);
  // Flat round an upright axis: only the x size narrows towards the top.
  CHECK(geom::volume(f.get(box)->shape) == doctest::Approx(10 * 10 * (10 + 5) / 2.0).epsilon(1e-3));
}

TEST_CASE("Untrim AllSimilar takes every hole of the picked size") {
  Document d;
  auto srf = run(d, "Plane 0,0 100,100")[0];
  auto a = run(d, "Circle 20,20 5")[0];
  auto b = run(d, "Circle 70,70 5")[0];
  auto big = run(d, "Circle 70,20 12")[0];
  run(d, "Trim " + ref(a) + " " + ref(b) + " " + ref(big) + " enter 20,20 70,70 70,20 enter");
  REQUIRE(wires(d, srf) == 4);
  int small = -1, n = 0;
  for (TopExp_Explorer e(d.get(srf)->shape, TopAbs_EDGE); e.More(); e.Next(), ++n)
    if (small < 0 && std::abs(geom::length(e.Current()) - 10 * 3.14159265358979) < 0.1) small = n + 1;
  REQUIRE(small > 0);
  run(d, "Untrim " + ref(srf) + ".e" + std::to_string(small) + " AllSimilar=Yes enter");
  CHECK(wires(d, srf) == 2);
}
