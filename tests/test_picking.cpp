// Picking acts on what was clicked: the object under the cursor, the end that was clicked, whole
// groups, the order of picking, and surface edges as curves.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/history.hpp>
#include <akriti/modelling.hpp>
#include <akriti/nurbs.hpp>
#include <akriti/surfaces.hpp>

#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <doctest.h>

using namespace ak;

namespace {
constexpr double kPi = 3.14159265358979323846;
using Status = CommandSession::Status;

std::string ref(ObjectId id) { return "#" + std::to_string(id); }
ObjectId run1(Document& d, const std::string& line, const Plane& cp = Plane::worldXY()) {
  auto ids = CommandSession::runLine(d, line, cp);
  REQUIRE(!ids.empty());
  return ids.front();
}
ObjectId put(Document& d, const TopoDS_Shape& s) {
  Object o;
  o.shape = s;
  return d.add(o);
}
ObjectId square(Document& d, double z, double size = 100) {
  return put(d, geom::planarSurface({geom::polyline({{0, 0, z}, {size, 0, z}, {size, size, z}, {0, size, z}}, true).shape}).shape);
}
double away(const TopoDS_Shape& s, const Vec3& p) { return geom::distance(s, geom::point(p).shape); }
const TopoDS_Shape& shape(Document& d, ObjectId id) { return d.get(id)->shape; }
int count(const TopoDS_Shape& s, TopAbs_ShapeEnum t) {
  int n = 0;
  for (TopExp_Explorer e(s, t); e.More(); e.Next()) ++n;
  return n;
}
// The number of the edge of an object that passes through a point.
int edgeAt(const TopoDS_Shape& s, const Vec3& p) {
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(s, TopAbs_EDGE, m);
  for (int i = 1; i <= m.Extent(); ++i)
    if (away(m(i), p) < 1e-6) return i;
  return 0;
}
std::string edge(Document& d, ObjectId id, const Vec3& p) { return ref(id) + ".e" + std::to_string(edgeAt(shape(d, id), p)); }
bool ends(const TopoDS_Shape& s, const Vec3& a, const Vec3& b) {
  Vec3 p, q, t, u;
  mdl::curveEnds(s, p, q, t, u);
  return ((p - a).length() < 1e-6 && (q - b).length() < 1e-6) || ((p - b).length() < 1e-6 && (q - a).length() < 1e-6);
}
}  // namespace

// ---- 1. what is under the cursor

TEST_CASE("Trim cuts the object that was clicked, though another is nearer to the point") {
  Document d;
  const auto near = run1(d, "Line 0,0,0 100,0,0"), far = run1(d, "Line 0,0,40 100,0,40");
  const auto cut = put(d, geom::planarSurface({geom::polyline({{50, -50, -50}, {50, 50, -50}, {50, 50, 90}, {50, -50, 90}}, true).shape}).shape);
  d.clearSelection();
  CommandSession s(d);
  s.start("Trim");
  s.feedObjects({cut});
  s.enter();
  REQUIRE(s.currentInput());
  REQUIRE(s.currentInput()->onPick);
  CHECK(s.currentInput()->onPick(*d.get(far)));
  s.feedPick(far, {80, 0, 0});  // the point itself lies on the other line
  s.enter();
  REQUIRE(s.status() == Status::Done);
  CHECK(geom::length(shape(d, near)) == doctest::Approx(100));
  CHECK(geom::length(shape(d, far)) == doctest::Approx(50));
  CHECK(away(shape(d, far), {0, 0, 40}) < 1e-6);
}

TEST_CASE("Trim: several clicks on one curve each take the part that was clicked") {
  for (bool typed : {false, true}) {
    Document d;
    const auto line = run1(d, "Line 0,0 100,0");
    const auto a = run1(d, "Line 30,-10 30,10"), b = run1(d, "Line 70,-10 70,10");
    CommandSession s(d);
    s.start("Trim " + ref(a) + " " + ref(b) + " enter");
    for (const Vec3 p : {Vec3{10, 0, 0}, Vec3{90, 0, 0}}) typed ? s.feedPoint(p) : s.feedPick(line, p);
    s.enter();
    REQUIRE(s.status() == Status::Done);
    double left = 0;
    for (auto id : d.objectIds())
      if (id != a && id != b) {
        left += geom::length(shape(d, id));
        CHECK(away(shape(d, id), {50, 0, 0}) < 1e-9);
      }
    CHECK(left == doctest::Approx(40));
  }
  Document d;  // and a curve nothing crosses is still refused, with nothing changed
  const auto line = run1(d, "Line 0,0 100,0"), a = run1(d, "Line 130,-10 130,10");
  CHECK_THROWS(CommandSession::runLine(d, "Trim " + ref(a) + " enter 50,0 enter"));
  CHECK(geom::length(shape(d, line)) == doctest::Approx(100));
}

TEST_CASE("A typed point in place of a click still takes the nearest object") {
  Document d;
  const auto near = run1(d, "Line 0,0,0 100,0,0"), far = run1(d, "Line 0,0,40 100,0,40");
  const auto a = run1(d, "Extend 100,0,1 10");
  CHECK(a == near);
  CHECK(geom::length(shape(d, near)) == doctest::Approx(110));
  // The same point as a click on the other line, typed.
  CommandSession::runLine(d, "Extend " + ref(far) + "@100,0,1 10");
  CHECK(geom::length(shape(d, far)) == doctest::Approx(110));
  CHECK(geom::length(shape(d, near)) == doctest::Approx(110));
}

TEST_CASE("Taking a clicked point back and typing another forgets the object") {
  Document d;
  const auto near = run1(d, "Line 0,0,0 100,0,0"), far = run1(d, "Line 0,0,40 100,0,40");
  const auto cut = put(d, geom::planarSurface({geom::polyline({{50, -50, -50}, {50, 50, -50}, {50, 50, 90}, {50, -50, 90}}, true).shape}).shape);
  CommandSession s(d);
  s.start("Trim " + ref(cut) + " enter");
  s.feedPick(far, {80, 0, 0});
  s.feedText("undo");
  s.feedText("80,0,0");
  s.enter();
  REQUIRE(s.status() == Status::Done);
  CHECK(geom::length(shape(d, near)) == doctest::Approx(50));
  CHECK(geom::length(shape(d, far)) == doctest::Approx(100));
}

TEST_CASE("ExtendSrf, ContinueCurve and ContinueInterpCrv change what was clicked") {
  Document d;
  const auto low = square(d, 0), high = square(d, 5);
  CommandSession::runLine(d, "ExtendSrf " + ref(high) + "@100,50,0 20");
  CHECK(geom::area(shape(d, low)) == doctest::Approx(10000));
  CHECK(geom::area(shape(d, high)) == doctest::Approx(12000));
  for (const char* cmd : {"ContinueCurve", "ContinueInterpCrv"}) {
    Document e;
    const auto near = run1(e, "Line 0,0,0 100,0,0"), far = run1(e, "Line 0,0,40 100,0,40");
    CommandSession::runLine(e, std::string(cmd) + " " + ref(far) + "@0,0,0 -20,30,40 enter");
    CHECK(geom::length(shape(e, near)) == doctest::Approx(100));
    CHECK(away(shape(e, far), {-20, 30, 40}) < 1e-6);
  }
}

TEST_CASE("FilletSrf and ChamferSrf take the two surfaces clicked") {
  for (const char* cmd : {"FilletSrf", "ChamferSrf"}) {
    Document d;
    const auto floor = square(d, 0);
    const auto wall = put(d, geom::planarSurface({geom::polyline({{0, 0, 0}, {0, 100, 0}, {0, 100, 100}, {0, 0, 100}}, true).shape}).shape);
    const auto lid = square(d, 1);  // nearer to the points than either
    CommandSession s(d);
    s.start(cmd);
    s.feedPick(floor, {60, 50, 0.9});
    s.feedPick(wall, {0.5, 50, 60});
    s.feedText("10");
    REQUIRE(s.status() == Status::Done);
    CHECK(geom::area(shape(d, lid)) == doctest::Approx(10000));
    CHECK(geom::area(shape(d, floor)) == doctest::Approx(9000).epsilon(0.001));
    CHECK(geom::area(shape(d, wall)) == doctest::Approx(9000).epsilon(0.001));
  }
}

// ---- 2. which end

TEST_CASE("BlendCrv and ArcBlend join the ends that were clicked") {
  for (const std::string cmd : {"BlendCrv", "ArcBlend"}) {
    Document d;
    const auto a = run1(d, "Line 0,0 10,0"), b = run1(d, "Line 20,5 40,5");
    auto x = run1(d, cmd + " " + ref(a) + " " + ref(b));  // typed: the nearest ends, as before
    CHECK(ends(shape(d, x), {10, 0, 0}, {20, 5, 0}));
    x = run1(d, cmd + " " + ref(a) + "@1,0 " + ref(b) + "@38,5");
    CHECK(ends(shape(d, x), {0, 0, 0}, {40, 5, 0}));
    x = run1(d, cmd + " " + ref(a) + "@9,0 " + ref(b) + "@38,5");
    CHECK(ends(shape(d, x), {10, 0, 0}, {40, 5, 0}));
    // One end clicked: the other curve's end is the one nearest to it.
    x = run1(d, cmd + " " + ref(a) + " " + ref(b) + "@38,5");
    CHECK(ends(shape(d, x), {10, 0, 0}, {40, 5, 0}));
  }
}

TEST_CASE("BlendCrv closes a curve on itself, and works from a polyline") {
  Document d;
  const auto u = run1(d, "Polyline 0,0 0,50 50,50 50,0 enter No");
  const auto x = run1(d, "BlendCrv " + ref(u) + "@0,5 " + ref(u) + "@50,5");
  CHECK(ends(shape(d, x), {0, 0, 0}, {50, 0, 0}));
  CHECK_THROWS(CommandSession::runLine(d, "BlendCrv " + ref(u) + "@0,5 " + ref(u) + "@0,6"));
}

TEST_CASE("The end that was clicked is remembered by history, also when the curve moves") {
  Document d;
  history::setRecording(true);
  const auto a = run1(d, "Line 0,0 10,0"), b = run1(d, "Line 20,5 40,5");
  const auto x = run1(d, "BlendCrv " + ref(a) + "@1,0 " + ref(b) + "@38,5");
  history::setRecording(false);
  REQUIRE(d.get(x)->history);
  CommandSession::runLine(d, "Move " + ref(a) + " enter 0,0 200,0");
  CHECK(ends(shape(d, x), {200, 0, 0}, {40, 5, 0}));
}

TEST_CASE("Match and GCon use the ends that were clicked") {
  Document d;
  const auto a = run1(d, "Line 0,0 10,0"), b = run1(d, "Line 20,5 40,5");
  CommandSession::runLine(d, "Match " + ref(a) + "@1,0 " + ref(b) + "@38,5 Position");
  CHECK(ends(shape(d, a), {40, 5, 0}, {10, 0, 0}));
  std::string said;
  auto hear = [&](const std::string& m) { said += m + "\n"; };
  CommandSession::runLine(d, "GCon " + ref(a) + "@10,0 " + ref(b) + "@21,5", Plane::worldXY(), hear);
  CHECK(said.find("gap 11.18") != std::string::npos);
  said.clear();
  CommandSession::runLine(d, "GCon " + ref(a) + "@39,5 " + ref(b) + "@39,5", Plane::worldXY(), hear);
  CHECK(said.find("gap 0 ") != std::string::npos);
}

TEST_CASE("Match changes only the last piece of a polyline") {
  Document d;
  const auto a = run1(d, "Polyline 0,0 0,50 50,50 enter No"), b = run1(d, "Line 80,60 120,60");
  CommandSession::runLine(d, "Match " + ref(a) + "@49,50 " + ref(b) + "@81,60 Tangency");
  CHECK(ends(shape(d, a), {0, 0, 0}, {80, 60, 0}));
  CHECK(away(shape(d, a), {0, 25, 0}) < 1e-9);
  CHECK(away(shape(d, a), {0, 50, 0}) < 1e-9);
  CHECK(nurbs::curveContinuity(shape(d, a), {80, 60, 0}, shape(d, b), {80, 60, 0}).angle < 0.01);
}

TEST_CASE("ArrayCrv starts at the end that was clicked") {
  Document d;
  const auto path = run1(d, "Line 0,0 100,0");
  for (bool far : {false, true}) {
    const auto p = run1(d, far ? "Point 100,0" : "Point 0,0");
    const auto made = CommandSession::runLine(d, "ArrayCrv " + ref(p) + " enter " + ref(path) + (far ? "@95,0" : "@5,0") + " 3");
    double lo = 1e300, hi = -1e300;
    for (auto id : made) lo = std::min(lo, geom::boundingBox(shape(d, id)).min.x), hi = std::max(hi, geom::boundingBox(shape(d, id)).max.x);
    CHECK(lo == doctest::Approx(far ? 0 : 50).epsilon(1e-6));
    CHECK(hi == doctest::Approx(far ? 50 : 100).epsilon(1e-6));
  }
}

// ---- 3. control points of polylines and joined curves

TEST_CASE("Polylines and rectangles have their corners as control points, and moving one keeps lines") {
  Document d;
  const auto p = run1(d, "Polyline 0,0 10,0 10,10 30,10 enter No"), r = run1(d, "Rectangle 0,0 40,20");
  REQUIRE(srf::hasControlPoints(shape(d, p)));
  REQUIRE(srf::hasControlPoints(shape(d, r)));
  const auto net = srf::controlPoints(shape(d, p));
  REQUIRE(net.points.size() == 4);
  CHECK((net.points[2] - Vec3{10, 10, 0}).length() < 1e-9);
  const TopoDS_Shape moved = srf::moveControlPoints(shape(d, p), {2}, {5, 0, 3});
  CHECK(count(moved, TopAbs_EDGE) == 3);
  CHECK(away(moved, {15, 10, 3}) < 1e-9);
  CHECK(away(moved, {12.5, 5, 1.5}) < 1e-9);  // still straight
  CHECK(away(moved, {5, 0, 0}) < 1e-9);
  const auto box = srf::controlPoints(shape(d, r));
  REQUIRE(box.points.size() == 4);
  CHECK(box.closedU);
  for (int i = 0; i < 4; ++i) {
    const TopoDS_Shape s = srf::moveControlPoints(shape(d, r), {i}, {0, 0, 7});
    CHECK(count(s, TopAbs_EDGE) == 4);
    CHECK((srf::controlPoints(s).points[std::size_t(i)] - box.points[std::size_t(i)] - Vec3{0, 0, 7}).length() < 1e-9);
    CHECK(srf::controlPoints(s).closedU);  // it stays closed, the corner it starts from too
  }
  // Edit points are the corners as well.
  CHECK(nurbs::editPoints(shape(d, r)).size() == 4);
  CHECK(away(nurbs::moveEditPoint(shape(d, r), 0, {-5, -5, 0}), {-5, -5, 0}) < 1e-9);
}

TEST_CASE("A joined curve keeps its arc when a corner of its line is moved") {
  Document d;
  const auto arc = put(d, geom::arc3pt({0, 0, 0}, {10, 10, 0}, {20, 0, 0}).shape), line = run1(d, "Line 20,0 60,0");
  const auto j = run1(d, "Join " + ref(arc) + " " + ref(line));
  const auto net = srf::controlPoints(shape(d, j));
  int far = 0;
  for (std::size_t i = 0; i < net.points.size(); ++i)
    if ((net.points[i] - Vec3{60, 0, 0}).length() < 1e-6) far = int(i);
  const TopoDS_Shape s = srf::moveControlPoints(shape(d, j), {far}, {0, 30, 0});
  CHECK(count(s, TopAbs_EDGE) == 2);
  CHECK(away(s, {10, 10, 0}) < 1e-9);
  CHECK(away(s, {60, 30, 0}) < 1e-9);
  CHECK(geom::length(s) == doctest::Approx(10 * kPi + 50));
}

TEST_CASE("Knots and control points go into and out of polylines") {
  Document d;
  const auto r = run1(d, "Rectangle 0,0 40,20");
  CommandSession::runLine(d, "InsertKnot " + ref(r) + " 10,0");
  CHECK(srf::controlPoints(shape(d, r)).points.size() == 5);
  CHECK(geom::length(shape(d, r)) == doctest::Approx(120));
  CommandSession::runLine(d, "RemoveControlPoint " + ref(r) + " 10,0");
  CHECK(srf::controlPoints(shape(d, r)).points.size() == 4);
  CHECK(geom::length(shape(d, r)) == doctest::Approx(120));
  CommandSession::runLine(d, "InsertControlPoint " + ref(r) + " 20,20");
  CommandSession::runLine(d, "RemoveKnot " + ref(r) + " 20,20");
  CHECK(srf::controlPoints(shape(d, r)).points.size() == 4);
  CommandSession::runLine(d, "RemoveControlPoint " + ref(r) + " 0,0");  // the corner it starts from
  CHECK(srf::controlPoints(shape(d, r)).points.size() == 3);
  CHECK(away(shape(d, r), {0, 0, 0}) > 10);
  CHECK_THROWS(CommandSession::runLine(d, "RemoveControlPoint " + ref(r) + " 40,0"));  // a triangle keeps its corners
  const auto p = run1(d, "Polyline 0,0 10,0 10,10 enter No");
  CommandSession::runLine(d, "RemoveControlPoint " + ref(p) + " 10,10");
  CHECK(geom::length(shape(d, p)) == doctest::Approx(10));
  // The start of a closed polyline moves.
  const auto q = run1(d, "Rectangle 0,0 40,20");
  CommandSession::runLine(d, "CrvSeam " + ref(q) + " 40,20");
  CHECK((srf::controlPoints(shape(d, q)).points.front() - Vec3{40, 20, 0}).length() < 1e-9);
  CHECK(geom::length(shape(d, q)) == doctest::Approx(120));
}

// ---- 4. points on a surface

TEST_CASE("Points of InterpCrvOnSrf belong on the surface, and the curve goes over a seam the short way") {
  const auto* def = CommandRegistry::instance().find("InterpCrvOnSrf");
  REQUIRE(def);
  CHECK(def->inputs[1].onObject == 0);
  const TopoDS_Shape tube = geom::extrude(geom::circle(Plane::worldXY(), 50), {0, 0, 100}, false).shape;
  auto at = [](double deg, double z) { return Vec3{50 * std::cos(deg * kPi / 180), 50 * std::sin(deg * kPi / 180), z}; };
  const TopoDS_Shape c = srf::interpCrvOnSrf(tube, {at(-20, 20), at(20, 20)});
  CHECK(geom::length(c) == doctest::Approx(50 * 40 * kPi / 180).epsilon(1e-4));
  CHECK(away(c, at(0, 20)) < 1e-4);
}

// ---- 5. groups, taking off, order

TEST_CASE("A click at an object prompt brings the whole group, and Ctrl takes it off again") {
  Document d;
  const auto a = run1(d, "Line 0,0 10,0"), b = run1(d, "Line 0,5 10,5"), c = run1(d, "Line 0,9 10,9"), e = run1(d, "Line 0,20 10,20");
  CommandSession::runLine(d, "Group " + ref(a) + " " + ref(b) + " " + ref(e) + " enter");
  CommandSession::runLine(d, "Lock " + ref(e));
  d.clearSelection();
  CommandSession s(d);
  s.start("Move");
  CHECK(s.pickObjects({b}) == std::vector<ObjectId>{b, a});  // the one clicked first; not the locked one
  CHECK(s.pickObjects({c}) == std::vector<ObjectId>{c});
  CHECK(s.pickObjects({c}).empty());
  CHECK(s.pendingObjects() == std::vector<ObjectId>{b, a, c});
  CHECK(s.pickObjects({a}, true).size() == 2);
  CHECK(s.pendingObjects() == std::vector<ObjectId>{c});
  s.pickObjects({a});
  s.pickObjects({c}, true);
  s.enter();
  s.feedPoint({0, 0, 0});
  s.feedPoint({0, 0, 50});
  REQUIRE(s.status() == Status::Done);
  CHECK(away(shape(d, a), {0, 0, 50}) < 1e-9);
  CHECK(away(shape(d, b), {0, 5, 50}) < 1e-9);
  CHECK(away(shape(d, c), {0, 9, 0}) < 1e-9);
  // A prompt for one object takes only the one clicked, and typing a number names just that object.
  s.start("Sweep1");
  d.clearSelection();
  s.start("Sweep1");
  CHECK(s.pickObjects({a}) == std::vector<ObjectId>{a});
  s.cancel();
  s.start("Move " + ref(a));
  CHECK(s.pendingObjects() == std::vector<ObjectId>{a});
  s.cancel();
}

TEST_CASE("What is selected before a command keeps the order it was picked in") {
  Document d;
  const auto a = run1(d, "Line 0,0,0 10,0,0"), b = run1(d, "Line 0,0,10 10,0,10"), c = run1(d, "Line 0,0,20 10,0,20");
  d.clearSelection();
  for (auto id : {b, c, a}) d.select(id);
  CHECK(d.selectionInOrder() == std::vector<ObjectId>{b, c, a});
  d.select(b, false);
  d.select(b);
  CHECK(d.selectionInOrder() == std::vector<ObjectId>{c, a, b});
  // Loft goes 20, 0, 10 up and down, not in the order the lines were drawn: twice as much surface.
  CommandSession s(d);
  s.start("Loft No Straight");
  REQUIRE(s.status() == Status::Done);
  CHECK(geom::area(shape(d, s.lastCreated().front())) == doctest::Approx(300));
  d.selectOnly({c, a});
  s.start("Loft No Straight");
  CHECK(geom::area(shape(d, s.lastCreated().front())) == doctest::Approx(200));
}

TEST_CASE("Two curves selected before Sweep1 are the rail and the profile, in the order picked") {
  Document d;
  const auto profile = put(d, geom::circle(Plane::worldYZ(), 2).shape), rail = run1(d, "Line 0,0 100,0");
  d.selectOnly({rail, profile});
  CommandSession s(d);
  s.start("Sweep1 Yes");
  REQUIRE(s.status() == Status::Done);
  CHECK(measure::volume(*d.get(s.lastCreated().front())) == doctest::Approx(kPi * 4 * 100).epsilon(0.001));
  // With options still to choose the last prompt waits, so that they can be.
  const auto x = run1(d, "Line 0,0,5 50,0,5"), y = run1(d, "Line 50,0,5 50,50,5");
  d.selectOnly({x, y});
  s.start("Fillet");
  CHECK(s.status() == Status::Collecting);
  s.cancel();
}

// ---- 6. surface edges as curves

TEST_CASE("Loft, Sweep1, ExtrudeCrv, Revolve, Pipe and PlanarSrf take surface edges") {
  Document d;
  const auto low = square(d, 0), high = square(d, 30);
  const std::string a = edge(d, low, {50, 0, 0}), b = edge(d, high, {50, 0, 30});
  CHECK(geom::area(shape(d, run1(d, "Loft " + a + " " + b + " enter No Straight"))) == doctest::Approx(3000));
  CHECK(geom::area(shape(d, run1(d, "ExtrudeCrv " + a + " enter 10"))) == doctest::Approx(1000));
  CHECK(geom::area(shape(d, run1(d, "ExtrudeAlong " + a + " enter 0,0,0 0,0,7 Yes"))) == doctest::Approx(700));
  CHECK(geom::area(shape(d, run1(d, "Revolve " + a + " enter 0,-10,0 100,-10,0 360"))) == doctest::Approx(2 * kPi * 10 * 100));
  CHECK(measure::volume(*d.get(run1(d, "Pipe " + a + " enter 2"))) == doctest::Approx(kPi * 4 * 100).epsilon(0.001));
  const auto profile = put(d, geom::circle(Plane{{0, 0, 0}, {0, 1, 0}, {0, 0, 1}}, 3).shape);
  CHECK(measure::volume(*d.get(run1(d, "Sweep1 " + a + " " + ref(profile) + " Yes"))) == doctest::Approx(kPi * 9 * 100).epsilon(0.001));
  const std::string all = a + " " + edge(d, low, {100, 50, 0}) + " " + edge(d, low, {50, 100, 0}) + " " + edge(d, low, {0, 50, 0});
  CHECK(geom::area(shape(d, run1(d, "PlanarSrf " + all))) == doctest::Approx(10000));
  // DeleteInput leaves the surface the edge belongs to.
  CommandSession::runLine(d, "ExtrudeCrv " + a + " enter DeleteInput=Yes 10");
  CHECK(d.get(low));
  // Four edges as one solid block's outline: each edge is a wall of its own.
  CHECK(CommandSession::runLine(d, "ExtrudeCrv " + all + " enter 10").size() == 4);
}

TEST_CASE("PlanarSrf joins loose lines that close, and says so when they do not") {
  Document d;
  const auto a = run1(d, "Line 0,0 40,0"), b = run1(d, "Line 40,30 40,0"), c = run1(d, "Line 40,30 0,30"), e = run1(d, "Line 0,0 0,30");
  const auto hole = put(d, geom::circle(Plane{{20, 15, 0}, {1, 0, 0}, {0, 1, 0}}, 5).shape);
  const std::string some = "PlanarSrf " + ref(a) + " " + ref(c) + " " + ref(b);
  const auto s = run1(d, some + " " + ref(e) + " " + ref(hole));
  CHECK(geom::area(shape(d, s)) == doctest::Approx(1200 - 25 * kPi));
  CHECK_THROWS(CommandSession::runLine(d, some));
}

// ---- as a hand uses it: found by drawing with the mouse and the keyboard

TEST_CASE("What was selected before a command stays selected after it, what was picked for it does not") {
  Document d;
  const ObjectId box = run1(d, "Box 0,0 10,10 10");
  CommandSession s(d);
  d.selectOnly({box});
  s.start("Move");
  s.feedPoint({0, 0, 0});
  s.feedPoint({5, 0, 0});
  REQUIRE(s.status() == Status::Done);
  CHECK(d.selection().count(box) == 1);   // Rotate can follow without picking it again
  d.clearSelection();
  s.start("Move");
  s.pickObjects({box});
  s.enter();
  s.feedPoint({0, 0, 0});
  s.feedPoint({5, 0, 0});
  REQUIRE(s.status() == Status::Done);
  CHECK(d.selection().empty());
}

TEST_CASE("Enter at the first question ends the command; later it still says what is missing") {
  Document d;
  CommandSession s(d);
  s.start("Line");
  CHECK(s.enter() == Status::Cancelled);
  s.start("Move");   // nothing picked
  CHECK(s.enter() == Status::Cancelled);
  s.start("Curve");
  s.feedText("0,0");
  CHECK(s.enter() == Status::Collecting);   // one point is no curve, and no work to lose either
  s.cancel();
  s.start("Circle 0,0");
  CHECK(s.status() == Status::Collecting);
}

TEST_CASE("BooleanDifference cuts at the Enter after the cutters") {
  Document d;
  const ObjectId a = run1(d, "Box 0,0 10,10 10"), b = run1(d, "Box 5,5 15,15 10");
  CommandSession s(d);
  d.clearSelection();
  s.start("BooleanDifference");
  s.pickObjects({a});
  s.enter();
  s.pickObjects({b});
  CHECK(s.enter() == Status::Done);
  CHECK(d.objectCount() == 1);
  CHECK(geom::volume(shape(d, a)) == doctest::Approx(750));
  // The old way of writing it in a script, with the answer to a question that is asked no more.
  Document e;
  const ObjectId p = run1(e, "Box 0,0 10,10 10"), q = run1(e, "Box 5,5 15,15 10");
  CommandSession::runLine(e, "BooleanDifference " + ref(p) + " enter " + ref(q) + " enter No");
  CHECK(e.objectCount() == 2);
}

TEST_CASE("A height looked at from straight above previews what Enter gives") {
  Document d;
  CommandSession s(d);
  s.start("Box");
  s.feedPoint({0, 0, 0});
  s.feedPoint({10, 20, 0});
  const auto p = s.preview(Vec3{10, 20, 0});   // the mouse, brought onto the vertical line: no height
  REQUIRE(p);
  CHECK(p->label.empty());
  CHECK(!p->shapes.empty());
}

TEST_CASE("A control point can be taken from a curve that has just enough of them: the degree goes down") {
  Document d;
  const ObjectId id = run1(d, "Curve 0,0 10,20 20,-20 30,0 enter");
  const auto less = nurbs::removeControlPoint(shape(d, id), {10, 20, 0});
  CHECK(nurbs::controlPoints(less).at.size() == 3);
  CHECK(ends(less, {0, 0, 0}, {30, 0, 0}));
  CHECK(nurbs::controlPoints(nurbs::removeControlPoint(less, {20, -20, 0})).at.size() == 2);
}
