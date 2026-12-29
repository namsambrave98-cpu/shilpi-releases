// Everyday commands: measuring, extra solids, curves through points, curve pieces, Shear.
#include <TopExp_Explorer.hxx>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include <cmath>
#include <doctest.h>

using namespace ak;

namespace {
const double kPi = 3.14159265358979323846;
std::string said(Document& d, const std::string& line) {
  std::string all;
  CommandSession::runLine(d, line, Plane::worldXY(), [&](const std::string& m) { all += m + "\n"; });
  return all;
}
Vec3 pointOf(Document& d, ObjectId id) { return geom::boundingBox(d.get(id)->shape).center(); }
}  // namespace

TEST_CASE("Centroids, moments, radius, curvature, closest point, deviation, evaluate") {
  Document d;
  auto box = CommandSession::runLine(d, "Box 0,0 10,20 30");
  auto vc = CommandSession::runLine(d, "VolumeCentroid #" + std::to_string(box[0]) + " enter");
  REQUIRE(vc.size() == 1);
  Vec3 p = pointOf(d, vc[0]);
  CHECK(p.x == doctest::Approx(5));
  CHECK(p.y == doctest::Approx(10));
  CHECK(p.z == doctest::Approx(15));
  auto rect = CommandSession::runLine(d, "Rectangle 0,0 10,4");
  auto ac = CommandSession::runLine(d, "AreaCentroid #" + std::to_string(rect[0]) + " enter");
  REQUIRE(ac.size() == 1);
  CHECK(pointOf(d, ac[0]).x == doctest::Approx(5));
  CHECK(said(d, "VolumeMoments #" + std::to_string(box[0]) + " enter").find("volume 6000") != std::string::npos);
  auto circ = CommandSession::runLine(d, "Circle 100,0 7.5");
  CHECK(said(d, "Radius #" + std::to_string(circ[0]) + " 100,7.5,0").find("Radius = 7.5") != std::string::npos);
  CHECK(said(d, "Diameter #" + std::to_string(circ[0]) + " 100,7.5,0").find("Diameter = 15") != std::string::npos);
  auto sph = CommandSession::runLine(d, "Sphere 0,100,0 4");
  CHECK(said(d, "Curvature #" + std::to_string(sph[0]) + " 4,100,0").find("radii 4") != std::string::npos);
  auto cp = CommandSession::runLine(d, "ClosestPt #" + std::to_string(box[0]) + " enter 5,10,50");
  REQUIRE(cp.size() == 1);
  CHECK(pointOf(d, cp[0]).z == doctest::Approx(30));
  auto l1 = CommandSession::runLine(d, "Line 0,200 10,200");
  auto l2 = CommandSession::runLine(d, "Line 0,203 10,201");
  std::string dev = said(d, "CrvDeviation #" + std::to_string(l1[0]) + " #" + std::to_string(l2[0]));
  CHECK(dev.find("Largest gap 2.94") != std::string::npos);
  CHECK(dev.find("smallest gap 1") != std::string::npos);
  CHECK(said(d, "EvaluatePt 1,2,3").find("World 1, 2, 3") != std::string::npos);
}

TEST_CASE("TruncatedCone, TruncatedPyramid, Tube, Paraboloid") {
  Document d;
  auto c = CommandSession::runLine(d, "TruncatedCone 0,0,0 10 12 5");
  CHECK(geom::volume(d.get(c[0])->shape) == doctest::Approx(kPi * 12 / 3 * (100 + 50 + 25)).epsilon(1e-6));
  auto p = CommandSession::runLine(d, "TruncatedPyramid 0,0,0 10 5 4 12");
  // square bases with corner radius r have area 2 r^2
  double A1 = 200, A2 = 50;
  CHECK(geom::volume(d.get(p[0])->shape) == doctest::Approx(12.0 / 3 * (A1 + A2 + std::sqrt(A1 * A2))).epsilon(1e-6));
  auto t = CommandSession::runLine(d, "Tube 0,0,0 10 8 20");
  CHECK(geom::volume(d.get(t[0])->shape) == doctest::Approx(kPi * (100 - 64) * 20).epsilon(1e-6));
  auto pb = CommandSession::runLine(d, "Paraboloid 0,0,0 5 20 Yes");
  // volume of a paraboloid dish of depth h and rim radius R: pi R^2 h / 2, with R^2 = 4 f h
  CHECK(geom::volume(d.get(pb[0])->shape) == doctest::Approx(kPi * (4 * 5 * 20) * 20 / 2).epsilon(1e-3));
}

TEST_CASE("Curves through points, point grid, curve pieces, ExtractPt, Shear") {
  Document d;
  CommandSession::runLine(d, "Points 0,0 10,1 20,-1 30,0 enter");
  auto ct = CommandSession::runLine(d, "CurveThroughPt #1 #2 #3 #4 enter No");
  REQUIRE(ct.size() == 1);
  CHECK(geom::distance(d.get(ct[0])->shape, geom::point({20, -1, 0}).shape) < 1e-7);
  auto lt = CommandSession::runLine(d, "LineThroughPt #1 #2 #3 #4 enter");
  REQUIRE(lt.size() == 1);
  CHECK(geom::length(d.get(lt[0])->shape) == doctest::Approx(30).epsilon(1e-2));
  Document g;
  auto grid = CommandSession::runLine(g, "PointGrid 0,0 3 4 10 10");
  CHECK(grid.size() == 12);
  auto pl = CommandSession::runLine(g, "PlaneThroughPt all enter");
  REQUIRE(pl.size() == 1);
  CHECK(geom::area(g.get(pl[0])->shape) == doctest::Approx(600).epsilon(1e-6));
  Document s;
  auto ln = CommandSession::runLine(s, "Line 0,0 100,0");
  auto ex = CommandSession::runLine(s, "ExtractSubCrv #1 20,0 50,0");
  REQUIRE(ex.size() == 1);
  CHECK(geom::length(s.get(ex[0])->shape) == doctest::Approx(30));
  auto del = CommandSession::runLine(s, "DeleteSubCrv #1 20,0 50,0");
  CHECK(del.size() == 2);
  CHECK(geom::length(s.get(ln[0])->shape) == doctest::Approx(20));
  auto arc = CommandSession::runLine(s, "Circle 0,100 10");
  CommandSession::runLine(s, "SubCrv #" + std::to_string(arc[0]) + " 10,100 0,110");
  CHECK(geom::length(s.get(arc[0])->shape) == doctest::Approx(kPi * 10 / 2).epsilon(1e-6));
  auto pts = CommandSession::runLine(s, "ExtractPt #" + std::to_string(ln[0]) + " enter");
  CHECK(pts.size() == 2);
  Document h;
  auto b = CommandSession::runLine(h, "Box 0,0 10,10 10");
  CommandSession::runLine(h, "Shear #1 enter 0,0,0 0,10,0 -45");
  BBox bb = geom::boundingBox(h.get(b[0])->shape, true);
  CHECK(geom::volume(h.get(b[0])->shape) == doctest::Approx(1000).epsilon(1e-6));
  CHECK(bb.size().x == doctest::Approx(20).epsilon(1e-6));
}

TEST_CASE("A curve through points passes over repeated ones, and FindText takes a regular expression") {
  Document d;
  auto run = [&](const std::string& l) {
    d.clearSelection();
    return CommandSession::runLine(d, l);
  };
  run("Point 0,0");
  run("Point 0,0");
  run("Point 10,0");
  run("Point 10,10");
  CHECK(run("CurveThroughPt #1 #2 #3 #4 enter No").size() == 1);
  run("Text 0,0 \"Room 101\"");
  run("Text 0,20 \"Room A\"");
  run("FindText Regex=Yes Room.[0-9]+");
  CHECK(d.selection().size() == 1);
}

TEST_CASE("Copy onto an object's layer, keep the whole curve, regions as surfaces, smooth in the plane's axes") {
  Document d;
  auto run = [&](const std::string& l) {
    d.clearSelection();
    return CommandSession::runLine(d, l);
  };
  const ObjectId a = run("Line 0,0 10,0").at(0), b = run("Line 0,5 10,5").at(0);
  run("ChangeLayer #" + std::to_string(a) + " enter Walls");
  const auto copy = run("CopyToLayer #" + std::to_string(b) + " enter FromObject=Yes #" + std::to_string(a));
  CHECK(d.get(copy.at(0))->layer == d.get(a)->layer);
  CHECK(d.get(b)->layer != d.get(a)->layer);
  const auto part = run("SubCrv #" + std::to_string(a) + " Copy=Yes 2,0 6,0");
  CHECK(geom::length(d.get(part.at(0))->shape) == doctest::Approx(4));
  CHECK(geom::length(d.get(a)->shape) == doctest::Approx(10));
  const ObjectId loop = run("Rectangle 20,0 30,10").at(0);
  const auto face = run("CurveBoolean #" + std::to_string(loop) + " enter Output=Surfaces AllRegions");
  CHECK(geom::area(d.get(face.at(0))->shape) == doctest::Approx(100));
  const ObjectId bent = run("Polyline 40,0 45,5 50,0 enter").at(0);
  run("Smooth #" + std::to_string(bent) + " enter Axes=CPlane 1 1");
  CHECK(geom::boundingBox(d.get(bent)->shape).max.z == doctest::Approx(0));
}

TEST_CASE("SimplifyCrv joins pieces that carry straight on; OffsetMultiple takes several curves") {
  Document d;
  auto run = [&](const std::string& l) {
    d.clearSelection();
    return CommandSession::runLine(d, l);
  };
  auto edges = [&](ObjectId id) {
    int n = 0;
    for (TopExp_Explorer e(d.get(id)->shape, TopAbs_EDGE); e.More(); e.Next()) ++n;
    return n;
  };
  const ObjectId line = run("Polyline 0,0 5,0 10,0 10,10 enter").at(0);
  CHECK(edges(line) == 3);
  run("SimplifyCrv #" + std::to_string(line) + " enter 0.001");
  CHECK(edges(line) == 2);
  CHECK(geom::length(d.get(line)->shape) == doctest::Approx(20));
  const ObjectId a = run("Line 0,20 10,20").at(0), b = run("Line 0,40 10,40").at(0);
  CHECK(run("OffsetMultiple #" + std::to_string(a) + " #" + std::to_string(b) + " enter 2 3").size() == 6);
  d.clearSelection();
  CHECK(run("OffsetMultiple #" + std::to_string(a) + " 2 2").size() == 2);
}
