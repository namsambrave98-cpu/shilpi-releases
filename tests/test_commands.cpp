#include <akriti/blocks.hpp>
#include <akriti/io.hpp>
#include <filesystem>
#include <akriti/modelling.hpp>
#include <akriti/subd.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/nurbs.hpp>

#include <doctest.h>
#include <TopExp.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <TopoDS.hxx>
#include <TopExp_Explorer.hxx>

using namespace ak;

TEST_CASE("point parsing") {
  Plane cp = Plane::worldXY();
  CHECK(*parsePoint("1,2,3", cp, std::nullopt) == Vec3{1, 2, 3});
  CHECK(*parsePoint("1,2", cp, std::nullopt) == Vec3{1, 2, 0});
  CHECK(*parsePoint("@10,0", cp, Vec3{5, 5, 0}) == Vec3{15, 5, 0});
  auto polar = *parsePoint("@10<90", cp, Vec3{0, 0, 0});
  CHECK(polar.x == doctest::Approx(0).epsilon(1e-9));
  CHECK(polar.y == doctest::Approx(10));
  CHECK_FALSE(parsePoint("abc", cp, std::nullopt).has_value());
}

TEST_CASE("a whole command line runs as one undo step") {
  Document d;
  auto ids = CommandSession::runLine(d, "Box 0,0 100,50 18");
  REQUIRE(ids.size() == 1);
  CHECK(geom::volume(d.get(ids[0])->shape) == doctest::Approx(100 * 50 * 18));
  CHECK(d.undoLabel() == "Box");
}

TEST_CASE("interactive session: prompts, points, Enter") {
  Document d;
  std::string last;
  CommandSession s(d, [&](const std::string& m) { last = m; });
  CHECK(s.start("Polyline") == CommandSession::Status::Collecting);
  CHECK(s.prompt().find("Next point") == 0);
  s.feedPoint({0, 0, 0});
  s.feedPoint({10, 0, 0});
  s.feedText("10,10");
  CHECK(s.enter() == CommandSession::Status::Done);         // one Enter: no closing question
  CHECK(d.objectCount() == 1);
  CHECK(geom::length(d.get(d.objectIds()[0])->shape) == doctest::Approx(20));
  // Enter on an empty line repeats the last command.
  CHECK(s.start("") == CommandSession::Status::Collecting);
  CHECK(s.command()->name == "Polyline");
  s.cancel();
}

TEST_CASE("selection before the command is used as its objects") {
  Document d;
  auto ids = CommandSession::runLine(d, "Circle 0,0 10");
  d.selectOnly(ids);
  auto out = CommandSession::runLine(d, "ExtrudeCrv 5");
  REQUIRE(out.size() == 1);
  CHECK(geom::volume(d.get(out[0])->shape) == doctest::Approx(M_PI * 100 * 5).epsilon(1e-6));
}

TEST_CASE("failed commands leave the document unchanged and report why") {
  Document d;
  std::string msg;
  CHECK_THROWS(CommandSession::runLine(d, "Sphere 0,0,0 -5", Plane::worldXY(), [&](auto& m) { msg = m; }));
  CHECK(d.objectCount() == 0);
  CHECK(msg.find("radius") != std::string::npos);
}

TEST_CASE("a cabinet carcass in typed commands") {
  Document d;
  // Two 18 mm sides, a top, a bottom and a back, then drill a 35 mm hinge cup in a side.
  CommandSession::runLine(d, "Box 0,0,0 18,560 720");
  CommandSession::runLine(d, "Box 582,0,0 600,560 720");
  CommandSession::runLine(d, "Box 18,0,0 582,560 18");
  CommandSession::runLine(d, "Box 18,0,702 582,560 18");
  CommandSession::runLine(d, "Box 18,552,18 582,560 684");
  CHECK(d.objectCount() == 5);
  auto cup = CommandSession::runLine(d, "Cylinder 18,100,100 17.5 -13");
  REQUIRE(cup.size() == 1);
  // Rotate the cup so it drills into the side from its inner face.
  CommandSession::runLine(d, "Rotate #" + std::to_string(cup[0]) + " 18,100,100 0");
  CHECK(d.objectCount() == 6);
  auto all = d.objectIds();
  CommandSession::runLine(d, "Volume all");
  CommandSession::runLine(d, "Schedule");
}

TEST_CASE("command completion") {
  auto& reg = CommandRegistry::instance();
  auto c = reg.complete("bool");
  CHECK(c.size() == 5);  // Union, Difference, Intersection, 2Objects, Split
  CHECK(reg.find("bd") != nullptr);
  CHECK(reg.find("BooleanDifference") == reg.find("difference"));
}

TEST_CASE("a new command starts with no rubber band from the last one") {
  Document d;
  CommandSession s(d, nullptr);
  s.start("Line");
  s.feedPoint({0, 0, 0});
  s.feedPoint({20, 10, 0});
  REQUIRE(s.status() == CommandSession::Status::Done);
  s.start("Line");
  CHECK_FALSE(s.lastPoint().has_value());  // nothing to draw a line from, nothing for ortho to lock to
  s.feedText("@5,0");                      // typed relative input still starts at the last point
  REQUIRE(s.lastPoint().has_value());
  CHECK(*s.lastPoint() == Vec3{25, 10, 0});
  s.cancel();
}

TEST_CASE("Rhino's prefixes before a command and its words") {
  Document d;
  CommandSession::runLine(d, "_Line 0,0 10,0");
  CommandSession::runLine(d, "! _-Line 0,5 10,5");
  CommandSession::runLine(d, "-Circle 0,0 5");
  CHECK(d.objectIds().size() == 3);
  CommandSession::runLine(d, "_Polyline 0,0 1,0 1,1 _Enter");
  CHECK(d.objectIds().size() == 4);
}

TEST_CASE("A misspelt command is answered with the nearest one, and a choice is offered again") {
  Document d;
  std::string said;
  CommandSession s(d, [&](const std::string& m) { said += m; });
  s.start("Cyrcle");
  CHECK(said.find("did you mean Circle?") != std::string::npos);
  forgetCommandOptions();
  std::string points;
  for (const char* at : {"Point 0,0", "Point 10,0", "Point 10,10"})
    points += "#" + std::to_string(CommandSession::runLine(d, at).at(0)) + " ", d.clearSelection();
  auto throughPoints = [&](const char* closed) {   // as a person would: the question answered, or left to Enter
    d.clearSelection();
    s.start("CurveThroughPt");
    s.feedText(points);
    s.enter();
    if (closed) s.feedText(closed);
    else s.enter();
    const double length = geom::length(d.get(s.lastCreated().at(0))->shape);
    return length;
  };
  const double open = throughPoints("No");
  const double closed = throughPoints("Yes");
  CHECK(closed > open + 5);
  CHECK(throughPoints(nullptr) == doctest::Approx(closed));
  forgetCommandOptions();
}

TEST_CASE("Pull brings a curve onto a mesh") {
  Document d;
  auto run = [&](const std::string& l) {
    d.clearSelection();
    return CommandSession::runLine(d, l);
  };
  const ObjectId flat = run("MeshPlane 0,0 20,20").at(0);
  const ObjectId line = run("Line 2,2,5 18,18,5").at(0);
  const auto on = run("Pull #" + std::to_string(line) + " enter #" + std::to_string(flat) + " enter");
  REQUIRE(on.size() == 1);
  CHECK(geom::boundingBox(d.get(on[0])->shape).max.z == doctest::Approx(0).epsilon(1e-3));
}

TEST_CASE("Contour of a curve gives points, and Range stops at the two points given") {
  Document d;
  auto run = [&](const std::string& l) {
    d.clearSelection();
    return CommandSession::runLine(d, l);
  };
  const ObjectId line = run("Line 0,0,0 0,0,100").at(0);
  const auto all = run("Contour #" + std::to_string(line) + " enter 0,0,5 0,0,45 10");
  CHECK(all.size() == 10);   // 5, 15 ... 95
  for (auto id : all) CHECK(d.get(id)->kind() == GeomKind::Point);
  const auto some = run("Contour #" + std::to_string(line) + " enter 0,0,5 0,0,45 Range=Yes 10");
  CHECK(some.size() == 5);   // 5, 15, 25, 35, 45
}

TEST_CASE("SubCrv takes a length instead of the end point") {
  Document d;
  const ObjectId line = CommandSession::runLine(d, "Line 0,0 100,0").at(0);
  d.clearSelection();
  const auto made = CommandSession::runLine(d, "ExtractSubCrv #" + std::to_string(line) + " 20,0 30");
  REQUIRE(made.size() == 1);
  CHECK(geom::length(d.get(made[0])->shape) == doctest::Approx(30));
  CHECK(geom::boundingBox(d.get(made[0])->shape).min.x == doctest::Approx(20));
  d.clearSelection();
  CommandSession::runLine(d, "SubCrv #" + std::to_string(line) + " 50,0 -10");
  CHECK(geom::length(d.get(line)->shape) == doctest::Approx(10));
  CHECK(geom::boundingBox(d.get(line)->shape).min.x == doctest::Approx(40));
}

TEST_CASE("InsertKnot takes several places in one go") {
  Document d;
  const ObjectId curve = CommandSession::runLine(d, "Curve 0,0 10,10 20,0 30,10 enter").at(0);
  auto poles = [&] { return nurbs::controlPoints(d.get(curve)->shape).at.size(); };
  const auto before = poles();
  d.clearSelection();
  CommandSession::runLine(d, "InsertKnot #" + std::to_string(curve) + " Several=Yes 5,5 25,5 enter");
  CHECK(poles() == before + 2);
}

TEST_CASE("Curvature can draw the circle of a curve's bend") {
  Document d;
  const ObjectId circle = CommandSession::runLine(d, "Circle 0,0 10").at(0);
  d.clearSelection();
  const auto made = CommandSession::runLine(d, "Curvature #" + std::to_string(circle) + " MarkCurvature=Yes 10,0");
  REQUIRE(made.size() == 2);
  CHECK(geom::length(d.get(made[0])->shape) == doctest::Approx(2 * 3.14159265358979 * 10));
}

TEST_CASE("Drape takes a spacing, and can drape over the selected objects alone") {
  Document d;
  const ObjectId low = CommandSession::runLine(d, "Box 0,0,0 10,10,0 5").at(0);
  d.clearSelection();
  CommandSession::runLine(d, "Box 0,0,0 10,10,0 9");
  d.clearSelection();
  d.select(low, true);
  const auto made = CommandSession::runLine(d, "Drape 2,2 8,8 Spacing=2 Objects=Selected 40");
  REQUIRE(made.size() == 1);
  CHECK(geom::boundingBox(d.get(made[0])->shape).max.z == doctest::Approx(5).epsilon(1e-3));
}

TEST_CASE("Convert keeps new pieces under MaxLength, and OffsetCrvOnSrf makes several") {
  Document d;
  auto run = [&](const std::string& l) {
    d.clearSelection();
    return CommandSession::runLine(d, l);
  };
  const ObjectId curve = run("Curve 0,0 10,10 20,0 30,10 enter").at(0);
  run("Convert #" + std::to_string(curve) + " enter Lines MaxLength=2 0.1");
  int pieces = 0;
  for (TopExp_Explorer e(d.get(curve)->shape, TopAbs_EDGE); e.More(); e.Next(), ++pieces) CHECK(geom::length(e.Current()) <= 2.0001);
  CHECK(pieces > 15);
  const ObjectId plate = run("Plane 0,100 50,150").at(0);
  const ObjectId line = run("Line 0,110 50,110").at(0);
  const auto made = run("OffsetCrvOnSrf #" + std::to_string(line) + " #" + std::to_string(plate) + " Number=3 5");
  CHECK(made.size() == 3);
}

TEST_CASE("Match can merge the two curves into one") {
  Document d;
  auto run = [&](const std::string& l) {
    d.clearSelection();
    return CommandSession::runLine(d, l);
  };
  const ObjectId a = run("Curve 0,0 5,5 10,0 enter").at(0);
  const ObjectId b = run("Curve 12,0 17,-5 22,0 enter").at(0);
  run("Match #" + std::to_string(a) + " #" + std::to_string(b) + " Merge=Yes Curvature");
  CHECK(!d.get(b));
  int edges = 0;
  for (TopExp_Explorer e(d.get(a)->shape, TopAbs_EDGE); e.More(); e.Next()) ++edges;
  CHECK(edges == 1);
}

TEST_CASE("ExtrudeMesh goes along two points") {
  Document d;
  const ObjectId m = CommandSession::runLine(d, "MeshPlane 0,0 10,10 XCount=1 YCount=1").at(0);
  d.clearSelection();
  CommandSession::runLine(d, "ExtrudeMesh #" + std::to_string(m) + ".f1 enter Direction=Points 0,0,0 10,0,10 5");
  const BBox b = geom::boundingBox(d.get(m)->shape);
  CHECK(b.max.z == doctest::Approx(5 / std::sqrt(2.0)).epsilon(1e-3));
}

TEST_CASE("SelLast takes what the last command changed") {
  Document d;
  auto run = [&](const std::string& l) {
    d.clearSelection();
    return CommandSession::runLine(d, l);
  };
  const ObjectId a = run("Line 0,0 10,0").at(0);
  run("Line 0,5 10,5");
  run("Move #" + std::to_string(a) + " enter 0,0 0,20");
  run("SelLast");
  const auto picked = d.selection();
  REQUIRE(picked.size() == 1);
  CHECK(*picked.begin() == a);
}

TEST_CASE("BooleanUnion leaves a solid that meets none as its own object") {
  Document d;
  auto box = [&](const char* at) {
    d.clearSelection();
    return CommandSession::runLine(d, at).at(0);
  };
  const ObjectId a = box("Box 0,0,0 10,10,0 10"), b = box("Box 5,0,0 15,10,0 10"), c = box("Box 40,0,0 50,10,0 10");
  d.clearSelection();
  CommandSession::runLine(d, "BooleanUnion #" + std::to_string(a) + " #" + std::to_string(b) + " #" + std::to_string(c) + " enter");
  CHECK(d.objectCount() == 2);
  REQUIRE(d.get(c));
  CHECK(geom::volume(d.get(c)->shape) == doctest::Approx(1000));
  REQUIRE(d.get(a));
  CHECK(geom::volume(d.get(a)->shape) == doctest::Approx(1500));
}

TEST_CASE("SimplifyCrv takes a curve of lines and arcs apart into them") {
  Document d;
  const ObjectId curve = CommandSession::runLine(d, "Curve 0,0 10,0 10,10 30,10 Degree=1 enter").at(0);
  TopExp_Explorer one(d.get(curve)->shape, TopAbs_EDGE);
  REQUIRE(one.More());
  CHECK(BRepAdaptor_Curve(TopoDS::Edge(one.Current())).GetType() == GeomAbs_BSplineCurve);   // one piece to begin with
  d.clearSelection();
  CommandSession::runLine(d, "SimplifyCrv #" + std::to_string(curve) + " enter 0.001");
  int lines = 0;
  for (TopExp_Explorer e(d.get(curve)->shape, TopAbs_EDGE); e.More(); e.Next())
    if (BRepAdaptor_Curve(TopoDS::Edge(e.Current())).GetType() == GeomAbs_Line) ++lines;
  CHECK(lines == 3);
}

TEST_CASE("Section of a curve gives the points where the plane crosses it") {
  Document d;
  const ObjectId line = CommandSession::runLine(d, "Line 0,0 100,0").at(0);
  d.clearSelection();
  const auto made = CommandSession::runLine(d, "Section #" + std::to_string(line) + " enter 30,-10 30,10");
  REQUIRE(made.size() == 1);
  CHECK(d.get(made[0])->kind() == GeomKind::Point);
  CHECK(geom::boundingBox(d.get(made[0])->shape).center().x == doctest::Approx(30));
}

TEST_CASE("Moments are given for several objects together too") {
  Document d;
  auto box = [&](const char* at) {
    d.clearSelection();
    return CommandSession::runLine(d, at).at(0);
  };
  const ObjectId a = box("Box 0,0,0 10,10,0 10"), b = box("Box 30,0,0 40,10,0 10");
  d.clearSelection();
  std::string said;
  CommandSession s(d, [&](const std::string& m) { said += m + "\n"; });
  s.start("VolumeMoments #" + std::to_string(a) + " #" + std::to_string(b) + " enter");
  CHECK(said.find("All 2 together: volume 2000") != std::string::npos);
  CHECK(said.find("about the world axes") != std::string::npos);
}

TEST_CASE("Copy duplicates a picked face as a surface and an edge as a curve") {
  Document d;
  const ObjectId box = CommandSession::runLine(d, "Box 0,0,0 10,10,0 10").at(0);
  d.clearSelection();
  const auto face = CommandSession::runLine(d, "Copy #" + std::to_string(box) + ".f1 enter 0,0,0 30,0,0 enter");
  REQUIRE(face.size() == 1);
  CHECK(d.get(face[0])->kind() == GeomKind::Surface);
  d.clearSelection();
  const auto edge = CommandSession::runLine(d, "Copy #" + std::to_string(box) + ".e1 enter 0,0,0 0,30,0 enter");
  REQUIRE(edge.size() == 1);
  CHECK(d.get(edge[0])->kind() == GeomKind::Curve);
  CHECK(geom::volume(d.get(box)->shape) == doctest::Approx(1000));
}

TEST_CASE("OffsetMultiple can round the corners") {
  Document d;
  const ObjectId square = CommandSession::runLine(d, "Rectangle 0,0 20,20").at(0);
  d.clearSelection();
  const auto made = CommandSession::runLine(d, "OffsetMultiple #" + std::to_string(square) + " enter 2 Corner=Round 2");
  REQUIRE(made.size() == 2);
  const double outer = std::max(geom::length(d.get(made[0])->shape), geom::length(d.get(made[1])->shape));
  CHECK(outer == doctest::Approx(80 + 2 * 3.14159265358979 * 4).epsilon(1e-3));
}

TEST_CASE("SplitFace can pull a curve onto the face first") {
  Document d;
  const ObjectId box = CommandSession::runLine(d, "Box 0,0,0 10,10,0 10").at(0);
  d.clearSelection();
  // A line hanging off to the side of the wall at y = 0, not on it and not above it.
  const ObjectId line = CommandSession::runLine(d, "Line 0,-5,5 10,-5,5").at(0);
  int wall = 0;
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(d.get(box)->shape, TopAbs_FACE, faces);
  for (int i = 1; i <= faces.Extent(); ++i)
    if (geom::boundingBox(faces(i)).max.y < 1e-6) wall = i;
  REQUIRE(wall > 0);
  d.clearSelection();
  CommandSession::runLine(d, "SplitFace #" + std::to_string(box) + ".f" + std::to_string(wall) + " Pull=Yes #" + std::to_string(line) + " enter");
  TopTools_IndexedMapOfShape after;
  TopExp::MapShapes(d.get(box)->shape, TopAbs_FACE, after);
  CHECK(after.Extent() == 7);
}

TEST_CASE("A star takes its usual inner radius on Enter, and a polygon by its edge can be flipped") {
  Document d;
  const ObjectId star = CommandSession::runLine(d, "Polygon Star NumSides=5 0,0 10 enter").at(0);
  const BBox b = geom::boundingBox(d.get(star)->shape);
  CHECK(b.max.x == doctest::Approx(10));
  CHECK(geom::length(d.get(star)->shape) == doctest::Approx(10 * 7.2654253).epsilon(1e-4));
  d.clearSelection();
  const ObjectId tri = CommandSession::runLine(d, "Polygon NumSides=3 Edge 20,0 Flip=Yes 30,0").at(0);
  CHECK(geom::boundingBox(d.get(tri)->shape).min.y < -8);
}

TEST_CASE("Several control points are taken out in one go") {
  Document d;
  const ObjectId curve = CommandSession::runLine(d, "Curve 0,0 10,10 20,0 30,10 40,0 50,10 enter").at(0);
  auto poles = [&] { return nurbs::controlPoints(d.get(curve)->shape).at.size(); };
  const auto before = poles();
  d.clearSelection();
  CommandSession::runLine(d, "RemoveControlPoint #" + std::to_string(curve) + " Several=Yes 10,10 40,0 enter");
  CHECK(poles() == before - 2);
}

TEST_CASE("Ribbon goes through a clicked point, on its side") {
  Document d;
  const ObjectId line = CommandSession::runLine(d, "Line 0,0 100,0").at(0);
  d.clearSelection();
  const auto below = CommandSession::runLine(d, "Ribbon #" + std::to_string(line) + " 50,-15");
  REQUIRE(below.size() == 1);
  CHECK(geom::boundingBox(d.get(below[0])->shape).min.y == doctest::Approx(-15).epsilon(1e-3));
  d.clearSelection();
  const auto typed = CommandSession::runLine(d, "Ribbon #" + std::to_string(line) + " 8");
  REQUIRE(typed.size() == 1);
  CHECK(geom::area(d.get(typed[0])->shape) == doctest::Approx(800).epsilon(1e-3));
}

TEST_CASE("Stretch takes the new length") {
  Document d;
  const ObjectId box = CommandSession::runLine(d, "Box 0,0,0 10,10,0 10").at(0);
  d.clearSelection();
  CommandSession::runLine(d, "Stretch #" + std::to_string(box) + " enter 0,0,0 10,0,0 Length=Yes 25");
  CHECK(geom::boundingBox(d.get(box)->shape).max.x == doctest::Approx(25).epsilon(1e-3));
}

TEST_CASE("Groups: add by name, and take a copy out") {
  Document d;
  auto run = [&](const std::string& l) {
    d.clearSelection();
    return CommandSession::runLine(d, l);
  };
  const ObjectId a = run("Line 0,0 10,0").at(0), b = run("Line 0,5 10,5").at(0), c = run("Line 0,9 10,9").at(0);
  run("Group #" + std::to_string(a) + " #" + std::to_string(b) + " enter");
  REQUIRE(!d.get(a)->groups.empty());
  const std::string name = d.get(a)->groups.back();
  run("AddToGroup #" + std::to_string(c) + " enter Name \"" + name + "\"");
  REQUIRE(!d.get(c)->groups.empty());
  CHECK(d.get(c)->groups.back() == name);
  const auto before = d.objectCount();
  run("RemoveFromGroup Copy=Yes #" + std::to_string(c) + " enter");
  CHECK(d.objectCount() == before + 1);
  CHECK(!d.get(c)->groups.empty());
}

TEST_CASE("DraftCurve finds where a ball turns through an angle") {
  Document d;
  const ObjectId ball = CommandSession::runLine(d, "Sphere 0,0,0 10").at(0);
  d.clearSelection();
  const auto made = CommandSession::runLine(d, "DraftCurve #" + std::to_string(ball) + " enter 30");
  REQUIRE(!made.empty());
  const BBox b = geom::boundingBox(d.get(made[0])->shape);
  CHECK(b.center().z == doctest::Approx(5).epsilon(0.02));   // 10 * sin 30
}

TEST_CASE("Rectangle from the middle of an edge, a chain by its length, and a hyperbola's asymptotes") {
  Document d;
  const auto r = CommandSession::runLine(d, "Rectangle EdgeMidpoint 0,0 5,0 4").at(0);
  const BBox b = geom::boundingBox(d.get(r)->shape);
  CHECK(b.min.x == doctest::Approx(-5));
  CHECK(b.max.x == doctest::Approx(5));
  CHECK(b.max.y - b.min.y == doctest::Approx(4));
  const auto c = CommandSession::runLine(d, "Catenary 0,0 100,0 Length 150").at(0);
  CHECK(geom::length(d.get(c)->shape) == doctest::Approx(150).epsilon(1e-3));
  const auto t = CommandSession::runLine(d, "Catenary 0,0 100,0 ThroughPoint 30,0,-20").at(0);
  CHECK(geom::boundingBox(d.get(t)->shape).min.z < -20);
  const auto s = CommandSession::runLine(d, "Catenary 0,0 100,0 25").at(0);
  CHECK(geom::boundingBox(d.get(s)->shape).min.z == doctest::Approx(-25).epsilon(1e-3));
  CHECK(CommandSession::runLine(d, "Hyperbola ShowAsymptotes=Yes 0,0 10,0 20,15").size() == 3);
}

TEST_CASE("CutPlane along a line, through three points, and level") {
  Document d;
  const auto box = "#" + std::to_string(CommandSession::runLine(d, "Box 0,0,0 10,10,10 10").at(0));
  d.clearSelection();
  auto box3 = [&](const std::string& rest) {
    d.clearSelection();
    return geom::boundingBox(d.get(CommandSession::runLine(d, "CutPlane " + box + " enter " + rest).at(0))->shape);
  };
  CHECK(box3("0,5 10,5").size().y == doctest::Approx(0).epsilon(1e-6));
  CHECK(box3("Level 0,0,4").center().z == doctest::Approx(4));
  const BBox tilted = box3("3Point 0,0,0 10,0,0 0,10,5");
  CHECK(tilted.size().z > 1);
  CHECK(tilted.size().y > 1);
}

TEST_CASE("What gives the size of each object") {
  Document d;
  const auto box = CommandSession::runLine(d, "Box 0,0,0 10,20,0 5").at(0);
  d.clearSelection();
  std::string said;
  CommandSession s(d, [&](const std::string& m) { said += m + "\n"; });
  s.start("What #" + std::to_string(box) + " enter");
  REQUIRE(s.status() == CommandSession::Status::Done);
  CHECK(said.find("volume 1000") != std::string::npos);
  CHECK(said.find("10") != std::string::npos);
}

TEST_CASE("Small holes only, a control-point curve through points, and several faces moved") {
  Document d;
  CommandSession::runLine(d, "Rectangle 0,0 50,50");
  CommandSession::runLine(d, "Circle 15,15 3");
  CommandSession::runLine(d, "Circle 35,35 8");
  const auto s = CommandSession::runLine(d, "PlanarSrf #1 #2 #3 enter").at(0);
  d.clearSelection();
  CommandSession::runLine(d, "UntrimHoles #" + std::to_string(s) + " MaximumEdgeLength=20 enter");
  CHECK(geom::area(d.get(s)->shape) == doctest::Approx(2500 - 3.14159265358979 * 64).epsilon(1e-4));

  Document e;
  CommandSession::runLine(e, "Point 0,0");
  CommandSession::runLine(e, "Point 10,10");
  CommandSession::runLine(e, "Point 20,0");
  e.clearSelection();
  const auto c = CommandSession::runLine(e, "CurveThroughPt CurveType=ControlPoint Degree=2 #1 #2 #3 enter enter").at(0);
  CHECK(geom::length(e.get(c)->shape) == doctest::Approx(22.956).epsilon(1e-4));   // the parabola, not through the middle point

  Document f;
  const auto box = CommandSession::runLine(f, "Box 0,0,0 10,10,0 10").at(0);
  f.clearSelection();
  const auto ref = "#" + std::to_string(box);
  CommandSession::runLine(f, "MoveFace Several=Yes " + ref + ".f1 " + ref + ".f2 enter 5");
  const BBox b = geom::boundingBox(f.get(box)->shape);
  CHECK(b.size().x + b.size().y + b.size().z == doctest::Approx(40));
}

TEST_CASE("ExtrudeCrv and ExtrudeSrf up to a surface") {
  Document d;
  const auto ring = CommandSession::runLine(d, "Circle 0,0 5").at(0);
  // A plane standing 20 above, tilted from 20 to 30 across the circle.
  const auto roof = CommandSession::runLine(d, "SrfPt -10,-10,20 10,-10,30 10,10,30 -10,10,20 enter").at(0);
  d.clearSelection();
  const auto tube = CommandSession::runLine(d, "ExtrudeCrv #" + std::to_string(ring) + " enter ToBoundary #" + std::to_string(roof)).at(0);
  CHECK(geom::volume(d.get(tube)->shape) == doctest::Approx(3.14159265358979 * 25 * 25).epsilon(1e-4));
  d.clearSelection();
  const auto walls = CommandSession::runLine(d, "ExtrudeCrv #" + std::to_string(ring) + " enter ToBoundary Solid=No #" + std::to_string(roof)).at(0);
  CHECK(geom::area(d.get(walls)->shape) == doctest::Approx(2 * 3.14159265358979 * 5 * 25).epsilon(1e-4));
  d.clearSelection();
  const auto disc = CommandSession::runLine(d, "PlanarSrf #" + std::to_string(ring) + " enter").at(0);
  d.clearSelection();
  const auto block = CommandSession::runLine(d, "ExtrudeSrf #" + std::to_string(disc) + " enter ToBoundary #" + std::to_string(roof)).at(0);
  CHECK(geom::volume(d.get(block)->shape) == doctest::Approx(3.14159265358979 * 25 * 25).epsilon(1e-4));
}

TEST_CASE("OrientCrvToEdge: a curve already on the edge keeps its angle") {
  Document d;
  const auto plane = CommandSession::runLine(d, "Plane 0,0 20,10").at(0);
  // Leaves the near edge at 45 degrees to it.
  const auto line = CommandSession::runLine(d, "Line 5,0 8,-3").at(0);
  d.clearSelection();
  int near = 0, n = 0;
  for (TopExp_Explorer e(d.get(plane)->shape, TopAbs_EDGE); e.More(); e.Next()) {
    ++n;
    if (std::abs(geom::boundingBox(e.Current()).max.y) < 1e-6) near = n;
  }
  REQUIRE(near > 0);
  const auto made = CommandSession::runLine(d, "OrientCrvToEdge #" + std::to_string(line) + " #" + std::to_string(plane) + ".e" + std::to_string(near) + " 15,0 enter");
  REQUIRE(!made.empty());
  const BBox b = geom::boundingBox(d.get(made.back())->shape);
  CHECK(b.size().x == doctest::Approx(3).epsilon(1e-4));
  CHECK(b.size().y == doctest::Approx(3).epsilon(1e-4));
}

TEST_CASE("A block can be copied under a new name and written to its own file") {
  Document d;
  CommandSession::runLine(d, "Box 0,0,0 10,10,0 10");
  d.clearSelection();
  CommandSession::runLine(d, "Block #1 enter 0,0,0 cube");
  CommandSession::runLine(d, "DuplicateBlock cube cube2");
  REQUIRE(blocks::find(d, "cube2"));
  CHECK(blocks::find(d, "cube2")->objects.size() == 1);
  const std::string file = (std::filesystem::temp_directory_path() / "ak_block_export.3dm").string();
  CommandSession::runLine(d, "ExportBlock cube \"" + file + "\"");
  Document back;
  io::importFile(back, file);
  CHECK(back.state().objects.size() == 1);
  CHECK(geom::volume(back.state().objects.begin()->second->shape) == doctest::Approx(1000));
  std::filesystem::remove(file);
}

TEST_CASE("Project along two points, a closed handle curve, a spiral by diameters") {
  Document d;
  const auto plane = CommandSession::runLine(d, "Plane -50,-50 50,50").at(0);
  const auto line = CommandSession::runLine(d, "Line 0,0,10 5,0,10").at(0);
  d.clearSelection();
  const auto made = CommandSession::runLine(d, "Project #" + std::to_string(line) + " enter Direction=Yes #" + std::to_string(plane) + " enter 0,0,10 10,0,0");
  REQUIRE(made.size() == 1);
  CHECK(geom::boundingBox(d.get(made[0])->shape).center().x == doctest::Approx(12.5).epsilon(1e-3));
  d.clearSelection();
  const auto ring = CommandSession::runLine(d, "HandleCurve Closed=Yes 0,0 0,10 10,0 10,-10 enter").at(0);
  Vec3 s, e, ts, te;
  mdl::curveEnds(d.get(ring)->shape, s, e, ts, te);
  CHECK((s - e).length() < 1e-9);
  d.clearSelection();
  const auto spiral = CommandSession::runLine(d, "Spiral Diameter=Yes 0,0 0,0 20 40 2").at(0);
  CHECK(geom::boundingBox(d.get(spiral)->shape).max.x == doctest::Approx(20).epsilon(0.02));
}

TEST_CASE("MoveEdge moves several edges and can keep to one axis") {
  Document d;
  const auto box = CommandSession::runLine(d, "Box 0,0,0 10,10,0 10").at(0);
  int n = 0;
  std::vector<std::string> top;   // the two top edges running along Y
  for (TopExp_Explorer e(d.get(box)->shape, TopAbs_EDGE); e.More(); e.Next()) {}
  TopTools_IndexedMapOfShape edges;
  TopExp::MapShapes(d.get(box)->shape, TopAbs_EDGE, edges);
  for (int i = 1; i <= edges.Extent(); ++i) {
    const BBox b = geom::boundingBox(edges(i));
    if (b.min.z > 9 && b.size().y > 9) top.push_back("#" + std::to_string(box) + ".e" + std::to_string(i));
  }
  REQUIRE(top.size() == 2);
  d.clearSelection();
  CommandSession::runLine(d, "MoveEdge Several=Yes Along=Z " + top[0] + " " + top[1] + " enter 0,0,0 3,4,5");
  const BBox b = geom::boundingBox(d.get(box)->shape);
  CHECK(b.max.z == doctest::Approx(15).epsilon(1e-6));
  CHECK(b.max.x == doctest::Approx(10).epsilon(1e-6));
}

TEST_CASE("Split where curves only seem to cross") {
  Document d;
  const auto flat = CommandSession::runLine(d, "Line 0,0,0 10,0,0").at(0);
  const auto above = CommandSession::runLine(d, "Line 4,-5,3 4,5,3").at(0);
  d.clearSelection();
  CommandSession::runLine(d, "Split #" + std::to_string(flat) + " enter ApparentIntersections=Yes #" + std::to_string(above) + " enter");
  CHECK(d.state().objects.size() == 3);
}

TEST_CASE("ExtractIsocurve takes several places") {
  Document d;
  const auto plane = CommandSession::runLine(d, "Plane 0,0 10,10").at(0);
  d.clearSelection();
  const auto made = CommandSession::runLine(d, "ExtractIsocurve Several=Yes #" + std::to_string(plane) + " 2,2 U 5,5 8,8 enter");
  CHECK(made.size() == 3);
}

TEST_CASE("Layer states can be taken from another file") {
  Document d;
  CommandSession::runLine(d, "LayerState Save plans");
  const std::string file = (std::filesystem::temp_directory_path() / "ak_states.3dm").string();
  io::exportFile(d, file);
  Document e;
  CommandSession::runLine(e, "LayerState Import \"" + file + "\"");
  REQUIRE(e.state().layerStates.size() == 1);
  CHECK(e.state().layerStates[0].name == "plans");
  std::filesystem::remove(file);
}

TEST_CASE("RemoveFromBlock takes an object out of the block being edited") {
  for (const std::string keep : {"Save", "Cancel"}) {
    Document d;
    CommandSession::runLine(d, "Line 0,0 10,0");
    CommandSession::runLine(d, "Line 0,5 10,5");
    d.clearSelection();
    const auto use = CommandSession::runLine(d, "Block #1 #2 enter 0,0,0 pair").at(0);
    d.clearSelection();
    CommandSession::runLine(d, "BlockEdit #" + std::to_string(use));
    REQUIRE(d.state().blockEdit);
    const auto one = d.state().blockEdit->members.at(1);
    CommandSession::runLine(d, "RemoveFromBlock #" + std::to_string(one) + " enter");
    d.clearSelection();
    CommandSession::runLine(d, "BlockEditEnd " + keep);
    CAPTURE(keep);
    CHECK(blocks::find(d, "pair")->objects.size() == (keep == "Save" ? 1 : 2));
    CHECK(d.state().objects.size() == (keep == "Save" ? 2 : 1));
  }
}

TEST_CASE("Rib takes several curves") {
  Document r;   // an L of two plates, with two ribs between them
  CommandSession::runLine(r, "Box 0,0,0 100,60,0 5");
  CommandSession::runLine(r, "Box 0,0,5 5,60,5 95");
  CommandSession::runLine(r, "BooleanUnion all enter");
  const ObjectId l = r.objectIds()[0];
  const auto a = CommandSession::runLine(r, "Line 5,15,60 60,15,5").at(0);
  const auto b = CommandSession::runLine(r, "Line 5,45,60 60,45,5").at(0);
  const double was = geom::volume(r.get(l)->shape);
  r.clearSelection();
  CommandSession::runLine(r, "Rib #" + std::to_string(a) + " #" + std::to_string(b) + " enter 4 #" + std::to_string(l) + " AcrossCurvePlane");
  CHECK(geom::volume(r.get(l)->shape) == doctest::Approx(was + 55.0 * 55 * 4).epsilon(1e-6));
}

TEST_CASE("InsertEdge puts in a row for each edge picked") {
  Document d;
  const auto box = CommandSession::runLine(d, "SubDBox 0,0 20,20 20 XFaces=1 YFaces=1 ZFaces=1").at(0);
  d.clearSelection();
  const std::size_t before = d.get(box)->subd->cage.f.size();
  CommandSession::runLine(d, "InsertEdge #" + std::to_string(box) + ".e1 0.5 Way=Ring BothSides=No");
  const std::size_t once = d.get(box)->subd->cage.f.size();
  CommandSession::runLine(d, "Undo");
  d.clearSelection();
  CommandSession::runLine(d, "InsertEdge #" + std::to_string(box) + ".e1 #" + std::to_string(box) + ".e2 enter 0.5 Way=Ring BothSides=No");
  CHECK(once > before);
  CHECK(d.get(box)->subd->cage.f.size() > once);
}

TEST_CASE("PlaceHole can mirror the curve") {
  for (const bool flip : {false, true}) {
    Document d;
    const auto box = CommandSession::runLine(d, "Box 0,0,0 100,100,0 10").at(0);
    // A triangle above its base point.
    const auto t = CommandSession::runLine(d, "Polyline 200,0 210,0 205,10 close").at(0);
    d.clearSelection();
    CommandSession::runLine(d, "PlaceHole #" + std::to_string(t) + " 205,0 #" + std::to_string(box) + " 50,50,10 0 0" + (flip ? " Flip=Yes" : "") + " enter");
    CAPTURE(flip);
    // The hole is above the point it was placed at, or below it when mirrored.
    BRepClass3d_SolidClassifier in(d.get(box)->shape, gp_Pnt(50, 53, 5), 1e-6);
    CHECK((in.State() == TopAbs_OUT) == !flip);
  }
}

TEST_CASE("MeshBox and SubDBox make cubes") {
  Document d;
  const auto m = CommandSession::runLine(d, "MeshBox Cube=Yes 0,0 10,3").at(0);
  const BBox a = geom::boundingBox(d.get(m)->shape);
  CHECK(a.size().x == doctest::Approx(10));
  CHECK(a.size().y == doctest::Approx(10));
  CHECK(a.size().z == doctest::Approx(10));
  const auto s = CommandSession::runLine(d, "SubDBox Cube=Yes Crease=Yes 20,0 28,1").at(0);
  const BBox b = geom::boundingBox(d.get(s)->shape);
  CHECK(b.size().z == doctest::Approx(8));
  CHECK(b.size().y == doctest::Approx(8));
}

TEST_CASE("ArraySrf over one face of a solid") {
  Document d;
  const auto box = CommandSession::runLine(d, "Box 0,0,0 100,60,0 10").at(0);
  const auto peg = CommandSession::runLine(d, "Point 200,0").at(0);
  d.clearSelection();
  int side = 0, n = 0;   // the face at x = 100
  for (TopExp_Explorer f(d.get(box)->shape, TopAbs_FACE); f.More(); f.Next()) {
    ++n;
    if (geom::boundingBox(f.Current()).min.x > 99) side = n;
  }
  REQUIRE(side > 0);
  const auto made = CommandSession::runLine(d, "ArraySrf #" + std::to_string(peg) + " enter 200,0 #" + std::to_string(box) + ".f" + std::to_string(side) + " 2 2");
  REQUIRE(made.size() == 4);
  for (auto id : made) CHECK(geom::boundingBox(d.get(id)->shape).center().x == doctest::Approx(100));
}

TEST_CASE("Helix around a curve") {
  Document d;
  const auto ring = CommandSession::runLine(d, "Circle 0,0 50").at(0);
  d.clearSelection();
  const auto made = CommandSession::runLine(d, "Helix AroundCurve #" + std::to_string(ring) + " Turns=20 5");
  REQUIRE(made.size() == 1);
  const BBox b = geom::boundingBox(d.get(made[0])->shape);
  CHECK(b.max.x == doctest::Approx(55).epsilon(0.02));
  CHECK(b.size().z == doctest::Approx(10).epsilon(0.05));
}

TEST_CASE("Spiral around a curve") {
  Document d;
  const auto line = CommandSession::runLine(d, "Line 0,0,0 0,0,100").at(0);
  d.clearSelection();
  const auto made = CommandSession::runLine(d, "Spiral AroundCurve #" + std::to_string(line) + " 2 12 10");
  REQUIRE(made.size() == 1);
  const BBox b = geom::boundingBox(d.get(made[0])->shape);
  CHECK(b.size().x == doctest::Approx(23).epsilon(0.05));
  CHECK(b.max.z == doctest::Approx(100).epsilon(0.01));
}

TEST_CASE("SubCrv from its midpoint, marking the ends") {
  Document d;
  const auto line = CommandSession::runLine(d, "Line 0,0,0 100,0,0").at(0);
  d.clearSelection();
  const auto made = CommandSession::runLine(d, "ExtractSubCrv FromMidpoint=Yes MarkEnds=Yes #" + std::to_string(line) + " 50,0,0 20");
  REQUIRE(made.size() == 3);
  const BBox b = geom::boundingBox(d.get(made[0])->shape);
  CHECK(b.min.x == doctest::Approx(30).epsilon(0.001));
  CHECK(b.max.x == doctest::Approx(70).epsilon(0.001));
  CHECK(geom::boundingBox(d.get(made[2])->shape).min.x == doctest::Approx(70).epsilon(0.001));
}

TEST_CASE("CurveThroughPolyline as control points") {
  Document d;
  const auto poly = CommandSession::runLine(d, "Polyline 0,0 10,10 20,0 30,10 enter").at(0);
  d.clearSelection();
  const auto through = CommandSession::runLine(d, "CurveThroughPolyline #" + std::to_string(poly) + " enter").at(0);
  d.clearSelection();
  const auto ctrl = CommandSession::runLine(d, "CurveThroughPolyline CurveType=ControlPoint #" + std::to_string(poly) + " enter").at(0);
  CHECK(geom::length(d.get(ctrl)->shape) < geom::length(d.get(through)->shape) - 1);
}

TEST_CASE("Mesh and SubD spheres by two and three points") {
  Document d;
  const auto two = CommandSession::runLine(d, "MeshSphere 2Point 0,0,0 40,0,0").at(0);
  BBox b = geom::boundingBox(d.get(two)->shape);
  CHECK(b.min.x == doctest::Approx(0).epsilon(0.01));
  CHECK(b.max.x == doctest::Approx(40).epsilon(0.02));
  d.clearSelection();
  const auto three = CommandSession::runLine(d, "MeshSphere 3Point 110,0,0 90,0,0 100,10,0").at(0);
  b = geom::boundingBox(d.get(three)->shape);
  CHECK(b.min.x == doctest::Approx(90).epsilon(0.01));
  CHECK(b.max.x == doctest::Approx(110).epsilon(0.01));
  d.clearSelection();
  CHECK(CommandSession::runLine(d, "SubDSphere 2Point 0,0,0 40,0,0").size() == 1);
}

TEST_CASE("CurveBoolean SimplifyCurves joins split straight pieces") {
  Document d;
  CommandSession::runLine(d, "Rectangle 0,0 10,10");
  CommandSession::runLine(d, "Rectangle 10,0 20,10");
  d.clearSelection();
  auto edges = [&](ObjectId id) {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(d.get(id)->shape, TopAbs_EDGE, m);
    return m.Extent();
  };
  const auto made = CommandSession::runLine(d, "CurveBoolean #1 #2 enter SimplifyCurves=Yes AllRegions");
  REQUIRE(made.size() == 1);
  CHECK(edges(made[0]) == 4);
}

TEST_CASE("OffsetCrvOnSrf through a point") {
  Document d;
  const auto srf = CommandSession::runLine(d, "Plane 0,0 100,100").at(0);
  d.clearSelection();
  const auto line = CommandSession::runLine(d, "Line 10,50,0 90,50,0").at(0);
  d.clearSelection();
  const auto made = CommandSession::runLine(d, "OffsetCrvOnSrf #" + std::to_string(line) + " #" + std::to_string(srf) + " ThroughPoint 40,70,0");
  REQUIRE(made.size() == 1);
  CHECK(geom::boundingBox(d.get(made[0])->shape).min.y == doctest::Approx(70).epsilon(0.001));
  d.clearSelection();
  const auto other = CommandSession::runLine(d, "OffsetCrvOnSrf #" + std::to_string(line) + " #" + std::to_string(srf) + " ThroughPoint 40,35,0");
  CHECK(geom::boundingBox(d.get(other.at(0))->shape).min.y == doctest::Approx(35).epsilon(0.001));
}

TEST_CASE("Hide and lock under a name") {
  Document d;
  const auto a = CommandSession::runLine(d, "Line 0,0 10,0").at(0);
  d.clearSelection();
  const auto b = CommandSession::runLine(d, "Line 0,5 10,5").at(0);
  d.clearSelection();
  CommandSession::runLine(d, "Hide Name=walls #" + std::to_string(a) + " enter");
  CommandSession::runLine(d, "Hide #" + std::to_string(b) + " enter");
  CommandSession::runLine(d, "ShowNamed walls");
  CHECK(d.get(a)->hidden == 0);
  CHECK(d.get(b)->hidden != 0);
  CommandSession::runLine(d, "Lock Name=grid #" + std::to_string(a) + " enter");
  CHECK(d.get(a)->locked != 0);
  CommandSession::runLine(d, "UnlockNamed grid");
  CHECK(d.get(a)->locked == 0);
}

TEST_CASE("Section and CSec take several lines") {
  Document d;
  CommandSession::runLine(d, "Box 0,0,0 100,100,0 20");
  d.clearSelection();
  const auto cuts = CommandSession::runLine(d, "Section Several=Yes #1 enter 20,-10,0 20,110,0 60,-10,0 60,110,0 enter");
  CHECK(cuts.size() == 2);
  d.clearSelection();
  std::string profiles;
  for (int i = 0; i < 3; ++i) {
    profiles += " #" + std::to_string(CommandSession::runLine(d, "Circle " + std::to_string(i * 0) + ",0," + std::to_string(i * 30) + " " + std::to_string(20 + i * 5)).at(0));
    d.clearSelection();
  }
  const auto made = CommandSession::runLine(d, "CSec Several=Yes" + profiles + " enter -50,0,0 50,0,0 0,-50,0 0,50,0 enter Closed=No");
  CHECK(made.size() == 2);
}

TEST_CASE("Pyramid standing upright") {
  Document d;
  const auto made = CommandSession::runLine(d, "Pyramid Vertical=Yes 0,0,0 10,0,0 4 30").at(0);
  const BBox b = geom::boundingBox(d.get(made)->shape);
  CHECK(b.size().z > 10);
  CHECK(b.size().y == doctest::Approx(30).epsilon(0.01));
}

TEST_CASE("FitCrv keeps corners sharper than its angle tolerance") {
  Document d;
  const auto poly = CommandSession::runLine(d, "Polyline 0,0 10,0 10,10 enter").at(0);
  d.clearSelection();
  const auto kept = CommandSession::runLine(d, "FitCrv AngleTolerance=5 #" + std::to_string(poly) + " enter 3 0.01 No").at(0);
  CHECK(geom::length(d.get(kept)->shape) == doctest::Approx(20).epsilon(0.001));
  d.clearSelection();
  CHECK(CommandSession::runLine(d, "TweenCurves Refit=Yes #" + std::to_string(poly) + " #" + std::to_string(kept) + " enter").size() == 1);
}

TEST_CASE("Offset a piece of a curve") {
  Document d;
  const auto line = CommandSession::runLine(d, "Line 0,0 100,0").at(0);
  d.clearSelection();
  const auto made = CommandSession::runLine(d, "Offset SubCrv=Yes #" + std::to_string(line) + " 20,0 60,0 40,10");
  REQUIRE(made.size() == 1);
  const BBox b = geom::boundingBox(d.get(made[0])->shape);
  CHECK(b.min.x == doctest::Approx(20).epsilon(0.001));
  CHECK(b.max.x == doctest::Approx(60).epsilon(0.001));
}

TEST_CASE("SoftEditSrf held to the vertical") {
  Document d;
  const auto srf = CommandSession::runLine(d, "Plane 0,0 100,100").at(0);
  d.clearSelection();
  CommandSession::runLine(d, "SoftEditSrf Direction=Vertical #" + std::to_string(srf) + " 50,50,0 80,50,15");
  const BBox b = geom::boundingBox(d.get(srf)->shape);
  CHECK(b.max.z > 10);
  CHECK(b.max.x == doctest::Approx(100).epsilon(0.001));
}

TEST_CASE("Pipe with a size part way") {
  Document d;
  const auto line = CommandSession::runLine(d, "Line 0,0,0 100,0,0").at(0);
  d.clearSelection();
  const auto made = CommandSession::runLine(d, "Pipe #" + std::to_string(line) + " enter Cap=None Radii=0.5:5 2").at(0);
  const TopoDS_Shape pipe = d.get(made)->shape;
  auto across = [&](double x) { return (geom::closestPoint(pipe, {x, 0, 0}) - Vec3{x, 0, 0}).length(); };   // from the axis, with open ends
  CHECK(across(50) == doctest::Approx(5).epsilon(0.01));
  CHECK(across(1) == doctest::Approx(2).epsilon(0.02));
  CHECK(across(99) == doctest::Approx(2).epsilon(0.02));
  CHECK(across(25) == doctest::Approx(3.5).epsilon(0.03));
}

TEST_CASE("Parabola3Pt pick order and Convert MinLength") {
  Document d;
  const auto a = CommandSession::runLine(d, "Parabola3Pt 0,0 20,0 10,10").at(0);
  d.clearSelection();
  const auto b = CommandSession::runLine(d, "Parabola3Pt PickOrder=MiddleSecond 0,0 10,10 20,0").at(0);
  d.clearSelection();
  CHECK(geom::length(d.get(a)->shape) == doctest::Approx(geom::length(d.get(b)->shape)).epsilon(0.001));
  const auto ring = CommandSession::runLine(d, "Circle 0,0 50").at(0);
  d.clearSelection();
  CommandSession::runLine(d, "Convert #" + std::to_string(ring) + " enter Lines MinLength=30 0.01");
  TopTools_IndexedMapOfShape edges;
  TopExp::MapShapes(d.get(ring)->shape, TopAbs_EDGE, edges);
  CHECK(edges.Extent() <= 11);
}
