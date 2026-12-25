// Faults in the curve commands from the handover list.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/modelling.hpp>
#include <akriti/surfaces.hpp>

#include <doctest.h>

#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>

#include <cmath>

using namespace ak;

namespace {
using St = CommandSession::Status;
std::vector<ObjectId> run(Document& d, const std::string& line) {
  d.clearSelection();
  return CommandSession::runLine(d, line);
}
std::string ref(ObjectId id) { return "#" + std::to_string(id); }
int count(const TopoDS_Shape& s, TopAbs_ShapeEnum what) {
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(s, what, m);
  return m.Extent();
}
double len(const Document& d, ObjectId id) { return geom::length(d.get(id)->shape); }
BBox box(const Document& d, ObjectId id) { return geom::boundingBox(d.get(id)->shape, true); }
}  // namespace

TEST_CASE("A shape that fails at its last pick keeps the picks before it") {
  Document d;
  CommandSession s(d);
  s.start("Arc ThroughPoint");
  REQUIRE(s.status() == St::Collecting);
  s.feedPoint({0, 0, 0});
  s.feedPoint({10, 0, 0});
  s.feedPoint({20, 0, 0});  // three points in a line
  CHECK(d.objectCount() == 0);
  REQUIRE(s.status() == St::Collecting);
  CHECK(s.answered() == 2);
  s.feedPoint({5, 5, 0});
  CHECK(s.status() == St::Done);
  CHECK(d.objectCount() == 1);
}

TEST_CASE("A click at the rho prompt of Conic is a point on the curve, not a number") {
  Document d;
  CommandSession s(d);
  s.start("Conic");
  s.feedPoint({0, 0, 0}), s.feedPoint({10, 0, 0}), s.feedPoint({5, 10, 0});
  s.feedPoint({20, 3, 0});   // outside the triangle: no conic goes there
  CHECK(s.status() == St::Collecting);
  s.feedText("0.5");
  CHECK(d.objectCount() == 1);
}

TEST_CASE("Divide by Length does not put two points in one place on a closed curve") {
  Document d;
  run(d, "Rectangle 0,0 10,10");
  CHECK(run(d, "Divide #1 enter Length 10").size() == 4);
}

TEST_CASE("CloseCrv goes on past a closed curve, and MoveEnd moves the end of the last piece") {
  Document d;
  run(d, "Circle 50,50 5");
  run(d, "Polyline 0,0 10,0 10,10 0.5,9 enter No");
  run(d, "CloseCrv #1 #2 enter MoveEnd");
  const TopoDS_Shape s = d.get(2)->shape;
  CHECK(count(s, TopAbs_EDGE) == 3);  // no line was added
  CHECK(geom::length(s) == doctest::Approx(10 + 10 + std::sqrt(200.0)));
}

TEST_CASE("MatchCrvDir takes the reference first") {
  Document d;
  run(d, "Line 0,0 10,0");
  run(d, "Line 10,5 0,5");
  run(d, "MatchCrvDir #1 #2 enter");
  Vec3 a, b, ta, tb;
  mdl::curveEnds(d.get(2)->shape, a, b, ta, tb);
  CHECK(a.x == doctest::Approx(0));
}

TEST_CASE("SubCrv keeps the part across the join of a closed curve, and its pieces") {
  Document d;
  run(d, "Rectangle 0,0 10,10");
  // From the middle of one side to the middle of another, the way the curve runs, across the start.
  run(d, "SubCrv #1 0,5 5,0");
  CHECK(len(d, 1) == doctest::Approx(10));
  CHECK(count(d.get(1)->shape, TopAbs_EDGE) == 2);
}

TEST_CASE("ExtractPt gives control points") {
  Document d;
  const auto c = run(d, "Curve 0,0 5,10 10,0 15,10 enter");
  REQUIRE(!c.empty());
  CHECK(run(d, "ExtractPt " + ref(c[0]) + " enter").size() == 4);
  run(d, "Box 100,0 110,10 10");
  CHECK(run(d, "ExtractPt #" + std::to_string(d.objectIds().back()) + " enter").size() == 8);
}

TEST_CASE("SoftEditCrv keeps corners and reaches the point it is pulled to") {
  Document d;
  run(d, "Polyline 0,0 100,0 100,100 enter No");
  run(d, "SoftEditCrv #1 50,0 50,10");
  const TopoDS_Shape s = d.get(1)->shape;
  CHECK(count(s, TopAbs_EDGE) == 2);
  CHECK(geom::distance(s, geom::point({50, 10, 0}).shape) < 0.05);
  CHECK(geom::distance(s, geom::point({100, 0, 0}).shape) < 1e-6);   // the corner is still there
  CHECK(geom::distance(s, geom::point({100, 100, 0}).shape) < 1e-6);
  CHECK(geom::distance(s, geom::point({0, 0, 0}).shape) < 1e-6);
  CHECK(geom::distance(s, geom::point({20, 0, 0}).shape) < 1e-6);    // further off than it reaches: untouched
}

TEST_CASE("Section goes on past what the plane misses, and gives each loop of its own") {
  Document d;
  run(d, "Box 0,0 10,10 10");
  run(d, "Box 30,0 40,10 10");
  run(d, "Box 0,50 10,60 10");  // the line x = 0..40 at y = 5 misses this one
  const auto out = run(d, "Section all enter -5,5 45,5");
  REQUIRE(out.size() == 2);
  for (auto id : out) CHECK(len(d, id) == doctest::Approx(40));
}

TEST_CASE("Split takes the objects to split first") {
  Document d;
  run(d, "Line 0,0 100,0");
  run(d, "Line 25,-5 25,5");
  std::string said;
  CommandSession s(d, [&](const std::string& m) { said += m + "\n"; });
  d.clearSelection(), d.select(1);
  s.start("Split");
  REQUIRE(s.currentInput());
  CHECK(s.prompt() == "Cutting objects. Enter when done");
  s.feedText("#2"), s.enter();
  INFO(said);
  CHECK(s.status() == St::Done);
  CHECK(d.objectCount() == 3);
  CHECK(d.get(2) != nullptr);  // the cutter stays
}

TEST_CASE("CreateUVCrv lays a surface out at its real size, and ApplyCrv reads it back") {
  Document d;
  run(d, "Circle 0,0 5");
  run(d, "ExtrudeCrv #1 enter 20 No");
  const ObjectId tube = d.objectIds().back();
  const auto flat = run(d, "CreateUVCrv " + ref(tube));
  REQUIRE(!flat.empty());
  BBox b;
  for (auto id : flat) b.add(box(d, id));
  CHECK(b.size().x == doctest::Approx(2 * 3.14159265358979 * 5).epsilon(1e-3));
  CHECK(b.size().y == doctest::Approx(20));
  // A square drawn to size goes round the tube with its corners.
  run(d, "Rectangle 2,2 12,12");
  const ObjectId square = d.objectIds().back();
  const auto on = run(d, "ApplyCrv " + ref(square) + " enter " + ref(tube));
  REQUIRE(on.size() == 1);
  CHECK(len(d, on[0]) == doctest::Approx(40).epsilon(1e-3));
  CHECK(count(d.get(on[0])->shape, TopAbs_EDGE) == 4);
}
