// The mesh and SubD faults that the handover list named.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>
#include <akriti/subd.hpp>
#include <akriti/surfaces.hpp>

#include <doctest.h>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
std::string id(ObjectId i) { return "#" + std::to_string(i); }
std::size_t count(Document& d) { return d.objectIds().size(); }
}  // namespace

TEST_CASE("MultiPipe joins curves that cross in the middle") {
  Document d;
  auto a = run(d, "Line -100,0,0 100,0,0")[0];
  auto b = run(d, "Line 0,-100,0 0,100,0")[0];
  auto pipe = run(d, "MultiPipe " + id(a) + " " + id(b) + " enter 5")[0];
  // One joined body, not two pipes passing through each other.
  const auto& cage = d.get(pipe)->subd->cage;
  std::vector<int> root(cage.v.size());
  for (std::size_t i = 0; i < root.size(); ++i) root[i] = int(i);
  auto find = [&](int i) {
    while (root[std::size_t(i)] != i) i = root[std::size_t(i)];
    return i;
  };
  for (auto& f : cage.f)
    for (int v : f) root[std::size_t(find(v))] = find(f[0]);
  std::set<int> pieces;
  for (auto& f : cage.f) pieces.insert(find(f[0]));
  CHECK(pieces.size() == 1);
  CHECK(subd::closed(cage));
}

TEST_CASE("FillMeshHoles leaves the outer border of an open sheet") {
  Document d;
  auto p = run(d, "MeshPlane 0,0,0 40,40,0 XFaces=4 YFaces=4")[0];
  const auto before = mesh::of(d.get(p)->shape)->f.size();
  run(d, "DeleteMeshFaces " + id(p) + ".f6 enter");
  REQUIRE(mesh::of(d.get(p)->shape)->f.size() == before - 1);
  run(d, "FillMeshHoles " + id(p) + " enter");
  const auto m = mesh::of(d.get(p)->shape);
  CHECK(mesh::area(*m) == doctest::Approx(1600));
  // A box with a side off is closed again.
  auto b = run(d, "MeshBox 0,0,0 10,10,0 10")[0];
  run(d, "DeleteMeshFaces " + id(b) + ".f1 enter");
  run(d, "FillMeshHoles " + id(b) + " enter");
  const mesh::Topology t(*mesh::of(d.get(b)->shape));
  CHECK(mesh::nakedLoops(*mesh::of(d.get(b)->shape), t).empty());
}

TEST_CASE("MeshBooleanSplit leaves a mesh the cutter misses alone") {
  Document d;
  auto a = run(d, "MeshBox 0,0,0 10,10,0 10")[0];
  auto far = run(d, "MeshBox 100,0,0 110,10,0 10")[0];
  CHECK_THROWS(run(d, "MeshBooleanSplit " + id(a) + " enter " + id(far) + " enter DeleteInput=Yes"));
  CHECK(count(d) == 2);
}

TEST_CASE("PointsOn moves mesh vertices") {
  Document d;
  auto p = run(d, "MeshPlane 0,0,0 10,10,0 XFaces=1 YFaces=1")[0];
  const auto moved = srf::moveControlPoints(d.get(p)->shape, {0}, {0, 0, 3});
  CHECK(geom::boundingBox(moved).max.z == doctest::Approx(3));
}

TEST_CASE("Faces with many sides are not cut over themselves") {
  SubD s;
  // An L seen from above, begun at its inner corner, where a fan would overlap.
  s.v = {{5, 5, 0}, {5, 10, 0}, {0, 10, 0}, {0, 0, 0}, {10, 0, 0}, {10, 5, 0}};
  s.f = {{2, 3, 4, 5, 0, 1}};
  const Mesh m = subd::cageMesh(s);
  CHECK(mesh::area(m) == doctest::Approx(75));
}

TEST_CASE("Inset refuses more than the face can take") {
  Document d;
  auto p = run(d, "MeshPlane 0,0,0 10,10,0 XFaces=1 YFaces=1")[0];
  CHECK_THROWS(run(d, "Inset " + id(p) + ".f1 enter 8"));
  run(d, "Inset " + id(p) + ".f1 enter 2");
}

TEST_CASE("ReduceMesh keeps texture coordinates and colours") {
  Document d;
  auto p = run(d, "MeshPlane 0,0,0 10,10,0 XFaces=8 YFaces=8")[0];
  Object o = *d.get(p);
  Mesh m = *mesh::of(o.shape);
  for (auto& v : m.v) m.uv.push_back({v.x / 10, v.y / 10}), m.color.push_back(Color{200, 10, 10});
  o.shape = mesh::toShape(m);
  d.begin("Looks");
  d.replace(p, o);
  d.commit();
  run(d, "ReduceMesh " + id(p) + " enter");
  const auto r = mesh::of(d.get(p)->shape);
  CHECK(r->f.size() < 100);  // of 128 triangles
  REQUIRE(r->uv.size() == r->v.size());
  CHECK(r->color.size() == r->v.size());
  for (std::size_t i = 0; i < r->v.size(); ++i) CHECK(r->uv[i][0] == doctest::Approx(r->v[i].x / 10).epsilon(1e-3));
}

TEST_CASE("ReduceMesh on a textured round mesh does not split every corner") {
  Document d;
  auto ball = run(d, "Sphere 0,0,0 20")[0];
  auto p = run(d, "Mesh " + id(ball) + " enter")[0];
  run(d, "ReduceMesh " + id(p) + " enter");
  const auto r = mesh::of(d.get(p)->shape);
  const mesh::Topology t(*r);
  CHECK(r->v.size() < t.first.size() * 3 / 2);  // only the texture's seam and poles are doubled
}

TEST_CASE("SubDSweep1 puts a section where it stands on the rail") {
  Document d;
  auto rail = run(d, "Line 0,0,0 100,0,0")[0];
  auto small = run(d, "Circle 3Point 30,2,0 30,0,2 30,-2,0")[0];
  auto big = run(d, "Circle 3Point 100,8,0 100,0,8 100,-8,0")[0];
  auto s = run(d, "SubDSweep1 " + id(rail) + " " + id(small) + " " + id(big) + " enter Along=4")[0];
  // The small section is 2 across at x = 30, between the divisions at 25 and 50.
  CHECK(geom::distance(d.get(s)->shape, geom::point({30, 2, 0}).shape) < 0.3);
  CHECK(geom::boundingBox(d.get(s)->shape).max.x == doctest::Approx(100).epsilon(0.01));
}
