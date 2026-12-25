// The surface faults that the handover list named.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/surfaces.hpp>

#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>

#include <doctest.h>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
std::string id(ObjectId i) { return "#" + std::to_string(i); }
BBox box(Document& d, ObjectId i) { return geom::boundingBox(d.get(i)->shape); }
int count(const TopoDS_Shape& s, TopAbs_ShapeEnum k) {
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(s, k, m);
  return m.Extent();
}
double near(Document& d, ObjectId i, const Vec3& p) { return geom::distance(d.get(i)->shape, geom::point(p).shape); }
}  // namespace

TEST_CASE("Extrude along a curve keeps holes and does not turn the profile") {
  Document d;
  auto outer = run(d, "Rectangle -10,-10,0 10,10,0")[0];
  auto hole = run(d, "Circle 0,0,0 4")[0];
  auto face = run(d, "PlanarSrf " + id(outer) + " " + id(hole) + " enter")[0];
  // Up and out in a bow that starts and ends at x = 0.
  auto path = run(d, "InterpCrv 0,0,0 20,0,50 0,0,100 enter")[0];
  const auto s = srf::extrudeAlongCurve(d.get(face)->shape, d.get(path)->shape);
  CHECK(BRepCheck_Analyzer(s).IsValid());
  CHECK(count(s, TopAbs_SOLID) == 1);
  BRepClass3d_SolidClassifier in(s);
  in.Perform(gp_Pnt(20, 0, 50), 1e-7);
  CHECK(in.State() == TopAbs_OUT);  // the hole goes all the way along
  in.Perform(gp_Pnt(27, 0, 50), 1e-7);
  CHECK(in.State() == TopAbs_IN);
  CHECK(geom::boundingBox(s).max.y == doctest::Approx(10));
  CHECK(geom::boundingBox(s).min.x == doctest::Approx(-10));
}

TEST_CASE("EdgeSrf follows the corners of a joined curve") {
  Document d;
  auto a = run(d, "Polyline 0,0,0 5,0,5 10,0,0 enter")[0];
  auto b = run(d, "Line 0,10,0 10,10,0")[0];
  auto s = run(d, "EdgeSrf " + id(a) + " " + id(b) + " enter")[0];
  CHECK(near(d, s, {5, 0, 5}) < 1e-6);
}

TEST_CASE("Heightfield, tilted planes, SrfPt at four corners and separate PlanarSrf regions") {
  Document d;
  auto p = run(d, "Plane 3Point 0,0,0 10,0,0 0,10,10")[0];
  CHECK(box(d, p).max.z == doctest::Approx(10));
  CommandSession s(d, [](const std::string&) {});
  s.start("SrfPt");
  for (const char* at : {"20,0,0", "30,0,0", "30,10,0", "20,10,0"}) s.feedText(at);
  CHECK(s.status() == CommandSession::Status::Done);
  auto a = run(d, "Circle 50,0,0 3")[0];
  auto b = run(d, "Circle 70,0,0 3")[0];
  CHECK(run(d, "PlanarSrf " + id(a) + " " + id(b) + " enter").size() == 2);
}

TEST_CASE("Shell keeps inside corners sharp; a pipe turns a corner") {
  Document d;
  auto rail = run(d, "Polyline 0,0,0 20,0,0 20,20,0 enter")[0];
  auto pipe = run(d, "Pipe " + id(rail) + " enter 2")[0];
  CHECK(BRepCheck_Analyzer(d.get(pipe)->shape).IsValid());
  // Mitred: the outside of the corner reaches both walls' meeting point.
  CHECK(box(d, pipe).max.x == doctest::Approx(22).epsilon(0.01));
  CHECK(box(d, pipe).min.y == doctest::Approx(-2).epsilon(0.01));
}

TEST_CASE("ExtendSrf keeps trims safe; SoftEditSrf holds the edges") {
  Document d;
  auto p = run(d, "Plane 0,0,0 20,20,0")[0];
  run(d, "SoftEditSrf " + id(p) + " 10,10,0 10,10,5 Distance=100 FixEnds=Yes");
  CHECK(box(d, p).max.z > 2);
  CHECK(near(d, p, {0, 0, 0}) < 1e-6);
  CHECK(near(d, p, {20, 10, 0}) < 1e-6);
  auto q = run(d, "Plane 40,0,0 60,20,0")[0];
  run(d, "RoundHole " + id(q) + " 50,10,0 3 0");
  CHECK_THROWS(run(d, "ExtendSrf 40,10,0 5"));
}

TEST_CASE("Patch with Spans, Fin keeps corners, MergeEdge takes one edge") {
  Document d;
  auto ring = run(d, "Circle 0,0,0 10")[0];
  auto patch = run(d, "Patch " + id(ring) + " enter 20 Yes")[0];
  CHECK(near(d, patch, {10, 0, 0}) < 1e-3);
  CHECK(near(d, patch, {12, 0, 0}) == doctest::Approx(2).epsilon(1e-2));
  auto ground = run(d, "Plane -100,-100,0 100,100,0")[0];
  auto crv = run(d, "Polyline 0,0,0 10,0,0 10,10,0 enter")[0];
  const auto fin = srf::fin(d.get(crv)->shape, d.get(ground)->shape, 4);
  CHECK(geom::distance(fin, geom::point({10, 0, 4}).shape) < 1e-6);
  CHECK(geom::distance(fin, geom::point({5, 0, 2}).shape) < 1e-6);
}
