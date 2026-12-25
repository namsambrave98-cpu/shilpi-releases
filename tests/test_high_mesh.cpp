// Mesh and SubD commands that the handover list marked High.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>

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
