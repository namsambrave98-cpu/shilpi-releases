#include <akriti/clipping.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/mesh.hpp>
#include <doctest.h>

#include <TopExp_Explorer.hxx>
#include <filesystem>
#include <fstream>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& line, std::string* said = nullptr) {
  return CommandSession::runLine(d, line, Plane::worldXY(), [said](const std::string& s) {
    if (said) *said = s;
  });
}
double vol(const Document& d, ObjectId id) { return geom::volume(d.get(id)->shape); }
int faces(const Document& d, ObjectId id) {
  int n = 0;
  for (TopExp_Explorer f(d.get(id)->shape, TopAbs_FACE); f.More(); f.Next()) ++n;
  return n;
}
// The face of an object whose middle is nearest a point, and likewise an edge.
std::string part(const Document& d, ObjectId id, char what, const Vec3& near) {
  double best = 1e300;
  std::string r;
  for (int i = 1; i < 200; ++i) {
    try {
      const ObjectId ref = what == 'f' ? faceRef(id, i) : edgeRef(id, i);
      const TopoDS_Shape s = shapeOfRef(d, ref);
      if (s.IsNull()) break;
      if (const double q = (geom::centroid(s) - near).length(); q < best) best = q, r = "#" + std::to_string(id) + "." + what + std::to_string(i);
    } catch (const std::exception&) {
      break;
    }
  }
  return r;
}
constexpr double kPi = 3.14159265358979323846;
}  // namespace

TEST_CASE("Edges that are picked are rounded and bevelled, the rest stay") {
  Document d;
  run(d, "Box 0,0,0 100,60,0 40");
  const std::string e = part(d, 1, 'e', {0, 0, 20});
  run(d, "FilletEdge " + e + " enter 10");
  CHECK(vol(d, 1) == doctest::Approx(240000 - (100 - 25 * kPi) * 40));
  CHECK(faces(d, 1) == 7);
  d.undo();
  run(d, "ChamferEdge OtherDistance=20 " + e + " enter 10");
  CHECK(vol(d, 1) == doctest::Approx(240000 - 100 * 40));
  d.undo();
  run(d, "FilletEdge EndRadius=20 " + e + " enter 10");   // from 10 to 20
  CHECK(vol(d, 1) == doctest::Approx(240000 - (1 - kPi / 4) * 40 * (100 + 200 + 400) / 3).epsilon(1e-3));
  d.undo();
  run(d, "FilletEdge #1 enter 5");
  CHECK(faces(d, 1) == 26);
  d.undo();
  // A selected solid is not taken for its edges: the command asks.
  d.select(1);
  CommandSession s(d);
  s.start("FilletEdge");
  REQUIRE(s.currentInput());
  CHECK(s.currentInput()->kind == InputKind::Objects);
  s.cancel();
  // Open on top.
  run(d, "Shell " + part(d, 1, 'f', {50, 30, 40}) + " enter 2");
  CHECK(vol(d, 1) == doctest::Approx(240000 - 96.0 * 56 * 38));
}

TEST_CASE("Boss, Rib, PushPull and merging faces") {
  Document d;
  run(d, "Box 0,0,0 100,60,0 40");
  run(d, "Circle 50,30,60 10");
  run(d, "Boss #2 enter #1 0 Yes");
  CHECK(vol(d, 1) == doctest::Approx(240000 + 100 * kPi * 20));
  run(d, "PushPull " + part(d, 1, 'f', {50, 30, 0}) + " 5");
  CHECK(vol(d, 1) == doctest::Approx(240000 + 100 * kPi * 20 + 30000));
  CHECK(faces(d, 1) == 8);     // the sides ran on: no seams
  run(d, "PushPull " + part(d, 1, 'f', {0, 30, 17}) + " -10");
  CHECK(vol(d, 1) == doctest::Approx(90 * 60 * 45 + 100 * kPi * 20));

  Document r;   // an L of two plates, with a rib between them
  run(r, "Box 0,0,0 100,60,0 5"), run(r, "Box 0,0,5 5,60,5 95"), run(r, "BooleanUnion all enter");
  const ObjectId l = r.objectIds()[0];
  run(r, "Line 5,30,60 60,30,5");
  const ObjectId k = r.objectIds()[1];
  const double was = vol(r, l);
  run(r, "Rib #" + std::to_string(k) + " 4 #" + std::to_string(l) + " AcrossCurvePlane");
  CHECK(vol(r, l) == doctest::Approx(was + 55.0 * 55 / 2 * 4).epsilon(1e-6));

  std::string said;
  Document q;
  run(q, "Plane 0,0 10,10"), run(q, "Plane 10,0 20,10"), run(q, "Join all enter");
  const ObjectId j = q.objectIds()[0];
  REQUIRE(faces(q, j) == 2);
  run(q, "MergeAllCoplanarFaces all enter", &said);
  CHECK(said == "1 face fewer");
  CHECK(faces(q, j) == 1);
}

TEST_CASE("Taking one border of a surface away") {
  Document d;
  run(d, "Circle 50,30 50"), run(d, "Circle 40,30 5"), run(d, "PlanarSrf all enter");
  const ObjectId id = d.objectIds().back();
  REQUIRE(geom::area(d.get(id)->shape) == doctest::Approx(kPi * 2475));
  run(d, "UntrimBorder " + part(d, id, 'e', {40, 30, 0}));
  CHECK(geom::area(d.get(id)->shape) == doctest::Approx(kPi * 2500));
  d.undo();
  std::string outer;
  for (int i = 1; i <= 2; ++i)
    if (geom::length(shapeOfRef(d, edgeRef(id, i))) > 100) outer = "#" + std::to_string(id) + ".e" + std::to_string(i);
  run(d, "UntrimBorder " + outer);
  CHECK(geom::area(d.get(id)->shape) == doctest::Approx(10000 - kPi * 25));
}

TEST_CASE("Cutting with a wire, planes and boxes") {
  Document d;
  std::string said;
  run(d, "Box 0,0,0 100,60,0 40"), run(d, "Line 30,-10,0 30,70,0");
  const auto p = run(d, "WireCut #2 #1 enter CPlaneNormal Yes");
  REQUIRE(p.size() == 2);
  CHECK(vol(d, p[0]) == doctest::Approx(70 * 60 * 40));
  CHECK(vol(d, p[1]) == doctest::Approx(30 * 60 * 40));
  Document e;
  run(e, "Box 0,0,0 10,10,0 10"), run(e, "Box 5,5,5 15,15,5 10");
  run(e, "CutVolume #1 #2", &said);
  CHECK(said == "Shared volume 125 mm3");
  run(e, "Clash #1 enter #2 enter 0 Yes", &said);
  CHECK(said == "1 clash");
  CHECK(e.objectCount() == 3);
  run(e, "Hydrostatics #1 enter 5 1000", &said);
  CHECK(said == "Displacement 0.0005 kg");
  const auto k = run(e, "InfinitePlane #1 enter 0,0,4 XY");
  REQUIRE(k.size() == 1);
  CHECK(geom::length(e.get(k[0])->shape) == doctest::Approx(40));
}

TEST_CASE("Surfaces that change along their way") {
  Document d;
  run(d, "Plane 0,0 100,60");
  const auto o = run(d, "VariableOffsetSrf #1 0 10 20 10");
  const BBox b = geom::boundingBox(d.get(o[0])->shape, true);
  CHECK(std::max(std::abs(b.max.z), std::abs(b.min.z)) == doctest::Approx(20).epsilon(1e-6));
  CHECK(geom::distance(d.get(o[0])->shape, geom::point({0, 0, 0}).shape) < 1e-6);
  run(d, "Copy #1 enter 0,0,0 0,0,40");
  const ObjectId top = d.objectIds().back();
  const auto t = run(d, "TweenSurfaces #1 #" + std::to_string(top) + " 3");
  REQUIRE(t.size() == 3);
  CHECK(geom::centroid(d.get(t[1])->shape).z == doctest::Approx(20));

  for (std::string what : {"Fillet", "Chamfer", "Blend"}) {
    CAPTURE(what);
    Document e;
    run(e, "Plane 0,0 100,60"), run(e, "Plane 0,0 100,60"), run(e, "Rotate3D #2 enter 0,30,0 1,30,0 90");
    const auto m = run(e, "Variable" + what + "Srf #1@50,50,0 #2@50,30,25 5 15");
    REQUIRE(m.size() == 3);
    // At the start the plane keeps 25 of its 30, at the end 15.
    CHECK(geom::area(e.get(1)->shape) == doctest::Approx(2000).epsilon(1e-3));
    CHECK(geom::distance(e.get(m[2])->shape, e.get(1)->shape) < 1e-3);
    CHECK(geom::distance(e.get(m[2])->shape, e.get(2)->shape) < 1e-3);
  }
  Document s;
  run(s, "Box 0,0,0 100,100,0 100");
  const auto k = run(s, "SphereTangentToThreeSurfaces " + part(s, 1, 'f', {0, 50, 50}) + " " + part(s, 1, 'f', {50, 0, 50}) + " " + part(s, 1, 'f', {50, 50, 0}) + " enter 10 12,9,14");
  CHECK((geom::centroid(s.get(k[0])->shape) - Vec3{10, 10, 10}).length() < 1e-4);
}

TEST_CASE("Selecting, draw order and undo of one object") {
  Document d;
  std::string said;
  run(d, "Line 0,0 10,0"), run(d, "Line 0,5 10,5"), run(d, "Box 0,0,0 1,1,0 1");
  run(d, "SetUserText #1 enter Code A-12");
  run(d, "SelValue A-*", &said);
  CHECK(said == "1 object added to the selection");
  run(d, "GetUserText #1 enter Code", &said);
  CHECK(said == "1 value");
  run(d, "SetLinetype #2 enter Dashed");
  d.clearSelection(), run(d, "SelLinetype dashed");
  CHECK(d.selection() == std::set<ObjectId>{2});
  d.clearSelection(), run(d, "SelVolumePipe #1 6 Inside");
  CHECK(d.selection() == std::set<ObjectId>{2, 3});
  d.clearSelection();
  run(d, "BringToFront #1 enter");
  CHECK(d.get(1)->plot.drawOrder == 1);
  run(d, "SendToBack #2 enter"), run(d, "BringForward #1 enter");
  CHECK(d.get(2)->plot.drawOrder == -1);
  CHECK(d.get(1)->plot.drawOrder == 2);
  const auto file = (std::filesystem::temp_directory_path() / "order.3dm").string();
  { std::ofstream(file, std::ios::binary); io::export3dm(d, file, {}); }
  Document back;
  io::import3dm(back, file);
  std::multiset<int> orders;
  for (auto id : back.objectIds()) orders.insert(back.get(id)->plot.drawOrder);
  CHECK(orders == std::multiset<int>{-1, 0, 2});

  run(d, "Move #3 enter 0,0 100,0"), run(d, "Move #1 enter 0,0 0,50");
  run(d, "UndoSelected #3 enter");
  CHECK(geom::centroid(d.get(3)->shape).x == doctest::Approx(0.5));
  CHECK(geom::centroid(d.get(1)->shape).y == doctest::Approx(50));
  run(d, "UndoMultiple 3", &said);
  CHECK(said == "Undid 3 steps");
  CHECK(geom::centroid(d.get(1)->shape).y == doctest::Approx(0));
  run(d, "RedoMultiple 2");
  CHECK(geom::centroid(d.get(1)->shape).y == doctest::Approx(50));
  CHECK(geom::centroid(d.get(3)->shape).x == doctest::Approx(100.5));
}

TEST_CASE("Moving one piece of a curve, and drawings of sections") {
  Document d;
  run(d, "Polyline 0,0 10,0 10,10 20,10 enter");
  run(d, "MoveCrv #1.e2 0,0 5,0");
  CHECK(geom::length(d.get(1)->shape) == doctest::Approx(15 + 10 + 5));
  Document s;
  run(s, "Plane 0,0 100,60"), run(s, "Line 20,30 60,40");
  run(s, "ExtendCrvOnSrf #2 #1 Both");
  CHECK(geom::length(s.get(2)->shape) == doctest::Approx(100 * std::hypot(1, 0.25)).epsilon(1e-6));

  Document c;
  std::string said;
  run(c, "Box 0,0,0 100,60,0 40"), run(c, "Box 20,20,20 50,30,20 60");
  run(c, "ClippingPlane -50,-50,30 150,150,30");
  ObjectId plane = kNoObject;
  for (auto id : c.objectIds())
    if (clip::isClippingPlane(*c.get(id))) plane = id;
  REQUIRE(plane != kNoObject);
  const std::string p = "#" + std::to_string(plane);
  const auto slices = run(c, "ExtractClippingSlices " + p + " enter #1 enter");
  REQUIRE(slices.size() == 1);
  CHECK(geom::area(c.get(slices[0])->shape) == doctest::Approx(6000));
  run(c, "Delete last enter");
  const auto made = run(c, "ClippingDrawings " + p + " enter 500,0", &said);
  CHECK(said == "1 drawing made");
  REQUIRE(made.size() == 3);     // two outlines, and what is seen behind
  const BBox b = geom::boundingBox(c.get(made[0])->shape);
  CHECK(b.max.x - b.min.x == doctest::Approx(100).epsilon(1e-4));
  CHECK(std::abs(b.max.z) < 1e-6);
  CHECK(b.min.x > 300);
  run(c, "Move #1 enter 0,0 0,7");
  run(c, "UpdateClippingDrawings", &said);
  CHECK(said == "1 drawing drawn again");
}

TEST_CASE("Document text, base point, display modes and pictures") {
  Document d;
  std::string said;
  run(d, "SetDocumentUserText Client Asha"), run(d, "GetDocumentUserText Client", &said);
  CHECK(said == "1 value");
  run(d, "Box 0,0,0 10,10,0 10");
  run(d, "SetObjectDisplayMode #1 enter Wireframe");
  CHECK(d.get(1)->plot.display == "Wireframe");
  run(d, "Audit", &said);
  CHECK(said == "Checked 1 object: no faults");
  run(d, "ModelBasepoint 10,0,0");
  const auto dir = std::filesystem::temp_directory_path();
  const std::string part = (dir / "akriti-basepoint.akr").string();
  io::saveAkr(d, part);
  Document e;
  io::loadAkr(e, part);
  CHECK(e.get(1)->plot.display == "Wireframe");
  Document h;
  const auto put = run(h, "Insert \"" + part + "\" 100,0,0");
  REQUIRE(put.size() == 1);
  CHECK(geom::boundingBox(h.get(put[0])->shape).max.x == doctest::Approx(100));
  run(d, "ClearAllObjectDisplayModes");
  CHECK(d.get(1)->plot.display.empty());
  run(d, "ExtractWireframe #1 enter", &said);
  CHECK(said == "12 curves");

  // A picture of 2 by 1 pixels.
  const std::string pic = (dir / "akriti two.bmp").string();
  {
    const unsigned char bmp[] = {'B', 'M', 62, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0, 40, 0, 0, 0, 2, 0, 0, 0, 1, 0, 0, 0, 1, 0, 24, 0, 0, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 255, 0, 0, 0, 0};
    std::ofstream(pic, std::ios::binary).write(reinterpret_cast<const char*>(bmp), sizeof bmp);
  }
  Document q;
  const auto p = run(q, "Picture \"" + pic + "\" 0,0 200");
  REQUIRE(p.size() == 1);
  CHECK(geom::area(q.get(p[0])->shape) == doctest::Approx(200 * 100));
  CHECK_FALSE(q.get(p[0])->material.empty());
  run(q, "SelPicture", &said);
  CHECK(said == "1 picture selected");
}

TEST_CASE("FilletEdge takes a face for the edges round it, and a radius for each pick") {
  Document d;
  run(d, "Box 0,0,0 100,60,0 40");
  run(d, "FilletEdge FaceEdges=Yes " + part(d, 1, 'f', {50, 30, 40}) + " enter 5");
  CHECK(faces(d, 1) == 10);   // the four edges of the top, mitred at the corners
  d.undo();
  const std::string a = part(d, 1, 'e', {0, 0, 20}), b = part(d, 1, 'e', {100, 60, 20});
  run(d, "FilletEdge EachEdge=Yes " + a + " " + b + " enter 10 20");
  CHECK(vol(d, 1) == doctest::Approx(240000 - (1 - kPi / 4) * (100 + 400) * 40).epsilon(1e-6));
  d.undo();
  run(d, "ChamferEdge EachEdge=Yes " + a + " " + b + " enter 10 20");
  CHECK(vol(d, 1) == doctest::Approx(240000 - (50 + 200) * 40));
}

TEST_CASE("WireCut to a depth cuts a pocket, and PushPull shows what it will make") {
  Document d;
  run(d, "Box 0,0,0 100,60,0 40");
  run(d, "Circle 50,30,40 10");
  run(d, "WireCut #2 #1 CurveNormal Yes Depth=15");
  REQUIRE(d.objectCount() == 3);
  double total = 0, small = 1e300;
  for (auto id : d.objectIds())
    if (d.get(id)->kind() == GeomKind::Solid) total += vol(d, id), small = std::min(small, vol(d, id));
  CHECK(total == doctest::Approx(240000));
  CHECK(small == doctest::Approx(kPi * 100 * 15));
  // The preview of a push.
  Document e;
  run(e, "Box 0,0,0 100,60,0 40");
  CommandSession s(e);
  s.start("PushPull");
  s.feedText(part(e, 1, 'f', {50, 30, 40}));
  const auto shown = s.preview(Vec3{50, 30, 55});
  REQUIRE(shown);
  REQUIRE(shown->shapes.size() == 1);
  CHECK(geom::volume(shown->shapes[0]) > 240000);
}

TEST_CASE("SplitFace takes a cut drawn on a face, a side wall included") {
  Document d;
  run(d, "Box 0,0,0 100,60,0 40");
  const std::string wall = part(d, 1, 'f', {50, 0, 20});
  run(d, "SplitFace " + wall + " Draw=Yes 0,0,20 100,0,20 enter");
  CHECK(faces(d, 1) == 7);
  CHECK(vol(d, 1) == doctest::Approx(240000));
}

TEST_CASE("Inset splits a flat face of a solid with a smaller copy of its outline") {
  Document d;
  run(d, "Box 0,0,0 100,60,0 40");
  run(d, "Inset " + part(d, 1, 'f', {50, 30, 40}) + " enter 10");
  CHECK(faces(d, 1) == 7);
  CHECK(vol(d, 1) == doctest::Approx(240000));
  const std::string in = part(d, 1, 'f', {50, 30, 40});
  CHECK(geom::area(shapeOfRef(d, faceRef(1, std::stoi(in.substr(in.find(".f") + 2))))) == doctest::Approx(80 * 40).epsilon(1e-6));
}

TEST_CASE("FilletSrf takes a face of a solid, which comes away as its own surface") {
  Document d;
  run(d, "Box 0,0,0 100,60,0 40");
  run(d, "Plane 40,0,20 140,60,20");
  run(d, "FilletSrf 100,30,35 125,30,20 5");
  CHECK(d.objectCount() == 4);
}

TEST_CASE("VariableFilletSrf takes a size part way along") {
  Document plain, handled;
  for (auto [doc, handles] : {std::pair{&plain, ""}, std::pair{&handled, " Handles=0.5:8"}}) {
    run(*doc, "Plane 0,0,0 100,60,0");
    run(*doc, "Line 50,0,-20 50,60,-20");
    run(*doc, "ExtrudeCrv #2 enter 40");
    run(*doc, std::string("VariableFilletSrf #1@10,30,0 #3@50,30,15 2 2 TrimAndJoin=No") + handles);
    REQUIRE(doc->objectCount() >= 3);
  }
  auto blendArea = [](Document& doc) { return geom::area(doc.get(doc.objectIds().back())->shape); };
  CHECK(blendArea(handled) > blendArea(plain) * 1.5);
}

TEST_CASE("FlowAlongSrf takes the clicked corner of the base to the clicked corner of the target") {
  Document d;
  run(d, "Plane 0,0,0 100,60,0");
  run(d, "Plane 200,0,0 300,60,0");
  run(d, "Point 10,10,0");
  run(d, "FlowAlongSrf #3 enter #1@1,1,0 #2@299,59,0 Copy=Yes");
  REQUIRE(d.objectCount() == 4);
  const Vec3 p = geom::boundingBox(d.get(d.objectIds().back())->shape).center();
  CHECK(p.x == doctest::Approx(290).epsilon(1e-4));
  CHECK(p.y == doctest::Approx(50).epsilon(1e-4));
}

TEST_CASE("Sweep1 runs along a rail of two pieces and keeps to a surface") {
  Document d;
  run(d, "Line 0,0,0 100,0,0");
  run(d, "Line 100,0,0 200,40,0");
  run(d, "Line 0,0,0 0,0,20");
  run(d, "Sweep1 ChainEdges=Yes #1 #2 enter #3 enter");
  REQUIRE(d.objectCount() == 4);
  CHECK(geom::area(d.get(d.objectIds().back())->shape) > 100 * 20 + 90 * 20);

  Document s;
  run(s, "Cylinder 0,0,0 50 100");
  run(s, "Line 50,0,100 60,0,100");
  run(s, "Sweep1 " + part(s, 1, 'e', {-50, 0, 100}) + " #2 enter AlignWithSurface=Yes");
  CHECK(s.objectCount() == 3);
}

TEST_CASE("Insert LayerStyle=Reference keeps a file's layers locked under one of its own") {
  Document from;
  run(from, "Box 0,0,0 10,10,0 10");
  const std::string path = "/tmp/ak_reference_part.akr";
  io::exportFile(from, path);
  Document d;
  run(d, "Insert LinkFile=Yes LayerStyle=Reference " + path + " 0,0,0");
  const Layer* top = d.layerAt("ak_reference_part");
  REQUIRE(top);
  CHECK(top->locked);
  run(d, "UpdateLinkedBlocks");
  CHECK(d.layerAt("ak_reference_part")->locked);
  std::remove(path.c_str());
}

TEST_CASE("QuadRemesh goes by an edge length too") {
  Document d;
  run(d, "Box 0,0,0 100,100,0 100");
  run(d, "QuadRemesh #1 enter EdgeLength=10");
  REQUIRE(d.objectCount() == 2);
  const auto m = mesh::of(d.get(d.objectIds().back())->shape);
  CHECK(m->f.size() > 300);
  CHECK(m->f.size() < 1200);
}

TEST_CASE("Curve commands show their result before the last answer") {
  Document d;
  auto a = run(d, "Line 0,0 10,0")[0];
  d.clearSelection();
  CommandSession s(d);
  auto shown = [&](const std::string& cmd, const std::vector<std::string>& answers, std::optional<Vec3> cursor) {
    d.clearSelection();
    s.start(cmd);
    for (auto& x : answers) s.feedText(x);
    const std::size_t before = d.objectCount();
    auto p = s.preview(cursor);
    CHECK(d.objectCount() == before);
    s.cancel();
    return p && !p->shapes.empty();
  };
  const std::string one = "#" + std::to_string(a);
  CHECK(shown("Divide", {one, "enter"}, std::nullopt));
  CHECK(shown("Parabola", {"0,0,0", "0,5,0"}, Vec3{10, 20, 0}));
  CHECK(shown("Spiral", {"0,0,0", "0,0,50", "10"}, Vec3{20, 0, 0}));
  CHECK(shown("Hyperbola", {"0,0,0", "20,0,0"}, Vec3{10, 20, 0}));
  CHECK(shown("Conic", {"0,0,0", "20,0,0", "10,10,0"}, Vec3{10, 5, 0}));
  CHECK(shown("Catenary", {"0,0,0", "100,0,0"}, Vec3{50, -20, 0}));
}

TEST_CASE("Divide measures from the other end, and CloseCrv leaves wide gaps") {
  Document d;
  run(d, "Line 0,0 10,0");
  run(d, "Divide #1 enter Length Reverse=Yes 3 MarkEnds=No");
  bool at7 = false;
  for (auto id : d.objectIds())
    if (d.get(id)->kind() == GeomKind::Point) at7 = at7 || std::abs(geom::boundingBox(d.get(id)->shape).center().x - 7) < 1e-6;
  CHECK(at7);
  run(d, "Polyline 0,20 10,20 10,30 0,28 enter");
  const ObjectId open = d.objectIds().back();
  d.clearSelection();
  CHECK_THROWS(run(d, "CloseCrv #" + std::to_string(open) + " enter Tolerance=1 Line"));
  run(d, "CloseCrv #" + std::to_string(open) + " enter Tolerance=20 Line");
}

TEST_CASE("Small options: union keeping the originals, boxes one each, copies of pieces and faces, sublayers") {
  Document d;
  run(d, "Box 0,0,0 10,10,0 10");
  run(d, "Box 5,0,0 15,10,0 10");
  run(d, "BooleanUnion #1 #2 enter DeleteInput=No");
  CHECK(d.objectCount() == 3);
  run(d, "BoundingBox #1 #2 enter Cumulative=No");
  CHECK(d.objectCount() == 5);
  run(d, "ExtractSrf " + part(d, 1, 'f', {5, 5, 10}) + " enter Copy=Yes");
  CHECK(d.objectCount() == 6);
  CHECK(faces(d, 1) == 6);

  Document l;
  run(l, "Layer New A");
  l.addLayer("A::B", Color{0, 0, 0});
  run(l, "DupLayer A C No");
  CHECK(l.layerAt("C::B"));

  Document t;
  run(t, "Box 0,0,0 10,10,0 10");
  run(t, "Taper #1 enter 5,5,0 5,5,10 5 2 Rigid=Yes No");
  CHECK(geom::volume(t.get(1)->shape) == doctest::Approx(1000));
  run(t, "Stretch #1 enter Rigid=Yes 0,0,0 10,0,0 2");
  CHECK(geom::volume(t.get(1)->shape) == doctest::Approx(1000));
  Document ball;
  run(ball, "Sphere 0,0,0 5");
  ball.clearSelection();
  run(ball, "SelClosedPolysrf");
  CHECK(ball.selection().empty());
  run(ball, "SelSrf");
  CHECK(ball.selection().size() == 1);
}

TEST_CASE("Polygon, Ellipse and Rectangle can stand up or face along a curve") {
  Document d;
  run(d, "Polygon Vertical=Yes 0,0,0 10 6");
  CHECK(geom::boundingBox(d.get(1)->shape).size().z > 10);
  run(d, "Line 100,0,0 200,0,0");
  run(d, "Ellipse AroundCurve=Yes 150,0,0 10 5");
  const Vec3 size = geom::boundingBox(d.get(d.objectIds().back())->shape).size();
  CHECK(size.x < 1e-3);
  CHECK(size.z > 5);
}

TEST_CASE("Offset and Trim take an edge of a surface as a curve") {
  Document d;
  run(d, "Plane 0,0,0 100,60,0");
  run(d, "Offset " + part(d, 1, 'e', {50, 0, 0}) + " 50,-10,0 Distance=5");
  REQUIRE(d.objectCount() == 2);
  CHECK(geom::boundingBox(d.get(d.objectIds().back())->shape).center().y == doctest::Approx(-5));
  run(d, "Line 50,-30,0 50,-20,0");
  run(d, "Line -10,30,0 120,30,0");
  const ObjectId cut = d.objectIds().back();
  run(d, "Trim " + part(d, 1, 'e', {0, 30, 0}) + " enter #" + std::to_string(cut) + "@-5,30,0 enter");
  CHECK(geom::boundingBox(d.get(cut)->shape).min.x == doctest::Approx(0).epsilon(1e-6));
}

TEST_CASE("DeleteInput and OutputLayer on commands that make new objects") {
  Document d;
  run(d, "Layer Below");
  run(d, "Point 0,0");
  run(d, "Point 10,5");
  run(d, "Point 20,0");
  run(d, "Layer Above");
  d.clearSelection();
  run(d, "CurveThroughPt DeleteInput=Yes OutputLayer=Input #1 #2 #3 enter");
  REQUIRE(d.objectCount() == 1);
  CHECK(d.layer(d.get(d.objectIds()[0])->layer)->name == "Below");
}

TEST_CASE("Ribbon on both sides, Length in another unit, grouped contours and flats side by side") {
  Document d;
  run(d, "Line 0,0 100,0");
  run(d, "Ribbon #1 enter 10 BothSides=Yes");
  CHECK(d.objectCount() == 3);
  std::string said;
  d.clearSelection();
  CommandSession::runLine(d, "Length #1 enter Units=cm", Plane::worldXY(), [&](const std::string& m) { said += m; });
  d.clearSelection();
  CHECK(said.find("10 cm") != std::string::npos);
  Document b;
  run(b, "Box 0,0,0 10,10,0 10");
  run(b, "Contour #1 enter 0,0,0 0,0,1 4 GroupOutput=Yes");
  REQUIRE(b.objectCount() > 2);
  CHECK(!b.get(b.objectIds().back())->groups.empty());
  Document f;
  run(f, "Plane 0,0,0 10,10,0");
  run(f, "Smash #1");
  f.clearSelection();
  run(f, "Smash #1");
  const auto ids = f.objectIds();
  CHECK(geom::boundingBox(f.get(ids[ids.size() - 1])->shape).min.x > geom::boundingBox(f.get(ids[ids.size() - 2])->shape).max.x);
}

TEST_CASE("Angle of two lines picked, InverseIntersection, and a combined centroid") {
  Document d;
  run(d, "Line 0,0 10,0");
  run(d, "Line 0,0 10,10");
  std::string said;
  auto say = [&](const std::string& m) { said += m; };
  d.clearSelection();
  CommandSession::runLine(d, "Angle TwoObjects=Yes #1 #2", Plane::worldXY(), say);
  CHECK(said.find("45") != std::string::npos);
  Document b;
  run(b, "Box 0,0,0 10,10,0 10");
  run(b, "Box 5,0,0 15,10,0 10");
  b.clearSelection();
  run(b, "Boolean2Objects #1 #2 InverseIntersection");
  double v = 0;
  for (auto id : b.objectIds()) v += geom::volume(b.get(id)->shape);
  CHECK(v == doctest::Approx(1000));
  said.clear();
  b.clearSelection();
  CommandSession::runLine(b, "SelAll", Plane::worldXY(), say);
  CommandSession::runLine(b, "VolumeCentroid", Plane::worldXY(), say);
  CHECK(said.find("All together: centroid = 7.5") != std::string::npos);
}

TEST_CASE("Union keeping seams, box edges, a shell beside the original") {
  Document d;
  run(d, "Box 0,0,0 10,10,0 10");
  run(d, "Box 10,0,0 20,10,0 10");
  d.clearSelection();
  run(d, "BooleanUnion #1 #2 enter MergeCoplanarFaces=No");
  CHECK(faces(d, 1) == 10);
  Document b;
  run(b, "Box 0,0,0 10,10,0 10");
  b.clearSelection();
  run(b, "BoundingBox #1 enter Output=Curves");
  CHECK(b.objectCount() == 13);
  Document s;
  run(s, "Box 0,0,0 10,10,0 10");
  s.clearSelection();
  run(s, "Shell #1 enter DeleteInput=No 1");
  CHECK(s.objectCount() == 2);
}

TEST_CASE("RoundHole Direction=CPlane drills straight down into a slanted face") {
  Document d;
  run(d, "Polyline 0,0,0 40,0,0 40,0,40 0,0,20 0,0,0 enter");
  run(d, "ExtrudeCrv #1 enter 40");
  d.clearSelection();
  const ObjectId wedge = d.objectIds().back();
  const double before = std::abs(geom::volume(d.get(wedge)->shape));
  REQUIRE(before > 1000);
  run(d, "RoundHole #" + std::to_string(wedge) + " 20,-20,30 4 0 enter Direction=CPlane");
  const BBox box = geom::boundingBox(d.get(wedge)->shape);
  CHECK(box.valid());
  CHECK(std::abs(geom::volume(d.get(wedge)->shape)) < before);
}

TEST_CASE("A layer can be picked by an object on it, and untrimming can keep the cut curves") {
  Document d;
  auto run = [&](const std::string& l) { return CommandSession::runLine(d, l); };
  const ObjectId a = run("Line 0,0 10,0").at(0);
  run("ChangeLayer #" + std::to_string(a) + " enter Walls");
  d.clearSelection();
  const ObjectId b = run("Line 0,5 10,5").at(0);
  d.clearSelection();
  run("ChangeLayer #" + std::to_string(b) + " enter FromObject=Yes #" + std::to_string(a));
  CHECK(d.get(b)->layer == d.get(a)->layer);
  CHECK(d.layer(d.get(a)->layer)->name == "Walls");
  d.clearSelection();
  run("OneLayerOff FromObject=Yes #" + std::to_string(a));
  CHECK_FALSE(d.isVisible(*d.get(b)));
  run("OneLayerOn Walls");
  CHECK(d.isVisible(*d.get(b)));
  d.clearSelection();
  const ObjectId box = run("Box 20,0 30,10 5").at(0);
  d.clearSelection();
  run("RoundHole #" + std::to_string(box) + " 25,5,5 enter Diameter 4 2");
  const std::size_t before = d.objectIds().size();
  d.clearSelection();
  const ObjectId sheet = run("Plane 50,0 60,10").at(0);
  d.clearSelection();
  CHECK(sheet != kNoObject);
  CHECK(d.objectIds().size() == before + 1);
  run("UntrimAll #" + std::to_string(sheet) + " enter KeepTrimObjects=Yes");
  CHECK(d.objectIds().size() == before + 2);
}

TEST_CASE("Surfaces extrude along a direction or as walls alone") {
  Document d;
  auto run = [&](const std::string& l) {
    d.clearSelection();
    return CommandSession::runLine(d, l);
  };
  const std::string sheet = "#" + std::to_string(run("Plane 0,0 10,10").at(0));
  const auto walls = run("ExtrudeSrf " + sheet + " enter Solid=No 5");
  CHECK(geom::area(d.get(walls.at(0))->shape) == doctest::Approx(200));
  const auto slanted = run("ExtrudeSrf " + sheet + " enter Direction 0,0,0 5,0,5 10");
  const BBox b = geom::boundingBox(d.get(slanted.at(0))->shape);
  CHECK(b.max.x == doctest::Approx(10 + 10 / std::sqrt(2.0)));
  CHECK(b.max.z == doctest::Approx(10 / std::sqrt(2.0)));
}

TEST_CASE("QuadRemesh runs along the form, or evenly, all four-sided either way") {
  Document d;
  run(d, "Torus 0,0,0 50 10");
  for (const char* method : {"AlongForm", "Even"}) {
    d.clearSelection();
    const ObjectId made = CommandSession::runLine(d, std::string("QuadRemesh #1 enter Faces=600 Method=") + method).at(0);
    const auto m = mesh::of(d.get(made)->shape);
    REQUIRE(m);
    CHECK(mesh::closed(*m));
    CHECK(std::all_of(m->f.begin(), m->f.end(), [](auto& f) { return f.quad(); }));
    CHECK(mesh::volume(*m) == doctest::Approx(2 * 3.14159265 * 3.14159265 * 50 * 100).epsilon(0.1));
  }
}
