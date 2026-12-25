// Faults found by reading the solids, booleans and prompts against Rhino's behaviour: geometry that
// was lost, shapes on the wrong plane, radii measured from the wrong place, slips that acted as Enter.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include <doctest.h>

#include <TopExp_Explorer.hxx>

#include <cmath>

using namespace ak;

namespace {
using St = CommandSession::Status;
constexpr double kPi = 3.14159265358979323846;

std::vector<ObjectId> run(Document& d, const std::string& line) {
  d.clearSelection();
  return CommandSession::runLine(d, line);
}
int faces(const Document& d, ObjectId id) {
  int n = 0;
  for (TopExp_Explorer f(d.get(id)->shape, TopAbs_FACE); f.More(); f.Next()) ++n;
  return n;
}
double vol(const Document& d, ObjectId id) { return geom::volume(d.get(id)->shape); }
double area(const Document& d, ObjectId id) { return geom::area(d.get(id)->shape); }
BBox box(const Document& d, ObjectId id) { return geom::boundingBox(d.get(id)->shape, true); }
std::string ref(ObjectId id) { return "#" + std::to_string(id); }
// The face whose middle is nearest a point.
std::string face(const Document& d, ObjectId id, const Vec3& near) {
  double best = 1e300;
  std::string r;
  for (int i = 1; i <= faces(d, id); ++i)
    if (const double q = (geom::centroid(shapeOfRef(d, faceRef(id, i))) - near).length(); q < best) best = q, r = ref(id) + ".f" + std::to_string(i);
  return r;
}
}  // namespace

TEST_CASE("PushPull on an open polysurface keeps its other faces") {
  Document d;
  run(d, "Plane 0,0 10,10"), run(d, "Plane 10,0 20,10"), run(d, "Join all enter");
  const ObjectId j = d.objectIds()[0];
  REQUIRE(faces(d, j) == 2);
  run(d, "PushPull " + face(d, j, {5, 5, 0}) + " 5");
  CHECK(d.get(j)->kind() == GeomKind::PolySurface);
  CHECK(faces(d, j) == 6);  // the other face, four walls and the face itself
  CHECK(area(d, j) == doctest::Approx(100 + 4 * 50 + 100));

  // A box without a floor made lower: the walls get shorter, with nothing doubled.
  Document b;
  run(b, "Box 0,0 10,10 10");
  run(b, "ExtractSrf " + face(b, b.objectIds()[0], {5, 5, 0}) + " enter");
  ObjectId open = 0;
  for (auto id : b.objectIds())
    if (faces(b, id) == 5) open = id;
  REQUIRE(open != 0);
  run(b, "PushPull " + face(b, open, {5, 5, 10}) + " -4");
  CHECK(faces(b, open) == 5);
  CHECK(area(b, open) == doctest::Approx(100 + 4 * 60));
}

TEST_CASE("Booleans that would leave nothing, or change nothing, change nothing") {
  for (const char* line : {"BooleanIntersection #1 #2", "BooleanDifference #1 enter #2 enter Yes", "BooleanUnion #1 #2 enter",
                           "BooleanSplit #1 enter #2 enter Yes", "Boolean2Objects #1 #2 Intersection", "Boolean2Objects #1 #2 FirstMinusSecond"}) {
    CAPTURE(line);
    Document d;
    run(d, "Box 0,0 10,10 10"), run(d, "Box 50,0 60,10 10");
    CHECK_THROWS_AS(run(d, line), GeometryError);
    REQUIRE(d.objectCount() == 2);
    CHECK(vol(d, 1) == doctest::Approx(1000));
    CHECK(vol(d, 2) == doctest::Approx(1000));
  }
  Document d;  // the cutter covers the whole box
  run(d, "Box 0,0 10,10 10"), run(d, "Box -5,-5,-5 15,15,-5 20");
  CHECK_THROWS_AS(run(d, "BooleanDifference #1 enter #2 enter Yes"), GeometryError);
  CHECK(d.objectCount() == 2);
  CHECK(vol(d, 1) == doctest::Approx(1000));
  // One of two is reached: that one is cut, the other stays, and the cutter is used up.
  Document m;
  run(m, "Box 0,0 10,10 10"), run(m, "Box 50,0 60,10 10"), run(m, "Box 5,-5,-5 20,15,-5 20");
  run(m, "BooleanDifference #1 #2 enter #3 enter Yes");
  CHECK(m.objectCount() == 2);
  CHECK(vol(m, 1) == doctest::Approx(500));
  CHECK(vol(m, 2) == doctest::Approx(1000));
}

TEST_CASE("BooleanSplit cuts a solid with an open surface") {
  Document d;
  run(d, "Box 0,0 10,10 10"), run(d, "Plane -5,-5,4 15,15,4");
  const auto out = run(d, "BooleanSplit #1 enter #2 enter No");
  REQUIRE(out.size() == 2);
  CHECK(std::min(vol(d, out[0]), vol(d, out[1])) == doctest::Approx(400));
  CHECK(std::max(vol(d, out[0]), vol(d, out[1])) == doctest::Approx(600));
  Document s;  // a surface that stops inside does not split
  run(s, "Box 0,0 10,10 10"), run(s, "Plane -5,-5,4 5,15,4");
  CHECK_THROWS_AS(run(s, "BooleanSplit #1 enter #2 enter Yes"), GeometryError);
  CHECK(s.objectCount() == 2);
  CHECK(vol(s, 1) == doctest::Approx(1000));
}

TEST_CASE("A shape stays on the plane of its first pick when a later click is in another view") {
  Document d;
  CommandSession s(d);
  s.setScripted(true);
  auto top = [&](const Vec3& p) { s.cplane = Plane::worldXY(), s.feedPoint(p); };
  auto front = [&](const Vec3& p) { s.cplane = Plane::worldXZ(), s.feedPoint(p); };
  auto begin = [&](const char* name) { d.clearSelection(), s.cplane = Plane::worldXY(), s.start(name); };
  begin("Box"), top({0, 0, 0}), top({10, 20, 0}), front({10, 0, 30});
  REQUIRE(s.status() == St::Done);
  CHECK((box(d, s.lastCreated()[0]).max - Vec3{10, 20, 30}).length() < 1e-3);
  begin("Cylinder"), top({0, 0, 0}), top({10, 0, 0}), front({0, 0, 25});
  REQUIRE(s.status() == St::Done);
  CHECK((box(d, s.lastCreated()[0]).size() - Vec3{20, 20, 25}).length() < 1e-2);
  begin("Pyramid"), top({0, 0, 0}), top({10, 0, 0}), s.feedText("4"), front({0, 0, 15});
  REQUIRE(s.status() == St::Done);
  CHECK(box(d, s.lastCreated()[0]).size().z == doctest::Approx(15).epsilon(1e-3));
  begin("Rectangle"), top({0, 0, 0}), front({10, 20, 0});
  REQUIRE(s.status() == St::Done);
  CHECK((box(d, s.lastCreated()[0]).max - Vec3{10, 20, 0}).length() < 1e-3);
}

TEST_CASE("A clicked second radius is measured from the centre") {
  Document d;
  CommandSession s(d);
  s.setScripted(true);
  s.start("Tube");
  for (const Vec3& p : {Vec3{0, 0, 0}, Vec3{10, 0, 0}, Vec3{8, 0, 0}}) s.feedPoint(p);
  s.feedText("20");
  REQUIRE(s.status() == St::Done);
  CHECK(vol(d, s.lastCreated()[0]) == doctest::Approx(kPi * (100 - 64) * 20));
  d.clearSelection();
  s.start("Tube 2Point");  // the diameter from -10 to 10
  for (const Vec3& p : {Vec3{-10, 0, 0}, Vec3{10, 0, 0}, Vec3{8, 0, 0}}) s.feedPoint(p);
  s.feedText("20");
  REQUIRE(s.status() == St::Done);
  CHECK(vol(d, s.lastCreated()[0]) == doctest::Approx(kPi * (100 - 64) * 20));
  d.clearSelection();
  s.start("TruncatedCone");
  for (const Vec3& p : {Vec3{0, 0, 0}, Vec3{10, 0, 0}}) s.feedPoint(p);
  s.feedText("30");
  s.feedPoint({4, 0, 30});
  REQUIRE(s.status() == St::Done);
  CHECK(vol(d, s.lastCreated()[0]) == doctest::Approx(kPi * 30 / 3 * (100 + 40 + 16)));
  d.clearSelection();
  s.start("Ellipsoid");
  for (const Vec3& p : {Vec3{0, 0, 0}, Vec3{20, 0, 0}, Vec3{0, 10, 0}, Vec3{0, 0, 5}}) s.feedPoint(p);
  REQUIRE(s.status() == St::Done);
  CHECK((box(d, s.lastCreated()[0]).size() - Vec3{40, 20, 10}).length() < 0.05);
  // The tube of a torus still goes from the ring.
  d.clearSelection();
  s.start("Torus");
  for (const Vec3& p : {Vec3{0, 0, 0}, Vec3{10, 0, 0}, Vec3{12, 0, 0}}) s.feedPoint(p);
  REQUIRE(s.status() == St::Done);
  CHECK(vol(d, s.lastCreated()[0]) == doctest::Approx(2 * kPi * kPi * 10 * 4));
}

TEST_CASE("Lines leaves out a point clicked twice") {
  Document d;
  CHECK(run(d, "Lines 0,0 10,0 10,0 10,10 enter").size() == 2);
  CHECK_THROWS_AS(run(d, "Lines 5,5 5,5 enter"), GeometryError);
  CHECK(d.objectCount() == 2);
}

TEST_CASE("Scripted sessions neither take nor leave remembered options") {
  forgetRememberedOptions();
  Document d;
  run(d, "Box 0,0 10,10 10");
  d.clearSelection();
  CommandSession user(d);
  user.start("Move #1 enter Vertical=Yes 0,0,0 0,0,5");
  REQUIRE(user.status() == St::Done);
  {
    CommandSession drag(d);  // as dragging, nudging and the gumball do it
    drag.setScripted(true);
    d.selectOnly({1});
    drag.start("Move");
    drag.feedPoint({0, 0, 0});
    drag.feedPoint({7, 0, 0});
    REQUIRE(drag.status() == St::Done);
    CHECK((box(d, 1).min - Vec3{7, 0, 5}).length() < 1e-3);
  }
  d.selectOnly({1});
  user.start("Move");
  bool vertical = false;
  for (auto& o : user.options())
    if (o.name == "Vertical") vertical = o.value == "Yes";
  CHECK(vertical);  // the person's own choice is still there
  user.cancel();
  forgetRememberedOptions();
}

TEST_CASE("A slip at a prompt is said so and is not an Enter") {
  Document d;
  run(d, "Box 0,0 10,10 10"), run(d, "Box 50,0 60,10 10");
  d.clearSelection();
  std::string said;
  CommandSession s(d, [&](const std::string& m) { said = m; });
  s.start("Polyline 0,0 10,0");
  for (const char* slip : {"10,,5", "SelCrv", "History Yes Yes"}) {
    CAPTURE(slip);
    said.clear();
    s.feedText(slip);
    CHECK_FALSE(said.empty());
    REQUIRE(s.status() == St::Collecting);
    CHECK(s.pendingPoints().size() == 2);
  }
  s.feedText("10,10");
  CHECK(s.pendingPoints().size() == 3);
  s.feedText("Yes");  // the answer to "Close it" still ends the points
  REQUIRE(s.status() == St::Done);
  CHECK(geom::length(d.get(s.lastCreated()[0])->shape) == doctest::Approx(20 + std::sqrt(200.0)));

  d.clearSelection();
  s.start("BooleanDifference #1");
  s.feedText("SelCrv");
  REQUIRE(s.status() == St::Collecting);
  CHECK(s.answered() == 0);
  CHECK(s.pendingObjects().size() == 1);
  s.cancel();

  // A name is any word: typed alone it waits for Enter, on a whole line it follows the objects.
  d.clearSelection();
  s.start("SetObjectName #1");
  s.feedText("SelCrv");
  CHECK(s.status() == St::Collecting);
  s.enter();
  s.feedText("Lid");
  REQUIRE(s.status() == St::Done);
  CHECK(d.get(1)->name == "Lid");
  run(d, "SetObjectName #2 Side");
  CHECK(d.get(2)->name == "Side");
}
