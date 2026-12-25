// Things that were wrong or missing and are not any more.
#include <akriti/commands.hpp>
#include <akriti/draft/file.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/onefile.hpp>

#include <doctest.h>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <filesystem>
#include <fstream>

using namespace ak;

namespace {
ObjectId run(Document& doc, const std::string& line) {
  auto made = CommandSession::runLine(doc, line, Plane::worldXY(), [](const std::string&) {});
  return made.empty() ? kNoObject : made[0];
}
ObjectId newest(const Document& doc) {
  auto ids = doc.objectIds();
  return *std::max_element(ids.begin(), ids.end());
}
std::string say(ObjectId id) { return "#" + std::to_string(id); }
}  // namespace

TEST_CASE("Chamfer takes a typed number as both its distances") {
  Document doc;
  const ObjectId a = run(doc, "Line 0,0 100,0"), b = run(doc, "Line 0,0 0,100");
  run(doc, "Chamfer 10 " + say(a) + "@60,0,0 " + say(b) + "@0,60,0");
  CHECK(geom::length(doc.get(newest(doc))->shape) == doctest::Approx(std::sqrt(200.0)));
}

TEST_CASE("RefitTrim works on a corner cut, a disk and a triangle") {
  for (const char* outline : {"Polyline 0,0 20,0 20,10 10,20 0,20 close", "Circle 10,10 5", "Polyline 0,0 20,0 10,15 close",
                              "Polyline 0,0 20,0 14,12 2,9 close"}) {
    CAPTURE(outline);
    Document doc;
    const ObjectId c = run(doc, outline);
    run(doc, "PlanarSrf " + say(c) + " enter");
    const ObjectId face = newest(doc);
    const double area = geom::area(doc.get(face)->shape);
    CHECK_NOTHROW(run(doc, "RefitTrim " + say(face) + ".e1"));
    CHECK(geom::area(doc.get(face)->shape) == doctest::Approx(area).epsilon(0.02));
  }
}

TEST_CASE("Circle and Arc take Rhino's ways of being drawn") {
  const double pi = 3.14159265358979;
  auto len = [](const std::string& line) {
    Document doc;
    const ObjectId id = run(doc, line);
    return geom::length(doc.get(id)->shape);
  };
  CHECK(len("Circle 0,0 5") == doctest::Approx(10 * pi));
  CHECK(len("Circle 0,0 Diameter 10") == doctest::Approx(10 * pi));
  CHECK(len("Circle 0,0 Circumference 100") == doctest::Approx(100));
  CHECK(len("Circle 2Point 0,0 10,0") == doctest::Approx(10 * pi));
  CHECK(len("Circle 3Point 0,0 10,0 5,5") == doctest::Approx(10 * pi));
  CHECK(len("Arc ThroughPoint 10,0 0,10 -10,0") == doctest::Approx(10 * pi));
  CHECK(len("Arc Center 0,0 10,0 0,10") == doctest::Approx(5 * pi));
  CHECK(len("Arc Center 0,0 10,0 270") == doctest::Approx(15 * pi));
  CHECK(len("Arc Center 0,0 10,0 -90") == doctest::Approx(5 * pi));
  CHECK(len("Arc Direction 10,0 10,10 -10,0") == doctest::Approx(10 * pi));
  Document doc;
  const ObjectId c = run(doc, "Circle 3Point 0,0,0 10,0,0 5,0,5");
  CHECK(geom::boundingBox(doc.get(c)->shape).size().z == doctest::Approx(10));
}

TEST_CASE("words left over on a typed line are said so") {
  for (const char* line : {"Line 0,0 10,0 banana", "Circle 0,0 5 banana", "Rectangle 0,0 5,5 banana"}) {
    Document doc;
    std::string said;
    CommandSession::runLine(doc, line, Plane::worldXY(), [&](const std::string& m) { said += m + "\n"; });
    CHECK_MESSAGE(said.find("left out: banana") != std::string::npos, line);
    CHECK(doc.objectCount() == 1);
  }
  Document doc;
  std::string said;
  run(doc, "Line 0,0 10,0");
  CommandSession::runLine(doc, "Delete all enter banana", Plane::worldXY(), [&](const std::string& m) { said += m + "\n"; });
  CHECK(said.find("left out: banana") != std::string::npos);
  said.clear();
  CommandSession::runLine(doc, "Line 0,0 10,0 enter", Plane::worldXY(), [&](const std::string& m) { said += m + "\n"; });
  CHECK(said.find("left out") == std::string::npos);
}

TEST_CASE("ExtrudeCrv takes Solid as an option, and a distance typed or pointed") {
  Document doc;
  const ObjectId r = run(doc, "Rectangle 0,0 10,5");
  CHECK(geom::volume(doc.get(run(doc, "ExtrudeCrv " + say(r) + " enter 8"))->shape) == doctest::Approx(400));
  CHECK(doc.get(run(doc, "ExtrudeCrv " + say(r) + " enter 8 No"))->kind() == GeomKind::PolySurface);
  CHECK(doc.get(run(doc, "ExtrudeCrv " + say(r) + " enter Solid=No 8"))->kind() == GeomKind::PolySurface);
  CHECK(geom::volume(doc.get(run(doc, "ExtrudeCrv " + say(r) + " enter 5,2,3 Yes"))->shape) == doctest::Approx(150));
  // The preview follows the pointer.
  CommandSession s(doc, [](const std::string&) {});
  s.start("ExtrudeCrv " + say(r) + " enter Solid=Yes");
  const auto pv = s.preview(Vec3{5, 2.5, 6});
  REQUIRE(pv);
  REQUIRE(pv->shapes.size() == 1);
  CHECK(geom::volume(pv->shapes[0]) == doctest::Approx(300));
}

TEST_CASE("A drawing comes into the model at its real size, in the model's unit") {
  draft::MemDb db;
  draft::Session drawing(db, [](const std::string&) {});
  drawing.script("LINE 0,0 2500,0 \n");
  drawing.script("CIRCLE 0,0 500 \n");
  const auto path = std::filesystem::temp_directory_path() / "akriti_open_items_drawing.akd";
  std::ofstream(path, std::ios::binary) << draft::writeDrawing(db);
  Document doc;
  doc.editState("Units", [](Document::State& s) { s.units = LengthUnit::Metre; });
  const auto report = io::importFile(doc, path.string());
  std::filesystem::remove(path);
  CHECK(report.objects == 2);
  double longest = 0;
  for (auto id : doc.objectIds()) longest = std::max(longest, geom::boundingBox(doc.get(id)->shape).max.x);
  CHECK(longest == doctest::Approx(2.5).epsilon(1e-4));
}

TEST_CASE("A model in metres is saved as a .3dm at its real size") {
  if (!io::has3dmSupport()) return;
  Document doc;
  doc.editState("Units", [](Document::State& s) { s.units = LengthUnit::Metre; });
  run(doc, "Line 0,0 2.5,0");
  const auto path = std::filesystem::temp_directory_path() / "akriti_open_items_metres.3dm";
  io::save3dm(doc, path.string(), {});
  Document back;
  io::import3dm(back, path.string());
  std::filesystem::remove(path);
  REQUIRE(back.objectCount() == 1);
  CHECK(geom::length(back.get(back.objectIds()[0])->shape) == doctest::Approx(2500));
}

// How many edges of a shape are straight lines, and how many faces are planes.
static std::pair<int, int> plain(const TopoDS_Shape& s) {
  int lines = 0, planes = 0;
  TopTools_IndexedMapOfShape edges, faces;
  TopExp::MapShapes(s, TopAbs_EDGE, edges);
  TopExp::MapShapes(s, TopAbs_FACE, faces);
  for (int i = 1; i <= edges.Extent(); ++i) lines += BRepAdaptor_Curve(TopoDS::Edge(edges(i))).GetType() == GeomAbs_Line;
  for (int i = 1; i <= faces.Extent(); ++i) planes += BRepAdaptor_Surface(TopoDS::Face(faces(i))).GetType() == GeomAbs_Plane;
  return {lines, planes};
}

TEST_CASE("Scaling one way keeps flat faces flat, straight edges straight and circles ellipses") {
  Document doc;
  const ObjectId box = run(doc, "Box 10,10 60,40 30");
  const double volume = geom::volume(doc.get(box)->shape);
  run(doc, "Scale1D " + say(box) + " enter 0,0 2 100,70");
  CHECK(plain(doc.get(box)->shape) == std::pair<int, int>{12, 6});
  CHECK(geom::volume(doc.get(box)->shape) == doctest::Approx(volume * 2));
  CHECK(geom::isValid(doc.get(box)->shape));
  const ObjectId circle = run(doc, "Circle 0,100 10");
  run(doc, "Scale1D " + say(circle) + " enter 0,100 3 10,100");
  CHECK(BRepAdaptor_Curve(TopoDS::Edge(TopExp_Explorer(doc.get(circle)->shape, TopAbs_EDGE).Current())).GetType() == GeomAbs_Ellipse);
  CHECK(geom::boundingBox(doc.get(circle)->shape, true).max.x == doctest::Approx(30));
  const ObjectId can = run(doc, "Cylinder 200,0 10 30");
  run(doc, "ScaleNU " + say(can) + " enter 200,0 2 1 1");
  CHECK(plain(doc.get(can)->shape).second == 2);
  CHECK(geom::volume(doc.get(can)->shape) == doctest::Approx(3.14159265 * 100 * 30 * 2).epsilon(1e-4));
  CHECK(geom::isValid(doc.get(can)->shape));
}

TEST_CASE("A drawing's shapes stay in the drawing when they are scaled one way") {
  draft::MemDb db;
  draft::Session drawing(db, [](const std::string&) {});
  drawing.script("RECTANG F 10 0,0 100,50 \n");
  drawing.script("CIRCLE 200,0 20 \n");
  drawing.script("RECTANG F 0 0,100 100,150 \n");
  Document doc;
  onefile::Links links;
  onefile::sync(db, doc, links, onefile::Side::Drawing);
  for (auto id : doc.objectIds()) doc.select(id);
  CommandSession::runLine(doc, "Scale1D 0,0 2 100,0", Plane::worldXY(), [](const std::string&) {});
  onefile::sync(db, doc, links, onefile::Side::Model);
  std::vector<draft::EType> kinds;
  for (auto id : db.orderOf("")) kinds.push_back(db.get(id)->type);
  // The rounded one has elliptic corners now: one spline, not gone and not in pieces.
  CHECK(kinds == std::vector<draft::EType>{draft::EType::Spline, draft::EType::Ellipse, draft::EType::Polyline});
}

TEST_CASE("Curve Boolean in the drawing outlines the clicked areas and keeps the curves") {
  draft::MemDb db;
  draft::Session drawing(db, [](const std::string&) {});
  drawing.script("RECTANG 0,0 10,10 \n");
  drawing.script("RECTANG 5,5 15,15 \n");
  // Two clicks in areas that touch: one outline, and both rectangles still there.
  drawing.script("CURVEBOOLEAN ALL\n\n2,2 7,7\n\n");
  REQUIRE(db.orderOf("").size() == 3);
  CHECK(db.get(db.orderOf("")[2])->type == draft::EType::Polyline);
  drawing.script("ERASE L\n\n");
  // Every area, as one outline, taking the curves away: D is DeleteInput, A is AllRegions.
  drawing.script("CURVEBOOLEAN ALL\n\nD All A\n");
  CHECK(db.orderOf("").size() == 1);
}

namespace {
// Runs a line and hands back the size of what came out.
BBox made(Document& doc, const std::string& line) {
  CommandSession s(doc);
  auto st = s.start(line);
  if (st == CommandSession::Status::Collecting) st = s.enter();
  INFO(line);
  REQUIRE(st == CommandSession::Status::Done);
  BBox b;
  for (auto id : doc.lastCreated()) b.add(geom::boundingBox(doc.get(id)->shape, true));
  return b;
}
}  // namespace

TEST_CASE("Drawing commands take Rhino's other ways by name or by one letter") {
  Document doc;
  forgetRememberedOptions();
  // V: a line standing up. B: a line through its middle.
  CHECK(made(doc, "Line V 0,0 25").max.z == doctest::Approx(25));
  CHECK(made(doc, "Line BothSides 0,0 10,0").min.x == doctest::Approx(-10));
  CHECK(made(doc, "Rectangle C 0,0 5,3").min.x == doctest::Approx(-5));
  CHECK(made(doc, "Rectangle 3Point 0,0 0,10 4").max.y == doctest::Approx(10));
  CHECK(made(doc, "Rectangle Vertical 0,0 10,0 7").max.z == doctest::Approx(7));
  CHECK(made(doc, "Rectangle 0,0 30 20").max.y == doctest::Approx(20));
  CHECK(made(doc, "Polygon Star 0,0 10 5 5").max.x == doctest::Approx(10));
  CHECK(made(doc, "Polygon Edge 0,0 10,0 4").max.y == doctest::Approx(10));
  CHECK(made(doc, "Ellipse Diameter -8,0 8,0 3").max.x == doctest::Approx(8));
  CHECK(made(doc, "Box Center 0,0 5,4 3").min.y == doctest::Approx(-4));
  CHECK(made(doc, "Box Diagonal 0,0,0 2,3,4").max.z == doctest::Approx(4));
  CHECK(made(doc, "Sphere 2Point -6,0 6,0").max.z == doctest::Approx(6));
  CHECK(made(doc, "Cylinder BothSides 0,0 D 10 20").min.z == doctest::Approx(-20));
  CHECK(geom::length(doc.get(newest(doc))->shape) >= 0);
  CHECK(made(doc, "Torus 3Point 10,0 0,10 -10,0 2").max.x == doctest::Approx(12));
  forgetRememberedOptions();
}

TEST_CASE("Offset has a side, a distance, a point to pass through, both sides and caps") {
  Document doc;
  const ObjectId line = run(doc, "Line 0,0 10,0");
  const std::string l = say(line);
  CHECK(made(doc, "Offset " + l + " D 3 5,-1").min.y == doctest::Approx(-3));
  CHECK(made(doc, "Offset " + l + " ThroughPoint 4,7").max.y == doctest::Approx(7));
  auto both = made(doc, "Offset " + l + " BothSides=Yes 2 5,1");
  CHECK(both.min.y == doctest::Approx(-2));
  CHECK(both.max.y == doctest::Approx(2));
  CHECK(doc.lastCreated().size() == 2);
  made(doc, "Offset " + l + " BothSides=No Cap=Flat 2 5,1");
  CHECK(doc.lastCreated().size() == 1);
  CHECK(geom::length(doc.get(doc.lastCreated()[0])->shape) == doctest::Approx(24));
  made(doc, "Offset " + l + " Cap=Round 2 5,1");
  CHECK(geom::length(doc.get(doc.lastCreated()[0])->shape) == doctest::Approx(20 + 2 * 3.14159265));
  forgetRememberedOptions();
}

TEST_CASE("Extrude both ways, revolve all the way round, and pipe ends") {
  Document doc;
  forgetRememberedOptions();
  const ObjectId circle = run(doc, "Circle 0,0 10");
  const BBox both = made(doc, "ExtrudeCrv " + say(circle) + " enter BothSides 5");
  CHECK(both.min.z == doctest::Approx(-5));
  CHECK(both.max.z == doctest::Approx(5));
  made(doc, "ExtrudeCrv " + say(circle) + " enter DeleteInput 5");
  CHECK_FALSE(doc.get(circle));
  const ObjectId face = run(doc, "Plane 0,0 10,10");
  CHECK(made(doc, "ExtrudeSrf " + say(face) + " enter BothSides 3").min.z == doctest::Approx(-3));
  const ObjectId profile = run(doc, "Line 20,0,0 20,0,10");
  CHECK(made(doc, "Revolve " + say(profile) + " enter 0,0,0 0,0,1 FullCircle").min.x == doctest::Approx(-20));
  const ObjectId rail = run(doc, "Line 100,0 130,0");
  CHECK(made(doc, "Pipe " + say(rail) + " enter Cap=Round 2").max.x == doctest::Approx(132));
  made(doc, "Pipe " + say(rail) + " enter Cap=None D 4");
  CHECK(doc.get(doc.lastCreated()[0])->kind() == GeomKind::Surface);
  forgetRememberedOptions();
}

// A box stretched once and then again, as a gumball scale handle does it: still a box.
TEST_CASE("A box already stretched one way stretches again and stays flat") {
  Document doc;
  const ObjectId box = run(doc, "Box 0,0,0 100,100,0 100");
  made(doc, "Scale1D " + say(box) + " enter 50,50,0 100,50,0 150,50,0");
  made(doc, "ScaleNU " + say(box) + " enter 50,50,50 1.3 1 1");
  const TopoDS_Shape s = doc.get(box)->shape;
  CHECK(BRepCheck_Analyzer(s).IsValid());
  int planes = 0;
  for (TopExp_Explorer f(s, TopAbs_FACE); f.More(); f.Next())
    if (BRepAdaptor_Surface(TopoDS::Face(f.Current())).GetType() == GeomAbs_Plane) ++planes;
  CHECK(planes == 6);
  CHECK(geom::boundingBox(s, true).max.x == doctest::Approx(180));
}
