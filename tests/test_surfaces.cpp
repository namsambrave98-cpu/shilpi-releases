#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/surfaces.hpp>

#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>

#include <cmath>
#include <cstdio>
#include <fstream>

#include <doctest.h>

using namespace ak;

namespace {
std::string ref(ObjectId id) { return "#" + std::to_string(id); }
ObjectId run1(Document& d, const std::string& line) {
  auto ids = CommandSession::runLine(d, line);
  REQUIRE(!ids.empty());
  return ids.front();
}
int count(const TopoDS_Shape& s, TopAbs_ShapeEnum t) {
  int n = 0;
  for (TopExp_Explorer e(s, t); e.More(); e.Next()) ++n;
  return n;
}
GeomKind kind(Document& d, ObjectId id) { return d.get(id)->kind(); }
}  // namespace

TEST_CASE("EdgeSrf from four edges of a square makes a 100 x 100 surface") {
  Document d;
  auto a = run1(d, "Line 0,0 100,0");
  auto b = run1(d, "Line 100,0 100,100");
  auto c = run1(d, "Line 100,100 0,100");
  auto e = run1(d, "Line 0,100 0,0");
  auto s = run1(d, "EdgeSrf " + ref(a) + " " + ref(b) + " " + ref(c) + " " + ref(e) + " enter");
  CHECK(kind(d, s) == GeomKind::Surface);
  CHECK(geom::area(d.get(s)->shape) == doctest::Approx(10000).epsilon(0.01));
}

TEST_CASE("EdgeSrf from two curves makes a ruled surface") {
  Document d;
  auto a = run1(d, "Line 0,0 100,0");
  auto b = run1(d, "Line 0,50,20 100,50,20");
  auto s = run1(d, "EdgeSrf " + ref(a) + " " + ref(b) + " enter");
  CHECK(geom::area(d.get(s)->shape) == doctest::Approx(100 * std::sqrt(50.0 * 50 + 20 * 20)).epsilon(0.01));
}

TEST_CASE("SrfPt makes a flat four-corner surface") {
  Document d;
  auto s = run1(d, "SrfPt 0,0 50,0 50,40 0,40");
  CHECK(geom::area(d.get(s)->shape) == doctest::Approx(2000).epsilon(0.01));
}

TEST_CASE("Sweep2 runs a section between two rails") {
  Document d;
  auto r1 = run1(d, "Line 0,0 0,200");
  auto r2 = run1(d, "Line 100,0 100,200");
  auto sec = run1(d, "Arc ThroughPoint 0,0 50,0,30 100,0");
  auto s = run1(d, "Sweep2 " + ref(r1) + " " + ref(r2) + " " + ref(sec) + " enter No");
  CHECK(count(d.get(s)->shape, TopAbs_FACE) >= 1);
  auto bb = geom::boundingBox(d.get(s)->shape, true);
  CHECK(bb.max.y == doctest::Approx(200).epsilon(0.01));
  CHECK(bb.max.z == doctest::Approx(30).epsilon(0.05));
}

TEST_CASE("NetworkSrf through two by two curves") {
  Document d;
  auto u1 = run1(d, "Line 0,0 100,0");
  auto u2 = run1(d, "InterpCrv 0,100 50,100,20 100,100 enter");
  auto v1 = run1(d, "Line 0,0 0,100");
  auto v2 = run1(d, "Line 100,0 100,100");
  auto s = run1(d, "NetworkSrf " + ref(u1) + " " + ref(u2) + " " + ref(v1) + " " + ref(v2) + " enter");
  CHECK(geom::area(d.get(s)->shape) > 9900);
  CHECK(geom::boundingBox(d.get(s)->shape, true).max.z > 5);
}

TEST_CASE("Patch fits a surface inside a closed boundary") {
  Document d;
  auto c = run1(d, "Circle 0,0 50");
  auto s = run1(d, "Patch " + ref(c) + " enter 10");
  CHECK(geom::area(d.get(s)->shape) == doctest::Approx(3.14159265 * 2500).epsilon(0.03));
}

TEST_CASE("BlendSrf joins two surface edges") {
  Document d;
  auto p1 = run1(d, "Plane 0,0 100,50");
  auto p2 = run1(d, "Plane 0,100,40 100,150,40");
  // Edge numbers on a rectangle follow its construction; pick the edges facing each other.
  int best1 = 0, best2 = 0;
  double d1 = 1e9, d2 = 1e9;
  int i = 0;
  for (TopExp_Explorer e(d.get(p1)->shape, TopAbs_EDGE); e.More(); e.Next()) {
    ++i;
    auto bb = geom::boundingBox(e.Current());
    if (std::abs(bb.min.y - 50) < 1e-6 && std::abs(bb.max.y - 50) < 1e-6 && d1 > 0) best1 = i, d1 = 0;
  }
  i = 0;
  for (TopExp_Explorer e(d.get(p2)->shape, TopAbs_EDGE); e.More(); e.Next()) {
    ++i;
    auto bb = geom::boundingBox(e.Current());
    if (std::abs(bb.min.y - 100) < 1e-6 && std::abs(bb.max.y - 100) < 1e-6 && d2 > 0) best2 = i, d2 = 0;
  }
  REQUIRE(best1 > 0);
  REQUIRE(best2 > 0);
  auto s = run1(d, "BlendSrf " + ref(p1) + ".e" + std::to_string(best1) + " " + ref(p2) + ".e" +
                       std::to_string(best2) + " 1");
  auto bb = geom::boundingBox(d.get(s)->shape, true);
  CHECK(bb.min.y == doctest::Approx(50).epsilon(0.01));
  CHECK(bb.max.y == doctest::Approx(100).epsilon(0.01));
  CHECK(bb.max.z == doctest::Approx(40).epsilon(0.01));
}

TEST_CASE("ExtrudeSrf makes a solid") {
  Document d;
  auto p = run1(d, "Plane 0,0 10,10");
  auto s = run1(d, "ExtrudeSrf " + ref(p) + " enter 5");
  CHECK(kind(d, s) == GeomKind::Solid);
  CHECK(geom::volume(d.get(s)->shape) == doctest::Approx(500));
}

TEST_CASE("ExtrudeCrvToPoint makes a cone") {
  Document d;
  auto c = run1(d, "Circle 0,0 10");
  auto s = run1(d, "ExtrudeCrvToPoint " + ref(c) + " enter 0,0,30 No");
  CHECK(geom::boundingBox(d.get(s)->shape, true).max.z == doctest::Approx(30));
  CHECK(geom::area(d.get(s)->shape) == doctest::Approx(3.14159265 * 10 * std::sqrt(100.0 + 900)).epsilon(0.01));
  auto solid = run1(d, "ExtrudeCrvToPoint " + ref(c) + " enter 0,0,30 Yes");
  CHECK(kind(d, solid) == GeomKind::Solid);
  CHECK(geom::volume(d.get(solid)->shape) == doctest::Approx(3.14159265 * 100 * 30 / 3).epsilon(0.01));
}

TEST_CASE("ExtrudeCrvTapered narrows a square") {
  Document d;
  auto r = run1(d, "Rectangle 0,0 100,100");
  auto s = run1(d, "ExtrudeCrvTapered " + ref(r) + " enter 50 10");
  auto bb = geom::boundingBox(d.get(s)->shape, true);
  CHECK(bb.max.z == doctest::Approx(50).epsilon(0.01));
  CHECK(geom::volume(d.get(s)->shape) > 0);
  CHECK(geom::volume(d.get(s)->shape) < 100 * 100 * 50);
}

TEST_CASE("RailRevolve follows the rail") {
  Document d;
  auto prof = run1(d, "Line 0,0,0 0,0,20");
  auto rail = run1(d, "Circle 0,0 50");
  (void)prof;
  auto pr = run1(d, "Line 50,0,0 50,0,20");
  auto s = run1(d, "RailRevolve " + ref(pr) + " " + ref(rail) + " 0,0,0 0,0,1");
  auto bb = geom::boundingBox(d.get(s)->shape, true);
  CHECK(bb.max.x == doctest::Approx(50).epsilon(0.02));
  CHECK(bb.min.x == doctest::Approx(-50).epsilon(0.02));
}

TEST_CASE("Rebuild keeps a curve's ends") {
  Document d;
  auto c = run1(d, "InterpCrv 0,0 30,20 60,-10 100,0 enter");
  CommandSession::runLine(d, "Rebuild " + ref(c) + " enter 6 3");
  auto bb = geom::boundingBox(d.get(c)->shape, true);
  CHECK(bb.min.x == doctest::Approx(0).epsilon(0.01));
  CHECK(bb.max.x == doctest::Approx(100).epsilon(0.01));
}

TEST_CASE("ExtractIsocurve, DupEdge and DupBorder copy curves") {
  Document d;
  auto p = run1(d, "Plane 0,0 100,50");
  auto iso = CommandSession::runLine(d, "ExtractIsocurve " + ref(p) + " 30,20 Both");
  CHECK(iso.size() == 2);
  for (auto id : iso) CHECK(kind(d, id) == GeomKind::Curve);
  auto edges = CommandSession::runLine(d, "DupEdge " + ref(p) + " enter");
  CHECK(edges.size() == 4);
  auto border = CommandSession::runLine(d, "DupBorder " + ref(p) + " enter");
  REQUIRE(border.size() == 1);
  CHECK(geom::length(d.get(border[0])->shape) == doctest::Approx(300));
}

TEST_CASE("Trim and Split on a surface, then Untrim and ShrinkTrimmedSrf") {
  Document d;
  auto p = run1(d, "Plane 0,0 100,100");
  auto c = run1(d, "Circle 50,50 20");
  CommandSession::runLine(d, "Trim " + ref(c) + " enter 50,50 enter");
  double holed = geom::area(d.get(p)->shape);
  CHECK(holed == doctest::Approx(10000 - 3.14159265 * 400).epsilon(0.01));
  CommandSession::runLine(d, "Untrim " + ref(p) + " enter");
  CHECK(geom::area(d.get(p)->shape) == doctest::Approx(10000).epsilon(0.01));

  auto line = run1(d, "Line 30,-10 30,110");
  auto pieces = CommandSession::runLine(d, "Split " + ref(p) + " enter " + ref(line) + " enter");
  REQUIRE(pieces.size() == 2);
  double total = 0;
  for (auto id : pieces) total += geom::area(d.get(id)->shape);
  CHECK(total == doctest::Approx(10000).epsilon(0.01));

  CommandSession::runLine(d, "ShrinkTrimmedSrf " + ref(pieces[0]) + " enter");
  CHECK(geom::area(d.get(pieces[0])->shape) > 0);
}

TEST_CASE("Flip and ExtendSrf") {
  Document d;
  auto p = run1(d, "Plane 0,0 100,50");
  CommandSession::runLine(d, "Flip " + ref(p) + " enter");
  CHECK(geom::area(d.get(p)->shape) == doctest::Approx(5000));
  CommandSession::runLine(d, "ExtendSrf 100,25 20");
  CHECK(geom::boundingBox(d.get(p)->shape, true).max.x == doctest::Approx(120).epsilon(0.01));
}

TEST_CASE("Contour slices a box every 10 units") {
  Document d;
  auto b = run1(d, "Box 0,0 100,100 45");
  auto ids = CommandSession::runLine(d, "Contour " + ref(b) + " enter 0,0,0 0,0,1 10");
  CHECK(ids.size() == 5);  // z = 0, 10, 20, 30, 40
}

TEST_CASE("ExtractSrf takes the top face off a box") {
  Document d;
  auto b = run1(d, "Box 0,0 10,10 10");
  int top = 0, i = 0;
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(d.get(b)->shape, TopAbs_FACE, faces);
  for (i = 1; i <= faces.Extent(); ++i)
    if (geom::boundingBox(faces(i), true).min.z > 9.99) top = i;
  REQUIRE(top > 0);
  auto out = CommandSession::runLine(d, "ExtractSrf " + ref(b) + ".f" + std::to_string(top) + " enter");
  REQUIRE(out.size() == 1);
  CHECK(geom::area(d.get(out[0])->shape) == doctest::Approx(100));
  CHECK(count(d.get(b)->shape, TopAbs_FACE) == 5);
  CHECK(kind(d, b) == GeomKind::PolySurface);
  auto borders = CommandSession::runLine(d, "DupFaceBorder " + ref(out[0]) + " enter");
  REQUIRE(borders.size() == 1);
  CHECK(geom::length(d.get(borders[0])->shape) == doctest::Approx(40));
}

TEST_CASE("ExtrudeSrfToPoint, ExtrudeSrfTapered and ExtrudeSrfAlongCrv") {
  Document d;
  auto p = run1(d, "Plane 0,0 10,10");
  auto pyr = run1(d, "ExtrudeSrfToPoint " + ref(p) + " enter 5,5,30");
  CHECK(kind(d, pyr) == GeomKind::Solid);
  CHECK(geom::volume(d.get(pyr)->shape) == doctest::Approx(1000).epsilon(0.01));
  auto tap = run1(d, "ExtrudeSrfTapered " + ref(p) + " enter 2 10");
  CHECK(geom::volume(d.get(tap)->shape) > 0);
  CHECK(geom::volume(d.get(tap)->shape) < 200);
  auto path = run1(d, "Line 0,0,0 0,0,20");
  auto along = run1(d, "ExtrudeSrfAlongCrv " + ref(p) + " enter " + ref(path));
  CHECK(geom::volume(d.get(along)->shape) == doctest::Approx(2000));
}

TEST_CASE("Intersect, Project and Pull") {
  Document d;
  auto s = run1(d, "Sphere 0,0,0 10");
  auto p = run1(d, "Plane -20,-20 20,20");
  auto ix = CommandSession::runLine(d, "Intersect " + ref(s) + " " + ref(p) + " enter");
  REQUIRE(ix.size() == 1);
  CHECK(geom::length(d.get(ix[0])->shape) == doctest::Approx(2 * 3.14159265 * 10).epsilon(0.01));

  auto c = run1(d, "Circle 0,0,30 5");
  auto pr = CommandSession::runLine(d, "Project " + ref(c) + " enter " + ref(s) + " enter");
  CHECK(pr.size() >= 1);
  for (auto id : pr) CHECK(geom::boundingBox(d.get(id)->shape, true).max.z < 10.01);

  auto l = run1(d, "Line -5,-5,1 5,5,1");
  auto pl = CommandSession::runLine(d, "Pull " + ref(l) + " enter " + ref(p));
  REQUIRE(pl.size() == 1);
  CHECK(geom::boundingBox(d.get(pl[0])->shape, true).max.z == doctest::Approx(0).epsilon(0.001));
}

TEST_CASE("FilletSrf and ChamferSrf between two crossing planes") {
  for (bool chamfer : {false, true}) {
    Document e;
    auto f = run1(e, "Plane -50,0 50,100");
    // A vertical plane through x = 0 from z = -50 to 50.
    auto w = run1(e, "SrfPt 0,0,-50 0,100,-50 0,100,50 0,0,50");
    auto out = CommandSession::runLine(e, std::string(chamfer ? "ChamferSrf" : "FilletSrf") + " 30,50,0 0,50,30 5");
    REQUIRE(out.size() == 1);
    CHECK(geom::boundingBox(e.get(f)->shape, true).min.x == doctest::Approx(5).epsilon(0.01));
    CHECK(geom::boundingBox(e.get(w)->shape, true).min.z == doctest::Approx(5).epsilon(0.01));
    double expect = chamfer ? 100 * 5 * std::sqrt(2.0) : 100 * 3.14159265 * 5 / 2;
    CHECK(geom::area(e.get(out[0])->shape) == doctest::Approx(expect).epsilon(0.01));
  }
}

TEST_CASE("control points move a curve and a trimmed surface") {
  Document d;
  auto c = run1(d, "InterpCrv 0,0 30,20 60,-10 100,0 enter");
  auto net = srf::controlPoints(d.get(c)->shape);
  REQUIRE(net.points.size() >= 4);
  auto moved = srf::moveControlPoints(d.get(c)->shape, {1}, {0, 0, 10});
  CHECK(geom::boundingBox(moved, true).max.z > 1);
  CHECK(srf::controlPoints(moved).points[1].z == doctest::Approx(net.points[1].z + 10));

  auto p = run1(d, "Plane 0,0 100,100");
  auto h = run1(d, "Circle 50,50 20");
  CommandSession::runLine(d, "Trim " + ref(h) + " enter 50,50 enter");
  auto pn = srf::controlPoints(d.get(p)->shape);
  REQUIRE(pn.uCount >= 2);
  REQUIRE(pn.vCount >= 2);
  // Lift the far corner: the hole stays, the surface bends up.
  auto bent = srf::moveControlPoints(d.get(p)->shape, {int(pn.points.size()) - 1}, {0, 0, 30});
  CHECK(geom::isValid(bent));
  CHECK(geom::boundingBox(bent, true).max.z > 20);
  int wires = 0;
  for (TopExp_Explorer w(bent, TopAbs_WIRE); w.More(); w.Next()) ++wires;
  CHECK(wires == 2);
}

TEST_CASE("Fin, Ribbon, ChangeDegree, InsertKnot and InterpCrvOnSrf") {
  Document d;
  auto p = run1(d, "Plane 0,0 100,100");
  auto l = run1(d, "Line 10,50 90,50");
  auto f = run1(d, "Fin " + ref(l) + " " + ref(p) + " 20");
  CHECK(geom::area(d.get(f)->shape) == doctest::Approx(80 * 20).epsilon(0.01));
  CHECK(geom::boundingBox(d.get(f)->shape, true).max.z == doctest::Approx(20).epsilon(0.01));

  auto c = run1(d, "Line 0,200 100,200");
  auto r = run1(d, "Ribbon " + ref(c) + " 10");
  CHECK(geom::area(d.get(r)->shape) == doctest::Approx(1000).epsilon(0.01));

  auto ic = run1(d, "InterpCrv 0,300 30,320 60,290 100,300 enter");
  int before = int(srf::controlPoints(d.get(ic)->shape).points.size());
  CommandSession::runLine(d, "ChangeDegree " + ref(ic) + " enter 5");
  CHECK(int(srf::controlPoints(d.get(ic)->shape).points.size()) > before);
  double len = geom::length(d.get(ic)->shape);
  int n = int(srf::controlPoints(d.get(ic)->shape).points.size());
  CommandSession::runLine(d, "InsertKnot " + ref(ic) + " 50,305");
  CHECK(int(srf::controlPoints(d.get(ic)->shape).points.size()) == n + 1);
  CHECK(geom::length(d.get(ic)->shape) == doctest::Approx(len).epsilon(0.001));

  auto s = run1(d, "Sphere 0,0,500 50");
  auto on = run1(d, "InterpCrvOnSrf " + ref(s) + " 50,0,500 0,50,500 -50,0,500 enter");
  // Points on the equator: the curve stays on the sphere.
  CHECK(geom::boundingBox(d.get(on)->shape, true).max.z == doctest::Approx(500).epsilon(0.001));
  CHECK(geom::distance(d.get(on)->shape, d.get(s)->shape) < 1e-3);
}

TEST_CASE("MergeSrf joins two surfaces that share an edge; UnrollSrf lays a cylinder and a cone flat") {
  Document d;
  auto a = run1(d, "SrfPt 0,0 100,0 100,100,20 0,100,20");
  auto b = run1(d, "SrfPt 100,0 200,0,-10 200,100,30 100,100,20");
  double area = geom::area(d.get(a)->shape) + geom::area(d.get(b)->shape);
  CommandSession::runLine(d, "MergeSrf " + ref(a) + " " + ref(b));
  CHECK(d.get(b) == nullptr);
  CHECK(count(d.get(a)->shape, TopAbs_FACE) == 1);
  CHECK(geom::area(d.get(a)->shape) == doctest::Approx(area).epsilon(0.02));

  auto cyl = run1(d, "Cylinder 500,0,0 10 50");
  auto flat = CommandSession::runLine(d, "UnrollSrf " + ref(cyl) + " enter");
  REQUIRE(flat.size() == 3);  // two caps and the side
  double total = 0;
  for (auto id : flat) {
    total += geom::area(d.get(id)->shape);
    CHECK(geom::boundingBox(d.get(id)->shape, true).max.z == doctest::Approx(0).epsilon(1e-6));
  }
  CHECK(total == doctest::Approx(2 * 3.14159265 * 10 * 50 + 2 * 3.14159265 * 100).epsilon(0.01));

  auto cone = run1(d, "ExtrudeCrvToPoint " + ref(run1(d, "Circle 800,0 30")) + " enter 800,0,40 No");
  auto fc = CommandSession::runLine(d, "UnrollSrf " + ref(cone) + " enter");
  REQUIRE(fc.size() == 1);
  CHECK(geom::area(d.get(fc[0])->shape) == doctest::Approx(geom::area(d.get(cone)->shape)).epsilon(0.01));
}

TEST_CASE("MatchSrf moves a surface's edge onto another's, with tangency") {
  Document d;
  auto a = run1(d, "SrfPt 0,0 100,0 100,100 0,100");
  auto b = run1(d, "SrfPt 120,0,10 220,0,30 220,100,30 120,100,10");
  auto edgeAt = [&](ObjectId id, double x) {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(d.get(id)->shape, TopAbs_EDGE, m);
    for (int i = 1; i <= m.Extent(); ++i) {
      auto bb = geom::boundingBox(m(i), true);
      if (std::abs(bb.min.x - x) < 1e-6 && std::abs(bb.max.x - x) < 1e-6) return i;
    }
    return 0;
  };
  int ea = edgeAt(a, 100), eb = edgeAt(b, 120);
  REQUIRE(ea > 0);
  REQUIRE(eb > 0);
  CommandSession::runLine(d, "MatchSrf " + ref(a) + ".e" + std::to_string(ea) + " " + ref(b) + ".e" + std::to_string(eb) +
                                 " Tangency");
  // A now reaches B's edge.
  auto bbA = geom::boundingBox(d.get(a)->shape, true);
  CHECK(bbA.max.x == doctest::Approx(120).epsilon(0.002));
  auto pv = geom::point({120, 50, 10}).shape;
  CHECK(geom::distance(d.get(a)->shape, pv) < 0.2);
  // Near the join A rises at B's slope (0.2): 5 mm back from the edge it is about 1 mm lower.
  auto probe = geom::point({115, 50, 9}).shape;
  CHECK(geom::distance(d.get(a)->shape, probe) < 0.6);
}

TEST_CASE("UntrimAll, RebuildUV, MergeAllEdges, RebuildEdges, CreateUVCrv and EvaluateUVPt") {
  Document d;
  auto s = run1(d, "SrfPt 0,0 100,0 100,100 0,100");
  auto c = run1(d, "Circle 50,50 20");
  CommandSession::runLine(d, "Trim " + ref(s) + " " + ref(c) + " enter 50,50");
  ObjectId trimmed = 0;
  for (auto id : d.objectIds())
    if (d.get(id)->kind() == GeomKind::Surface) trimmed = id;
  REQUIRE(trimmed != 0);
  double holed = geom::area(d.get(trimmed)->shape);
  CHECK(holed < 10000 - 1000);
  // CreateUVCrv gives the outer square and the hole.
  auto uv = CommandSession::runLine(d, "CreateUVCrv " + ref(trimmed));
  CHECK(uv.size() == 2);
  CommandSession::runLine(d, "EvaluateUVPt " + ref(trimmed) + " 25,25");
  CommandSession::runLine(d, "UntrimAll " + ref(trimmed) + " enter");
  CHECK(geom::area(d.get(trimmed)->shape) == doctest::Approx(10000).epsilon(0.01));
  CommandSession::runLine(d, "RebuildUV " + ref(trimmed) + " enter 6 4 3");
  CHECK(geom::area(d.get(trimmed)->shape) == doctest::Approx(10000).epsilon(0.01));
  auto box = run1(d, "Box 0,0,0 10,10 10");
  CommandSession::runLine(d, "RebuildEdges " + ref(box) + " enter");
  CHECK(count(d.get(box)->shape, TopAbs_FACE) == 6);
  // Two boxes unioned leave split faces; MergeAllEdges brings them back to 6.
  auto b2 = run1(d, "Box 10,0,0 20,10 10");
  auto u = run1(d, "BooleanUnion " + ref(box) + " " + ref(b2) + " enter");
  CommandSession::runLine(d, "MergeAllEdges " + ref(u) + " enter");
  CHECK(count(d.get(u)->shape, TopAbs_FACE) == 6);
}

TEST_CASE("SrfPtGrid, Heightfield, MakePeriodic and RemoveKnot") {
  Document d;
  auto g = run1(d, "SrfPtGrid 3 0,0,0 50,0,10 100,0,0 0,50,10 50,50,20 100,50,10 0,100,0 50,100,10 100,100,0 enter");
  CHECK(kind(d, g) == GeomKind::Surface);
  CHECK(geom::distance(d.get(g)->shape, geom::point({50, 50, 20}).shape) < 1e-3);
  // A 4 x 4 grey image that brightens from black on the left to white on the right.
  std::string path = "heightfield_test.pgm";
  {
    std::ofstream f(path, std::ios::binary);
    f << "P5\n4 4\n255\n";
    for (int r = 0; r < 4; ++r)
      for (int col = 0; col < 4; ++col) f.put(char(col * 85));
  }
  auto h = run1(d, "Heightfield " + path + " 0,0 400 400 50 12");
  auto bb = geom::boundingBox(d.get(h)->shape, true);
  CHECK(bb.max.z == doctest::Approx(50).epsilon(0.05));
  CHECK(bb.min.z == doctest::Approx(0).epsilon(0.05));
  std::remove(path.c_str());
  auto c = run1(d, "Circle 0,0 30");
  CommandSession::runLine(d, "MakeNonPeriodic " + ref(c) + " enter");
  CommandSession::runLine(d, "MakePeriodic " + ref(c) + " enter");
  CHECK(geom::length(d.get(c)->shape) == doctest::Approx(2 * M_PI * 30).epsilon(0.01));
  auto cv = run1(d, "Curve 0,0 10,10 20,0 30,10 40,0 50,10 enter");
  double before = geom::length(d.get(cv)->shape);
  CommandSession::runLine(d, "InsertKnot " + ref(cv) + " 25,5 enter");
  CommandSession::runLine(d, "RemoveKnot " + ref(cv) + " 25,5");
  CHECK(geom::length(d.get(cv)->shape) == doctest::Approx(before).epsilon(0.05));
}

TEST_CASE("Length of an ellipse is exact") {
  Document d;
  auto e = run1(d, "Ellipse 0,0 60 30");
  CHECK(geom::length(d.get(e)->shape) == doctest::Approx(290.65345).epsilon(1e-6));
}

TEST_CASE("Shell with no open faces leaves a closed hollow solid") {
  Document d;
  auto b = run1(d, "Box 0,0,0 100,100 50");
  CommandSession::runLine(d, "Shell " + ref(b) + " 3");
  CHECK(count(d.get(b)->shape, TopAbs_FACE) == 12);
  CHECK(geom::volume(d.get(b)->shape) == doctest::Approx(500000 - 94 * 94 * 44).epsilon(1e-6));
}

TEST_CASE("Fifth set: SrfControlPtGrid, Reparameterize, ApplyCrv, CurveThroughSrfControlPt, ShrinkTrimmedSrfToEdge") {
  Document d;
  auto g = run1(d, "SrfControlPtGrid 3 2 0,0,0 50,0,0 100,0,0 0,50,0 50,50,40 100,50,0 0,100,0 50,100,0 100,100,0 enter");
  CHECK(kind(d, g) == GeomKind::Surface);
  auto bb = geom::boundingBox(d.get(g)->shape, true);
  CHECK(bb.max.z > 5);
  CHECK(bb.max.z < 40);  // control points pull, they are not passed through
  // Automatic domain: u runs 0 to about 100 (the surface's length).
  CommandSession::runLine(d, "Reparameterize " + ref(g) + " enter Automatic");
  auto [u, v] = srf::evaluateUV(d.get(g)->shape, {100, 100, 0});
  CHECK(u > 99);
  CHECK(v > 99);
  // A line drawn at v = 50 in (u, v) space lands across the middle of the surface.
  auto ln = run1(d, "Line 10,50 90,50");
  auto on = run1(d, "ApplyCrv " + ref(ln) + " enter " + ref(g));
  CHECK(geom::distance(d.get(on)->shape, d.get(g)->shape) < 0.01);
  auto row = run1(d, "CurveThroughSrfControlPt " + ref(g) + " 50,50,40 U");
  CHECK(geom::distance(d.get(row)->shape, geom::point({50, 50, 40}).shape) < 1e-4);
  auto pl = run1(d, "Plane 0,0 100,100");
  auto c = run1(d, "Circle 50,50 20");
  CommandSession::runLine(d, "Trim " + ref(pl) + " " + ref(c) + " enter 5,5");
  ObjectId disc = 0;
  for (auto id : d.objectIds())
    if (id != g && d.get(id)->kind() == GeomKind::Surface && geom::area(d.get(id)->shape) < 2000) disc = id;
  REQUIRE(disc != 0);
  double area = geom::area(d.get(disc)->shape);
  CommandSession::runLine(d, "ShrinkTrimmedSrfToEdge " + ref(disc) + " enter");
  CHECK(geom::area(d.get(disc)->shape) == doctest::Approx(area).epsilon(1e-4));
}

TEST_CASE("Fifth set: SplitFace, SplitEdge, MergeEdge, JoinEdge, EdgeContinuity, FitSrf") {
  Document d;
  auto b = run1(d, "Box 0,0,0 100,100 50");
  auto ln = run1(d, "Line 50,-10,60 50,110,60");
  // the top face: find it by height
  int top = 0;
  {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(d.get(b)->shape, TopAbs_FACE, m);
    for (int i = 1; i <= m.Extent(); ++i)
      if (geom::boundingBox(m(i)).min.z > 49) top = i;
  }
  REQUIRE(top > 0);
  CommandSession::runLine(d, "SplitFace " + ref(b) + ".f" + std::to_string(top) + " " + ref(ln) + " enter");
  CHECK(count(d.get(b)->shape, TopAbs_FACE) == 7);
  CHECK(geom::volume(d.get(b)->shape) == doctest::Approx(500000).epsilon(1e-6));
  CommandSession::runLine(d, "MergeEdge " + ref(b) + " enter");
  CHECK(count(d.get(b)->shape, TopAbs_FACE) == 7);  // faces stay; only edges merge
  auto b2 = run1(d, "Box 200,0,0 300,100 50");
  int e1 = 0;
  {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(d.get(b2)->shape, TopAbs_EDGE, m);
    for (int i = 1; i <= m.Extent(); ++i) {
      auto bb = geom::boundingBox(m(i));
      if (bb.min.z > 49 && bb.max.x - bb.min.x > 99) e1 = i;
    }
  }
  REQUIRE(e1 > 0);
  int edgesBefore = count(d.get(b2)->shape, TopAbs_EDGE);
  CommandSession::runLine(d, "SplitEdge " + ref(b2) + ".e" + std::to_string(e1) + " 250,0,50");
  // TopExp_Explorer counts each edge once per face it bounds; one edge became two on both faces.
  CHECK(count(d.get(b2)->shape, TopAbs_EDGE) == edgesBefore + 2);
  CHECK(geom::volume(d.get(b2)->shape) == doctest::Approx(500000).epsilon(1e-6));
  // Two surfaces 0.05 apart join with JoinEdge's looser tolerance.
  auto s1 = run1(d, "SrfPt 0,300 100,300 100,400 0,400");
  auto s2 = run1(d, "SrfPt 100.05,300 200,300 200,400 100.05,400");
  CommandSession::runLine(d, "JoinEdge " + ref(s1) + " " + ref(s2) + " enter 0.1");
  CHECK(!d.get(s2));
  CHECK(count(d.get(s1)->shape, TopAbs_FACE) == 2);
  // Twelve edges of the box and one more where an edge was split; all of them square corners.
  std::string report;
  CommandSession::runLine(d, "EdgeContinuity " + ref(b2) + " enter", Plane::worldXY(), [&](const std::string& m) { report += m; });
  CHECK(report.find("13 joined edges") != std::string::npos);
  CHECK(report.find("largest kink 90 degrees") != std::string::npos);
  CHECK(report.find("13 G0") != std::string::npos);
  auto w = run1(d, "SrfPtGrid 3 0,500,0 50,500,10 100,500,0 0,550,10 50,550,20 100,550,10 0,600,0 50,600,10 100,600,0 enter");
  CommandSession::runLine(d, "FitSrf " + ref(w) + " enter 3 0.01");
  CHECK(geom::distance(d.get(w)->shape, geom::point({50, 550, 20}).shape) < 0.02);
}

TEST_CASE("Fifth set: Drape, OrientOnSrf, ArraySrf") {
  Document d;
  run1(d, "Sphere 50,50 30");
  auto dr = run1(d, "Drape 0,0 100,100 20");
  auto bb = geom::boundingBox(d.get(dr)->shape, true);
  CHECK(bb.max.z > 24);
  CHECK(bb.max.z <= 30.001);                               // never above the sphere
  CHECK(bb.min.z == doctest::Approx(-30).epsilon(0.01));  // misses hang to the bottom of the objects
  auto base = run1(d, "Box -5,-5,0 5,5 20");
  auto cyl = run1(d, "Cylinder 300,0 50 100");
  auto copies = CommandSession::runLine(d, "OrientOnSrf " + ref(base) + " enter 0,0,0 enter " + ref(cyl) + " 350,0,50 enter");
  REQUIRE(copies.size() == 1);
  // Standing out of the cylinder side along +x: the copy reaches 20 mm out from the surface.
  auto cb = geom::boundingBox(d.get(copies[0])->shape);
  CHECK(cb.max.x == doctest::Approx(370).epsilon(0.001));
  auto pl = run1(d, "Plane 0,500 100,600");
  auto arr = CommandSession::runLine(d, "ArraySrf " + ref(base) + " enter 0,0,0 " + ref(pl) + " 3 2");
  CHECK(arr.size() == 6);
}

TEST_CASE("A long part bent half way round follows the true curve") {
  Document d;
  auto bar = run1(d, "Box 0,0 200,10 10");
  CommandSession::runLine(d, "Bend " + ref(bar) + " enter 0,0,0 200,0,0 180");
  REQUIRE(kind(d, bar) == GeomKind::Solid);
  // The spine lies along one corner, so the section's middle runs 5 mm inside its arc.
  CHECK(geom::volume(d.get(bar)->shape) == doctest::Approx(200 * 100 - M_PI * 5 * 100).epsilon(2e-5));
  const double R = 200 / M_PI;
  for (double a : {0.2, 0.9, 1.7, 2.6})
    CHECK(geom::distance(d.get(bar)->shape, geom::point({R * std::sin(a), R * (1 - std::cos(a)), 5}).shape) < 0.005);
}

TEST_CASE("Space warps: Twist, Taper, Bend, Flow, FlowAlongSrf") {
  Document d;
  auto bx = run1(d, "Box -10,-10,0 10,10 100");
  CommandSession::runLine(d, "Twist " + ref(bx) + " enter 0,0,0 0,0,100 90");
  CHECK(kind(d, bx) == GeomKind::Solid);
  CHECK(geom::volume(d.get(bx)->shape) == doctest::Approx(40000).epsilon(0.01));  // twisting keeps the volume
  // The top square has turned 90 degrees: its corner (10,10,100) is now at (-10,10,100).
  CHECK(geom::distance(d.get(bx)->shape, geom::point({-10, 10, 100}).shape) < 0.05);
  auto bx2 = run1(d, "Box 90,-10,0 110,10 100");
  CommandSession::runLine(d, "Taper " + ref(bx2) + " enter 100,0,0 100,0,100 10 5");
  auto tb = geom::boundingBox(d.get(bx2)->shape, true);
  CHECK(tb.max.x == doctest::Approx(110).epsilon(1e-3));
  CHECK(geom::distance(d.get(bx2)->shape, geom::point({105, 5, 100}).shape) < 0.05);
  // A 100 mm rod bent by 90 degrees about its spine ends 63.66 mm (2R/pi * ... ) away in both directions.
  auto rod = run1(d, "Line 0,200,0 100,200,0");
  CommandSession::runLine(d, "Bend " + ref(rod) + " enter 0,200,0 100,200,0 90");
  double R = 100 / (M_PI / 2);
  CHECK(geom::length(d.get(rod)->shape) == doctest::Approx(100).epsilon(0.002));
  CHECK(geom::distance(d.get(rod)->shape, geom::point({R, 200 + R, 0}).shape) < 0.05);
  // Flow a short bar from a straight line onto a quarter circle.
  auto base = run1(d, "Line 0,400,0 157.08,400,0");
  auto arc = run1(d, "Arc ThroughPoint 0,400 70.7107,429.2893 100,500");
  auto bar = run1(d, "Box 0,395,0 157.08,405 5");
  auto flowed = CommandSession::runLine(d, "Flow " + ref(bar) + " enter " + ref(base) + " " + ref(arc));
  REQUIRE(flowed.size() == 1);
  CHECK(geom::volume(d.get(flowed[0])->shape) == doctest::Approx(157.08 * 10 * 5).epsilon(0.02));
  // FlowAlongSrf: a point-sized box from the middle of a flat square onto the middle of a raised one.
  auto s1 = run1(d, "Plane 0,700 100,800");
  auto s2 = run1(d, "SrfPt 200,700,0 400,700,0 400,900,100 200,900,100");
  auto cube = run1(d, "Box 45,745,0 55,755 10");
  CommandSession::runLine(d, "FlowAlongSrf " + ref(cube) + " enter " + ref(s1) + " " + ref(s2));
  auto cb = geom::boundingBox(d.get(cube)->shape);
  CHECK(cb.min.x == doctest::Approx(290).epsilon(0.01));
  CHECK((cb.min.y + cb.max.y) / 2 == doctest::Approx(800).epsilon(0.01));
  auto ball = run1(d, "Sphere 50,750,0 15");
  CommandSession::runLine(d, "FlowAlongSrf " + ref(ball) + " enter " + ref(s1) + " " + ref(s2));
  CHECK(kind(d, ball) == GeomKind::Solid);
}

TEST_CASE("Sixth set: Silhouette, DevLoft, SetSurfaceTangent, FitCurveToSurface") {
  Document d;
  auto sp = run1(d, "Sphere 0,0 50");
  auto outl = CommandSession::runLine(d, "Silhouette " + ref(sp) + " enter");
  REQUIRE(!outl.empty());
  double total = 0;
  for (auto id : outl) total += geom::length(d.get(id)->shape);
  CHECK(total == doctest::Approx(2 * M_PI * 50).epsilon(0.01));  // the equator, seen from above
  auto bx = run1(d, "Box 200,0,0 300,100 50");
  auto bo = CommandSession::runLine(d, "Silhouette " + ref(bx) + " enter");
  double bl = 0;
  for (auto id : bo) bl += geom::length(d.get(id)->shape);
  CHECK(bl == doctest::Approx(400).epsilon(1e-6));  // the top square
  // DevLoft between two lines in different planes is a flat-ish ruled surface that unrolls without stretch.
  auto r1 = run1(d, "Curve 0,300,0 50,320,0 100,300,0 enter");
  auto r2 = run1(d, "Curve 0,300,100 50,340,100 100,300,100 enter");
  auto dl = run1(d, "DevLoft " + ref(r1) + " " + ref(r2) + " 20");
  CHECK(kind(d, dl) == GeomKind::Surface);
  auto flat = srf::flatten(d.get(dl)->shape, true);
  CHECK(geom::area(flat.flat) == doctest::Approx(geom::area(d.get(dl)->shape)).epsilon(0.01));
  auto pl = run1(d, "SrfPtGrid 3 0,500,0 50,500,0 100,500,0 0,550,0 50,550,0 100,550,0 0,600,0 50,600,0 100,600,0 enter");
  int e1 = 0;
  {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(d.get(pl)->shape, TopAbs_EDGE, m);
    for (int i = 1; i <= m.Extent(); ++i)
      if (geom::boundingBox(m(i)).max.y < 500.01) e1 = i;
  }
  REQUIRE(e1 > 0);
  CommandSession::runLine(d, "SetSurfaceTangent " + ref(pl) + ".e" + std::to_string(e1) + " 0,0,0 0,1,1");
  // The surface now leaves the y = 500 edge rising at 45 degrees: just inside, it is above the plane.
  auto bb = geom::boundingBox(d.get(pl)->shape, true);
  CHECK(bb.max.z > 5);
  auto ln = run1(d, "Line 10,520,30 90,580,30");
  auto fc = run1(d, "FitCurveToSurface " + ref(ln) + " enter " + ref(pl));
  CHECK(geom::distance(d.get(fc)->shape, d.get(pl)->shape) < 0.05);
}

TEST_CASE("Sixth set: Squish, Smash, FlattenSrf, ConnectSrf") {
  Document d;
  // A cylinder wall is developable: Squish lays it flat with no stretch, as a 2 pi r x h rectangle.
  auto cyl = run1(d, "Cylinder 0,0 50 100");
  auto faces = CommandSession::runLine(d, "Explode " + ref(cyl));
  ObjectId wall = 0;
  for (auto id : d.objectIds())
    if (d.get(id)->kind() == GeomKind::Surface && geom::area(d.get(id)->shape) > 20000) wall = id;
  REQUIRE(wall != 0);
  auto sq = run1(d, "Squish " + ref(wall));
  CHECK(geom::area(d.get(sq)->shape) == doctest::Approx(2 * M_PI * 50 * 100).epsilon(0.01));
  auto fs = CommandSession::runLine(d, "FlattenSrf " + ref(wall));
  CHECK(fs.size() >= 4);
  // A sphere cap is not developable: Squish keeps the area within a few percent, Smash less so.
  auto sp = run1(d, "Sphere 300,0 50");
  auto cut = run1(d, "Box 200,-100,-100 400,100 125");  // keeps the top 25 mm
  CommandSession::runLine(d, "BooleanDifference " + ref(sp) + " enter " + ref(cut) + " enter");
  TopoDS_Shape capFace;
  for (TopExp_Explorer e(d.get(sp)->shape, TopAbs_FACE); e.More(); e.Next())
    if (geom::area(e.Current()) > 5000) capFace = e.Current();
  REQUIRE(!capFace.IsNull());
  auto cap = srf::flatten(capFace, true);
  double capArea = geom::area(capFace);
  CHECK(geom::area(cap.flat) == doctest::Approx(capArea).epsilon(0.05));
  // ConnectSrf: two planes that stop short of each other are extended to meet.
  auto a = run1(d, "SrfPt 0,500,0 100,500,0 100,600,0 0,600,0");
  auto b = run1(d, "SrfPt 150,500,50 150,600,50 150,600,150 150,500,150");
  CommandSession::runLine(d, "ConnectSrf " + ref(a) + " 99,550,0 " + ref(b) + " 150,550,51");
  auto ab = geom::boundingBox(d.get(a)->shape, true), bbx = geom::boundingBox(d.get(b)->shape, true);
  CHECK(ab.max.x == doctest::Approx(150).epsilon(1e-4));
  CHECK(bbx.min.z == doctest::Approx(0).epsilon(1e-3));
}

TEST_CASE("FilletSrfCrv, FilletSrfToRail, RefitTrim, ReplaceEdge") {
  Document d;
  auto pl = run1(d, "Plane -50,-50 150,150");
  auto ln = run1(d, "Line 0,0,10 100,0,10");
  auto fl = run1(d, "FilletSrfCrv " + ref(pl) + " " + ref(ln) + " 10");
  // The fillet passes through the curve and touches the plane.
  CHECK(geom::distance(d.get(fl)->shape, d.get(ln)->shape) < 0.01);
  auto bb = geom::boundingBox(d.get(fl)->shape, true);
  CHECK(bb.min.z == doctest::Approx(0).epsilon(0.01));
  // Two walls at right angles; a rail on the floor 10 mm from the wall gives a 10 mm quarter round.
  auto floor = run1(d, "Plane 0,300 200,500");
  auto wall = run1(d, "SrfPt 0,300,0 200,300,0 200,300,100 0,300,100");
  auto rail = run1(d, "Line 0,310,0 200,310,0");
  auto fr = run1(d, "FilletSrfToRail " + ref(rail) + " " + ref(floor) + " " + ref(wall));
  CHECK(geom::area(d.get(fr)->shape) == doctest::Approx(M_PI / 2 * 10 * 200).epsilon(0.02));
  // A plane trimmed by a line across it: RefitTrim turns the cut into a natural edge with the same area.
  auto sq = run1(d, "SrfPt 0,700,0 100,700,0 100,800,0 0,800,0");
  auto cut = run1(d, "Line -10,760 110,760");
  CommandSession::runLine(d, "Trim " + ref(sq) + " " + ref(cut) + " enter 50,790");
  double area = geom::area(d.get(sq)->shape);
  CHECK(area == doctest::Approx(6000).epsilon(1e-3));
  int e1 = 0;
  {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(d.get(sq)->shape, TopAbs_EDGE, m);
    for (int i = 1; i <= m.Extent(); ++i) {
      auto b = geom::boundingBox(m(i));
      if (std::abs(b.min.y - 760) < 0.01 && std::abs(b.max.y - 760) < 0.01) e1 = i;
    }
  }
  REQUIRE(e1 > 0);
  CommandSession::runLine(d, "ReplaceEdge " + ref(sq) + ".e" + std::to_string(e1));
  CHECK(geom::area(d.get(sq)->shape) == doctest::Approx(6000).epsilon(1e-3));
  CommandSession::runLine(d, "RefitTrim " + ref(sq) + ".e" + std::to_string(e1));
  CHECK(geom::area(d.get(sq)->shape) == doctest::Approx(6000).epsilon(1e-3));
}
