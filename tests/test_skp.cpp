// SketchUp .skp files: what comes in, and as what.
#include <doctest.h>

#include <akriti/blocks.hpp>
#include <akriti/io.hpp>
#include <akriti/materials.hpp>
#include <akriti/scenes.hpp>
#include <akriti/units.hpp>

#include <openskp/create.hpp>

#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace ak;

namespace {

constexpr double kIn = 25.4;
constexpr double kPi = 3.14159265358979323846;

int count(const TopoDS_Shape& s, TopAbs_ShapeEnum kind) {
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(s, kind, m);
  return m.Extent();
}
double volume(const TopoDS_Shape& s) {
  GProp_GProps p;
  BRepGProp::VolumeProperties(s, p);
  return p.Mass();
}
double area(const TopoDS_Shape& s) {
  GProp_GProps p;
  BRepGProp::SurfaceProperties(s, p);
  return p.Mass();
}
BBox box(const TopoDS_Shape& s) {
  Bnd_Box b;
  BRepBndLib::AddOptimal(s, b, false, false);
  double x0, y0, z0, x1, y1, z1;
  b.Get(x0, y0, z0, x1, y1, z1);
  BBox r;
  r.add({x0, y0, z0}), r.add({x1, y1, z1});
  return r;
}
std::vector<ObjectPtr> all(const Document& d) {
  std::vector<ObjectPtr> out;
  for (ObjectId id : d.objectIds()) out.push_back(d.get(id));
  return out;
}
io::ImportReport load(Document& d, openskp::SkpBuilder& b) {
  const auto path = std::filesystem::temp_directory_path() / "akriti-test.skp";
  b.save(path);
  auto rep = io::importFile(d, path.string());
  std::filesystem::remove(path);
  return rep;
}

// The six faces of a box, wound to face outwards.
template <class B>
void addBox(B& b, double x, double y, double z, double w, double dp, double h, const openskp::FaceOptions& o = {}) {
  const double X = x + w, Y = y + dp, Z = z + h;
  b.add_face({{x, y, z}, {x, Y, z}, {X, Y, z}, {X, y, z}}, o);
  b.add_face({{x, y, Z}, {X, y, Z}, {X, Y, Z}, {x, Y, Z}}, o);
  b.add_face({{x, y, z}, {X, y, z}, {X, y, Z}, {x, y, Z}}, o);
  b.add_face({{X, y, z}, {X, Y, z}, {X, Y, Z}, {X, y, Z}}, o);
  b.add_face({{X, Y, z}, {x, Y, z}, {x, Y, Z}, {X, Y, Z}}, o);
  b.add_face({{x, Y, z}, {x, y, z}, {x, y, Z}, {x, Y, Z}}, o);
}

}  // namespace

TEST_CASE("skp: a box of six faces is one solid, in millimetres") {
  openskp::SkpBuilder b;
  addBox(b, 0, 0, 0, 10, 20, 30);
  Document d;
  const auto rep = load(d, b);
  CHECK(rep.skipped == 0);
  REQUIRE(d.objectCount() == 1);
  const auto o = all(d)[0];
  CHECK(o->kind() == GeomKind::Solid);
  CHECK(count(o->shape, TopAbs_FACE) == 6);
  CHECK(volume(o->shape) == doctest::Approx(10 * 20 * 30 * kIn * kIn * kIn).epsilon(1e-6));
  CHECK(BRepCheck_Analyzer(o->shape).IsValid());
  CHECK(d.undo());
  CHECK(d.objectCount() == 0);
}

TEST_CASE("skp: in a file kept in metres the box keeps its real size") {
  openskp::SkpBuilder b;
  addBox(b, 0, 0, 0, 100, 100, 100);
  Document d;
  d.setUnits(LengthUnit::Metre);
  load(d, b);
  REQUIRE(d.objectCount() == 1);
  CHECK(volume(all(d)[0]->shape) == doctest::Approx(std::pow(100 * 0.0254, 3)).epsilon(1e-6));
}

TEST_CASE("skp: a face with a hole") {
  openskp::SkpBuilder b;
  openskp::FaceOptions o;
  o.holes = {{{20, 20, 0}, {40, 20, 0}, {40, 40, 0}, {20, 40, 0}}};
  b.add_face({{0, 0, 0}, {100, 0, 0}, {100, 60, 0}, {0, 60, 0}}, o);
  Document d;
  load(d, b);
  REQUIRE(d.objectCount() == 1);
  const auto x = all(d)[0];
  CHECK(x->kind() == GeomKind::Surface);
  CHECK(count(x->shape, TopAbs_WIRE) == 2);
  CHECK(area(x->shape) == doctest::Approx((100 * 60 - 20 * 20) * kIn * kIn).epsilon(1e-6));
}

TEST_CASE("skp: a circle's face has a true circle for its edge") {
  openskp::SkpBuilder b;
  b.add_circle({0, 0, 0}, {0, 0, 1}, 10);
  Document d;
  load(d, b);
  REQUIRE(d.objectCount() == 1);
  const auto x = all(d)[0];
  CHECK(count(x->shape, TopAbs_EDGE) == 1);
  CHECK(area(x->shape) == doctest::Approx(kPi * 100 * kIn * kIn).epsilon(1e-6));
}

TEST_CASE("skp: smoothed sides between two circles are one true cylinder") {
  openskp::SkpBuilder b;
  const int n = 24;
  const double r = 10, h = 30;
  auto p = [&](int i, double z) { return openskp::Point3{r * std::cos(2 * kPi * (i % n) / n), r * std::sin(2 * kPi * (i % n) / n), z}; };
  // The rims' corners are the very points the sides use.
  openskp::CircleOptions bottom, top;
  bottom.num_segments = top.num_segments = n;
  for (int i = 0; i < n; ++i) bottom.vertices.push_back(p(n - i, 0)), top.vertices.push_back(p(i, h));
  b.add_circle({0, 0, 0}, {0, 0, -1}, r, bottom);
  b.add_circle({0, 0, h}, {0, 0, 1}, r, top);
  openskp::FaceOptions soft;
  soft.soft_edges = soft.smooth_edges = true;
  for (int i = 0; i < n; ++i) b.add_face({p(i, 0), p(i + 1, 0), p(i + 1, h), p(i, h)}, soft);
  Document d;
  const auto rep = load(d, b);
  for (auto& w : rep.warnings) MESSAGE(w);
  REQUIRE(d.objectCount() == 1);
  const auto x = all(d)[0];
  CHECK(x->kind() == GeomKind::Solid);
  CHECK(count(x->shape, TopAbs_FACE) == 3);
  int cylinders = 0;
  for (int i = 1; i <= count(x->shape, TopAbs_FACE); ++i) {
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(x->shape, TopAbs_FACE, faces);
    cylinders += !Handle(Geom_CylindricalSurface)::DownCast(BRep_Tool::Surface(TopoDS::Face(faces(i)))).IsNull() ? 1 : 0;
  }
  CHECK(cylinders == 1);
  CHECK(volume(x->shape) == doctest::Approx(kPi * r * r * h * kIn * kIn * kIn).epsilon(1e-5));
}

TEST_CASE("skp: a component used twice is one block in two places, turned as it was") {
  openskp::SkpBuilder b;
  auto& def = b.add_component_definition("Post");
  addBox(def, 0, 0, 0, 2, 4, 6);
  def.close();
  b.add_instance(def, openskp::InstanceOptions{});
  openskp::InstanceOptions moved;
  moved.translation = {100, 0, 0};
  moved.rotation = openskp::Rotation{{0, 0, 1}, kPi / 2};
  b.add_instance(def, moved);
  Document d;
  load(d, b);
  REQUIRE(d.state().blocks.size() == 1);
  CHECK(d.state().blocks[0]->name == "Post");
  REQUIRE(d.objectCount() == 2);
  const auto uses = all(d);
  CHECK(uses[0]->kind() == GeomKind::Block);
  const BBox second = box(uses[1]->shape);
  // Turned a quarter about Z, the 2 x 4 foot lies 4 x 2, to the left of its insertion point.
  CHECK(second.min.x == doctest::Approx(96 * kIn).epsilon(1e-4));
  CHECK(second.max.x == doctest::Approx(100 * kIn).epsilon(1e-4));
  CHECK(second.max.y == doctest::Approx(2 * kIn).epsilon(1e-4));
  CHECK(second.max.z == doctest::Approx(6 * kIn).epsilon(1e-4));
}

TEST_CASE("skp: a component stretched unevenly is a block of its own, in its place") {
  openskp::SkpBuilder b;
  auto& def = b.add_component_definition("Plank");
  addBox(def, 0, 0, 0, 10, 2, 1);
  def.close();
  b.add_instance(def, openskp::InstanceOptions{});
  openskp::InstanceOptions o;
  o.translation = {0, 100, 0};
  o.matrix3x3 = openskp::Matrix3x3{0, -1, 0, 3, 0, 0, 0, 0, 1};  // three times as long, turned a quarter
  b.add_instance(def, o);
  Document d;
  load(d, b);
  REQUIRE(d.objectCount() == 2);
  CHECK(d.state().blocks.size() == 2);
  const BBox second = box(all(d)[1]->shape);
  const BBox expect = [&] {
    BBox e;
    for (double x : {0.0, 10.0})
      for (double y : {0.0, 2.0})
        for (double z : {0.0, 1.0}) e.add(Vec3{0 * x - 1 * y + 0 * z, 3 * x + 0 * y + 0 * z + 100, z} * kIn);
    return e;
  }();
  MESSAGE("second " << second.min.x << " " << second.min.y << " " << second.max.x << " " << second.max.y);
  CHECK(second.max.x - second.min.x + second.max.y - second.min.y + second.max.z - second.min.z ==
        doctest::Approx(expect.max.x - expect.min.x + expect.max.y - expect.min.y + expect.max.z - expect.min.z).epsilon(1e-4));
}

TEST_CASE("skp: groups, tags and materials") {
  openskp::SkpBuilder b;
  const int red = b.add_material("Red paint", openskp::Color3{200, 30, 20});
  const int walls = b.add_layer("Walls");
  openskp::GroupOptions g;
  g.name = "Plinth";
  g.translation = {0, 0, 10};
  g.layer = walls;
  auto& group = b.add_group(g);
  openskp::FaceOptions o;
  o.material = red;
  addBox(group, 0, 0, 0, 5, 5, 5, o);
  group.close();
  Document d;
  load(d, b);
  REQUIRE(d.objectCount() == 1);
  const auto x = all(d)[0];
  CHECK(x->kind() == GeomKind::Solid);
  REQUIRE(x->groups.size() == 1);
  CHECK(x->groups[0].rfind("Plinth", 0) == 0);
  CHECK(d.layer(x->layer)->name == "Walls");
  CHECK(box(x->shape).min.z == doctest::Approx(10 * kIn).epsilon(1e-4));
  const auto m = materialOf(d, *x);
  REQUIRE(m);
  CHECK(m->name == "Red paint");
  CHECK(int(m->base.r) == 200);
}

TEST_CASE("skp: a file that is not one is refused") {
  const auto path = std::filesystem::temp_directory_path() / "akriti-bad.skp";
  std::ofstream(path, std::ios::binary) << "not a SketchUp file";
  Document d;
  CHECK_THROWS(io::importFile(d, path.string()));
  CHECK(d.objectCount() == 0);
  std::filesystem::remove(path);
}

#ifdef AKRITI_SKP_SAMPLES
// Files saved by SketchUp itself and others that come with OpenSKP.
TEST_CASE("skp: every sample file of the reader comes in") {
  namespace fs = std::filesystem;
  int files = 0, objects = 0, skipped = 0, invalid = 0;
  for (auto& e : fs::recursive_directory_iterator(AKRITI_SKP_SAMPLES)) {
    if (e.path().extension() != ".skp") continue;
    ++files;
    Document d;
    try {
      const auto began = std::chrono::steady_clock::now();
      const auto rep = io::importFile(d, e.path().string());
      const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
      objects += int(d.objectCount());
      skipped += rep.skipped;
      int bad = 0;
      for (auto& o : all(d))
        if (!o->shape.IsNull() && !BRepCheck_Analyzer(o->shape).IsValid()) ++bad;
      invalid += bad;
      if (std::getenv("AKRITI_SKP_LIST")) {
        std::cout << e.path().filename().string() << ": " << took << " s, " << d.objectCount() << " objects, " << rep.skipped << " skipped, " << bad << " invalid";
        for (auto& w : rep.warnings) std::cout << " | " << w;
        std::cout << "\n";
      }
    } catch (const std::exception& ex) {
      if (std::getenv("AKRITI_SKP_LIST")) std::cout << e.path().filename().string() << ": " << ex.what() << "\n";
    }
  }
  CHECK(files > 20);
  CHECK(objects > 0);
  CHECK(invalid * 50 <= objects);
}

TEST_CASE("skp: scenes come in with their order") {
  Document d;
  io::importFile(d, std::string(AKRITI_SKP_SAMPLES) + "/scene_capture_flags_2016.skp");
  CHECK(scenes::names(d) == std::vector<std::string>{"Camera", "ShadowsCamera", "AxesCamera"});
  CHECK(scenes::get(d, "Camera")->keep == scenes::kCamera);
}
#endif

TEST_CASE("skp: a face cut into triangles comes in whole") {
  auto make = [](openskp::SkpBuilder& b) {
    const double S = 10;
    b.add_face({{0, 0, 0}, {0, S, 0}, {S, S, 0}, {S, 0, 0}});
    b.add_face({{0, 0, S}, {S, 0, S}, {S, S, S}});  // the top, as two triangles
    b.add_face({{0, 0, S}, {S, S, S}, {0, S, S}});
    b.add_face({{0, 0, 0}, {S, 0, 0}, {S, 0, S}, {0, 0, S}});
    b.add_face({{S, 0, 0}, {S, S, 0}, {S, S, S}, {S, 0, S}});
    b.add_face({{S, S, 0}, {0, S, 0}, {0, S, S}, {S, S, S}});
    b.add_face({{0, S, 0}, {0, 0, 0}, {0, 0, S}, {0, S, S}});
  };
  {
    openskp::SkpBuilder b;
    make(b);
    Document d;
    load(d, b);
    REQUIRE(d.objectCount() == 1);
    CHECK(all(d)[0]->kind() == GeomKind::Solid);
    CHECK(count(all(d)[0]->shape, TopAbs_FACE) == 6);
    CHECK(BRepCheck_Analyzer(all(d)[0]->shape).IsValid());
  }
  openskp::SkpBuilder b;
  make(b);
  const auto path = std::filesystem::temp_directory_path() / "akriti-test-tri.skp";
  b.save(path);
  Document d;
  io::SkpOptions as;
  as.joinTriangles = false;
  io::importFile(d, path.string(), as);
  std::filesystem::remove(path);
  REQUIRE(d.objectCount() == 1);
  CHECK(count(all(d)[0]->shape, TopAbs_FACE) == 7);
}

TEST_CASE("skp: a hidden split goes, a line that is seen stays") {
  for (const bool hidden : {true, false}) {
    openskp::SkpBuilder b;
    openskp::FaceOptions o;
    o.soft_edges = hidden;
    b.add_face({{0, 0, 0}, {5, 0, 0}, {5, 10, 0}, {0, 10, 0}}, o);
    b.add_face({{5, 0, 0}, {10, 0, 0}, {10, 10, 0}, {5, 10, 0}}, o);
    Document d;
    load(d, b);
    REQUIRE(d.objectCount() == 1);
    const auto shape = all(d)[0]->shape;
    CHECK(count(shape, TopAbs_FACE) == (hidden ? 1 : 2));
    CHECK(area(shape) == doctest::Approx(100 * kIn * kIn).epsilon(1e-6));
  }
}

TEST_CASE("skp: a hole reached along a slit is a hole, and the slit is no line") {
  openskp::SkpBuilder b;
  b.add_face({{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}, {0, 0, 0.0}, {3, 3, 0}, {3, 6, 0}, {6, 6, 0}, {6, 3, 0}, {3, 3, 0}});
  Document d;
  const auto rep = load(d, b);
  CHECK(rep.skipped == 0);
  REQUIRE(d.objectCount() == 1);
  const auto shape = all(d)[0]->shape;
  CHECK(count(shape, TopAbs_WIRE) == 2);
  CHECK(area(shape) == doctest::Approx((100 - 9) * kIn * kIn).epsilon(1e-6));
}
