#include <akriti/commands.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>

#include <TopExp_Explorer.hxx>

#include <doctest.h>

#include "test_tmp.hpp"

#include <fstream>
#include <sstream>

using namespace ak;

namespace {
ObjectId run1(Document& d, const std::string& line) {
  auto ids = CommandSession::runLine(d, line);
  REQUIRE(!ids.empty());
  return ids.front();
}
int countEdges(const TopoDS_Shape& s) {
  int n = 0;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) ++n;
  return n;
}
std::string slurp(const std::string& p) {
  std::ifstream f(p, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}
}  // namespace

TEST_CASE("trim removes the picked part of a crossing line") {
  Document d;
  auto a = run1(d, "Line 0,0 100,0");
  auto b = run1(d, "Line 50,-50 50,50");
  CommandSession::runLine(d, "Trim #" + std::to_string(b) + " enter 80,0 enter");
  CHECK(geom::length(d.get(a)->shape) == doctest::Approx(50));
  CHECK(geom::boundingBox(d.get(a)->shape).max.x == doctest::Approx(50));
  CHECK(d.objectCount() == 2);
}

TEST_CASE("trim a closed rectangle between two cutters keeps one open piece") {
  Document d;
  auto r = run1(d, "Rectangle 0,0 100,50");
  auto c1 = run1(d, "Line 30,-10 30,60");
  auto c2 = run1(d, "Line 70,-10 70,60");
  auto out =
      CommandSession::runLine(d, "Trim #" + std::to_string(c1) + " #" + std::to_string(c2) + " enter 50,50 enter");
  // The cutters cross top and bottom: the top middle (40) goes, three pieces stay.
  REQUIRE(out.size() == 3);
  CHECK(out[0] == r);
  double total = 0;
  for (auto id : out) total += geom::length(d.get(id)->shape);
  CHECK(total == doctest::Approx(260));
  CHECK_FALSE(drafting::isClosed(d.get(r)->shape));
}

TEST_CASE("split makes two pieces, extend adds length") {
  Document d;
  auto a = run1(d, "Line 0,0 100,0");
  auto b = run1(d, "Line 25,-5 25,5");
  auto out = CommandSession::runLine(d, "Split #" + std::to_string(a) + " enter #" + std::to_string(b) + " enter");
  REQUIRE(out.size() == 2);
  double l0 = geom::length(d.get(out[0])->shape), l1 = geom::length(d.get(out[1])->shape);
  CHECK(l0 + l1 == doctest::Approx(100));
  CHECK(std::min(l0, l1) == doctest::Approx(25));
  CHECK_THROWS(CommandSession::runLine(d, "Split #" + std::to_string(b) + " enter #" + std::to_string(b) + " enter"));

  Document e;
  auto l = run1(e, "Line 0,0 10,0");
  CommandSession::runLine(e, "Extend 10,0 5");
  CHECK(geom::length(e.get(l)->shape) == doctest::Approx(15));
}

TEST_CASE("linear dimensions measure horizontally or vertically by placement") {
  Document d;
  auto h = run1(d, "Dim 0,0 600,400 300,-50");
  auto a = d.get(h)->annotation;
  REQUIRE(a);
  CHECK(a->display == "600");
  CHECK(a->textDir.x == doctest::Approx(1));
  auto v = run1(d, "Dim 0,0 600,400 -50,200");
  CHECK(d.get(v)->annotation->display == "400");
  auto al = run1(d, "DimAligned 0,0 300,400 0,100");
  CHECK(d.get(al)->annotation->display == "500");
  CHECK(countEdges(d.get(h)->shape) == 3);  // two extension lines and the dimension line
  CHECK(d.get(h)->annotation->fills.size() == 2);  // the arrowheads
}

TEST_CASE("dimensions follow moves and update when scaled") {
  Document d;
  auto id = run1(d, "Dim 0,0 100,0 50,-20");
  CommandSession::runLine(d, "Move #" + std::to_string(id) + " enter 0,0 100,100");
  auto a = *d.get(id)->annotation;
  CHECK(a.points[0].x == doctest::Approx(100));
  CHECK(a.display == "100");
  CommandSession::runLine(d, "Scale #" + std::to_string(id) + " enter 100,100 2");
  a = *d.get(id)->annotation;
  CHECK(a.display == "200");
  CHECK(a.height == doctest::Approx(3.5));  // the letters keep their size
  CommandSession::runLine(d, "Rotate #" + std::to_string(id) + " enter 100,100 90");
  a = *d.get(id)->annotation;
  CHECK(a.display == "200");  // still measures along its own (rotated) plane
}

TEST_CASE("radius, diameter, angle, text and leaders") {
  Document d;
  auto c = run1(d, "Circle 0,0 25");
  auto r = run1(d, "DimRadius #" + std::to_string(c) + " 50,50");
  CHECK(d.get(r)->annotation->display == "R25");
  auto dd = run1(d, "DimDiameter #" + std::to_string(c) + " 10,5");
  CHECK(d.get(dd)->annotation->display == "\xC3\x98" "50");
  auto ang = run1(d, "DimAngle Points 0,0 100,0 0,100 50,50");
  CHECK(d.get(ang)->annotation->display == "90\xC2\xB0");
  auto t = run1(d, "Text 10,10 Shelf");
  CHECK(d.get(t)->annotation->display == "Shelf");
  auto ld = run1(d, "Leader 0,0 20,20 enter \"18mm ply\"");
  CHECK(d.get(ld)->annotation->display == "18mm ply");
  CommandSession::runLine(d, "SetText #" + std::to_string(r) + " \"<> TYP\"");
  CHECK(d.get(r)->annotation->display == "R25 TYP");
}

TEST_CASE("hatch fills a region, with holes") {
  Document d;
  auto outer = run1(d, "Rectangle 0,0 100,50");
  auto h = run1(d, "Hatch #" + std::to_string(outer) + " enter Pattern=Metal Scale=1 Rotation=0 enter");
  auto hs = d.get(h)->shape;
  CHECK(countEdges(hs) > 20);
  BBox b = geom::boundingBox(hs);
  CHECK(b.min.x >= -1e-3);
  CHECK(b.max.x <= 100 + 1e-3);
  CHECK(d.get(h)->drafting->hatch == "Metal");
  auto hole = run1(d, "Circle 50,25 10");
  auto s = run1(d, "Hatch #" + std::to_string(outer) + " #" + std::to_string(hole) + " enter Pattern=Solid enter");
  CHECK(geom::area(d.get(s)->shape) == doctest::Approx(5000 - 3.14159265358979 * 100).epsilon(1e-4));
  // Lines skip the hole: nothing of the pattern lies inside the circle's middle.
  auto h2 = run1(d, "Hatch #" + std::to_string(outer) + " #" + std::to_string(hole) + " enter Pattern=Grid Rotation=0 enter");
  CHECK(geom::distance(d.get(h2)->shape, geom::point({50, 25, 0}).shape) > 9.9);
}

TEST_CASE("construction plane commands report the new plane") {
  Document d;
  CommandSession s(d);
  s.start("CPlane3Pt 10,0,0 10,10,0 10,0,10");
  REQUIRE(s.status() == CommandSession::Status::Done);
  std::optional<Plane> p;
  REQUIRE(s.takeCPlaneChange(p));
  REQUIRE(p);
  CHECK(p->origin.x == doctest::Approx(10));
  CHECK(p->normal().x == doctest::Approx(1));
  // Later commands in the session draw on it.
  s.start("Circle 0,0 5");
  auto bb = geom::boundingBox(d.get(s.lastCreated()[0])->shape);
  CHECK(bb.max.x == doctest::Approx(10).epsilon(1e-6));
  CHECK(bb.size().z == doctest::Approx(10));
  // As in Rhino, View lays the plane parallel to the screen, about the same origin.
  s.view.screen = Plane::worldXZ();
  s.start("CPlane View");
  REQUIRE(s.takeCPlaneChange(p));
  REQUIRE(p);
  CHECK(p->normal().y == doctest::Approx(-1));
  CHECK(p->origin.x == doctest::Approx(10));
  auto sq = run1(d, "Rectangle 0,0,5 10,10,5");
  s.start("CPlaneObject #" + std::to_string(sq));
  REQUIRE(s.takeCPlaneChange(p));
  CHECK(p->origin.z == doctest::Approx(5));
  // A face of a mesh (a steel part is one) gives the plane of that face.
  auto box = run1(d, "MeshBox 0,0,0 10,10,0 7 XFaces=1 YFaces=1 ZFaces=1");
  int tops = 0;
  for (int face = 1; face <= 6; ++face) {
    s.start("CPlaneObject #" + std::to_string(box) + ".f" + std::to_string(face));
    REQUIRE(s.takeCPlaneChange(p));
    REQUIRE(p);
    if (std::abs(p->normal().z) > 0.99 && std::abs(p->origin.z - 7) < 1e-9) ++tops;
  }
  CHECK(tops == 1);
}

TEST_CASE("annotations survive save, open and 2D export") {
  Document d;
  run1(d, "Rectangle 0,0 600,720");
  run1(d, "Dim 0,0 600,0 300,-60");
  run1(d, "DimRadius #" + std::to_string(run1(d, "Circle 300,360 20")) + " 400,450");
  std::string akr = io::toAkrString(d);
  Document e;
  io::fromAkrString(e, akr);
  int found = 0;
  for (auto id : e.objectIds())
    if (auto o = e.get(id); o->annotation) {
      ++found;
      CHECK(!o->annotation->display.empty());
    }
  CHECK(found == 2);
  std::string tmp = AKRITI_TEST_TMP;
  io::exportFile(e, tmp + "/dims.svg");
  io::exportFile(e, tmp + "/dims.dxf");
  auto svg = slurp(tmp + "/dims.svg");
  auto dxf = slurp(tmp + "/dims.dxf");
  CHECK(svg.find(">600</text>") != std::string::npos);
  CHECK(svg.find(">R20</text>") != std::string::npos);
  CHECK(dxf.find("TEXT\n8\n") != std::string::npos);
  CHECK(dxf.find("\n600\n") != std::string::npos);
}

#include <akriti/sheets.hpp>

TEST_CASE("sheets lay out views in projection and export a PDF") {
  Document d;
  run1(d, "Box 0,0 600,560 720");
  run1(d, "Dim 0,0 600,0 300,-60");
  d.clearSelection();
  CommandSession::runLine(d, "Sheet A3 Standard First");
  auto sh = sheets::load(d);
  REQUIRE(sh.size() == 1);
  REQUIRE(sh[0].views.size() >= 3);
  const auto& front = sh[0].views[0];
  const auto& top = sh[0].views[1];
  CHECK(front.direction == "Front");
  CHECK(top.direction == "Top");
  CHECK(front.x == doctest::Approx(top.x));  // plan sits under the front view
  CHECK(top.y < front.y);
  CHECK(front.scale == doctest::Approx(10));  // 1160 x 1280 of views fits A3 at 1:10
  CommandSession::runLine(d, "TitleBlock Title \"Base cabinet\"");
  CommandSession::runLine(d, "TitleBlock Project \"Sample House\"");
  auto dr = sheets::draw(d, sheets::load(d)[0]);
  CHECK(dr.width == doctest::Approx(420));
  CHECK(dr.lines.size() > 40);
  bool title = false, label = false, dimText = false, scale = false;
  for (auto& t : dr.texts) {
    title |= t.text == "Base cabinet";
    label |= t.text == "FRONT VIEW";
    dimText |= t.text == "600";
    scale |= t.text.find("1:10") != std::string::npos;
  }
  CHECK(title);
  CHECK(label);
  CHECK(dimText);
  CHECK(scale);
  // Every line stays on the paper.
  for (auto& l : dr.lines) {
    CHECK(l.x0 >= 0);
    CHECK(l.x1 <= 420);
    CHECK(l.y0 >= 0);
    CHECK(l.y1 <= 297);
  }
  std::string tmp = AKRITI_TEST_TMP;
  CommandSession::runLine(d, "Sheet A4 Top First");
  CommandSession::runLine(d, "ExportPDF " + tmp + "/sheets.pdf");
  auto pdf = slurp(tmp + "/sheets.pdf");
  CHECK(pdf.rfind("%PDF-1.4", 0) == 0);
  CHECK(pdf.find("/Count 2") != std::string::npos);
  CHECK(pdf.find("(Base cabinet) Tj") != std::string::npos);
  CHECK(pdf.find("%%EOF") != std::string::npos);
  CommandSession::runLine(d, "DeleteSheet 2");
  CHECK(sheets::load(d).size() == 1);
}

TEST_CASE("a PDF of a document without sheets shows its top view") {
  Document d;
  run1(d, "Rectangle 0,0 1200,600");
  std::string p = std::string(AKRITI_TEST_TMP) + "/quick.pdf";
  io::exportFile(d, p);
  CHECK(slurp(p).find("/Count 1") != std::string::npos);
}

TEST_CASE("CPlane takes Rhino's options") {
  Document d;
  CommandSession s(d);
  s.setScripted(true);
  auto plane = [&](const std::string& line) {
    s.start(line);
    INFO(line);
    REQUIRE(s.status() == CommandSession::Status::Done);
    std::optional<Plane> p;
    REQUIRE(s.takeCPlaneChange(p));
    REQUIRE(p);
    s.cplane = *p;
    return *p;
  };
  CHECK(plane("CPlane World Front").normal().y == doctest::Approx(-1));
  CHECK(plane("CPlane Bottom").normal().z == doctest::Approx(-1));
  CHECK(plane("CPlane Top").normal().z == doctest::Approx(1));
  CHECK(plane("CPlane 5,6,7").origin.z == doctest::Approx(7));
  CHECK(plane("CPlane Elevation 3").origin.z == doctest::Approx(10));
  CHECK(plane("CPlane Through 0,0,-9").origin.z == doctest::Approx(1));  // typed points are on the plane: 10 - 9
  plane("CPlane World Top");
  CHECK(plane("CPlane Rotate 0,0,0 1,0,0 90").normal().y == doctest::Approx(-1));
  plane("CPlane World Top");
  CHECK(plane("CPlane 3Point 0,0,0 10,0,0 0,0,10").normal().y == doctest::Approx(-1));
  plane("CPlane World Top");
  CHECK(plane("CPlane ZAxis 0,0,0 10,0,0").normal().x == doctest::Approx(1));
  plane("CPlane World Top");
  CHECK(plane("CPlane Vertical 0,0,0 0,10,0").normal().x == doctest::Approx(1));
  plane("CPlane World Top");
  const auto circle = run1(d, "Circle 20,30 5");
  CHECK(plane("CPlane Object #" + std::to_string(circle)).origin.x == doctest::Approx(20));
  plane("CPlane World Top");
  const auto line = run1(d, "Line 0,0 0,10");
  CHECK(plane("CPlane Curve #" + std::to_string(line) + " 0,5").normal().y == doctest::Approx(1));
  s.start("CPlane All Top");
  CHECK(s.takeCPlaneEverywhere());
  s.start("CPlane Undo");
  CHECK(s.takeCPlaneStep() == -1);
}

TEST_CASE("one-time point helps and point filters") {
  Document d;
  auto line = [&](const std::string& text) {
    CommandSession s(d);
    s.setScripted(true);
    s.start(text);
    INFO(text);
    REQUIRE(s.status() == CommandSession::Status::Done);
    return geom::boundingBox(d.get(s.lastCreated()[0])->shape);
  };
  CHECK(line("Line 0,0 Between 10,0 20,10").max.x == doctest::Approx(15));
  CHECK(line("Line 0,0 From 100,100 r5,0").max.x == doctest::Approx(105));
  // Along the line through (0,5) and (10,5): 7 from its start.
  auto b = line("Line 0,0 Along 0,5 10,5 7");
  CHECK(b.max.x == doctest::Approx(7));
  CHECK(b.max.y == doctest::Approx(5));
  b = line("Line 0,0 AlongParallel 0,0 0,10 30,2 8");
  CHECK(b.max.x == doctest::Approx(30));
  CHECK(b.max.y == doctest::Approx(10));
  const auto c = run1(d, "Circle 50,0 10");
  const std::string id = "#" + std::to_string(c);
  b = line("Line 0,0 OnCrv " + id + " 90,0");
  CHECK(b.max.x == doctest::Approx(60));
  const auto l = run1(d, "Line 0,20 40,20");
  b = line("Line 0,0 Percent 25 #" + std::to_string(l) + " 11,19");
  CHECK(b.max.x == doctest::Approx(10));
  b = line("Line 0,0 PerpFrom #" + std::to_string(l) + " 12,20 6");
  CHECK(b.max.x == doctest::Approx(12));
  CHECK(b.max.y == doctest::Approx(26));
  // .x from one pick, .y from the next, z from the last.
  b = line("Line 0,0,0 .x 3,9,9 .y 8,4,9 1,1,2");
  CHECK(b.max.x == doctest::Approx(3));
  CHECK(b.max.y == doctest::Approx(4));
  CHECK(b.max.z == doctest::Approx(2));
  b = line("Line 0,0,0 .xy 6,7 0,0,5");
  CHECK(b.max.x == doctest::Approx(6));
  CHECK(b.max.y == doctest::Approx(7));
  CHECK(b.max.z == doctest::Approx(5));
}

TEST_CASE("Trim can carry a straight cutting line on") {
  Document d;
  CommandSession::runLine(d, "Line 0,0 20,0");
  CommandSession::runLine(d, "Line 10,5 10,15");   // stops short of the line it is to cut
  CommandSession::runLine(d, "Trim #2 enter ExtendCuttingLines=Yes 15,0 enter");
  CHECK(geom::length(d.get(1)->shape) == doctest::Approx(10));
}

TEST_CASE("Trim cuts where the cutter misses by less than the file's tolerance") {
  Document d;
  CommandSession::runLine(d, "Line 0,0 20,0");
  CommandSession::runLine(d, "Line 10,0.0006 10,15");
  CommandSession::runLine(d, "Trim #2 enter 15,0 enter");
  CHECK(geom::length(d.get(1)->shape) == doctest::Approx(10).epsilon(1e-4));
}
