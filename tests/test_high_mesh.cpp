// Mesh and SubD commands that the handover list marked High.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>
#include <akriti/subd.hpp>

#include <doctest.h>

#include <string>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
std::string ref(ObjectId i) { return "#" + std::to_string(i); }
}  // namespace

TEST_CASE("Crease and RemoveCrease work on mesh edges") {
  Document d;
  auto box = run(d, "MeshBox 0,0 10,10 10 XFaces=1 YFaces=1 ZFaces=1")[0];
  const auto points = [&] { return mesh::of(d.get(box)->shape)->v.size(); };
  d.clearSelection();
  run(d, "RemoveCrease " + ref(box) + " enter");
  CHECK(points() == 8);
  d.clearSelection();
  run(d, "Crease " + ref(box) + ".e1 enter");
  CHECK(points() >= 8);
  d.clearSelection();
  run(d, "Crease " + ref(box) + " enter");
  CHECK(points() == 24);
  CHECK(mesh::of(d.get(box)->shape)->f.size() == 6);
}

TEST_CASE("InsertEdge by distance, ExtrudeMesh along an axis") {
  Document d;
  auto box = run(d, "MeshBox 0,0 10,10 10 XFaces=1 YFaces=1 ZFaces=1")[0];
  d.clearSelection();
  run(d, "InsertEdge " + ref(box) + ".e1 Distance=2");
  const auto m = mesh::of(d.get(box)->shape);
  CHECK(m->f.size() == 10);
  bool two = false, eight = false;
  for (auto& p : m->v)
    for (double c : {p.x, p.y, p.z}) two |= std::abs(c - 2) < 1e-9, eight |= std::abs(c - 8) < 1e-9;
  CHECK((two || eight));

  auto plane = run(d, "MeshPlane 20,0 30,10 XFaces=1 YFaces=1")[0];
  d.clearSelection();
  run(d, "ExtrudeMesh " + ref(plane) + ".f1 enter 5 Direction=X");
  CHECK(geom::boundingBox(d.get(plane)->shape).max.x == doctest::Approx(35));
}

TEST_CASE("Mesh and SubD primitives: Diameter, BothSides, Center") {
  Document d;
  auto box = [&](const std::string& line) {
    d.clearSelection();
    return geom::boundingBox(d.get(run(d, line)[0])->shape);
  };
  CHECK(box("MeshSphere 0,0 10 Diameter=Yes").max.x == doctest::Approx(5));
  const auto cyl = box("MeshCylinder 30,0 10 20 BothSides=Yes Diameter=No");
  CHECK(cyl.min.z == doctest::Approx(-20));
  CHECK(cyl.max.z == doctest::Approx(20));
  const auto b = box("MeshBox 60,0 65,5 10 Center=Yes");
  CHECK(b.min.x == doctest::Approx(55));
  CHECK(b.max.x == doctest::Approx(65));
  CHECK(b.min.y == doctest::Approx(-5));
}

TEST_CASE("Smooth works on meshes and SubD; sweeps can rebuild their curves") {
  Document d;
  auto plane = run(d, "MeshPlane 0,0 20,20 XFaces=2 YFaces=2")[0];
  d.clearSelection();
  run(d, "Move " + ref(plane) + " enter 0,0,0 0,0,0");
  // Lift the middle point, then smooth it back down.
  Mesh m = *mesh::of(d.get(plane)->shape);
  for (auto& p : m.v)
    if (std::abs(p.x - 10) < 1e-9 && std::abs(p.y - 10) < 1e-9) p.z = 8;
  d.replaceShape(plane, mesh::toShape(m), d.get(plane)->names);
  d.clearSelection();
  run(d, "Smooth " + ref(plane) + " enter 0.5 1");
  CHECK(geom::boundingBox(d.get(plane)->shape).max.z == doctest::Approx(4));
  CHECK(geom::boundingBox(d.get(plane)->shape).max.x == doctest::Approx(20));   // the border stays

  auto box = run(d, "SubDBox 40,0 60,20 20")[0];
  const double before = geom::boundingBox(d.get(box)->shape).max.x;
  d.clearSelection();
  run(d, "Smooth " + ref(box) + " enter 0.5 1");
  CHECK(geom::boundingBox(d.get(box)->shape).max.x < before);

  auto rail = run(d, "Line 100,0,0 100,100,0")[0];
  auto section = run(d, "InterpCrv 95,0,0 100,0,5 105,0,0 enter")[0];
  d.clearSelection();
  CHECK(!run(d, "Sweep1 " + ref(rail) + " " + ref(section) + " enter Yes Sections=Rebuild Points=6").empty());
}

TEST_CASE("ToSubD can crease where a mesh is unwelded; OffsetSrf through a point") {
  Document d;
  auto box = run(d, "MeshBox 0,0 10,10 10 XFaces=2 YFaces=2 ZFaces=2")[0];
  d.clearSelection();
  run(d, "RemoveCrease " + ref(box) + " enter");   // all welded
  d.clearSelection();
  auto smooth = run(d, "ToSubD " + ref(box) + " enter CreaseBy=Weld DeleteInput=No")[0];
  CHECK(d.get(smooth)->subd->cage.crease.empty());
  d.clearSelection();
  run(d, "Crease " + ref(box) + ".e1 enter");
  run(d, "Crease " + ref(box) + " enter");
  d.clearSelection();
  auto sharp = run(d, "ToSubD " + ref(box) + " enter CreaseBy=Weld DeleteInput=No")[0];
  CHECK(!d.get(sharp)->subd->cage.crease.empty());

  auto r = run(d, "Rectangle 30,0 40,10")[0];
  d.clearSelection();
  auto face = run(d, "PlanarSrf " + ref(r) + " enter")[0];
  d.clearSelection();
  auto off = run(d, "OffsetSrf " + ref(face) + " enter ThroughPoint 35,5,-7 enter");
  REQUIRE(off.size() == 1);
  CHECK(geom::boundingBox(d.get(off[0])->shape).center().z == doctest::Approx(-7));
}

TEST_CASE("Move, Rotate and Scale act on picked faces, edges and vertices") {
  Document d;
  auto mesh = run(d, "MeshBox 0,0 10,10 10 XFaces=1 YFaces=1 ZFaces=1")[0];
  d.clearSelection();
  run(d, "RemoveCrease " + ref(mesh) + " enter");
  d.clearSelection();
  const auto top = geom::boundingBox(d.get(mesh)->shape).max.z;
  CHECK(top == doctest::Approx(10));
  run(d, "Move " + ref(mesh) + ".v1 enter 0,0,0 0,0,-3");
  CHECK(mesh::of(d.get(mesh)->shape)->f.size() == 6);
  CHECK(geom::boundingBox(d.get(mesh)->shape).min.z == doctest::Approx(-3));

  auto box = run(d, "Box 30,0 40,10 10")[0];
  d.clearSelection();
  for (int f = 1; f <= 6; ++f) {
    // Find the top face and lift it.
    const auto face = shapeOfRef(d, faceRef(box, f));
    if (std::abs(geom::boundingBox(face).min.z - 10) > 1e-6) continue;
    run(d, "Move " + ref(box) + ".f" + std::to_string(f) + " enter 0,0,0 0,0,5");
    break;
  }
  CHECK(std::abs(geom::volume(d.get(box)->shape)) == doctest::Approx(1500));
  CHECK(d.get(box)->kind() == GeomKind::Solid);
  d.clearSelection();
  // Copying a face makes a surface of its own and leaves the solid as it was.
  const auto copied = run(d, "Copy " + ref(box) + ".f1 enter 0,0,0 0,0,5 enter");
  REQUIRE(copied.size() == 1);
  CHECK(d.get(copied[0])->kind() == GeomKind::Surface);
  CHECK(std::abs(geom::volume(d.get(box)->shape)) == doctest::Approx(1500));

  auto soft = run(d, "SubDBox 60,0 70,10 10")[0];
  const double before = geom::boundingBox(d.get(soft)->shape).max.z;
  d.clearSelection();
  run(d, "Move " + ref(soft) + ".v1 " + ref(soft) + ".v2 " + ref(soft) + ".v3 enter 0,0,0 0,0,20");
  CHECK(geom::boundingBox(d.get(soft)->shape).max.z > before + 1);
}

TEST_CASE("Mesh takes a density from coarse to fine") {
  Document d;
  CommandSession::runLine(d, "Sphere 0,0,0 50");
  const auto coarse = CommandSession::runLine(d, "Mesh Density=0 #1 enter");
  const auto fine = CommandSession::runLine(d, "Mesh Density=1 #1 enter");
  CHECK(mesh::of(d.get(coarse.at(0))->shape)->f.size() * 4 < mesh::of(d.get(fine.at(0))->shape)->f.size());
}

TEST_CASE("ExtractAnalysisMesh can paint the copy by curvature") {
  Document d;
  CommandSession::runLine(d, "Sphere 0,0,0 50");
  std::string said;
  const auto made = CommandSession::runLine(d, "ExtractAnalysisMesh Colours=Gaussian #1 enter", Plane::worldXY(), [&](const std::string& s) { said += s + "\n"; });
  CHECK(said.find("Gaussian curvature") != std::string::npos);
  // A sphere is curved the same everywhere, 1/2500 per mm squared: one band, the reddest.
  REQUIRE(made.size() == 1);
  const auto o = d.get(made.at(0));
  REQUIRE(o->color);
  CHECK(int(o->color->r) > 200);
  CHECK(int(o->color->b) == 0);
  CHECK(mesh::of(o->shape)->color.size() == mesh::of(o->shape)->v.size());
  CHECK(said.find("0.0004") != std::string::npos);
}
