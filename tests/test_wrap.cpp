// ShrinkWrap, thickness, single mesh faces, named positions and snapshots.
#include "doctest.h"

#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>
#include <akriti/positions.hpp>

#include <TopExp_Explorer.hxx>

#include <algorithm>
#include <cmath>

using namespace ak;

namespace {
struct Bench {
  Document doc;
  std::string said;
  CommandSession s{doc, [this](const std::string& m) { said += m + "\n"; }};
  ObjectId run(const std::string& line) {
    said.clear();
    auto st = s.start(line);
    if (st == CommandSession::Status::Collecting) st = s.finishWithDefaults();
    INFO(line << "\n" << said);
    CHECK(st == CommandSession::Status::Done);
    return doc.lastCreated().empty() ? kNoObject : doc.lastCreated().back();
  }
  BBox box(ObjectId id) { return geom::boundingBox(doc.get(id)->shape); }
};
std::string id(ObjectId i) { return "#" + std::to_string(i); }
}  // namespace

TEST_CASE("ShrinkWrap makes one closed skin of overlapping and open things") {
  Bench b;
  const auto a = b.run("Box 0,0,0 40,40 20"), c = b.run("Sphere 40,20,20 15");
  const auto w = b.run("ShrinkWrap " + id(a) + " " + id(c) + " enter 2 0 2 Yes");
  const auto m = mesh::of(b.doc.get(w)->shape);
  REQUIRE(m);
  CHECK(mesh::closed(*m));
  CHECK(mesh::manifold(*m));
  CHECK(mesh::oriented(*m));
  const auto u = b.run("BooleanUnion " + id(a) + " " + id(c) + " enter");
  CHECK(mesh::volume(*m) == doctest::Approx(geom::volume(b.doc.get(u)->shape)).epsilon(0.03));
  // A box without a lid: the hole is wider than an edge, so the skin goes inside too, still closed.
  const auto open = b.run("MeshBox 200,0,0 240,40 20 XFaces=4 YFaces=4 ZFaces=2");
  const auto off = b.run("ShrinkWrap " + id(open) + " enter 2.5 3 0 Yes");
  const auto k = mesh::of(b.doc.get(off)->shape);
  CHECK(mesh::closed(*k));
  CHECK(b.box(off).max.z == doctest::Approx(23).epsilon(0.01));
  CHECK(b.box(off).min.x == doctest::Approx(197).epsilon(0.01));
}

TEST_CASE("Thickness is found and shown, and goes away again") {
  Bench b;
  const auto a = b.run("Box 0,0,0 60,40 4");
  b.run("ThicknessAnalysis " + id(a) + " enter 2 20 5");
  CHECK(b.said.find("Thinnest: 4 mm") != std::string::npos);
  CHECK(b.doc.get(a)->hidden == 1);
  CHECK(b.doc.objectCount() > 2);
  b.run("ThicknessAnalysisOff");
  CHECK(b.doc.objectCount() == 1);
  CHECK(b.doc.get(a)->hidden == 0);
}

TEST_CASE("PatchSingleFace closes a hole face by face") {
  Bench b;
  const auto m = b.run("MeshBox 0,0,0 10,10 10 XFaces=1 YFaces=1 ZFaces=1");
  b.run("DeleteMeshFaces " + id(m) + ".f1 enter");
  const auto was = mesh::of(b.doc.get(m)->shape);
  CHECK(!mesh::closed(*was));
  const mesh::Topology t(*was);
  const auto loop = mesh::nakedLoops(*was, t);
  REQUIRE(loop.size() == 1);
  std::string line = "PatchSingleFace";
  for (std::size_t i = 0; i < 4; ++i) line += " " + id(m) + ".v" + std::to_string(loop[0][i] + 1);
  b.run(line + " enter");
  const auto now = mesh::of(b.doc.get(m)->shape);
  CHECK(mesh::closed(*now));
  CHECK(mesh::oriented(*now));
}

TEST_CASE("Named positions put moved and turned objects back") {
  Bench b;
  const auto a = b.run("Box 0,0,0 10,20 30"), s = b.run("Sphere 50,0,0 10"), l = b.run("Line 0,50,0 10,60,5");
  b.run("NamedPosition Save Home " + id(a) + " " + id(s) + " " + id(l) + " enter");
  b.run("Move " + id(a) + " " + id(s) + " " + id(l) + " enter Vertical=No 0,0,0 100,50,20");
  b.run("Rotate " + id(a) + " " + id(l) + " enter 0,0,0 37");
  b.run("NamedPosition Restore Home");
  CHECK((b.box(a).max - Vec3{10, 20, 30}).length() < 1e-4);
  CHECK((b.box(s).center() - Vec3{50, 0, 0}).length() < 1e-4);
  CHECK((b.box(l).max - Vec3{10, 60, 5}).length() < 1e-4);
  b.run("Scale " + id(a) + " enter 0,0,0 2");
  b.run("NamedPosition Restore Home");
  CHECK(b.said.find("left alone") != std::string::npos);
  b.run("NamedPosition List");
  CHECK(b.said.find("Home") != std::string::npos);
}

TEST_CASE("Snapshots bring back places, visibility, layers and colours") {
  Bench b;
  const auto a = b.run("Box 0,0,0 10,20 30"), s = b.run("Sphere 50,0,0 10");
  b.run("Snapshots Save First");
  b.run("Move " + id(a) + " enter Vertical=No 0,0,0 100,0,0");
  b.run("Hide " + id(s) + " enter");
  b.run("Snapshots Save Second");
  b.run("Snapshots Restore First");
  CHECK(b.box(a).max.x == doctest::Approx(10).epsilon(1e-4));
  CHECK(b.doc.get(s)->hidden == 0);
  b.run("Snapshots Restore Second");
  CHECK(b.box(a).max.x == doctest::Approx(110).epsilon(1e-4));
  CHECK(b.doc.get(s)->hidden == 1);
  b.run("Snapshots Delete First");
  b.run("Snapshots List");
  CHECK(b.said.find("First") == std::string::npos);
}

TEST_CASE("Guides, Select, the earth anchor and AlignVertices") {
  Bench b;
  b.run("AddGuide 0,0,0 10,0,0");
  b.run("AddGuide 0,50,0 0,60,0");
  auto lines = [&] {
    const auto it = b.doc.state().notes.find("guides");
    return it == b.doc.state().notes.end() ? 0 : int(std::count(it->second.begin(), it->second.end(), '\n'));
  };
  CHECK(lines() == 2);
  b.run("RemoveGuide 40,1,0");
  CHECK(lines() == 1);
  CHECK(b.doc.state().notes.at("guides").rfind("0 50 0", 0) == 0);
  b.run("RemoveGuide Which=All");
  CHECK(lines() == 0);
  const auto a = b.run("Box 0,0,0 10,20 30");
  b.run("Sphere 50,0,0 10");
  b.run("Select " + id(a) + " enter");
  CHECK(b.doc.selection().size() == 1);
  CHECK(b.doc.selection().count(a) == 1);
  b.run("EarthAnchorPoint 0,0,0 15.5 73.8 10 0");
  CHECK(b.said.find("15.5") != std::string::npos);
  b.doc.clearSelection();
  const auto m = b.run("MeshBox 0,0,0 10,10 10"), n = b.run("MeshBox 10.05,0,0 20,10 10");
  b.run("AlignVertices " + id(m) + " " + id(n) + " enter 0.1");
  CHECK(b.box(m).max.x == doctest::Approx(10.025));
  CHECK(b.box(n).min.x == doctest::Approx(10.025));
}

TEST_CASE("FoldFace turns a face and its neighbours follow") {
  Bench b;
  const auto a = b.run("Box 0,0,0 40,40 20");
  // The top turned about its left side: a wedge, 40 deep.
  int top = 0, k = 0;
  for (TopExp_Explorer x(b.doc.get(a)->shape, TopAbs_FACE); x.More(); x.Next()) {
    ++k;
    if (geom::centroid(x.Current()).z > 19.9) top = k;
  }
  b.run("FoldFace " + id(a) + ".f" + std::to_string(top) + " enter 0,0,20 0,40,20 -10");
  const auto o = b.doc.get(a);
  CHECK(o->kind() == GeomKind::Solid);
  const double w = 40 * std::cos(10 * M_PI / 180), h = 40 * std::sin(10 * M_PI / 180);
  CHECK(b.box(a).max.z == doctest::Approx(20 + h).epsilon(1e-4));
  (void)w;
}

TEST_CASE("ShrinkWrap takes points, sizes its own edges and can go inwards") {
  Bench b;
  const auto box = b.run("Box 0,0 40,40 40");
  const auto own = b.run("ShrinkWrap " + id(box) + " enter 0 0 0 Yes");
  const auto in = b.run("ShrinkWrap " + id(box) + " enter 2 -3 0 Yes");
  REQUIRE(own != kNoObject);
  REQUIRE(in != kNoObject);
  CHECK(geom::volume(b.doc.get(own)->shape) == doctest::Approx(64000).epsilon(0.05));
  CHECK(geom::volume(b.doc.get(in)->shape) == doctest::Approx(34.0 * 34 * 34).epsilon(0.08));
  const auto p = b.run("Point 100,100,100");
  const auto ball = b.run("ShrinkWrap " + id(p) + " enter 1 5 2 Yes");
  REQUIRE(ball != kNoObject);
  CHECK(geom::volume(b.doc.get(ball)->shape) == doctest::Approx(4.0 / 3 * 3.14159 * 125).epsilon(0.1));
}
