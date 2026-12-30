// The result shown before it is made, and options that can still change then: Loft, Sweep1, Sweep2,
// Flow, FlowAlongSrf, Twist, Bend, OffsetSrf, and the previews of commands that ask for a number.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/history.hpp>
#include <akriti/nurbs.hpp>
#include <akriti/surfaces.hpp>

#include <TopExp_Explorer.hxx>

#include <cmath>
#include <string>
#include <vector>

#include <doctest.h>

using namespace ak;

namespace {
constexpr double kPi = 3.14159265358979323846;
using Status = CommandSession::Status;
using geom::area;

std::string ref(ObjectId id) { return "#" + std::to_string(id); }
ObjectId run1(Document& d, const std::string& line, const Plane& cp = Plane::worldXY()) {
  auto ids = CommandSession::runLine(d, line, cp);
  REQUIRE(!ids.empty());
  return ids.front();
}
const TopoDS_Shape& at(Document& d, ObjectId id) { return d.get(id)->shape; }
double away(const TopoDS_Shape& s, const Vec3& p) { return geom::distance(s, geom::point(p).shape); }
int count(const TopoDS_Shape& s, TopAbs_ShapeEnum t) {
  int n = 0;
  for (TopExp_Explorer e(s, t); e.More(); e.Next()) ++n;
  return n;
}
// A person at the prompt: nothing is remembered from other tests.
struct Desk {
  Document d;
  std::string said;
  CommandSession s{d, [this](const std::string& m) { said = m; }};
  Desk() { forgetCommandOptions(); }
  ~Desk() { forgetCommandOptions(); }
  bool reviewing() const { return s.currentInput() && s.currentInput()->review; }
};
}  // namespace

TEST_CASE("Preview: commands that ask for a number show what they would make") {
  Desk k;
  const auto line = run1(k.d, "Line 10,0,0 10,0,20");
  k.s.start("Revolve " + ref(line) + " enter 0,0,0 0,0,1");
  auto pv = k.s.preview(std::nullopt);  // the mouse is elsewhere: what Enter would give, a full turn
  REQUIRE(pv);
  REQUIRE(pv->shapes.size() == 1);
  CHECK(area(pv->shapes[0]) == doctest::Approx(2 * kPi * 10 * 20));
  k.s.cancel();

  const auto plate = run1(k.d, "Plane 100,0 110,10");
  k.s.start("ExtrudeSrf " + ref(plate) + " enter");
  pv = k.s.preview(Vec3{105, 5, 7});
  REQUIRE(pv);
  CHECK(geom::volume(pv->shapes.at(0)) == doctest::Approx(700));
  k.s.feedPoint({105, 5, 7});
  CHECK(k.s.status() == Status::Done);
  CHECK(geom::volume(at(k.d, k.s.lastCreated().at(0))) == doctest::Approx(700));

  const auto box = run1(k.d, "Box 0,50,0 10,60 10");
  for (const char* c : {"FilletEdge ", "ChamferEdge "}) {
    k.s.start(c + ref(box) + ".e1 enter");
    pv = k.s.preview(std::nullopt);
    REQUIRE(pv);
    REQUIRE(pv->shapes.size() == 1);
    CHECK(count(pv->shapes[0], TopAbs_FACE) == 7);
    CHECK(count(at(k.d, box), TopAbs_FACE) == 6);  // only shown
    k.s.cancel();
  }
}

TEST_CASE("Preview: a clicked distance shows as the mouse moves, and is worked out only when something changed") {
  Desk k;
  k.s.start("Circle 0,0");
  CHECK((!k.s.preview(std::nullopt) || k.s.preview(std::nullopt)->shapes.empty()));
  auto pv = k.s.preview(Vec3{0, 25, 0});
  REQUIRE(pv);
  REQUIRE(pv->shapes.size() == 1);
  CHECK(geom::length(pv->shapes[0]) == doctest::Approx(2 * kPi * 25));
  const auto stamp = k.s.previewStamp();
  k.s.preview(Vec3{0, 25, 0});
  CHECK(k.s.previewStamp() == stamp);
  k.s.preview(Vec3{0, 26, 0});
  CHECK(k.s.previewStamp() != stamp);
}

TEST_CASE("Review: the result shows, options change it, and Enter makes it") {
  Desk k;
  const auto a = run1(k.d, "Circle 0,0,0 10"), b = run1(k.d, "Circle 0,0,10 20"), c = run1(k.d, "Circle 0,0,20 10");
  k.s.start("Loft");
  for (auto id : {a, b, c}) k.s.feedObjects({id});
  k.s.enter();
  REQUIRE(k.reviewing());
  const auto before = k.d.objectIds().size();
  auto pv = k.s.preview(std::nullopt);
  REQUIRE(pv);
  CHECK(away(pv->shapes.at(0), {20, 0, 10}) < 1e-6);
  const double normal = area(pv->shapes[0]);
  k.s.feedText("Style=Loose");
  CHECK(k.reviewing());
  pv = k.s.preview(std::nullopt);
  REQUIRE(pv);
  CHECK(away(pv->shapes.at(0), {20, 0, 10}) > 1);  // pulled towards the middle circle, not through it
  CHECK(area(pv->shapes[0]) < normal);
  k.s.feedText("CapEnds");
  CHECK(k.d.objectIds().size() == before);
  k.s.enter();
  REQUIRE(k.s.status() == Status::Done);
  const auto made = k.s.lastCreated().at(0);
  CHECK(k.d.get(made)->kind() == GeomKind::Solid);
  // Escape leaves nothing behind.
  k.s.start("Loft " + ref(a) + " " + ref(b) + " enter");
  CHECK(k.reviewing());
  k.s.preview(std::nullopt);
  k.s.cancel();
  CHECK(k.d.objectIds().size() == before + 1);
}

TEST_CASE("Review: what stands in the way is said, and can be put right") {
  Desk k;
  const auto a = run1(k.d, "Line 0,0,0 10,0,0"), b = run1(k.d, "Line 0,10,0 10,10,0");
  k.s.start("Loft " + ref(a) + " " + ref(b) + " enter");
  k.s.setOption("Closed", "Yes");
  auto pv = k.s.preview(std::nullopt);
  REQUIRE(pv);
  CHECK(pv->shapes.empty());
  CHECK(pv->label.find("three curves") != std::string::npos);
  k.s.setOption("Closed", "No");
  k.s.enter();
  CHECK(k.s.status() == Status::Done);
}

TEST_CASE("Review: one line with every answer still runs at once, with the older words too") {
  Desk k;
  const auto a = run1(k.d, "Circle 0,0,0 5"), b = run1(k.d, "Circle 0,0,10 5");
  k.s.start("Loft " + ref(a) + " " + ref(b) + " enter Yes Straight");
  REQUIRE(k.s.status() == Status::Done);
  CHECK(geom::volume(at(k.d, k.s.lastCreated().at(0))) == doctest::Approx(kPi * 250));
  k.s.start("Loft " + ref(a) + " " + ref(b) + " enter No Smooth");
  CHECK(k.s.status() == Status::Done);
  const auto line = run1(k.d, "Line 30,0,0 30,0,20"), ring = run1(k.d, "Circle 30,0,0 2");
  k.s.start("Sweep1 " + ref(line) + " " + ref(ring) + " Yes");
  REQUIRE(k.s.status() == Status::Done);
  CHECK(geom::volume(at(k.d, k.s.lastCreated().at(0))) == doctest::Approx(kPi * 80));
  const auto plate = run1(k.d, "Plane 50,0 60,10");
  k.s.start("OffsetSrf " + ref(plate) + " enter Solid=Yes 2");
  REQUIRE(k.s.status() == Status::Done);
  CHECK(geom::volume(at(k.d, k.s.lastCreated().at(0))) == doctest::Approx(200));
  const auto box = run1(k.d, "Box -5,95,0 5,105 20");
  k.s.start("Twist " + ref(box) + " enter 0,100,0 0,100,20 45 Yes");
  CHECK(k.s.status() == Status::Done);
  CHECK(k.s.lastCreated().at(0) != box);
  // Part of the answers: the rest is still asked for.
  k.s.start("Twist " + ref(box) + " enter 0,100,0 0,100,20 45");
  CHECK(k.reviewing());
  CHECK(k.s.preview(std::nullopt)->moved.size() == 1);
  k.s.feedText("Angle=90");
  k.s.enter();
  REQUIRE(k.s.status() == Status::Done);
  CHECK(away(at(k.d, box), {-5, 105, 20}) < 0.05);
}

TEST_CASE("Loft: the five styles, and curves that run or start differently") {
  Document d;
  const auto a = run1(d, "InterpCrv 0,0,0 50,0,10 100,0,0 enter"), b = run1(d, "InterpCrv 100,40,20 50,40,50 0,40,20 enter"),  // the other way round
      c = run1(d, "InterpCrv 0,50,0 50,50,5 100,50,0 enter"), e = run1(d, "InterpCrv 0,120,0 50,120,10 100,120,0 enter");
  const std::string l = "Loft " + ref(a) + " " + ref(b) + " " + ref(c) + " " + ref(e) + " enter Style=";
  for (const char* s : {"Normal", "Tight", "Straight", "Uniform"}) {
    CAPTURE(s);
    const auto id = run1(d, l + s);
    for (const Vec3 p : {Vec3{50, 0, 10}, Vec3{50, 40, 50}, Vec3{50, 50, 5}, Vec3{0, 40, 20}, Vec3{100, 120, 0}}) CHECK(away(at(d, id), p) < 1e-5);
    CHECK(count(at(d, id), TopAbs_FACE) == (std::string(s) == "Straight" ? 3 : 1));
  }
  // Uneven gaps are where the spacings differ.
  const double n = area(at(d, run1(d, l + "Normal"))), t = area(at(d, run1(d, l + "Tight"))), u = area(at(d, run1(d, l + "Uniform"))), o = area(at(d, run1(d, l + "Loose")));
  CHECK(std::abs(n - t) > 1);
  CHECK(std::abs(t - u) > 1);
  CHECK(o < std::min({n, t, u}));
  // Loose: exactly the control points of the curves.
  const auto loose = run1(d, l + "Loose");
  const auto net = srf::controlPoints(at(d, loose)).points;
  const auto own = srf::controlPoints(at(d, b)).points;
  for (auto& p : own) CHECK(std::any_of(net.begin(), net.end(), [&](const Vec3& q) { return (p - q).length() < 1e-6; }));
}

TEST_CASE("Loft: Closed goes back to the first curve, CapEnds fills the ends") {
  Document d;
  std::string ring;  // circles round a ring of radius 50
  for (int i = 0; i < 8; ++i) {
    const double t = 2 * kPi * i / 8;
    Plane p;
    p.origin = {50 * std::cos(t), 50 * std::sin(t), 0}, p.xAxis = {std::cos(t), std::sin(t), 0}, p.yAxis = {0, 0, 1};
    Object o;
    o.shape = geom::circle(p, 10).shape;
    d.begin("ring");
    ring += " " + ref(d.add(o));
    d.commit();
  }
  for (const char* s : {"Normal", "Loose", "Tight", "Straight", "Uniform"}) {
    CAPTURE(s);
    const auto id = run1(d, "Loft" + ring + " enter Closed=Yes Style=" + s);
    CHECK(d.get(id)->kind() == GeomKind::Solid);
    CHECK(nurbs::countEdges(at(d, id)).naked == 0);
    CHECK(geom::isValid(at(d, id)));
  }
  const auto torus = run1(d, "Loft" + ring + " enter Closed=Yes");
  CHECK(geom::volume(at(d, torus)) == doctest::Approx(2 * kPi * kPi * 50 * 100).epsilon(0.01));
  // Open, with flat ends filled: a different thing.
  const auto capped = run1(d, "Loft" + ring + " enter CapEnds=Yes");
  CHECK(d.get(capped)->kind() == GeomKind::Solid);
  CHECK(geom::volume(at(d, capped)) == doctest::Approx(2 * kPi * kPi * 50 * 100 * 7 / 8).epsilon(0.02));
  const auto open = run1(d, "Loft" + ring + " enter");
  CHECK(nurbs::countEdges(at(d, open)).naked == 2);
  const auto x = run1(d, "Line 0,0,0 10,0,0"), y = run1(d, "Line 0,10,0 10,10,0");
  CHECK_THROWS(run1(d, "Loft " + ref(x) + " " + ref(y) + " enter CapEnds=Yes"));
  CHECK_THROWS(run1(d, "Loft " + ref(x) + " " + ref(y) + " enter Closed=Yes"));
}

TEST_CASE("Loft: closed curves that start in different places do not twist; points, edges and rebuilt curves") {
  Document d;
  const auto a = run1(d, "Polyline 0,0,0 10,0,0 10,10,0 0,10,0 0,0,0 enter"), b = run1(d, "Polyline 10,10,20 10,0,20 0,0,20 0,10,20 10,10,20 enter");  // another corner, backwards
  const auto s = run1(d, "Loft " + ref(a) + " " + ref(b) + " enter Yes Straight");
  CHECK(geom::volume(at(d, s)) == doctest::Approx(2000));
  CHECK(count(at(d, s), TopAbs_FACE) == 6);
  const auto tip = run1(d, "Point 5,5,30");
  const auto roof = run1(d, "Loft " + ref(b) + " " + ref(tip) + " enter Yes Straight");
  CHECK(geom::volume(at(d, roof)) == doctest::Approx(100 * 10 / 3.0).epsilon(1e-4));
  const auto plate = run1(d, "Plane 100,0 110,10"), far = run1(d, "Line 100,0,30 110,0,30");
  const auto web = run1(d, "Loft " + ref(plate) + ".e1 " + ref(far) + " enter");
  CHECK(area(at(d, web)) > 100);
  const auto p = run1(d, "Circle 200,0,0 10"), q = run1(d, "Circle 200,0,20 15");
  const auto even = run1(d, "Loft " + ref(p) + " " + ref(q) + " enter Sections=Rebuild Points=12");
  CHECK(srf::controlPoints(at(d, even)).points.size() == 30);  // twelve round each circle, and three more where it closes
  CHECK_NOTHROW(run1(d, "Loft " + ref(p) + " " + ref(q) + " enter Sections=Refit Tolerance=0.05"));
}

TEST_CASE("Sweep1: corners of the rail are mitred, open and closed") {
  Document d;
  const auto rail = run1(d, "Polyline 0,0,0 0,0,100 100,0,100 enter"), sq = run1(d, "Polyline -5,-5,0 5,-5,0 5,5,0 -5,5,0 -5,-5,0 enter");
  const auto elbow = run1(d, "Sweep1 " + ref(rail) + " " + ref(sq) + " Yes");
  CHECK(d.get(elbow)->kind() == GeomKind::Solid);
  CHECK(geom::isValid(at(d, elbow)));
  CHECK(geom::volume(at(d, elbow)) == doctest::Approx(100 * 200));
  CHECK(away(at(d, elbow), {-5, 0, 105}) < 1e-6);  // the outer corner is sharp
  // A picture frame: the section stands in the middle of one side.
  const auto frame = run1(d, "Polyline 0,200,0 100,200,0 100,260,0 0,260,0 0,200,0 enter");
  Plane pl;
  pl.origin = {50, 200, 0}, pl.xAxis = {0, 1, 0}, pl.yAxis = {0, 0, 1};
  Object o;
  o.shape = geom::polyline({pl.toWorld(-3, -2), pl.toWorld(3, -2), pl.toWorld(3, 2), pl.toWorld(-3, 2)}, true).shape;
  d.begin("section");
  const auto sec = d.add(o);
  d.commit();
  const auto border = run1(d, "Sweep1 " + ref(frame) + " " + ref(sec) + " Yes");
  CHECK(d.get(border)->kind() == GeomKind::Solid);
  CHECK(geom::volume(at(d, border)) == doctest::Approx(24 * 320));
  // A section whose plane cuts the rail again far away stands where it was drawn.
  const auto wave = run1(d, "InterpCrv 0,500,0 60,540,20 140,480,-60 200,530,0 enter"), small = run1(d, "Circle 0,500,0 1");
  CHECK(geom::distance(at(d, run1(d, "Sweep1 " + ref(wave) + " " + ref(small) + " enter CapEnds=No")), at(d, small)) < 1e-6);
  CHECK(away(at(d, run1(d, "Sweep1 " + ref(wave) + " " + ref(small) + " enter CapEnds=No")), {200, 530, 0}) < 2);
  // Bends too close for the section are refused, not folded.
  const auto tight = run1(d, "Polyline 0,0,0 0,0,100 3,0,100 3,0,0 enter");
  CHECK_THROWS(run1(d, "Sweep1 " + ref(tight) + " " + ref(sq) + " Yes"));
}

TEST_CASE("Sweep1: several sections, a corner after a bend, and light surfaces") {
  Document d;
  const auto rail = run1(d, "Line 0,0,0 0,0,90");
  const auto a = run1(d, "Circle 0,0,0 5"), b = run1(d, "Circle 0,0,90 10"), c = run1(d, "Circle 0,0,45 12");
  const auto cone = run1(d, "Sweep1 " + ref(rail) + " " + ref(a) + " " + ref(b) + " Yes");
  CHECK(geom::volume(at(d, cone)) == doctest::Approx(kPi * 90 / 3 * (25 + 50 + 100)).epsilon(1e-5));
  const auto vase = run1(d, "Sweep1 " + ref(rail) + " " + ref(b) + " " + ref(a) + " " + ref(c) + " enter CapEnds=No");  // in any order
  CHECK(away(at(d, vase), {12, 0, 45}) < 1e-4);
  CHECK(away(at(d, vase), {5, 0, 0}) < 1e-4);
  CHECK(away(at(d, vase), {10, 0, 90}) < 1e-4);
  CHECK(nurbs::countEdges(at(d, vase)).naked == 2);
  // A quarter of a ring is held exactly, with no more control points than it needs.
  const auto arc = run1(d, "Arc Center 200,0,0 250,0,0 90");
  Plane pl;
  pl.origin = {250, 0, 0}, pl.xAxis = {1, 0, 0}, pl.yAxis = {0, 0, 1};
  Object o;
  o.shape = geom::circle(pl, 10).shape;
  d.begin("section");
  const auto ring = d.add(o);
  d.commit();
  const auto quarter = run1(d, "Sweep1 " + ref(arc) + " " + ref(ring) + " Yes");
  CHECK(geom::volume(at(d, quarter)) == doctest::Approx(kPi * kPi * 50 * 100 / 2).epsilon(1e-6));
  // Straight, bend, corner: mitred where it is sharp, smooth where it is not.
  const auto s1 = run1(d, "Line 300,0,0 300,50,0"), s2 = run1(d, "Arc Center 320,50,0 300,50,0 -90"), s3 = run1(d, "Line 320,70,0 320,70,60");
  const auto path = run1(d, "Join " + ref(s1) + " " + ref(s2) + " " + ref(s3) + " enter");
  Plane q;
  q.origin = {300, 0, 0}, q.xAxis = {1, 0, 0}, q.yAxis = {0, 0, 1};
  o.shape = geom::circle(q, 3).shape;
  d.begin("section");
  const auto pipe = d.add(o);
  d.commit();
  const auto bent = run1(d, "Sweep1 " + ref(path) + " " + ref(pipe) + " Yes");
  CHECK(d.get(bent)->kind() == GeomKind::Solid);
  CHECK(geom::isValid(at(d, bent)));
  CHECK(geom::volume(at(d, bent)) == doctest::Approx(kPi * 9 * geom::length(at(d, path))).epsilon(2e-3));
}

TEST_CASE("Sweep1: Freeform and Roadlike, and a closed rail with several sections") {
  Document d;
  // A helix-like climb: Roadlike keeps the strip level across, Freeform lets it bank.
  const auto rail = run1(d, "InterpCrv 50,0,0 0,50,30 -50,0,60 0,-50,90 50,0,120 enter");
  const auto cps = srf::controlPoints(at(d, rail)).points;
  const Vec3 side = Vec3{0, 0, 1}.cross(cps[1] - cps[0]).normalized() * 5;  // level, square to the start
  Object flat;
  flat.shape = geom::line(cps[0] - side, cps[0] + side).shape;
  d.begin("section");
  const auto strip = d.add(flat);
  d.commit();
  const auto road = run1(d, "Sweep1 " + ref(rail) + " " + ref(strip) + " enter Frame=Roadlike"), free = run1(d, "Sweep1 " + ref(rail) + " " + ref(strip) + " enter Frame=Freeform");
  auto tilt = [&](ObjectId id) {  // the largest height difference across the strip
    const auto net = srf::controlPoints(at(d, id));
    const std::size_t nu = std::size_t(net.uCount), nv = std::size_t(net.vCount);
    double w = 0;
    const bool across = nu == 2;
    for (std::size_t j = 0; j < (across ? nv : nu); ++j) {
      const Vec3 a = net.points[across ? j : j * nv], b = net.points[across ? nv + j : j * nv + 1];
      w = std::max(w, std::abs(a.z - b.z));
    }
    return w;
  };
  CHECK(tilt(road) < 1e-6);
  CHECK(tilt(free) > 0.5);
  // A ring, thick on one side and thin on the other.
  const auto ring = run1(d, "Circle 300,0,0 50");
  auto section = [&](double x, double r) {
    Plane pl;
    pl.origin = {x, 0, 0}, pl.xAxis = {1, 0, 0}, pl.yAxis = {0, 0, 1};
    Object o;
    o.shape = geom::circle(pl, r).shape;
    d.begin("section");
    const auto id = d.add(o);
    d.commit();
    return id;
  };
  const auto thick = section(350, 12), thin = section(250, 6);
  const std::string l = "Sweep1 " + ref(ring) + " " + ref(thick) + " " + ref(thin) + " enter ";
  const auto whole = run1(d, l + "Closed=Yes");
  CHECK(d.get(whole)->kind() == GeomKind::Solid);
  CHECK(away(at(d, whole), {300, 40.5, 0}) < 2);
  CHECK(away(at(d, whole), {300, -40.5, 0}) < 2);
  const auto half = run1(d, l + "Closed=No CapEnds=No");
  CHECK(nurbs::countEdges(at(d, half)).naked == 2);
  CHECK(area(at(d, half)) == doctest::Approx(area(at(d, whole)) / 2).epsilon(0.02));
  // One section on a closed rail goes all the way round.
  const auto torus = run1(d, "Sweep1 " + ref(ring) + " " + ref(thick) + " Yes");
  CHECK(geom::volume(at(d, torus)) == doctest::Approx(2 * kPi * kPi * 50 * 144).epsilon(1e-5));
}

TEST_CASE("Sweep2 shows its result before Enter") {
  Desk k;
  const auto a = run1(k.d, "Line 0,0,0 0,50,0"), b = run1(k.d, "Line 10,0,0 30,50,0"), s = run1(k.d, "Arc ThroughPoint 0,0,0 5,0,5 10,0,0");
  k.d.clearSelection();
  k.s.start("Sweep2");
  k.s.feedObjects({a});
  k.s.feedObjects({b});
  k.s.feedObjects({s});
  k.s.enter();
  REQUIRE(k.reviewing());
  auto high = k.s.preview(std::nullopt);
  REQUIRE(high);
  CHECK(geom::boundingBox(high->shapes.at(0)).max.z == doctest::Approx(15).epsilon(0.01));
  k.s.feedText("MaintainHeight=Yes");
  auto low = k.s.preview(std::nullopt);
  CHECK(geom::boundingBox(low->shapes.at(0)).max.z == doctest::Approx(5).epsilon(0.01));
  k.s.enter();
  CHECK(k.s.status() == Status::Done);
}

TEST_CASE("Flow: true lengths or stretched, from the ends that were clicked, straight on past both") {
  Document d;
  const auto base = run1(d, "Line 0,0,0 100,0,0"), target = run1(d, "Line 0,100,0 0,400,0"), bar = run1(d, "Line 10,5,0 30,5,0");
  auto box = [&](ObjectId id) { return geom::boundingBox(at(d, id)); };
  const std::string l = "Flow " + ref(bar) + " enter " + ref(base);
  const auto kept = run1(d, l + " " + ref(target));
  CHECK(d.get(bar));
  CHECK(geom::length(at(d, kept)) == doctest::Approx(20));
  CHECK(box(kept).min.y == doctest::Approx(110));
  CHECK(box(kept).min.x == doctest::Approx(-5));
  const auto wide = run1(d, l + " " + ref(target) + " Stretch=Yes");
  CHECK(geom::length(at(d, wide)) == doctest::Approx(60));
  CHECK(box(wide).min.y == doctest::Approx(130));
  // The target clicked near its far end: it runs from there.
  const auto back = run1(d, l + "@1,0,0 " + ref(target) + "@0,390,0");
  CHECK(box(back).max.y == doctest::Approx(390));
  CHECK(box(back).min.x == doctest::Approx(5));
  const auto same = run1(d, l + "@1,0,0 " + ref(target) + "@0,390,0 Reverse=Yes");
  CHECK(box(same).min.y == doctest::Approx(110));
  // Both clicked at their far ends: matched there.
  const auto both = run1(d, l + "@99,0,0 " + ref(target) + "@0,390,0");
  CHECK(box(both).max.y == doctest::Approx(330));
  CHECK(box(both).min.x == doctest::Approx(-5));
  // Past the far end of a curved base, measured from that end.
  const auto bend = run1(d, "Arc Center 0,1000,0 100,1000,0 90");  // ends at 0,1100 heading for -x
  const auto past = run1(d, "Point -20,1103,0");
  const auto line = run1(d, "Line 0,2000,0 500,2000,0");
  const auto moved = run1(d, "Flow " + ref(past) + " enter " + ref(bend) + " " + ref(line));
  CHECK(box(moved).center().x == doctest::Approx(100 * kPi / 2 + 20).epsilon(1e-5));
  CHECK(box(moved).center().y == doctest::Approx(1997).epsilon(1e-6));
  // A closed target goes round and round.
  const auto ring = run1(d, "Circle 0,3000,0 50"), far = run1(d, "Point 0,0,7");
  const auto longer = run1(d, "Line -400,0,0 0,0,0");
  const auto turned = run1(d, "Flow " + ref(far) + " enter " + ref(longer) + " " + ref(ring));
  const double t = 400.0 / 50;
  CHECK((box(turned).center() - Vec3{50 * std::cos(t), 3000 + 50 * std::sin(t), 7}).length() < 1e-4);
}

TEST_CASE("Flow: Rigid keeps shapes, and the preview shows where things land") {
  Desk k;
  const auto base = run1(k.d, "Line 0,0,0 157.0796327,0,0"), arc = run1(k.d, "Arc Center 0,100,0 0,0,0 90"), box = run1(k.d, "Box 100,-5,0 110,5 10");
  k.d.clearSelection();
  k.s.start("Flow");
  k.s.feedObjects({box});
  k.s.enter();
  k.s.pickedAt(base, {1, 0, 0});
  k.s.feedObjects({base});
  k.s.pickedAt(arc, {1, 0, 0});
  k.s.feedObjects({arc});
  REQUIRE(k.reviewing());
  auto pv = k.s.preview(std::nullopt);
  REQUIRE(pv);
  REQUIRE(pv->moved.size() == 1);
  const double t = 105.0 / 100;
  const Vec3 there{100 * std::sin(t), 100 - 100 * std::cos(t), 0};
  CHECK((pv->moved[0].second({105, 0, 0}) - there).length() < 1e-6);
  k.s.feedText("Rigid=Yes");
  pv = k.s.preview(std::nullopt);
  CHECK((pv->moved.at(0).second({105, 0, 0}) - there).length() < 1e-5);
  k.s.enter();
  REQUIRE(k.s.status() == Status::Done);
  const auto& s = at(k.d, k.s.lastCreated().at(0));
  CHECK(geom::volume(s) == doctest::Approx(1000).epsilon(1e-9));
  CHECK(count(s, TopAbs_FACE) == 6);
  CHECK(k.d.get(box));  // a copy
}

TEST_CASE("FlowAlongSrf: parts that hang over the base hang over the target as far") {
  Document d;
  const auto base = run1(d, "Plane 0,0 100,100"), wide = run1(d, "Plane 200,0 400,100"), pt = run1(d, "Point -10,50,5"), out = run1(d, "Point 120,110,0");
  auto where = [&](ObjectId id) { return geom::boundingBox(at(d, id)).center(); };
  const std::string to = " enter " + ref(base) + " " + ref(wide) + " Yes";
  CHECK((where(run1(d, "FlowAlongSrf " + ref(pt) + to)) - Vec3{180, 50, 5}).length() < 1e-6);
  CHECK((where(run1(d, "FlowAlongSrf " + ref(out) + to)) - Vec3{440, 110, 0}).length() < 1e-6);
  // A spline base, whose nearest place stops at the border.
  const auto net = run1(d, "SrfPt 0,0,0 100,0,0 100,100,0 0,100,0"), spline = run1(d, "Rebuild " + ref(net) + " enter 6 3");
  CHECK((where(run1(d, "FlowAlongSrf " + ref(out) + " enter " + ref(spline) + " " + ref(wide) + " Yes")) - Vec3{440, 110, 0}).length() < 1e-3);
  const auto box = run1(d, "Box -20,40,0 20,60 10");
  const auto flowed = run1(d, "FlowAlongSrf " + ref(box) + to);
  CHECK(geom::volume(at(d, flowed)) == doctest::Approx(2 * 8000).epsilon(1e-3));
  CHECK((where(run1(d, "FlowAlongSrf " + ref(pt) + to + " ReverseU=Yes")) - Vec3{420, 50, 5}).length() < 1e-6);
  CHECK((where(run1(d, "FlowAlongSrf " + ref(pt) + to + " OtherSide=Yes")) - Vec3{180, 50, -5}).length() < 1e-6);
}

TEST_CASE("Twist: a clicked angle is an angle, and Infinite goes on past the axis") {
  Desk k;
  const auto rod = run1(k.d, "Line 10,0,0 10,0,30");
  k.s.start("Twist " + ref(rod) + " enter 0,0,0 0,0,20");
  k.s.feedPoint({300, 0, 0});  // far away: a direction, not 300 degrees
  auto pv = k.s.preview(Vec3{0, 77, 0});
  REQUIRE(pv);
  CHECK((pv->moved.at(0).second({10, 0, 20}) - Vec3{0, 10, 20}).length() < 1e-9);
  k.s.feedPoint({0, 77, 0});
  REQUIRE(k.reviewing());
  CHECK((k.s.preview(std::nullopt)->moved.at(0).second({10, 0, 30}) - Vec3{0, 10, 30}).length() < 1e-9);
  k.s.feedText("Infinite=Yes");
  const double t = 1.5 * kPi / 2;
  CHECK((k.s.preview(std::nullopt)->moved.at(0).second({10, 0, 30}) - Vec3{10 * std::cos(t), 10 * std::sin(t), 30}).length() < 1e-9);
  k.s.enter();
  REQUIRE(k.s.status() == Status::Done);
  CHECK(away(at(k.d, rod), {10 * std::cos(t), 10 * std::sin(t), 30}) < 0.01);
}

TEST_CASE("Bend: towards a clicked point, Symmetric, and past the spine") {
  Desk k;
  const auto rod = run1(k.d, "Line -100,0,0 100,0,0");
  k.s.start("Bend " + ref(rod) + " enter 0,0,0 100,0,0");
  auto pv = k.s.preview(Vec3{500, 500, 0});  // the end of the spine points there: a quarter turn
  REQUIRE(pv);
  const double r = 100 / (kPi / 2);
  CHECK((pv->moved.at(0).second({100, 0, 0}) - Vec3{r, r, 0}).length() < 1e-9);
  CHECK((k.s.preview(Vec3{500, -500, 0})->moved.at(0).second({100, 0, 0}) - Vec3{r, -r, 0}).length() < 1e-9);
  k.s.feedPoint({500, 500, 0});
  REQUIRE(k.reviewing());
  CHECK((k.s.preview(std::nullopt)->moved.at(0).second({-100, 0, 0}) - Vec3{-100, 0, 0}).length() < 1e-9);
  k.s.feedText("Symmetric=Yes");
  CHECK((k.s.preview(std::nullopt)->moved.at(0).second({-100, 0, 0}) - Vec3{-r, r, 0}).length() < 1e-9);
  k.s.enter();
  REQUIRE(k.s.status() == Status::Done);
  CHECK(geom::length(at(k.d, rod)) == doctest::Approx(200).epsilon(0.002));
  const srf::Warp on = srf::bendWarp({0, 0, 0}, {100, 0, 0}, {0, 0, 1}, 90, false, false);
  CHECK((on({200, 0, 0}) - Vec3{0, 2 * r, 0}).length() < 1e-9);
}

TEST_CASE("OffsetSrf: sharp or round corners, both sides, and the original taken away") {
  Desk k;
  const auto box = run1(k.d, "Box 0,0,0 10,10 10");
  k.d.clearSelection();
  k.s.start("OffsetSrf");
  k.s.feedObjects({box});
  k.s.enter();
  k.s.feedText("2");
  REQUIRE(k.reviewing());
  CHECK(geom::volume(k.s.preview(std::nullopt)->shapes.at(0)) == doctest::Approx(14 * 14 * 14));
  k.s.feedText("Corner=Round");
  const double round = 1000 + 6 * 100 * 2 + 12 * 10 * kPi * 4 / 4 + 4.0 / 3 * kPi * 8;
  CHECK(geom::volume(k.s.preview(std::nullopt)->shapes.at(0)) == doctest::Approx(round));
  k.s.feedText("Distance=1");
  k.s.feedText("Corner=Sharp");
  k.s.feedText("BothSides");
  k.s.feedText("DeleteInput");
  CHECK(k.s.preview(std::nullopt)->shapes.size() == 2);
  k.s.enter();
  REQUIRE(k.s.status() == Status::Done);
  const auto made = k.s.lastCreated();
  REQUIRE(made.size() == 2);
  CHECK(geom::volume(at(k.d, made[0])) == doctest::Approx(12 * 12 * 12));
  CHECK(geom::volume(at(k.d, made[1])) == doctest::Approx(8 * 8 * 8));
  CHECK(!k.d.get(box));

  Document& d = k.d;
  const auto plate = run1(d, "Plane 50,0 60,10");
  const auto slab = run1(d, "OffsetSrf " + ref(plate) + " enter Solid=Yes BothSides=Yes 2");
  CHECK(geom::volume(at(d, slab)) == doctest::Approx(400));
  const auto b = geom::boundingBox(at(d, slab));
  CHECK(b.min.z == doctest::Approx(-2));
  CHECK(b.max.z == doctest::Approx(2));
  // Two walls that meet: thickened, the corner stays a corner.
  const auto path = run1(d, "Polyline 100,0,0 120,0,0 120,20,0 enter"), wall = run1(d, "ExtrudeCrv " + ref(path) + " enter 10 No");
  for (int side : {1, -1}) {
    const auto thick = run1(d, "OffsetSrf " + ref(wall) + " enter Solid=Yes " + std::to_string(2 * side));
    CHECK(geom::isValid(at(d, thick)));
    const double v = geom::volume(at(d, thick));
    CAPTURE(v);
    CHECK((v == doctest::Approx(10 * (22 * 22 - 20 * 20)) || v == doctest::Approx(10 * (20 * 20 - 18 * 18))));
  }
}

TEST_CASE("History keeps the options and the clicked ends") {
  struct Recording {
    Recording() { history::setRecording(true), history::setUpdating(true); }
    ~Recording() { history::setRecording(false); }
  } on;
  Document d;
  const auto a = run1(d, "Circle 0,0,0 10"), b = run1(d, "Circle 0,0,20 10");
  const auto loft = run1(d, "Loft " + ref(a) + " " + ref(b) + " enter CapEnds=Yes Style=Straight");
  run1(d, "Move " + ref(b) + " enter 0,0,0 0,0,20");
  CHECK(geom::volume(at(d, loft)) == doctest::Approx(kPi * 4000));
  const auto base = run1(d, "Line 100,0,0 200,0,0"), target = run1(d, "Line 0,100,0 0,400,0"), p = run1(d, "Point 110,0,5");
  const auto flowed = run1(d, "Flow " + ref(p) + " enter " + ref(base) + "@101,0,0 " + ref(target) + "@0,399,0");
  CHECK(away(at(d, flowed), {0, 390, 5}) < 1e-6);
  run1(d, "Move " + ref(p) + " enter 0,0,0 10,0,0");
  CHECK(away(at(d, flowed), {0, 380, 5}) < 1e-6);
}

TEST_CASE("Preview: more commands show what they would make, also at a number that Enter would answer") {
  Desk k;
  auto shows = [&](const char* start, std::optional<Vec3> cursor) {
    k.s.start(start);
    const auto p = k.s.preview(cursor);
    const std::size_t n = p ? p->shapes.size() : 0;
    k.s.cancel();
    return n;
  };
  CHECK(shows("Paraboloid", Vec3{0, 0, 0}) == 1);
  CHECK(shows("Paraboloid 0,0", std::nullopt) == 1);
  CHECK(shows("SrfPt 0,0 10,0", Vec3{10, 10, 0}) == 1);
  CHECK(shows("TruncatedPyramid 0,0", std::nullopt) == 1);
  CHECK(shows("PointGrid 0,0", std::nullopt) > 1);
  CHECK(k.d.objectIds().empty());   // only shown
}

TEST_CASE("Preview: the SubD through curves, and making a SubD, are shown before they are made") {
  Desk k;
  const auto a = run1(k.d, "Circle 0,0,0 10");
  const auto b = run1(k.d, "Circle 0,0,20 6");
  const std::size_t before = k.d.objectCount();
  k.s.start("SubDLoft");
  k.s.feedText(ref(a));
  k.s.feedText(ref(b));
  k.s.enter();
  REQUIRE(k.reviewing());
  auto pv = k.s.preview(std::nullopt);
  REQUIRE(pv);
  CHECK((!pv->shapes.empty() || !pv->lines.empty()));
  CHECK(k.d.objectCount() == before);
  k.s.enter();
  CHECK(k.d.objectCount() == before + 1);
  k.s.cancel();

  const auto box = run1(k.d, "Box 40,0,0 50,10,0 10");
  k.d.clearSelection();
  k.s.start("ToSubD");
  k.s.feedText(ref(box));
  k.s.enter();
  REQUIRE(k.reviewing());
  CHECK(k.s.preview(std::nullopt));
  k.s.enter();
  CHECK(k.d.get(box) == nullptr);
}
