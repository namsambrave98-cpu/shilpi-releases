#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/mesh.hpp>
#include <akriti/reverse.hpp>
#include <akriti/tessellate.hpp>

#include <doctest.h>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <random>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
Mesh cube(double s, Vec3 at = {}, int n = 1) { return mesh::box({at, {1, 0, 0}, {0, 1, 0}}, s, s, s, n, n, n); }
MeshPtr get(const Document& d, ObjectId id) { return mesh::of(d.get(id)->shape); }
}  // namespace

TEST_CASE("Meshes live in shapes and keep everything they carry") {
  Mesh m = cube(10);
  m.color.assign(m.v.size(), Color{1, 2, 3, 255});
  auto s = mesh::toShape(m);
  CHECK(mesh::isMesh(s));
  CHECK(classify(s) == GeomKind::Mesh);
  CHECK(*mesh::of(s) == m);
  CHECK(geom::volume(s) == doctest::Approx(1000));
  CHECK(geom::area(s) == doctest::Approx(600));
  CHECK((geom::centroid(s) - Vec3{5, 5, 5}).length() < 1e-9);
  auto t = tessellate(s);
  CHECK(t.triangleCount() == 12);
  CHECK(t.meshVertices.size() == 8);
  CHECK(t.segmentEdge.size() == 12);
  CHECK_THROWS(mesh::toShape(Mesh{}));
  CHECK(geom::closestPoint(s, {5, 5, 20}) == Vec3{5, 5, 10});
}

TEST_CASE("The simple mesh shapes are closed, face out and have the right size") {
  Document d;
  struct {
    const char* line;
    double volume, within;
  } all[] = {{"MeshBox 0,0 10,20 5", 1000, 1e-6},
             {"MeshSphere 0,0,0 10 VerticalFaces=40 AroundFaces=80", 4188.79, 20},
             {"MeshSphere 0,0,0 10 Style=Quad QuadFaces=20", 4188.79, 30},
             {"MeshCylinder 0,0,0 10 20 AroundFaces=100", 6283.19, 10},
             {"MeshCone 0,0,0 10 30 AroundFaces=100", 3141.59, 5},
             {"MeshTruncatedCone 0,0,0 10 30 5 AroundFaces=100", 5497.8, 8},
             {"MeshTorus 0,0,0 20 5 AroundFaces=100 TubeFaces=60", 9869.6, 60},
             {"MeshEllipsoid 0,0,0 10 20 5 VerticalFaces=40 AroundFaces=80", 4188.79, 20}};
  for (auto& a : all) {
    CAPTURE(a.line);
    auto id = run(d, a.line).at(0);
    auto m = get(d, id);
    CHECK(mesh::closed(*m));
    CHECK(mesh::oriented(*m));
    CHECK(std::abs(mesh::volume(*m) - a.volume) < a.within);
  }
  CHECK(std::abs(mesh::volume(*get(d, run(d, "MeshBox 0,0 -10,20 -5").at(0))) - 1000) < 1e-6);
  CHECK(mesh::faceNormal(*get(d, run(d, "MeshPlane 0,0 -10,20").at(0)), 0).z == doctest::Approx(1));
}

TEST_CASE("Moving, mirroring and stretching meshes") {
  Document d;
  auto id = run(d, "MeshBox 0,0 10,20 5").at(0);
  run(d, "Move #" + std::to_string(id) + " enter 0,0,0 5,0,0");
  CHECK(geom::boundingBox(d.get(id)->shape).min.x == doctest::Approx(5));
  run(d, "Scale1D #" + std::to_string(id) + " enter 5,0,0 1,0,0 2");
  auto r = run(d, "Mirror #" + std::to_string(id) + " enter 0,0,0 0,10,0");
  auto m = get(d, r.empty() ? id : r[0]);
  CHECK(mesh::volume(*m) > 0);  // still facing out
  CHECK(mesh::oriented(*m));
}

TEST_CASE("Welding, unwelding and turning faces") {
  Mesh c = cube(10);
  CHECK(c.v.size() == 24);
  Mesh w = mesh::welded(c, 180);
  CHECK(w.v.size() == 8);
  CHECK(mesh::unwelded(w, 0).v.size() == 24);
  CHECK(mesh::unwelded(w, 91).v.size() == 8);
  CHECK(mesh::welded(c, 45).v.size() == 24);
  std::swap(w.f[2].b, w.f[2].d);
  CHECK(!mesh::oriented(w));
  int n = 0;
  w = mesh::unified(w, &n);
  CHECK(n == 1);
  CHECK(mesh::volume(w) == doctest::Approx(1000));
  CHECK(mesh::volume(mesh::unified(mesh::flipped(w))) == doctest::Approx(1000));
}

TEST_CASE("Mesh edges and faces: split, swap, collapse, merge, fill") {
  Mesh c = mesh::welded(cube(10), 180);
  mesh::Topology t(c);
  Mesh s = mesh::splitEdge(c, 0, (c.v[t.first[t.edges[0].a]] + c.v[t.first[t.edges[0].b]]) * 0.5);
  CHECK(mesh::closed(s));
  CHECK(mesh::volume(s) == doctest::Approx(1000));
  Mesh tri = mesh::triangulated(c);
  CHECK(tri.f.size() == 12);
  CHECK(mesh::quadrangulated(tri, 1).f.size() == 6);
  mesh::Topology tt(tri);
  int swapped = 0;
  for (int e = 0; e < int(tt.edges.size()); ++e) try {
      swapped += std::abs(mesh::area(mesh::swapEdge(tri, e)) - 600) < 1e-6;
    } catch (const GeometryError&) {
    }
  CHECK(swapped == 6);  // the diagonals; any other edge changes the shape or cannot turn
  Mesh open = mesh::withoutFaces(c, {0});
  CHECK(!mesh::closed(open));
  auto loops = mesh::nakedLoops(open, mesh::Topology(open));
  REQUIRE(loops.size() == 1);
  Mesh full = mesh::filled(open, loops);
  CHECK(mesh::closed(full));
  CHECK(mesh::oriented(full));
  CHECK(mesh::volume(full) == doctest::Approx(1000));
  CHECK(mesh::collapseEdges(tri, {0}).f.size() == 10);
  CHECK(mesh::closed(mesh::collapseVertex(tri, 0)));
}

TEST_CASE("Offsetting a box moves its sides by the distance") {
  Mesh c = cube(10);
  CHECK(mesh::volume(mesh::offset(c, 1, false)) == doctest::Approx(1728));
  Mesh shell = mesh::offset(c, -1, true);
  CHECK(mesh::closed(shell));
  CHECK(std::abs(mesh::volume(shell)) == doctest::Approx(1000 - 512));
  Mesh plate = mesh::offset(mesh::plane(Plane::worldXY(), 10, 10, 3, 3), 2, true);
  CHECK(mesh::closed(plate));
  CHECK(mesh::volume(plate) == doctest::Approx(200));
}

TEST_CASE("Mesh booleans") {
  const Mesh a = cube(10), b = cube(10, {5, 5, 5});
  using B = mesh::Bool;
  CHECK(mesh::volume(mesh::boolean(a, b, B::Union)) == doctest::Approx(1875));
  CHECK(mesh::volume(mesh::boolean(a, b, B::Difference)) == doctest::Approx(875));
  CHECK(mesh::volume(mesh::boolean(a, b, B::Intersection)) == doctest::Approx(125));
  for (auto op : {B::Union, B::Difference, B::Intersection}) CHECK(mesh::closed(mesh::boolean(a, b, op)));
  SUBCASE("faces that lie on each other") {
    const Mesh side = cube(10, {10, 0, 0});  // touching along a whole face
    Mesh u = mesh::boolean(a, side, B::Union);
    CHECK(mesh::volume(u) == doctest::Approx(2000));
    CHECK(mesh::closed(u));
    const Mesh half = cube(5, {0, 0, 10});  // standing on the top, flush at a corner
    u = mesh::boolean(a, half, B::Union);
    CHECK(mesh::volume(u) == doctest::Approx(1125));
    CHECK(mesh::closed(u));
    const Mesh notch = mesh::box({{2, 0, 0}, {1, 0, 0}, {0, 1, 0}}, 6, 10, 10, 1, 1, 1);  // sides in the box's own planes
    Mesh r = mesh::boolean(a, notch, B::Difference);
    CHECK(mesh::volume(r) == doctest::Approx(400));
    CHECK(mesh::closed(r));
    CHECK(mesh::volume(mesh::boolean(a, a, B::Union)) == doctest::Approx(1000));
    CHECK_THROWS(mesh::boolean(a, a, B::Difference));
  }
  SUBCASE("round things at odd angles") {
    std::mt19937 rng(3);
    std::uniform_real_distribution<double> u(-1, 1);
    for (int i = 0; i < 25; ++i) {
      CAPTURE(i);
      Vec3 x = Vec3{u(rng), u(rng), u(rng)}.normalized(), y = x.cross(Vec3{u(rng), u(rng), u(rng)}).normalized();
      const Mesh p = mesh::ellipsoid(Plane::worldXY(), {10, 8, 9}, 24, 12), q = mesh::revolved({Vec3{u(rng), u(rng), u(rng)} * 6, x, y}, {{4, -20}, {4, 20}}, 20, true, true, true);
      Mesh un = mesh::boolean(p, q, B::Union), di = mesh::boolean(p, q, B::Difference), in = mesh::boolean(p, q, B::Intersection);
      CHECK(mesh::closed(un));
      CHECK(mesh::closed(di));
      CHECK(mesh::closed(in));
      CHECK(mesh::volume(di) + mesh::volume(in) == doctest::Approx(mesh::volume(p)).epsilon(1e-6));
      CHECK(mesh::volume(un) == doctest::Approx(mesh::volume(p) + mesh::volume(q) - mesh::volume(in)).epsilon(1e-6));
    }
  }
}

TEST_CASE("Splitting a mesh with a plane and with a mesh") {
  Document d;
  auto box = run(d, "MeshBox 0,0 10,10 10").at(0);
  auto cut = run(d, "MeshPlane -5,-5 15,15").at(0);
  run(d, "Move #" + std::to_string(cut) + " enter 0,0,0 0,0,4");
  auto p = run(d, "MeshSplit #" + std::to_string(box) + " enter #" + std::to_string(cut) + " enter");
  CHECK(p.size() == 2);
  auto l = mesh::section(cube(10), {{0, 0, 3}, {1, 0, 0}, {0, 1, 0}});
  REQUIRE(l.size() == 1);
  CHECK(l[0].size() == 5);
  CHECK(mesh::meet(cube(10), cube(10, {5, 5, 5})).size() >= 1);
}

TEST_CASE("Reducing and subdividing keep the shape") {
  Mesh s = mesh::ellipsoid(Plane::worldXY(), {10, 10, 10}, 80, 40);
  const double v = mesh::volume(s);
  Mesh r = mesh::reduced(s, 600);
  CHECK(r.f.size() <= 600);
  CHECK(mesh::closed(r));
  CHECK(mesh::volume(r) == doctest::Approx(v).epsilon(0.02));
  Mesh c = mesh::reduced(cube(10, {}, 8), 12);
  CHECK(c.f.size() == 12);
  CHECK(mesh::volume(c) == doctest::Approx(1000));
  CHECK(mesh::volume(mesh::subdivided(cube(10), 2)) == doctest::Approx(1000));
}

TEST_CASE("Flat triangulation holds lines and holes") {
  std::mt19937 rng(11);
  std::uniform_real_distribution<double> u(0, 100);
  for (int round = 0; round < 20; ++round) {
    CAPTURE(round);
    std::vector<std::array<double, 2>> p{{0, 0}, {100, 0}, {100, 100}, {0, 100}, {40, 40}, {60, 40}, {60, 60}, {40, 60}};
    for (int i = 0; i < 200; ++i) p.push_back({u(rng), u(rng)});
    std::vector<std::array<int, 2>> lines;
    for (int i = 0; i < 12; ++i) lines.push_back({int(8 + rng() % 200), int(8 + rng() % 200)});
    auto t = mesh::triangulate(p, {{0, 1, 2, 3}, {4, 5, 6, 7}}, lines);
    double a = 0;
    for (auto& f : t) {
      const double s = (p[f[1]][0] - p[f[0]][0]) * (p[f[2]][1] - p[f[0]][1]) - (p[f[1]][1] - p[f[0]][1]) * (p[f[2]][0] - p[f[0]][0]);
      CHECK(s >= 0);
      a += s / 2;
    }
    CHECK(a == doctest::Approx(9600));
  }
  std::vector<std::array<double, 2>> grid;
  for (int i = 0; i < 20; ++i)
    for (int j = 0; j < 20; ++j) grid.push_back({double(i), double(j)});
  CHECK(mesh::triangulate(grid).size() == 2 * 19 * 19);
}

TEST_CASE("From surfaces to meshes and back") {
  Document d;
  auto s = run(d, "Box 0,0 10,20 30").at(0);
  auto m = run(d, "Mesh #" + std::to_string(s) + " enter").at(0);
  CHECK(get(d, m)->f.size() == 6);
  CHECK(mesh::closed(*get(d, m)));
  CHECK(mesh::volume(*get(d, m)) == doctest::Approx(6000));
  auto b = run(d, "MeshToNURB #" + std::to_string(m) + " enter").at(0);
  CHECK(d.get(b)->kind() == GeomKind::Solid);
  CHECK(geom::describe(d.get(b)->shape) == "closed solid, 6 faces, 12 edges");
  CHECK(geom::volume(d.get(b)->shape) == doctest::Approx(6000));
  auto ball = run(d, "Sphere 0,0,0 10").at(0);
  auto fine = run(d, "Mesh #" + std::to_string(ball) + " enter MaxDistance=0.02 MaxEdgeLength=2").at(0);
  auto f = get(d, fine);
  CHECK(mesh::closed(*f));
  CHECK(mesh::volume(*f) == doctest::Approx(4188.79).epsilon(0.01));
  mesh::Topology t(*f);
  for (auto& e : t.edges) REQUIRE((f->v[t.first[e.a]] - f->v[t.first[e.b]]).length() < 2.9);
  auto ring = run(d, "Rectangle 0,0 40,40").at(0), hole = run(d, "Circle 20,20 10").at(0);
  auto flat = run(d, "PlanarMesh #" + std::to_string(ring) + " #" + std::to_string(hole) + " enter MaxDistance=0.01").at(0);
  CHECK(mesh::area(*get(d, flat)) == doctest::Approx(1600 - 314.16).epsilon(0.001));
}

TEST_CASE("Meshes are saved and read back") {
  auto dir = std::filesystem::temp_directory_path() / "akriti-tests";
  std::filesystem::create_directories(dir);
  Document d;
  auto id = run(d, "MeshSphere 1,2,3 10").at(0);
  run(d, "AddNgonsToMesh #" + std::to_string(id) + " enter");
  run(d, "ComputeVertexColors #" + std::to_string(id) + " enter");
  for (std::string ext : {"akr", "3dm", "stl", "obj", "ply"}) {
    CAPTURE(ext);
    if (ext == "3dm" && !io::has3dmSupport()) continue;
    const std::string f = (dir / ("mesh." + ext)).string();
    io::exportFile(d, f);
    Document e;
    io::importFile(e, f);
    REQUIRE(e.objectIds().size() == 1);
    auto o = e.get(e.objectIds()[0]);
    REQUIRE(o->kind() == GeomKind::Mesh);
    auto m = mesh::of(o->shape);
    CHECK(mesh::closed(*m));
    CHECK(mesh::volume(*m) == doctest::Approx(mesh::volume(*get(d, id))).epsilon(1e-5));
    if (ext == "akr") CHECK(*m == *get(d, id));
    if (ext == "3dm") {
      CHECK(m->v == get(d, id)->v);
      CHECK(m->f == get(d, id)->f);
      CHECK(m->color == get(d, id)->color);
      CHECK(m->ngons == get(d, id)->ngons);
    }
  }
}

TEST_CASE("Parts of meshes: picking, taking out, repair") {
  Document d;
  auto id = run(d, "MeshBox 0,0 10,10 10 XFaces=1 YFaces=1 ZFaces=1").at(0);
  const std::string n = "#" + std::to_string(id);
  auto out = run(d, "ExtractMeshFaces " + n + ".f2 enter");
  REQUIRE(out.size() == 1);
  CHECK(get(d, out[0])->f.size() == 1);
  CHECK(get(d, id)->f.size() == 5);
  run(d, "FillMeshHoles " + n + " enter");
  CHECK(mesh::closed(*get(d, id)));
  run(d, "Weld " + n + " enter 180");
  CHECK(get(d, id)->v.size() == 8);
  CommandSession s(d);
  s.start("SelMeshEdges " + n + " enter Edges=All");
  s.finishWithDefaults();
  CHECK(s.takeParts().size() == mesh::Topology(*get(d, id)).edges.size());
  run(d, "MeshRepair " + n + " enter");
  CHECK(mesh::volume(*get(d, id)) == doctest::Approx(1000));
  auto o = run(d, "MeshOutline " + n + " enter");
  REQUIRE(o.size() == 1);
  CHECK(geom::length(d.get(o[0])->shape) == doctest::Approx(40));
}

TEST_CASE("A mesh is drawn in 2D by its bends, not by every triangle") {
  Document d;
  run(d, "MeshBox 0,0 40,30 20 XFaces=4 YFaces=4 ZFaces=4");
  auto out = run(d, "Make2D all enter");
  REQUIRE(!out.empty());
  double len = 0;
  for (auto id : out)
    if (d.get(id)->kind() == GeomKind::Curve) len += geom::length(d.get(id)->shape);
  CHECK(len > 100);
  CHECK(len < 2000);
}

// Commands made for surfaces and curves meet a mesh, whole and in parts: they may refuse, not crash.
TEST_CASE("Every command survives being given a mesh") {
  using St = CommandSession::Status;
  const char* only = std::getenv("AKRITI_FLOW");
  std::vector<std::string> took;
  for (auto* def : CommandRegistry::instance().all()) {
    if (only && def->name != only) continue;
    if (def->group == "Files" || def->group == "File") continue;
    if (std::getenv("AKRITI_SAY")) std::fprintf(stderr, "%s\n", def->name.c_str()), std::fflush(stderr);  // a crash names its command
    for (int round = 0; round < 4; ++round) {   // the last with a block of a box, a mesh and a text
      CAPTURE(def->name);
      Document d;
      run(d, "Box 100,0 140,30 20");
      run(d, "Line 0,-20 80,-35");
      auto id = run(d, round == 1 ? "MeshSphere 0,0,0 20 VerticalFaces=6 AroundFaces=8" : "MeshBox 0,0 40,40 20 XFaces=2 YFaces=2 ZFaces=2").at(0);
      if (round == 3) {
        run(d, "Box 60,0 80,10 20"), run(d, "Text 0,50 Name");
        id = run(d, "Block #" + std::to_string(id) + " #" + std::to_string(id + 1) + " #" + std::to_string(id + 2) + " enter 0,0,0 Part").at(0);
      }
      d.clearSelection();
      CommandSession s(d);
      s.start(def->name);
      bool gave = false;
      int k = 0;
      for (int step = 0; step < 16 && s.status() == St::Collecting; ++step) {
        auto* in = s.currentInput();
        if (!in) break;
        const auto before = s.answered();
        ++k;
        switch (in->kind) {
          case InputKind::Objects: {
            std::vector<ObjectId> ids{id};
            using P = InputSpec::MeshPart;
            if (in->meshPart == P::Face) ids = {faceRef(id, 1), faceRef(id, 2)};
            else if (in->meshPart == P::Edge) ids = {edgeRef(id, 1)};
            else if (in->meshPart == P::Vertex) ids = {vertexRef(id, 1)};
            else if (round == 2 && in->acceptEdges) ids = {edgeRef(id, 1), edgeRef(id, 2)};
            else if (round == 2 && in->acceptFaces) ids = {faceRef(id, 1)};
            else gave = gave || !in->filter || in->filter(*d.get(id));
            if (in->filter && in->meshPart == P::None && !isSubRef(ids[0]) && !in->filter(*d.get(id))) ids = {ObjectId(k % 2 ? 1 : 2)};
            s.feedObjects(ids);
            if (s.status() == St::Collecting && s.answered() == before) s.enter();
            break;
          }
          case InputKind::Point: s.feedPoint({double(7 * k), double(5 * k % 11), in->repeat ? 0.0 : double(3 * k % 5)}); break;
          case InputKind::Number:
          case InputKind::Integer: in->defaultValue.empty() ? s.feedText("2") : s.enter(); break;
          case InputKind::Text: s.feedText("name"); break;
          case InputKind::Choice: in->defaultValue.empty() && !in->choices.empty() ? s.feedText(in->choices[0]) : s.enter(); break;
        }
        s.preview(Vec3{30, 20, 5});
        if (s.status() == St::Collecting && s.answered() == before && k > 8) s.enter();
      }
      if (round == 0 && gave && s.status() == St::Done) took.push_back(def->name);
      if (s.status() == St::Collecting) s.cancel();
    }
  }
  if (std::getenv("AKRITI_LIST")) for (auto& n : took) std::printf("%s ", n.c_str());
  CHECK((only || took.size() > 60));
}

TEST_CASE("Mending crossing faces leaves the mesh's own open border open") {
  // an open sheet with one point pushed through its neighbours
  Mesh m;
  const int n = 30;
  for (int j = 0; j <= n; ++j)
    for (int i = 0; i <= n; ++i) m.v.push_back({double(i), double(j), 0.3 * std::sin(i * 0.4) * std::cos(j * 0.4)});
  auto id = [&](int i, int j) { return j * (n + 1) + i; };
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < n; ++i) m.f.push_back({id(i, j), id(i + 1, j), id(i + 1, j + 1)}), m.f.push_back({id(i, j), id(i + 1, j + 1), id(i, j + 1)});
  m.v[std::size_t(id(19, 15))].z = 1.5;
  m.v[std::size_t(id(15, 15))] = {19.3, 15.2, 0.6};
  REQUIRE(reverse::examine(m).crossing > 0);
  reverse::Repairs how;
  how.holes = false;
  const Mesh out = reverse::repair(m, how);
  const reverse::Health h = reverse::examine(out);
  CHECK(h.holes == 1);   // the rim of the sheet, still open
  CHECK(h.shells == 1);
  CHECK(h.crossing == 0);
  CHECK(mesh::area(out) == doctest::Approx(mesh::area(m)).epsilon(0.02));
}

TEST_CASE("3DFace with Chain goes on face after face") {
  Document d;
  const auto before = d.objectIds().size();
  CommandSession::runLine(d, "3DFace Chain=Yes 0,0,0 10,0,0 10,10,0 0,10,0 0,20,0 10,20,0 10,30,0 enter enter");
  REQUIRE(d.objectIds().size() == before + 1);
  const auto m = mesh::of(d.get(d.objectIds().back())->shape);
  REQUIRE(m);
  CHECK(m->f.size() == 3);
  CHECK(m->v.size() == 7);
  CHECK(mesh::area(*m) == doctest::Approx(250));
  // Every shared edge is run once each way, so the faces look the same way.
  std::map<std::pair<int, int>, int> used;
  for (const auto& f : m->f)
    for (int k = 0; k < f.size(); ++k) ++used[{f[k], f[(k + 1) % f.size()]}];
  for (const auto& [e, n] : used) CHECK(n == 1);
}

TEST_CASE("MeshSplit takes a curve as a cutter, seen from above") {
  Document d;
  auto run = [&](const std::string& l) {
    d.clearSelection();
    return CommandSession::runLine(d, l);
  };
  const ObjectId box = run("MeshBox 0,0,0 20,10 10").at(0);
  const ObjectId line = run("Line 10,-5 10,15").at(0);
  const auto pieces = run("MeshSplit #" + std::to_string(box) + " enter #" + std::to_string(line) + " enter");
  CHECK(pieces.size() == 2);
}
