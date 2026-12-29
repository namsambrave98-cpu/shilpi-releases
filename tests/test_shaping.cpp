// Cage editing, corners and edges, and the other commands of shaping_commands.cpp.
#include "doctest.h"

#include <akriti/cage.hpp>
#include <akriti/commands.hpp>
#include <akriti/corners.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/nurbs.hpp>
#include <akriti/surfaces.hpp>
#include <BRepPrimAPI_MakeBox.hxx>

using namespace ak;

namespace {
struct Bench {
  Document doc;
  std::string said;
  CommandSession s{doc, [this](const std::string& m) { said += m + "\n"; }};
  std::vector<ObjectId> run(const std::string& line) {
    said.clear();
    auto st = s.start(line);
    if (st == CommandSession::Status::Collecting) st = s.enter();
    INFO(line << "\n" << said);
    CHECK(st == CommandSession::Status::Done);
    return doc.lastCreated();
  }
  bool fails(const std::string& line) {
    said.clear();
    const bool bad = s.start(line) != CommandSession::Status::Done;
    if (s.status() == CommandSession::Status::Collecting) s.cancel();
    return bad;
  }
  ObjectId last() { return doc.lastCreated().back(); }
  ObjectPtr at(ObjectId id) { return doc.get(id); }
  // Moves cage points as dragging them on the screen does.
  void drag(ObjectId cage, const std::vector<int>& which, const Vec3& by) {
    auto id = doc.addLayer("scratch");
    (void)id;
    Transaction t(doc, "drag");
    Object o = *doc.get(cage);
    o.shape = o.cage ? ak::cage::movePoints(o, which, by) : srf::moveControlPoints(o.shape, which, by);
    doc.replace(cage, o);
    ak::cage::follow(doc, {cage}, [](const std::string& m) { MESSAGE(m); });
  }
};
std::string id(ObjectId i) { return "#" + std::to_string(i); }
}  // namespace

TEST_CASE("CageEdit bends a solid with a cage and lets it go again") {
  Bench b;
  b.run("Box 0,0,0 60,30 30");
  const ObjectId box = b.last();
  b.run("CageEdit " + id(box) + " enter Control=BoundingBox");
  const ObjectId cage = b.last();
  REQUIRE(b.at(cage)->cage);
  const auto p = cage::points(*b.at(cage));
  CHECK(p.size() == 64);
  CHECK((p.back() - Vec3{60, 30, 30}).length() < 1e-6);
  REQUIRE(b.at(box)->captive);
  // The whole top layer up by 10: the box is 40 high and still a solid.
  std::vector<int> top;
  for (int i = 48; i < 64; ++i) top.push_back(i);
  b.drag(cage, top, {0, 0, 10});
  CHECK(b.at(box)->kind() == GeomKind::Solid);
  CHECK(geom::boundingBox(b.at(box)->shape).max.z == doctest::Approx(40).epsilon(1e-4));
  CHECK(geom::volume(b.at(box)->shape) == doctest::Approx(60 * 30 * 40).epsilon(1e-3));
  // Back again: as it was, not a copy of a copy.
  b.drag(cage, top, {0, 0, -10});
  CHECK(geom::volume(b.at(box)->shape) == doctest::Approx(60 * 30 * 30).epsilon(1e-5));
  // The cage itself moves: the box goes with it.
  b.run("Move " + id(cage) + " enter 0,0,0 100,0,0");
  CHECK(geom::boundingBox(b.at(box)->shape).min.x == doctest::Approx(100).epsilon(1e-4));
  REQUIRE(b.at(box)->captive);
  SUBCASE("saved and read again") {
    Document d2;
    io::fromAkrString(d2, io::toAkrString(b.doc));
    REQUIRE(d2.get(box)->captive);
    CHECK(d2.get(cage)->cage == b.at(cage)->cage);
    Transaction t(d2, "x");
    Object o = *d2.get(cage);
    o.shape = cage::movePoints(o, top, {0, 0, 10});
    d2.replace(cage, o);
    cage::follow(d2, {cage}, {});
    CHECK(geom::boundingBox(d2.get(box)->shape).max.z == doctest::Approx(40).epsilon(1e-4));
  }
  SUBCASE("the original") {
    b.run("ExtractOriginalCaptives " + id(box) + " enter");
    CHECK(geom::volume(b.at(b.last())->shape) == doctest::Approx(54000));
    CHECK(geom::boundingBox(b.at(b.last())->shape).min.x == doctest::Approx(0));
    CHECK(!b.at(b.last())->captive);
  }
  SUBCASE("selecting") {
    b.doc.clearSelection();
    b.run("SelControls");
    CHECK(b.doc.selection() == std::set<ObjectId>{cage});
    b.run("SelCaptives");
    CHECK(b.doc.selection() == std::set<ObjectId>{box});
  }
  SUBCASE("let go") {
    b.run("ReleaseFromCage " + id(box) + " enter");
    CHECK(!b.at(box)->captive);
    b.run("Move " + id(cage) + " enter 0,0,0 100,0,0");
    CHECK(geom::boundingBox(b.at(box)->shape).min.x == doctest::Approx(100).epsilon(1e-4));
  }
  SUBCASE("moved by itself it lets go") {
    b.run("Move " + id(box) + " enter 0,0,0 0,50,0");
    CHECK(!b.at(box)->captive);
  }
  SUBCASE("cage deleted") {
    b.run("Delete " + id(cage) + " enter");
    CHECK(!b.at(box)->captive);
  }
}

TEST_CASE("Curves and surfaces can be the control") {
  Bench b;
  b.run("Box 0,-5,0 100,5 10");
  const ObjectId box = b.last();
  b.run("CageEdit " + id(box) + " enter Control=Line 0,0,0 100,0,0");
  const ObjectId line = b.last();
  REQUIRE(b.at(line)->kind() == GeomKind::Curve);
  CHECK(geom::volume(b.at(box)->shape) == doctest::Approx(10000));
  b.drag(line, {2, 3}, {0, 40, 0});
  CHECK(geom::boundingBox(b.at(box)->shape).max.y > 30);
  CHECK(b.at(box)->kind() == GeomKind::Solid);
  b.run("Box 200,0,0 260,60 5");
  const ObjectId slab = b.last();
  b.run("CageEdit " + id(slab) + " enter Control=Rectangle 200,0,0 260,60,0");
  const ObjectId sheet = b.last();
  REQUIRE(b.at(sheet)->kind() == GeomKind::Surface);
  b.drag(sheet, {5, 6, 9, 10}, {0, 0, 30});
  const auto bb = geom::boundingBox(b.at(slab)->shape);
  CHECK(bb.max.z > 15);
  CHECK(bb.min.z > -1);
  // Only nearby things follow with Region=Local.
  b.run("Point 0,300,0");
  const ObjectId near = b.last();
  b.run("Point 0,400,0");
  const ObjectId away = b.last();
  b.run("CageEdit " + id(near) + " " + id(away) + " enter Region=Local Falloff=20 Control=Box -10,290,-10 10,310 20");
  const ObjectId c = b.last();
  std::vector<int> all;
  for (int i = 0; i < 64; ++i) all.push_back(i);
  b.drag(c, all, {0, 0, 7});
  CHECK(geom::boundingBox(b.at(near)->shape).center().z == doctest::Approx(7));
  CHECK(geom::boundingBox(b.at(away)->shape).center().z == doctest::Approx(0));
}

TEST_CASE("Cage by corners and round objects; blocks and text are refused") {
  Bench b;
  b.run("Cage 0,0,0 10,20 30 XPointCount=5 YPointCount=3 ZPointCount=2");
  REQUIRE(b.at(b.last())->cage);
  CHECK(cage::points(*b.at(b.last())).size() == 30);
  b.run("Sphere 50,0,0 10");
  const auto ball = b.last();
  b.run("Cage BoundingBox " + id(ball) + " enter");
  const auto bb = geom::boundingBox(b.at(b.last())->shape);
  CHECK(bb.min.x == doctest::Approx(40).epsilon(1e-3));
  b.run("Text 0,0,0 5 Hello");
  CHECK(b.fails("CageEdit " + id(b.last()) + " enter"));
}

TEST_CASE("MoveEdge and corners: neighbours follow") {
  Bench b;
  b.run("Box 0,0,0 60,30 30");
  const ObjectId box = b.last();
  const TopoDS_Shape s = b.at(box)->shape;
  CHECK(corners::of(s).size() == 8);
  int k = 0;
  for (int e = 1; e <= 12; ++e) {
    const Vec3 m = geom::centroid(shapeOfRef(b.doc, edgeRef(box, e)));
    if ((m - Vec3{30, 30, 30}).length() < 1e-6) k = e;
  }
  REQUIRE(k > 0);
  b.run("MoveEdge " + id(box) + ".e" + std::to_string(k) + " 0,0,0 0,0,10");
  CHECK(b.at(box)->kind() == GeomKind::Solid);
  CHECK(geom::volume(b.at(box)->shape) == doctest::Approx(60 * 30 * 35));
  // One corner: the three faces around it twist or stay flat, and it still closes.
  const auto t = corners::move(s, {corners::nearest(s, {60, 30, 30})}, {5, 5, 5});
  CHECK(classify(t) == GeomKind::Solid);
  CHECK(geom::volume(t) > 54000);
  // A face with a hole through it can move straight, but not twist.
  b.run("Cylinder 30,15,-5 5 50");
  const auto cyl = b.last();
  b.run("Box 0,0,0 60,30 30");
  const auto block = b.last();
  b.run("BooleanDifference " + id(block) + " enter " + id(cyl) + " enter");
  const auto drilled = b.last();
  const auto ds = b.at(drilled)->shape;
  CHECK_THROWS_AS(corners::move(ds, {corners::nearest(ds, {60, 30, 30})}, {0, 0, 5}), GeometryError);
}

TEST_CASE("Untrimmed edges and faces move with their control points") {
  Bench b;
  b.run("Box 0,0,0 10,10 10");
  const ObjectId box = b.last();
  int f = 0;
  for (int e = 1; e <= 6; ++e)
    if ((geom::centroid(shapeOfRef(b.doc, faceRef(box, e))) - Vec3{5, 5, 10}).length() < 1e-6) f = e;
  b.run("MoveUntrimmedFace " + id(box) + ".f" + std::to_string(f) + " 0,0,0 0,0,5");
  CHECK(geom::volume(b.at(box)->shape) == doctest::Approx(1500).epsilon(1e-6));
  int k = 0;
  for (int e = 1; e <= 12; ++e)
    if ((geom::centroid(shapeOfRef(b.doc, edgeRef(box, e))) - Vec3{10, 5, 15}).length() < 1e-4) k = e;
  REQUIRE(k > 0);
  b.run("MoveUntrimmedEdge " + id(box) + ".e" + std::to_string(k) + " 0,0,0 0,0,5");
  CHECK(geom::volume(b.at(box)->shape) == doctest::Approx(1750).epsilon(1e-6));
}

TEST_CASE("HBar turns a curve about a point that stays") {
  Bench b;
  b.run("Curve 0,0,0 10,20,0 30,20,0 40,0,0 60,0,0 enter");
  const ObjectId c = b.last();
  const Vec3 p = geom::closestPoint(b.at(c)->shape, {20, 17, 0});
  b.run("HBar " + id(c) + " " + std::to_string(p.x) + "," + std::to_string(p.y) + ",0 " + std::to_string(p.x) + "," + std::to_string(p.y + 8) + ",0");
  CHECK(geom::distance(b.at(c)->shape, geom::point(p).shape) < 1e-4);
  // It now runs straight up there.
  const Vec3 q = geom::closestPoint(b.at(c)->shape, p + Vec3{0, 0.01, 0}) - p;
  CHECK(std::abs(q.x) < 0.02 * std::abs(q.y) + 1e-6);
}

TEST_CASE("FixedLengthCrvEdit keeps the length and the ends") {
  Bench b;
  b.run("Curve 0,0,0 10,20,0 30,20,0 40,0,0 60,0,0 enter");
  const ObjectId c = b.last();
  const double len = geom::length(b.at(c)->shape);
  const Vec3 p = geom::closestPoint(b.at(c)->shape, {20, 17, 0});
  b.run("FixedLengthCrvEdit " + id(c) + " " + std::to_string(p.x) + "," + std::to_string(p.y) + ",0 " + std::to_string(p.x) + "," + std::to_string(p.y - 6) + ",0");
  CHECK(geom::length(b.at(c)->shape) == doctest::Approx(len).epsilon(1e-4));
  CHECK(geom::distance(b.at(c)->shape, geom::point({p.x, p.y - 6, 0}).shape) < 1e-2);
  CHECK(geom::distance(b.at(c)->shape, geom::point({60, 0, 0}).shape) < 1e-4);
  CHECK(b.fails("FixedLengthCrvEdit " + id(c) + " 20,17,0 20,900,0"));
}

TEST_CASE("AlignProfiles and Symmetry") {
  Bench b;
  b.run("Line 5,0,0 15,10,0");
  const auto a = b.last();
  b.run("Line 0,50,0 40,50,0");
  const auto g = b.last();
  b.run("AlignProfiles " + id(a) + " " + id(g) + " X");
  auto bb = geom::boundingBox(b.at(a)->shape);
  CHECK(bb.min.x == doctest::Approx(0).epsilon(1e-6));
  CHECK(bb.max.x == doctest::Approx(40));
  CHECK(bb.max.y == doctest::Approx(10));
  b.run("Curve 1,0,0 10,20,0 30,20,0 40,0,0 enter");
  const auto c = b.last();
  b.run("Symmetry " + id(c) + " 0,0,0 0,10,0");
  const auto m = b.last();
  CHECK(m != c);
  // They meet on the line and run straight across it.
  CHECK(geom::distance(b.at(c)->shape, b.at(m)->shape) < 1e-6);
  CHECK(geom::boundingBox(b.at(m)->shape).min.x == doctest::Approx(-40).epsilon(1e-4));
  const auto n = nurbs::controlPoints(b.at(c)->shape);
  CHECK(n.at[0].x == doctest::Approx(0));
  CHECK(n.at[1].y == doctest::Approx(n.at[0].y));
}

TEST_CASE("SquishBack carries a curve from the pattern to the surface") {
  Bench b;
  b.run("Curve 50,0,0 50,0,14 45,0,28 30,0,40 enter");
  const auto arc = b.last();
  b.run("Revolve " + id(arc) + " enter 0,0,0 0,0,1 60");
  const auto s = b.last();
  REQUIRE(b.at(s)->kind() == GeomKind::Surface);
  b.run("Squish " + id(s));
  const auto flat = b.last();
  CHECK(b.at(flat)->userText.count("Flattened from") == 1);
  b.run("Move " + id(flat) + " enter 0,0,0 200,0,0");
  b.run("Rotate " + id(flat) + " enter 200,0,0 30");
  const Vec3 mid = geom::centroid(b.at(flat)->shape);
  auto at = [](const Vec3& p) { return std::to_string(p.x) + "," + std::to_string(p.y) + ",0"; };
  b.run("Line " + at(mid - Vec3{5, 0, 0}) + " " + at(mid + Vec3{5, 0, 0}));
  const auto l = b.last();
  b.run("SquishBack " + id(flat) + " " + id(l) + " enter");
  const auto r = b.at(b.last());
  CHECK(geom::length(r->shape) == doctest::Approx(10).epsilon(0.08));
  CHECK(geom::distance(r->shape, b.at(s)->shape) < 0.01);
  b.run("SquishInfo " + id(flat));
  CHECK(b.said.find("squeezed") != std::string::npos);
}

TEST_CASE("Sweep1 refuses a solid as its profile") {
  Bench b;
  b.run("Box 0,0,0 10,10 10");
  const auto box = b.last();
  b.run("Line 0,0,0 100,0,0");
  CHECK_THROWS_AS(geom::sweep1({b.at(b.last())->shape, {}}, {b.at(box)->shape, {}}, true), GeometryError);
}

TEST_CASE("corners of a box face scale one way more than another") {
  const TopoDS_Shape s = BRepPrimAPI_MakeBox(100, 60, 40).Shape();
  std::vector<int> top;
  const auto at = corners::of(s);
  for (int i = 0; i < int(at.size()); ++i)
    if (at[std::size_t(i)].z > 39) top.push_back(i);
  const auto out = corners::moveBy(s, top, [](const Vec3& p) { return Vec3{50 + (p.x - 50) * 0.5, p.y, p.z}; });
  CHECK(geom::volume(out) == doctest::Approx(100 * 60 * 40 * 0.75).epsilon(1e-6));
}
