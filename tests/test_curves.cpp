#include <akriti/commands.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/surfaces.hpp>
#include <doctest.h>

#include <BRepAdaptor_Curve.hxx>
#include <Geom_BSplineCurve.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <cmath>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& line, std::string* said = nullptr) {
  return CommandSession::runLine(d, line, Plane::worldXY(), [said](const std::string& s) {
    if (said) *said = s;
  });
}
double len(const Document& d, ObjectId id) { return geom::length(d.get(id)->shape); }
double total(const Document& d) {
  double l = 0;
  for (auto id : d.objectIds()) l += len(d, id);
  return l;
}
constexpr double kPi = 3.14159265358979323846;
}  // namespace

TEST_CASE("Fillet, Chamfer and Connect between two curves") {
  Document d;
  run(d, "Line 0,0 40,0"), run(d, "Line 50,10 50,60");   // they would meet at 50,0
  run(d, "Connect #1@20,0,0 #2@50,40,0");
  CHECK(len(d, 1) == doctest::Approx(50)); CHECK(len(d, 2) == doctest::Approx(60));
  auto made = run(d, "Fillet Radius=10 #1@20,0,0 #2@50,40,0");
  REQUIRE(made.size() == 3);
  CHECK(len(d, 1) == doctest::Approx(40)); CHECK(len(d, 2) == doctest::Approx(50));
  CHECK(len(d, made[2]) == doctest::Approx(10 * kPi / 2));
  d.undo();
  made = run(d, "Fillet Radius=5 Join=Yes #1@20,0,0 #2@50,40,0");
  REQUIRE(made.size() == 1);
  CHECK(d.objectCount() == 1);
  CHECK(len(d, 1) == doctest::Approx(45 + 55 + 5 * kPi / 2));

  Document e;
  run(e, "Line 0,0 100,0"), run(e, "Line 50,-50 50,50");   // crossing: the picked sides stay
  run(e, "Chamfer Distance1=10 Distance2=20 #1@80,0,0 #2@50,30,0");
  CHECK(len(e, 1) == doctest::Approx(40)); CHECK(len(e, 2) == doctest::Approx(30)); CHECK(len(e, 3) == doctest::Approx(std::hypot(10, 20)));

  // A line and an arc, checked by the arc touching both.
  Document f;
  run(f, "Line -60,0 60,0"), run(f, "Circle 0,30 30.001 "), run(f, "Line 40,-40 40,40");
  auto k = run(f, "Fillet Radius=8 #1@-50,0,0 #3@40,-30,0");
  REQUIRE(k.size() == 3);
  CHECK(len(f, k[2]) == doctest::Approx(8 * kPi / 2));
  Document g;
  run(g, "Arc ThroughPoint 0,0 10,20 40,30"), run(g, "Line 60,0 60,80");
  auto m = run(g, "Fillet Radius=6 #1@10,20,0 #2@60,70,0");
  REQUIRE(m.size() == 3);
  CHECK(geom::distance(g.get(m[2])->shape, g.get(1)->shape) < 1e-6);
  CHECK(geom::distance(g.get(m[2])->shape, g.get(2)->shape) < 1e-6);
  // A corner of one polyline.
  Document h;
  run(h, "Polyline 0,0 50,0 50,50 100,50 enter");
  run(h, "Fillet Radius=10 #1@45,0,0 #1@45,0,0");
  CHECK(len(h, 1) == doctest::Approx(150 - 20 + 10 * kPi / 2));
  run(h, "FilletCorners #1 enter 5");
  CHECK(len(h, 1) == doctest::Approx(150 - 20 + 10 * kPi / 2 - 10 + 5 * kPi / 2));
}

TEST_CASE("FilletCorners rounds closed shapes, in space too") {
  Document d;
  run(d, "Rectangle 0,0 100,60");
  std::string said;
  run(d, "FilletCorners all enter 10", &said);
  CHECK(said == "4 corners rounded");
  CHECK(len(d, 1) == doctest::Approx(320 - 80 + 20 * kPi));
  CHECK(drafting::isClosed(d.get(1)->shape));
  Document e;
  run(e, "Polyline 0,0,0 30,0,0 30,30,0 30,30,30 enter");
  run(e, "FilletCorners all enter 5", &said);
  CHECK(said == "2 corners rounded");
  CHECK(len(e, 1) == doctest::Approx(90 - 20 + 5 * kPi));
}

TEST_CASE("Extend by length, to a point and to objects") {
  Document d;
  run(d, "Line 0,0 10,0"), run(d, "Line 30,-50 30,50");
  run(d, "Extend 10,0 5");
  CHECK(len(d, 1) == doctest::Approx(15));
  run(d, "Extend ToObjects=Yes #2 enter 15,0");
  CHECK(len(d, 1) == doctest::Approx(30));
  run(d, "Extend 0,0 -10");
  CHECK(len(d, 1) == doctest::Approx(20));
  Document e;
  run(e, "Arc ThroughPoint 0,0 10,10 20,0");
  run(e, "Extend 20,0 5");             // an arc goes on as one
  Vec3 c, on;
  double r = 0;
  CHECK(len(e, 1) == doctest::Approx(10 * kPi + 5));
  run(e, "Extend Type=Line 0,0 7");
  CHECK(len(e, 1) == doctest::Approx(10 * kPi + 12));
  (void)c, (void)on, (void)r;
}

TEST_CASE("Curves from curves") {
  Document d;
  std::string said;
  run(d, "Line 0,0 100,0"), run(d, "Line 0,40 100,40");
  auto t = run(d, "TweenCurves Number=3 #1 #2 Accept");
  REQUIRE(t.size() == 3);
  CHECK(geom::boundingBox(d.get(t[1])->shape).max.y == doctest::Approx(20));
  Document e;
  run(e, "Circle 0,0 10"), run(e, "Circle 0,0 20");
  auto m = run(e, "TweenCurves Number=1 #1 #2 Accept");
  CHECK(len(e, m[0]) == doctest::Approx(30 * kPi).epsilon(1e-6));
  m = run(e, "TweenCurves Number=1 MatchMethod=SamplePoints #1 #2 Accept");
  CHECK(len(e, m[0]) == doctest::Approx(30 * kPi).epsilon(1e-3));

  Document p;
  auto q = run(p, "Parabola3Pt 0,0 40,0 20,10");
  CHECK(geom::distance(p.get(q[0])->shape, geom::point({20, 10, 0}).shape) < 1e-9);
  run(p, "InterpCrv 0,50 30,70 60,50 90,70 enter");
  const double was = len(p, 2);
  run(p, "ContinueInterpCrv 90,70 120,40 150,60 enter");
  CHECK(len(p, 2) > was + 60);
  CHECK(geom::distance(p.get(2)->shape, geom::point({30, 70, 0}).shape) < 1e-6);
  run(p, "InsertLineIntoCrv #2 30,70 90,70");
  CHECK(geom::distance(p.get(2)->shape, geom::point({60, 70, 0}).shape) < 1e-6);
  run(p, "Convert #2 enter Arcs 0.05");
  CHECK(geom::distance(p.get(2)->shape, geom::point({30, 70, 0}).shape) < 0.06);

  Document x;
  run(x, "Polyline 0,0 40,40 40,0 0,40 enter");
  run(x, "IntersectSelf all enter", &said);
  CHECK(said == "1 crossing");
  auto box = geom::boundingBox(x.get(2)->shape);
  CHECK((box.center() - Vec3{20, 20, 0}).length() < 1e-6);
  run(x, "SelSelfIntersectingCrv", &said);
  CHECK(said == "1 curve selected");

  Document y;
  run(y, "Circle 0,0 10"), run(y, "Circle 15,0 10");
  CHECK(run(y, "CreateRegions all enter Surfaces").size() == 3);
  run(y, "ModifyRadius #1 enter 12");
  CHECK(len(y, 1) == doctest::Approx(24 * kPi));
}

TEST_CASE("Curves and points on surfaces") {
  Document d;
  std::string said;
  run(d, "Cylinder 0,0,0 10 50");
  auto f = run(d, "ExtractSrf #1.f1 enter");
  ObjectId wall = kNoObject;
  for (auto id : d.objectIds())
    if (geom::area(d.get(id)->shape) == doctest::Approx(1000 * kPi)) wall = id;
  if (wall == kNoObject) {
    run(d, "Explode all enter");
    for (auto id : d.objectIds())
      if (geom::area(d.get(id)->shape) == doctest::Approx(1000 * kPi)) wall = id;
  }
  REQUIRE(wall != kNoObject);
  // Round a cylinder the shortest way is a helix: a quarter turn and 30 up.
  auto s = run(d, "ShortPath #" + std::to_string(wall) + " 0,10,5 -10,0,35");
  CHECK(len(d, s[0]) == doctest::Approx(std::hypot(5 * kPi, 30)).epsilon(1e-3));

  Document p;
  run(p, "Polyline 0,0,0 60,0,0 60,40,0 enter"), run(p, "FilletCorners all enter 15"), run(p, "Pipe #1 enter 4");
  auto c = run(p, "ExtractPipedCurve last enter");
  REQUIRE(c.size() == 1);
  CHECK(len(p, c[0]) == doctest::Approx(len(p, 1)).epsilon(1e-3));

  Document b;
  run(b, "Plane -50,-50 50,50");
  auto z = run(b, "Bounce #1 enter -20,0,20 0,0,0 1");
  CHECK(geom::boundingBox(b.get(z[0])->shape).min.z == doctest::Approx(0).epsilon(1e-6));
  CHECK(run(b, "DrapePt #1 enter -10,-10 10,10 10").size() == 9);
  run(b, "Point 0,0,7");
  run(b, "PointDeviation last enter #1 enter", &said);
  CHECK(said.find("largest 7") != std::string::npos);
}

TEST_CASE("The calculators") {
  Document d;
  std::string said;
  run(d, "Calc \"2*(3+4)^2 - sqrt(16)\"", &said);
  CHECK(said == "= 94");
  run(d, "Calc ans/2", &said);
  CHECK(said == "= 47");
  run(d, "Calc sin(30)", &said);
  CHECK(said == "= 0.5");
  run(d, "CalcRPN \"3 4 + 2 *\"", &said);
  CHECK(said == "= 14");
  CHECK_THROWS(run(d, "Calc 1/0"));
  CHECK_THROWS(run(d, "Calc 2*(3"));
}

TEST_CASE("InterpCrv and Curve preview at the cursor, and take Rhino's options") {
  Document d;
  for (const char* name : {"InterpCrv", "Curve"}) {
    CommandSession s(d);
    s.start(name);
    REQUIRE(s.status() == CommandSession::Status::Collecting);
    CHECK_FALSE(s.preview(Vec3{0, 0, 0})->shapes.size());  // one point is no curve yet
    s.feedPoint({0, 0, 0});
    auto pv = s.preview(Vec3{10, 0, 0});
    REQUIRE(pv);
    CHECK(pv->shapes.size() == 1);
    s.feedPoint({10, 0, 0});
    CHECK(s.preview(std::nullopt)->shapes.size() == 1);   // the mouse off the view
    CHECK(s.preview(Vec3{10, 0, 0})->shapes.size() == 1);  // resting on the last point
    s.feedPoint({10, 10, 0});
    s.feedPoint({0, 10, 0});
    s.feedText("Undo");
    CHECK(s.pendingPoints().size() == 3);
    s.feedPoint({0, 10, 0});
    CHECK(s.pressOption("Close"));
    REQUIRE(s.status() == CommandSession::Status::Done);
    const TopoDS_Shape made = d.get(s.lastCreated().at(0))->shape;
    CHECK(geom::length(made) > 25);
    BRepAdaptor_Curve c(TopoDS::Edge(TopExp_Explorer(made, TopAbs_EDGE).Current()));
    CHECK(c.IsPeriodic());
  }
  // As scripts and saved macros write them.
  auto open = [&](const std::string& line) {
    const auto id = CommandSession::runLine(d, line).at(0);
    BRepAdaptor_Curve c(TopoDS::Edge(TopExp_Explorer(d.get(id)->shape, TopAbs_EDGE).Current()));
    return std::pair{c.IsClosed(), int(c.GetType() == GeomAbs_BSplineCurve ? c.BSpline()->Degree() : 0)};
  };
  CHECK_FALSE(open("InterpCrv 0,0 10,0 10,10 enter No").first);
  CHECK(open("InterpCrv 0,0 10,0 10,10 enter Yes").first);
  CHECK(open("InterpCrv 0,0 10,0 10,10 Knots=Uniform Sharp").first);
  CHECK(open("Curve 0,0 10,0 10,10 0,10 enter 2") == std::pair{false, 2});
  CHECK(open("Curve 0,0 10,0 10,10 0,10 Degree=1") == std::pair{false, 1});
}

TEST_CASE("Offset takes Rhino's corners, Loose, Trim, Tolerance and OutputLayer") {
  Document d;
  const auto sq = CommandSession::runLine(d, "Polyline 0,0 100,0 100,100 0,100 enter Yes").at(0);
  const std::string n = "Offset #" + std::to_string(sq) + " ";
  auto measure = [&](const std::string& opts) {
    double total = 0;
    const auto made = CommandSession::runLine(d, n + opts + " 10");
    for (auto id : made) total += geom::length(d.get(id)->shape);
    return std::pair{int(made.size()), total};
  };
  const double pi = 3.14159265358979323846;
  CHECK(measure("Corner=Sharp").second == doctest::Approx(480));
  CHECK(measure("Corner=Round").second == doctest::Approx(400 + 20 * pi));
  CHECK(measure("Corner=Chamfer").second == doctest::Approx(400 + 40 * std::sqrt(2.0)));
  const auto smooth = measure("Corner=Smooth");
  CHECK(smooth.first == 1);
  CHECK(smooth.second > 400 + 40 * std::sqrt(2.0));
  CHECK(smooth.second < 480);
  const auto none = measure("Corner=None");
  CHECK(none.first == 4);
  CHECK(none.second == doctest::Approx(400));
  CHECK(measure("Loose=Yes").second == doctest::Approx(400));
  CHECK(measure("Trim=No").second == doctest::Approx(400));
  // inwards, typed as a negative distance
  double in = 0;
  for (auto id : CommandSession::runLine(d, n + "Loose=Yes -10")) in += geom::length(d.get(id)->shape);
  CHECK(in == doctest::Approx(400));
  const auto box = geom::boundingBox(d.get(CommandSession::runLine(d, n + "Corner=Chamfer -10").at(0))->shape);
  CHECK(box.size().x == doctest::Approx(80).epsilon(0.001));
  // a free-form curve, refitted and loose
  const auto f = CommandSession::runLine(d, "InterpCrv 0,0 30,20 60,0 90,25 120,0 enter").at(0);
  for (const char* o : {"Tolerance=0.01", "Loose=Yes", "Trim=No", "Corner=Smooth"}) {
    const auto up = CommandSession::runLine(d, "Offset #" + std::to_string(f) + " " + o + " 3");
    const auto down = CommandSession::runLine(d, "Offset #" + std::to_string(f) + " " + o + " -3");
    REQUIRE(up.size() == 1);
    REQUIRE(down.size() == 1);
    const Vec3 a = geom::boundingBox(d.get(up[0])->shape).center(), b = geom::boundingBox(d.get(down[0])->shape).center();
    CHECK((a - b).length() > 3);  // the two signs go to the two sides
  }
  // a flat curve standing up is offset in its own plane
  const auto up = CommandSession::runLine(d, "Polyline 0,0,0 50,0,0 50,0,50 enter No").at(0);
  const auto off = CommandSession::runLine(d, "Offset #" + std::to_string(up) + " 5").at(0);
  CHECK(geom::boundingBox(d.get(off)->shape).size().y < 1e-6);
}

TEST_CASE("Extend to objects goes on end after end") {
  Document d;
  run(d, "Line 0,0 10,0");
  run(d, "Line 0,5 12,5");
  run(d, "Line 30,-5 30,10");
  run(d, "Extend ToObjects=Yes #3 enter 10,0 12,5 enter");
  CHECK(geom::length(d.get(1)->shape) == doctest::Approx(30));
  CHECK(geom::length(d.get(2)->shape) == doctest::Approx(30));
}

TEST_CASE("Extend takes one length to several ends, and grows an arc about a chosen centre") {
  Document d;
  run(d, "Line 0,0 40,0"), run(d, "Line 0,10 40,10");
  run(d, "Extend Several=Yes 40,0,0 5 40,10,0 enter");
  CHECK(len(d, 1) == doctest::Approx(45));
  CHECK(len(d, 2) == doctest::Approx(45));
  // From the end at 40,0 heading along x, about a centre square to it: a quarter turn up to 50,10.
  Document e;
  run(e, "Line 0,0 40,0");
  run(e, "Extend Type=Arc Center=Yes 40,0,0 40,10,0 50,10,0");
  CHECK(len(e, 1) == doctest::Approx(40 + 10 * kPi / 2));
}

TEST_CASE("Trim can cut curves that only look as if they cross") {
  Document d;
  run(d, "Line 50,-10,20 50,10,20"), run(d, "Line 0,0 100,0");
  std::string said;
  CHECK_THROWS(run(d, "Trim #1 enter 80,0,0 enter", &said));   // above it, not touching
  CHECK(len(d, 2) == doctest::Approx(100));
  run(d, "Trim #1 enter ApparentIntersections=Yes 80,0,0 enter", &said);
  CHECK(total(d) == doctest::Approx(20 + 50));
}
