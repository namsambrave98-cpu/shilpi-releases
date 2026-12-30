// The Sel* commands add what they find to the selection.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include <doctest.h>

using namespace ak;

namespace {
std::size_t sel(Document& d, const std::string& line) {
  d.clearSelection();
  CommandSession::runLine(d, line);
  return d.selection().size();
}
}  // namespace

TEST_CASE("Sel commands by kind") {
  Document d;
  CommandSession::runLine(d, "Line 0,0 10,0");                 // 1 line, open, planar
  CommandSession::runLine(d, "Polyline 0,5 10,5 10,10 enter No");  // 2 polyline
  CommandSession::runLine(d, "Circle 30,0 5");                 // 3 closed curve
  CommandSession::runLine(d, "Point 50,50");                   // 4
  CommandSession::runLine(d, "Plane 0,20 10,30");              // 5 planar untrimmed surface
  CommandSession::runLine(d, "Sphere 0,60,0 5");               // 6 closed single surface (solid)
  CommandSession::runLine(d, "Box 20,20 30,30 10");            // 7 closed polysurface
  CommandSession::runLine(d, "Helix 0,0,0 0,0,10 5 2 Right");  // 8 non-planar curve
  CHECK(sel(d, "SelCrv") == 4);
  CHECK(sel(d, "SelLine") == 1);
  CHECK(sel(d, "SelPolyline") == 1);
  CHECK(sel(d, "SelClosedCrv") == 1);
  CHECK(sel(d, "SelOpenCrv") == 3);
  CHECK(sel(d, "SelPlanarCrv") == 3);
  CHECK(sel(d, "SelPt") == 1);
  CHECK(sel(d, "SelSrf") == 2);  // a ball is one surface, as in Rhino
  CHECK(sel(d, "SelPlanarSrf") == 1);
  CHECK(sel(d, "SelUntrimmedSrf") == 1);
  CHECK(sel(d, "SelClosedPolysrf") == 1);
  CHECK(sel(d, "SelPolysrf") == 1);
  CHECK(sel(d, "SelClosedSrf") == 1);
  CHECK(sel(d, "SelShortCrv 20") == 2);
  CHECK(sel(d, "SelBox -1,-1,-1 11,11,1") == 2);
  CHECK(sel(d, "SelVolumeSphere 30,0,0 6") == 1);
  CHECK(sel(d, "SelID 7") == 1);
}

TEST_CASE("SelDup, SelLayer, SelName, SelKeyValue, SelChain, SelBoundary, SelVolumeObject") {
  Document d;
  CommandSession::runLine(d, "Box 0,0 10,10 10");
  CommandSession::runLine(d, "Box 0,0 10,10 10");
  CommandSession::runLine(d, "Box 0,0 10,10 10");
  CHECK(sel(d, "SelDup") == 2);
  CHECK(sel(d, "SelDupAll") == 3);
  CommandSession::runLine(d, "Layer Walls #ff0000");
  auto w = CommandSession::runLine(d, "Line 0,0 5,0");
  CHECK(sel(d, "SelLayer Walls") == 1);
  CommandSession::runLine(d, "SetName #" + std::to_string(w[0]) + " enter Beam-12");
  CHECK(sel(d, "SelName beam*") == 1);
  CHECK(sel(d, "SelName column*") == 0);
  CommandSession::runLine(d, "SetUserText #" + std::to_string(w[0]) + " enter Grade S355");
  CHECK(sel(d, "SelKey Grade") == 1);
  CHECK(sel(d, "SelKeyValue Grade S3*") == 1);
  Document c;
  auto a = CommandSession::runLine(c, "Line 0,0 10,0");
  CommandSession::runLine(c, "Line 10,0 10,10");
  CommandSession::runLine(c, "Line 10,10 20,10");
  CommandSession::runLine(c, "Line 50,50 60,60");
  CHECK(sel(c, "SelChain #" + std::to_string(a[0])) == 3);
  auto bnd = CommandSession::runLine(c, "Rectangle -1,-1 11,11");
  CHECK(sel(c, "SelBoundary #" + std::to_string(bnd[0]) + " Window") == 2);
  CHECK(sel(c, "SelBoundary #" + std::to_string(bnd[0]) + " Crossing") == 3);
  Document v;
  auto big = CommandSession::runLine(v, "Box 0,0 100,100 100");
  CommandSession::runLine(v, "Sphere 50,50,50 5");
  CommandSession::runLine(v, "Sphere 500,50,50 5");
  CHECK(sel(v, "SelVolumeObject #" + std::to_string(big[0]) + " enter") == 1);
}

TEST_CASE("SelLast, SelPrev, Invert and the word last") {
  Document d;
  CommandSession::runLine(d, "Line 0,0 10,0");
  auto pts = CommandSession::runLine(d, "Points 0,5 5,5 10,5 enter");
  REQUIRE(pts.size() == 3);
  CHECK(sel(d, "SelLast") == 3);
  auto c = CommandSession::runLine(d, "CurveThroughPt last enter No");  // "last" means all three points
  CHECK(c.size() == 1);
  d.selectOnly({1});
  d.clearSelection();
  CHECK(sel(d, "SelPrev") == 1);
  d.selectOnly({1});
  CommandSession::runLine(d, "Invert");
  CHECK(d.selection().size() == 4);
  CHECK_FALSE(d.selection().count(1));
}

TEST_CASE("SelBoundary and SelVolumePipe can select what is not inside") {
  Document d;
  auto run = [&](const std::string& l) {
    d.clearSelection();
    return CommandSession::runLine(d, l);
  };
  const ObjectId loop = run("Rectangle 0,0 10,10").at(0);
  run("Line 2,2 8,8");
  run("Line 5,5 20,5");
  run("Line 30,0 40,0");
  run("SelBoundary #" + std::to_string(loop) + " InvertWindow");
  CHECK(d.selection().size() == 1);
  run("SelBoundary #" + std::to_string(loop) + " InvertCrossing");
  CHECK(d.selection().size() == 2);
}
