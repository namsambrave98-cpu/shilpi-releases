// The last commands of Rhino's list: facts about STEP and IGES files, linked files, falloff moves, meshes over surfaces.
#include "doctest.h"

#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/materials.hpp>
#include <akriti/mesh.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace ak;
namespace fs = std::filesystem;

namespace {
struct Bench {
  Document doc;
  std::string said;
  fs::path dir = fs::temp_directory_path() / "akriti_more";
  Bench() { fs::remove_all(dir), fs::create_directories(dir); }
  std::vector<ObjectId> run(const std::string& line) {
    CommandSession s(doc, [&](const std::string& m) { said += m + "\n"; });
    said.clear();
    s.start(line);
    if (s.status() == CommandSession::Status::Collecting) s.finishWithDefaults();
    INFO(line << " -> " << said);
    CHECK(s.status() == CommandSession::Status::Done);
    return s.lastCreated();
  }
  std::string file(const char* n) const { return (dir / n).string(); }
  BBox box(ObjectId id) const { return geom::boundingBox(doc.get(id)->shape); }
};
bool has(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }
}  // namespace

TEST_CASE("Facts about STEP and IGES files") {
  Bench b;
  b.run("Box 0,0,0 100,50,0 20");
  b.run("Line 0,0,40 100,0,40");
  io::exportFile(b.doc, b.file("a.step"));
  io::exportFile(b.doc, b.file("a.igs"));
  b.run("StepUnitsAndTolerance " + b.file("a.step"));
  CHECK(has(b.said, "millimetres"));
  b.run("STEPTree " + b.file("a.step"));
  CHECK(has(b.said, "part"));
  b.run("IGESStudy " + b.file("a.igs"));
  CHECK(has(b.said, "surfaces"));
  b.run("SetIgesLayerLevelMap Yes");
  const auto n = b.doc.objectCount();
  io::importFile(b.doc, b.file("a.igs"));
  CHECK(b.doc.objectCount() > n);
  CHECK(std::any_of(b.doc.state().layers.begin(), b.doc.state().layers.end(), [](auto& l) { return has(l.name, "level 0"); }));
}

TEST_CASE("Files shown behind the open one, and linked blocks") {
  Bench b;
  {
    Document d;
    CommandSession s(d, [](const std::string&) {});
    s.start("Box 500,0,0 600,50,0 20");
    d.setNote("view:Corner", "x");
    io::saveAkr(d, b.file("other.akr"));
  }
  b.run("Box 0,0,0 10,10,0 10");
  b.run("Worksession Attach " + b.file("other.akr"));
  REQUIRE(b.doc.objectCount() == 2);
  const auto id = b.doc.objectIds()[1];
  CHECK(b.box(id).max.x == doctest::Approx(600));
  CHECK(!b.doc.isSelectable(*b.doc.get(id)));
  b.run("Worksession List");
  CHECK(has(b.said, "1 file attached"));
  {
    Document d;
    CommandSession s(d, [](const std::string&) {});
    s.start("Box 500,0,0 700,50,0 20");
    io::saveAkr(d, b.file("other.akr"));
  }
  b.run("Worksession Refresh");
  CHECK(b.box(id).max.x == doctest::Approx(700));
  // Only a part of it: a second box far off is left out until All.
  {
    Document d;
    CommandSession s(d, [](const std::string&) {});
    s.start("Box 500,0,0 700,50,0 20");
    CommandSession t(d, [](const std::string&) {});
    t.start("Box 5000,0,0 5100,50,0 20");
    io::saveAkr(d, b.file("other.akr"));
  }
  b.run("Worksession Refresh");
  CHECK(b.box(id).max.x == doctest::Approx(5100));
  b.run("LimitReferenceModel Box 400,-100,0 800,200,0 0");
  CHECK(b.box(id).max.x == doctest::Approx(700));
  b.run("Worksession Refresh");
  CHECK(b.box(id).max.x == doctest::Approx(700));
  b.run("LimitReferenceModel All");
  CHECK(b.box(id).max.x == doctest::Approx(5100));
  {
    Document d;
    CommandSession s(d, [](const std::string&) {});
    s.start("Box 500,0,0 700,50,0 20");
    io::saveAkr(d, b.file("other.akr"));
  }
  b.run("Worksession Refresh");
  b.run("ExportLinkedBlocks " + b.file("out"));
  CHECK(fs::exists(b.dir / "out" / "other.akr"));
  const std::string name = b.doc.state().blocks[0]->name;
  b.run("CopyLinkedBlockDefinition \"" + name + "\" Mine");
  CHECK(b.doc.state().blocks.size() == 2);
  b.run("Worksession Detach other.akr");
  CHECK(b.doc.objectCount() == 1);
  b.run("RescueBlockOrphans");
  CHECK(b.doc.objectCount() == 2);
}

TEST_CASE("Moving, turning and scaling with a falloff; extrusions; merging faces") {
  Bench b;
  const auto near = b.run("Box -5,-5,0 5,5,0 10")[0], mid = b.run("Box 45,-5,0 55,5,0 10")[0], far = b.run("Box 195,-5,0 205,5,0 10")[0];
  b.run("SoftTransform all enter Move 0,0,5 100 0,0,45");
  CHECK(b.box(near).min.z == doctest::Approx(40).epsilon(0.02));
  CHECK(b.box(mid).min.z == doctest::Approx(20).epsilon(0.1));
  CHECK(b.box(far).min.z == doctest::Approx(0));
  b.run("Sphere 0,300,0 20");
  b.run("SelNone");
  b.run("SelExtrusion");
  CHECK(b.doc.selection().size() == 3);
  // Two pieces of a tube, joined: two round faces become one.
  Bench q;
  const auto ring = q.run("Circle 0,0,0 20")[0];
  const auto low = q.run("ExtrudeCrv #" + std::to_string(ring) + " enter 50 No")[0];
  const auto high = q.run("Copy #" + std::to_string(low) + " enter 0,0,0 0,0,50 enter")[0];
  const auto tube = q.run("Join #" + std::to_string(low) + " #" + std::to_string(high))[0];
  const double area = geom::area(q.doc.get(tube)->shape);
  q.run("MergeFaces #" + std::to_string(tube) + ".f1 #" + std::to_string(tube) + ".f2 enter");
  CHECK(q.doc.get(tube)->kind() == GeomKind::Surface);
  CHECK(geom::area(q.doc.get(tube)->shape) == doctest::Approx(area));
}

TEST_CASE("Meshes laid over a surface, and its texture coordinates on them") {
  Bench b;
  const auto m = b.run("MeshPlane 0,0,0 10,10,0")[0];
  const auto s = b.run("Plane 100,0,0 300,100,0")[0];
  const auto n = b.run("ApplyMeshUVN #" + std::to_string(m) + " enter #" + std::to_string(s) + " 1 No")[0];
  CHECK(b.box(n).min.x == doctest::Approx(100));
  CHECK(b.box(n).max.x == doctest::Approx(300));
  CHECK(b.box(n).max.y == doctest::Approx(100));
  b.run("SetMeshSurfaceParameters #" + std::to_string(n) + " enter #" + std::to_string(s));
  const auto q = mesh::of(b.doc.get(n)->shape);
  REQUIRE(q->uv.size() == q->v.size());
  for (std::size_t i = 0; i < q->v.size(); ++i) CHECK(q->uv[i][0] == doctest::Approx((q->v[i].x - 100) / 200));
  // An isocurve slid along its surface.
  const auto k = b.run("ExtractIsocurve #" + std::to_string(s) + " 150,50,0 V")[0];
  b.run("MoveExtractedIsocurve #" + std::to_string(s) + " #" + std::to_string(k) + " 250,50,0");
  CHECK(b.box(k).max.x == doctest::Approx(250));
  // Cut across at a slant: both parts get the cut as an edge of their own.
  const auto l = b.run("Line 180,-10,0 220,110,0")[0];
  const auto parts = b.run("SplitRefitSurface #" + std::to_string(s) + " #" + std::to_string(l) + " enter");
  REQUIRE(parts.size() == 2);
  CHECK(geom::area(b.doc.get(parts[0])->shape) + geom::area(b.doc.get(parts[1])->shape) == doctest::Approx(20000).epsilon(1e-4));
}

TEST_CASE("Patterns become pictures, and empty pictures") {
  Bench b;
  const auto x = b.run("Box 0,0,0 100,100,0 10")[0];
  b.run("RenderAssignMaterialToObjects #" + std::to_string(x) + " enter \"Teak wood\"");
  b.run("Bake #" + std::to_string(x) + " enter 512");
  const auto m = materialOf(b.doc, *b.doc.get(x));
  CHECK(m->slot(TexSlot::Color).pattern == TexturePattern::Image);
  const auto pic = pictureBytes(b.doc, m->slot(TexSlot::Color).image);
  REQUIRE(pic);
  CHECK(pic->substr(1, 3) == "PNG");
  b.run("AssignBlankTexture #" + std::to_string(x) + " enter 64 Paint");
  CHECK(materialOf(b.doc, *b.doc.get(x))->slot(TexSlot::Color).image == "Paint.png");
}
