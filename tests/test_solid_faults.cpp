// The faults of the solid tools that the handover list named.
#include <akriti/subd.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRep_Tool.hxx>
#include <Geom_Circle.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>

#include <doctest.h>

#include <algorithm>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
std::string id(ObjectId i) { return "#" + std::to_string(i); }
double volume(Document& d, ObjectId i) { return geom::volume(d.get(i)->shape); }
double area(Document& d, ObjectId i) { return geom::area(d.get(i)->shape); }
BBox box(Document& d, ObjectId i) { return geom::boundingBox(d.get(i)->shape); }
bool inside(Document& d, ObjectId i, const Vec3& p) {
  BRepClass3d_SolidClassifier c(d.get(i)->shape, gp_Pnt(p.x, p.y, p.z), 1e-7);
  return c.State() == TopAbs_IN;
}
// The face, or the edge, whose box has its middle nearest a point.
int nearest(Document& d, ObjectId i, TopAbs_ShapeEnum kind, const Vec3& at) {
  TopTools_IndexedMapOfShape all;
  TopExp::MapShapes(d.get(i)->shape, kind, all);
  int best = 0;
  double bestD = 1e300;
  for (int k = 1; k <= all.Extent(); ++k) {
    const double far = (geom::boundingBox(all(k)).center() - at).length();
    if (far < bestD) bestD = far, best = k;
  }
  return best;
}
int circleEdge(Document& d, ObjectId i, const Vec3& at) { return nearest(d, i, TopAbs_EDGE, at); }
constexpr double kPi = 3.14159265358979323846;
}  // namespace

TEST_CASE("RoundHole inside a curve leaves no slivers across the opening") {
  Document d;
  auto tube = run(d, "Tube 0,0,0 12 10 20")[0];
  REQUIRE(inside(d, tube, {9.2, 4.5, 10}));
  run(d, "RoundHole " + id(tube) + " 10,0,10 5 1");
  CHECK(!inside(d, tube, {9.2, 4.5, 10}));
  CHECK(!inside(d, tube, {10.5, 0, 10}));
  CHECK(inside(d, tube, {-11, 0, 10}));
}

TEST_CASE("MakeHole refuses a hole that stops short of the object") {
  Document d;
  auto b = run(d, "Box 0,0,0 10,10,0 10")[0];
  auto c = run(d, "Circle 5,5,20 2")[0];
  CHECK_THROWS(run(d, "MakeHole " + id(c) + " enter " + id(b) + " 5"));
  CHECK(volume(d, b) == doctest::Approx(1000));
  run(d, "MakeHole " + id(c) + " enter " + id(b) + " 15");
  CHECK(volume(d, b) == doctest::Approx(1000 - kPi * 4 * 5).epsilon(1e-3));
}

TEST_CASE("A hole in one flat surface can be moved and copied") {
  Document d;
  auto p = run(d, "Plane 0,0,0 40,40,0")[0];
  run(d, "RoundHole " + id(p) + " 10,10,0 3 0");
  REQUIRE(area(d, p) == doctest::Approx(1600 - kPi * 9).epsilon(1e-3));
  run(d, "MoveHole " + id(p) + ".e" + std::to_string(circleEdge(d, p, {10, 10, 0})) + " 10,10,0 30,30,0");
  CHECK(area(d, p) == doctest::Approx(1600 - kPi * 9).epsilon(1e-3));
  CHECK(geom::distance(d.get(p)->shape, geom::point({10, 10, 0}).shape) < 1e-6);
  CHECK(geom::distance(d.get(p)->shape, geom::point({30, 30, 0}).shape) == doctest::Approx(3).epsilon(1e-3));
  run(d, "CopyHole " + id(p) + ".e" + std::to_string(circleEdge(d, p, {30, 30, 0})) + " 30,30,0 10,30,0 enter");
  CHECK(area(d, p) == doctest::Approx(1600 - 2 * kPi * 9).epsilon(1e-3));
}

TEST_CASE("WireCut can keep the smaller side") {
  Document d;
  auto b = run(d, "Box 0,0,0 10,10,0 10")[0];
  auto l = run(d, "Line 3,-5,0 3,15,0")[0];
  run(d, "WireCut " + id(l) + " " + id(b) + " enter CPlaneNormal No Yes");
  CHECK(volume(d, b) == doctest::Approx(300));
  CHECK(d.objectIds().size() == 2);
}

TEST_CASE("MoveFace and PushPull: a click gives the distance, names stay, a preselection is no face") {
  Document d;
  auto b = run(d, "Box 0,0,0 10,10,0 10")[0];
  const int top = nearest(d, b, TopAbs_FACE, {5, 5, 10});
  std::vector<std::string> names = d.get(b)->names.faces;
  for (const char* cmd : {"MoveFace", "PushPull"}) {
    d.clearSelection();
    d.select(b);
    CommandSession s(d, [](const std::string&) {});
    s.start(cmd);
    REQUIRE(s.status() == CommandSession::Status::Collecting);
    REQUIRE(s.currentInput()->kind == InputKind::Objects);
    s.feedObjects({faceRef(b, nearest(d, b, TopAbs_FACE, {5, 5, box(d, b).max.z}))});
    if (s.currentInput() && s.currentInput()->kind == InputKind::Objects) s.enter();
    REQUIRE(s.takesClick());
    const double was = box(d, b).max.z;
    s.feedPoint({40, 40, was + 3});
    CHECK(s.status() == CommandSession::Status::Done);
    CHECK(box(d, b).max.z == doctest::Approx(was + 3));
    if (std::string(cmd) == "MoveFace") {
      std::vector<std::string> now = d.get(b)->names.faces;
      std::sort(now.begin(), now.end()), std::sort(names.begin(), names.end());
      CHECK(now == names);
    }
  }
  CHECK(top > 0);
}

TEST_CASE("PlaceHole puts the curve on as drawn, not mirrored") {
  Document d;
  auto b = run(d, "Box 0,0,0 40,40,0 5")[0];
  auto tri = run(d, "Polyline 100,0,0 110,0,0 100,4,0 100,0,0 enter")[0];
  run(d, "PlaceHole " + id(tri) + " 100,0,0 " + id(b) + " 10,10,5 0 0");
  CHECK(!inside(d, b, {12, 11, 2}));
  CHECK(inside(d, b, {12, 9, 2}));
  CHECK(inside(d, b, {8, 11, 2}));
}

TEST_CASE("Boss on a curve inside the solid cuts a hole there") {
  Document d;
  auto b = run(d, "Box 0,0,0 10,10,0 10")[0];
  auto c = run(d, "Circle 5,5,5 2")[0];
  run(d, "Boss " + id(c) + " enter " + id(b) + " 0");
  // From the curve to one face of the box: half its height.
  CHECK(volume(d, b) == doctest::Approx(1000 - kPi * 4 * 5).epsilon(1e-3));
  auto above = run(d, "Circle 2,2,20 1")[0];
  run(d, "Boss " + id(above) + " enter " + id(b) + " 0");
  CHECK(volume(d, b) == doctest::Approx(1000 - kPi * 4 * 5 + kPi * 10).epsilon(1e-3));
}

TEST_CASE("MoveEdge and FoldFace keep a hole the right way round") {
  Document d;
  auto b = run(d, "Box 0,0,0 20,20,0 10")[0];
  run(d, "RoundHole " + id(b) + " 10,10,10 3 0");
  const double hollow = volume(d, b);
  const int edge = nearest(d, b, TopAbs_EDGE, {20, 10, 10});
  // Tilting the drilled face would leave the hole's rim off it: refused.
  CHECK_THROWS(run(d, "MoveEdge " + id(b) + ".e" + std::to_string(edge) + " 20,10,10 20,10,14"));
  CHECK(volume(d, b) == doctest::Approx(hollow));
  run(d, "MoveEdge " + id(b) + ".e" + std::to_string(edge) + " 20,10,10 24,10,10");
  CHECK(BRepCheck_Analyzer(d.get(b)->shape).IsValid());
  CHECK(volume(d, b) > hollow);
  CHECK(!inside(d, b, {10, 10, 5}));
}

TEST_CASE("Pipe with round ends on a tightly bent rail is one sound solid") {
  Document d;
  // A hook: the bend's radius is barely more than the pipe's.
  auto rail = run(d, "InterpCrv 0,0,0 30,0,0 37,4,0 37,10,0 30,14,0 enter")[0];
  auto out = run(d, "Pipe " + id(rail) + " enter Cap=Round 3");
  REQUIRE(out.size() == 1);
  const double len = geom::length(d.get(rail)->shape);
  CHECK(volume(d, out[0]) == doctest::Approx(kPi * 9 * len + 4.0 / 3 * kPi * 27).epsilon(0.01));
}

TEST_CASE("A SubD shown flat still cuts as its smooth form") {
  auto cut = [&](bool flat) {
    Document d;
    auto ball = run(d, "SubDSphere 0,0,0 10")[0];
    if (flat) run(d, "SubDDisplayToggle " + id(ball) + " enter");
    auto box = run(d, "Box -20,-20,0 20,20,0 20")[0];
    auto out = run(d, "BooleanDifference " + id(box) + " enter " + id(ball) + " enter");
    REQUIRE(!out.empty());
    return volume(d, out[0]);
  };
  CHECK(cut(true) == doctest::Approx(cut(false)).epsilon(1e-6));
}

TEST_CASE("MergeCoplanarFace keeps a SubD a SubD") {
  Document d;
  auto plane = run(d, "SubDPlane 0,0 40,30")[0];
  const auto before = d.get(plane)->subd->cage.f.size();
  REQUIRE(before > 1);
  run(d, "MergeAllCoplanarFaces " + id(plane) + " enter");
  REQUIRE(d.get(plane)->subd);
  CHECK(d.get(plane)->subd->cage.f.size() == 1);
}
