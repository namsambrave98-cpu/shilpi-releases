// From a mesh to surfaces: patches, the skin over them, and as few surfaces as say the same.
#include "../core/src/wrap.hpp"
#include "temp_file.hpp"

#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/mesh.hpp>
#include <akriti/reverse.hpp>

#include <BRep_Tool.hxx>
#include <BRepTools.hxx>
#include <Geom_Surface.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopExp_Explorer.hxx>

#include <doctest.h>

#include <cmath>
#include <map>
#include <random>
#include <tuple>

using namespace ak;

namespace {

constexpr double kPi = 3.14159265358979323846;

double relief(double x, double y) { return 22 * std::sin(x * 0.021) * std::cos(y * 0.026) + 9 * std::exp(-((x - 60) * (x - 60) + (y + 20) * (y + 20)) / 700); }
// the outline: a rounded, uneven one, so that the borders are curves too
Vec3 place(double r, double a) {
  const double wide = 180 * (1 + 0.16 * std::cos(2 * a + 0.4) + 0.05 * std::sin(3 * a));
  return {1.3 * wide * r * std::cos(a), 0.9 * wide * r * std::sin(a), 0};
}

// A modelled sheet; with a thickness it is a closed plate with sharp edges.
Mesh sheet(double thick, int rings = 45, int round = 180) {
  Mesh m;
  auto layer = [&](double drop) {
    const int base = int(m.v.size());
    m.v.push_back({0, 0, relief(0, 0) - drop});
    for (int i = 1; i <= rings; ++i)
      for (int j = 0; j < round; ++j) {
        Vec3 p = place(double(i) / rings, 2 * kPi * j / round);
        p.z = relief(p.x, p.y) - drop;
        m.v.push_back(p);
      }
    return base;
  };
  auto id = [&](int base, int i, int j) { return i == 0 ? base : base + 1 + (i - 1) * round + (j % round); };
  auto faces = [&](int base, bool up) {
    auto put = [&](int a, int b, int c) { up ? m.f.push_back({a, b, c}) : m.f.push_back({a, c, b}); };
    for (int j = 0; j < round; ++j) put(base, id(base, 1, j), id(base, 1, j + 1));
    for (int i = 1; i < rings; ++i)
      for (int j = 0; j < round; ++j) put(id(base, i, j), id(base, i + 1, j), id(base, i + 1, j + 1)), put(id(base, i, j), id(base, i + 1, j + 1), id(base, i, j + 1));
  };
  const int top = layer(0);
  faces(top, true);
  if (thick <= 0) return m;
  const int under = layer(thick);
  faces(under, false);
  for (int j = 0; j < round; ++j) {
    const int a = id(top, rings, j), b = id(top, rings, j + 1), c = id(under, rings, j), d = id(under, rings, j + 1);
    m.f.push_back({a, c, d}), m.f.push_back({a, d, b});
  }
  return m;
}

Mesh ball(double r, int n, double rough = 0) {  // a cube blown up: four-sided faces, cut in two
  Mesh m;
  std::map<std::tuple<long, long, long>, int> at;
  std::mt19937 dice(5);
  std::uniform_real_distribution<double> off(-rough, rough);
  auto point = [&](Vec3 p) {
    p = p.normalized() * r;
    auto [it, fresh] = at.try_emplace({std::lround(p.x * 1e6), std::lround(p.y * 1e6), std::lround(p.z * 1e6)}, int(m.v.size()));
    if (fresh) m.v.push_back(p * (1 + off(dice) / r));
    return it->second;
  };
  for (int side = 0; side < 6; ++side)
    for (int j = 0; j < n; ++j)
      for (int i = 0; i < n; ++i) {
        auto on = [&](int a, int b) {
          const double x = std::tan((2.0 * a / n - 1) * kPi / 4), y = std::tan((2.0 * b / n - 1) * kPi / 4);
          switch (side) {
            case 0: return point({x, y, 1});
            case 1: return point({-x, y, -1});
            case 2: return point({1, x, y});
            case 3: return point({-1, -x, y});
            case 4: return point({-x, 1, y});
            default: return point({x, -1, y});
          }
        };
        const int a = on(i, j), b = on(i + 1, j), c = on(i + 1, j + 1), d = on(i, j + 1);
        m.f.push_back({a, b, c}), m.f.push_back({a, c, d});
      }
  return m;
}

int count(const TopoDS_Shape& s, TopAbs_ShapeEnum what) {
  int n = 0;
  for (TopExp_Explorer x(s, what); x.More(); x.Next()) ++n;
  return n;
}

}  // namespace

TEST_CASE("A modelled sheet becomes few smooth surfaces and stays open") {
  const Mesh m = sheet(0);
  CHECK(reverse::beforeSurfaces(m).holes == false);  // its border is not a hole to fill
  reverse::AutoOptions o;
  o.fit.tolerance = 0.1;
  const auto r = reverse::autoSurface(m, o);
  CHECK_FALSE(r.solid);
  CHECK(r.valid);
  CHECK(r.faces <= 20);
  CHECK(r.patches >= r.faces);
  CHECK(r.kinked < 0.05);
  CHECK(r.worstKink < 3);  // degrees, across any border between patches
  // measured afresh, on the shape itself, both ways
  double over = 0;
  const auto d = reverse::deviation(m, r.shape, 0.1, nullptr, &over);
  CHECK(d.within > 0.99);
  CHECK(over < 0.6);
}

TEST_CASE("The edges of a plate stay sharp and in place, and it is a solid") {
  const Mesh m = sheet(12);
  reverse::AutoOptions o;
  o.fit.tolerance = 0.1;
  const auto r = reverse::autoSurface(m, o);
  CHECK(r.solid);
  CHECK(r.valid);
  CHECK(r.faces <= 40);
  std::vector<double> at;
  double over = 0;
  const auto d = reverse::deviation(m, r.shape, 0.1, &at, &over);
  CHECK(d.within > 0.99);
  CHECK(over < 1);
  // the points along the edges, by themselves
  const std::size_t layer = m.v.size() / 2, round = 180;
  double worst = 0;
  for (std::size_t i = layer - round; i < layer; ++i) worst = std::max({worst, at[i], at[i + layer]});
  CHECK(worst < 0.3);
}

TEST_CASE("Control points that belong off the mesh are not pulled back to it") {
  // over the bends of this plate they stand well off it, and the surface follows it all the same
  Mesh m = sheet(8.5, 40, 168);
  for (auto& p : m.v) p = {p.x * std::cos(0.37) - p.y * std::sin(0.37), p.x * std::sin(0.37) + p.y * std::cos(0.37), p.z};
  reverse::AutoOptions o;
  o.fit.tolerance = 0.1;
  const auto r = reverse::autoSurface(m, o);
  CHECK(r.solid);
  CHECK(r.valid);
  double over = 0;
  const auto d = reverse::deviation(m, r.shape, 0.1, nullptr, &over);
  CHECK(d.within > 0.998);
  CHECK(d.max < 0.5);
  CHECK(over < 0.6);
}

TEST_CASE("Joining patches leaves the form as it is") {
  const Mesh m = sheet(0);
  const Mesh net = reverse::layout(m, {60, 0.1, 35, 0.4});
  reverse::FitOptions o;
  o.tolerance = 0.1;
  const auto few = reverse::fit(m, net, o);
  o.join = 0;
  const auto all = reverse::fit(m, net, o);
  CHECK(all.faces == int(net.f.size()));
  CHECK(few.faces * 2 < all.faces);
  const auto a = reverse::deviation(m, few.shape, 0.1), b = reverse::deviation(m, all.shape, 0.1);
  CHECK(a.mean == doctest::Approx(b.mean).epsilon(0.05));
}

TEST_CASE("Any number of patches may be asked for") {
  const Mesh m = ball(50, 20);  // 4,800 triangles
  const Mesh some = reverse::layout(m, {24, 0, 35, 0}), many = reverse::layout(m, {3000, 0, 35, 0});
  CHECK(some.f.size() < 60);
  CHECK(many.f.size() > 2000);  // more than one patch for every two triangles
  for (auto& f : many.f) CHECK(f.quad());
}

TEST_CASE("Surfaces over a network from elsewhere, or with its points moved") {
  const Mesh m = ball(50, 24);
  Mesh cube;
  for (int i = 0; i < 8; ++i) cube.v.push_back(Vec3{i & 1 ? 1. : -1., i & 2 ? 1. : -1., i & 4 ? 1. : -1.}.normalized() * 50);
  cube.f = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
  reverse::FitOptions o;
  o.tolerance = 0.05;
  const auto r = reverse::fit(m, cube, o);
  CHECK(r.solid);
  CHECK(r.valid);
  CHECK(r.deviation.within > 0.99);
  Mesh net = reverse::layout(m, {30, 0.05, 35, 0.4});
  net.v[0] = (net.v[0] + (net.v[std::size_t(net.f[0][1])] - net.v[0]) * 0.2).normalized() * 50;
  const auto moved = reverse::fit(m, net, o);
  CHECK(moved.solid);
  CHECK(moved.deviation.within > 0.99);
  Mesh bad = cube;
  bad.f[0] = {0, 2, 3};
  CHECK_THROWS(reverse::fit(m, bad, o));
}

TEST_CASE("Rough ground is not taken for folds, a real edge is") {
  // steps between triangles of 40 degrees and more, everywhere
  const auto k = reverse::contours(ball(50, 30, 0.9), 35, 0);
  CHECK(k.edges.size() < 6);
  const auto e = reverse::contours(sheet(12), 35, 0);
  REQUIRE(e.edges.size() == 2);  // the edge above and the one below
  for (auto& l : e.edges) CHECK((l.front() - l.back()).length() < 1e-9);
}

TEST_CASE("The work can be stopped, and keeps to its memory") {
  const Mesh m = sheet(0);
  int heard = 0;
  CHECK_THROWS(reverse::autoSurface(m, {}, [&](const std::string&) {
    if (++heard > 40) throw GeometryError("cancelled");
  }));
  CHECK(heard == 41);
  reverse::AutoOptions o;
  o.fit.tolerance = 0.0005;  // far closer than the mesh itself
  o.fit.memory = 6e7;
  const auto r = reverse::autoSurface(m, o);
  CHECK(r.valid);
  CHECK(double(r.controlPoints) * 24 < 6e7);
}

TEST_CASE("The figures are measured from the mesh as it was given, not from the mended copy") {
  Mesh m = sheet(0, 30, 120);
  // a doubled fin standing 7 mm up from one edge: the mending takes it away
  const int a = m.f[600][0], b = m.f[600][1], x = int(m.v.size());
  m.v.push_back((m.v[size_t(a)] + m.v[size_t(b)]) * 0.5 + Vec3{0, 0, 7});
  m.f.push_back({a, b, x}), m.f.push_back({a, b, x});
  const Mesh mended = reverse::repair(m, reverse::beforeSurfaces(m));
  CHECK(mended.v.size() < m.v.size());
  reverse::AutoOptions o;
  o.fit.tolerance = 0.2;
  auto r = reverse::autoSurface(mended, o);
  CHECK(r.deviation.max < 2);
  reverse::measure(m, r, 0.2);
  CHECK(r.deviation.max > 5);
  CHECK(r.deviation.max == doctest::Approx(reverse::deviation(m, r.shape, 0.2).max));
  // and the command says so too
  Document d;
  Object thing;
  thing.shape = mesh::toShape(m);
  thing.names = nameFresh(thing.shape, "sheet");
  const ObjectId id = d.add(std::move(thing));
  std::string said;
  CommandSession::runLine(d, "AutoSurface #" + std::to_string(id) + " Tolerance=0.2 Enter", Plane::worldXY(), [&](const std::string& line) { said += line + "\n"; });
  const auto at = said.find("largest ");
  REQUIRE(at != std::string::npos);
  CHECK(std::stod(said.substr(at + 8)) > 5);
}

TEST_CASE("AutoSurface goes to STEP and back as one solid") {
  Document d;
  Object o;
  o.shape = mesh::toShape(sheet(12, 30, 120));
  o.names = nameFresh(o.shape, "plate");
  const ObjectId id = d.add(std::move(o));
  CommandSession::runLine(d, "AutoSurface #" + std::to_string(id) + " Tolerance=0.2 HideMesh=No Enter");
  REQUIRE(d.objectIds().size() == 2);
  const ObjectId made = d.objectIds().back();
  const int faces = count(d.get(made)->shape, TopAbs_FACE);
  CHECK(faces <= 40);
  d.selectOnly({id});
  CommandSession::runLine(d, "Delete");
  const std::string file = tempFile("shilpi_surfaces.step");
  io::exportFile(d, file);
  Document back;
  io::importFile(back, file);
  REQUIRE(back.objectIds().size() == 1);
  const TopoDS_Shape s = back.get(back.objectIds()[0])->shape;
  CHECK(count(s, TopAbs_SOLID) == 1);
  CHECK(count(s, TopAbs_FACE) == faces);
  CHECK(BRepCheck_Analyzer(s).IsValid());
}

namespace {

// A ball with an eye in it: two lids round a narrow slit, and a ball behind it.
Mesh eyed() {
  Mesh m = ball(60, 64);
  for (auto& p : m.v) {
    if (p.x <= 0) continue;
    const double across = std::max(0.0, 1 - (p.y / 34) * (p.y / 34)), z = p.z - 5 * across;
    const double lid = 5 * across * std::exp(-(z * z) / 130), slit = 7 * across * std::exp(-(z * z) / 9);
    p = p * ((60 + lid - slit) / 60);
  }
  return m;
}

// A sheet with a sharp crease that comes to an end in the middle of it.
Mesh creased() {
  Mesh m;
  const int n = 90;
  for (int j = 0; j <= n; ++j)
    for (int i = 0; i <= n; ++i) {
      const double x = 200.0 * i / n - 100, y = 200.0 * j / n - 100, deep = std::max(0.0, -x) * 0.5;
      m.v.push_back({x, y, 0.002 * x * x + deep * std::exp(-std::abs(y) / 30)});
    }
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < n; ++i) {
      const int a = j * (n + 1) + i;
      m.f.push_back({a, a + 1, a + n + 2}), m.f.push_back({a, a + n + 2, a + n + 1});
    }
  return m;
}

}  // namespace

TEST_CASE("An eye with its lids becomes a solid that cuts cleanly") {
  const Mesh m = eyed();
  reverse::AutoOptions o;
  o.fit.tolerance = 0.1;
  const auto r = reverse::autoSurface(m, o);
  REQUIRE(r.solid);
  CHECK(r.valid);
  CHECK(r.folded == 0);
  CHECK(r.crossing == 0);
  CHECK(r.worstKink < 3);
  double over = 0;
  const auto d = reverse::deviation(m, r.shape, 0.1, nullptr, &over);
  CHECK(d.within > 0.98);
  CHECK(over < 1);
  // cut through the slit, along it and across it
  const double whole = geom::volume(r.shape);
  for (const Vec3& across : {Vec3{0, 0, 1}, Vec3{0, 1, 0}, Vec3{0.3, 0.8, 0.52}}) {
    const Vec3 up = across.normalized(), x = up.cross({1, 0.2, 0}).normalized();
    const Plane cut{{0, 1, 5}, x, up.cross(x)};
    const NamedShape two = geom::splitByPlane({r.shape, {}}, cut);
    CHECK(count(two.shape, TopAbs_SOLID) == 2);
    CHECK(BRepCheck_Analyzer(two.shape).IsValid());
    CHECK(geom::volume(two.shape) == doctest::Approx(whole).epsilon(1e-5));
  }
}

TEST_CASE("Where a fold comes to an end the surfaces stay whole") {
  const Mesh m = creased();
  reverse::AutoOptions o;
  o.fit.tolerance = 0.1;
  const auto r = reverse::autoSurface(m, o);
  CHECK(r.valid);
  CHECK(r.folded == 0);
  CHECK(r.crossing == 0);
  CHECK(reverse::deviation(m, r.shape, 0.1).within > 0.98);
}

TEST_CASE("Points beside a narrow wall stay off it, however few the patches") {
  const Mesh m = sheet(12);
  for (int patches : {45, 70, 120}) {
    reverse::LayoutOptions lay;
    lay.patches = patches;
    reverse::FitOptions fit;
    fit.tolerance = 0.1;
    const auto r = reverse::fit(m, reverse::layout(m, lay), fit);
    CHECK(r.solid);
    CHECK(r.folded == 0);
    CHECK(reverse::deviation(m, r.shape, 0.1).within > 0.99);
  }
}

// The scan engine (one net over everything), on made-up shapes.
namespace {
reverse::Result net(const Mesh& m) {
  reverse::AutoOptions how;
  how.engine = reverse::AutoOptions::Engine::New;
  return reverse::autoSurface(m, how);
}
Mesh torus(double R, double r, int n, int k, Vec3 at = {0, 0, 0}) {
  Mesh m;
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < k; ++j) {
      const double a = 2 * kPi * i / n, b = 2 * kPi * j / k;
      m.v.push_back(at + Vec3{(R + r * std::cos(b)) * std::cos(a), (R + r * std::cos(b)) * std::sin(a), r * std::sin(b)});
    }
  auto id = [&](int i, int j) { return (i % n) * k + j % k; };
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < k; ++j) m.f.push_back({id(i, j), id(i + 1, j), id(i + 1, j + 1), id(i, j + 1)});
  return m;
}
// Corners inside the surface where only two patches meet: one of the two turns back on itself there.
int pinched(const TopoDS_Shape& shape) {
  TopTools_IndexedDataMapOfShapeListOfShape faces, edges;
  TopExp::MapShapesAndUniqueAncestors(shape, TopAbs_VERTEX, TopAbs_FACE, faces);
  TopExp::MapShapesAndUniqueAncestors(shape, TopAbs_EDGE, TopAbs_FACE, edges);
  TopTools_IndexedMapOfShape border;
  for (int i = 1; i <= edges.Extent(); ++i)
    if (edges(i).Extent() < 2) TopExp::MapShapes(edges.FindKey(i), TopAbs_VERTEX, border);
  int n = 0;
  for (int i = 1; i <= faces.Extent(); ++i) n += faces(i).Extent() < 3 && !border.Contains(faces.FindKey(i));
  return n;
}
void report(const char* what, const reverse::Result& r) {
  MESSAGE(what << ": " << r.patches << " patches, largest " << r.deviation.max << ", folded " << r.folded << ", kinked " << r.kinked << ", worst " << r.worstKink << ", valid " << r.valid << ", solid " << r.solid);
}
}  // namespace

TEST_CASE("The scan engine lays one smooth net over a rippled sheet") {
  Mesh m;  // as a scan comes: rows and columns, uneven by a little
  const int n = 120;
  std::mt19937 dice(3);
  std::uniform_real_distribution<double> off(-0.7, 0.7);
  for (int j = 0; j <= n; ++j)
    for (int i = 0; i <= n; ++i) {
      const double x = i * 3.0 - 180 + (i && i < n ? off(dice) : 0), y = j * 2.5 - 150 + (j && j < n ? off(dice) : 0);
      m.v.push_back({x, y, relief(x, y)});
    }
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < n; ++i) m.f.push_back({j * (n + 1) + i, j * (n + 1) + i + 1, (j + 1) * (n + 1) + i + 1, (j + 1) * (n + 1) + i});
  const auto r = net(m);
  report("sheet", r);
  CHECK(r.valid);
  CHECK_FALSE(r.solid);
  CHECK(r.folded == 0);
  CHECK(r.deviation.max < 1);
  CHECK(r.kinked < 0.01);
}

TEST_CASE("The scan engine closes a ball and a ring into solids, and keeps two rings apart") {
  const auto ball_ = net(ball(100, 30));
  report("ball", ball_);
  CHECK(ball_.valid);
  CHECK(pinched(ball_.shape) == 0);
  CHECK(ball_.solid);
  CHECK(ball_.folded == 0);
  CHECK(geom::volume(ball_.shape) == doctest::Approx(4.0 / 3 * kPi * 1e6).epsilon(0.005));
  const auto ring = net(torus(100, 30, 96, 32));
  report("ring", ring);
  CHECK(ring.valid);
  CHECK(pinched(ring.shape) == 0);
  CHECK(ring.solid);
  CHECK(ring.folded == 0);
  CHECK(geom::volume(ring.shape) == doctest::Approx(2 * kPi * kPi * 100 * 900).epsilon(0.01));
  Mesh two = torus(100, 30, 96, 32);
  const Mesh other = torus(100, 30, 96, 32, {400, 0, 0});
  const int base = int(two.v.size());
  two.v.insert(two.v.end(), other.v.begin(), other.v.end());
  for (auto f : other.f) two.f.push_back({f.a + base, f.b + base, f.c + base, f.d + base});
  const auto both = net(two);
  report("two rings", both);
  CHECK(both.valid);
  CHECK(both.solid);
  CHECK(geom::volume(both.shape) == doctest::Approx(4 * kPi * kPi * 100 * 900).epsilon(0.01));
}

TEST_CASE("The scan engine takes a small mesh and a flat one") {
  const auto small = net(ball(20, 4));
  report("small", small);
  CHECK(small.valid);
  CHECK(small.solid);
  Mesh flat;
  for (int j = 0; j <= 20; ++j)
    for (int i = 0; i <= 20; ++i) flat.v.push_back({i * 10.0, j * 10.0, 0});
  for (int j = 0; j < 20; ++j)
    for (int i = 0; i < 20; ++i) flat.f.push_back({j * 21 + i, j * 21 + i + 1, (j + 1) * 21 + i + 1, (j + 1) * 21 + i});
  const auto r = net(flat);
  report("flat", r);
  CHECK(r.valid);
  CHECK(r.folded == 0);
  CHECK(r.deviation.max < 0.5);
}

TEST_CASE("The scan engine does not turn a surface back on itself in a narrow slit") {
  Mesh m;  // a lens-shaped groove, deep and narrow towards its ends, as between two eyelids
  const int nx = 240, ny = 160;
  for (int j = 0; j <= ny; ++j)
    for (int i = 0; i <= nx; ++i) {
      const double x = i * 200.0 / nx - 100, y = j * 120.0 / ny - 60;
      const double open = std::max(0.0, 1 - x * x / (70.0 * 70.0)), half = 0.4 + 5 * open;
      m.v.push_back({x, y, -14 * std::sqrt(open) * std::exp(-std::pow(y / half, 4))});
    }
  for (int j = 0; j < ny; ++j)
    for (int i = 0; i < nx; ++i) m.f.push_back({j * (nx + 1) + i, j * (nx + 1) + i + 1, (j + 1) * (nx + 1) + i + 1, (j + 1) * (nx + 1) + i});
  const auto r = net(m);
  report("slit", r);
  CHECK(r.valid);
  CHECK(r.folded == 0);
  CHECK(pinched(r.shape) == 0);
}

TEST_CASE("AutoSurface leaves no mark on a scan where it folds back over itself a little") {
  Mesh m;  // a gently waving sheet, as finely meshed as a scan, with a hairline crease that runs back under itself
  const int n = 190;
  for (int j = 0; j <= n; ++j)
    for (int i = 0; i <= n; ++i) {
      double x = i * 2.0 - n;
      const double y = j * 2.0 - n;
      if (i == n / 2 && std::abs(j - n / 2) < 8) x += 2.1;  // a hair past the points beside it, still on the wave
      m.v.push_back({x, y, 8 * std::sin(x / 30) * std::cos(y / 35)});
    }
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < n; ++i) m.f.push_back({j * (n + 1) + i, j * (n + 1) + i + 1, (j + 1) * (n + 1) + i + 1, (j + 1) * (n + 1) + i});
  REQUIRE(reverse::examine(m).problems() > 0);
  Document d;
  Object o;
  o.shape = mesh::toShape(m);
  ObjectId id = 0;
  {
    Transaction tx(d, "add");
    id = d.add(o);
  }
  std::string said;
  CommandSession::runLine(d, "AutoSurface #" + std::to_string(id) + " Enter", Plane::worldXY(), [&](const std::string& line) { said += line + "\n"; });
  CHECK(said.find("turn back") == std::string::npos);
  // round the crease the surfaces still run with the wave
  int looked = 0;
  double worst = 0;
  for (auto& [key, made] : d.state().objects) {
    if (key == id) continue;
    for (TopExp_Explorer x(made->shape, TopAbs_FACE); x.More(); x.Next()) {
      const Handle(Geom_Surface) s = BRep_Tool::Surface(TopoDS::Face(x.Current()));
      double u0, u1, v0, v1;
      BRepTools::UVBounds(TopoDS::Face(x.Current()), u0, u1, v0, v1);
      for (int a = 0; a <= 12; ++a)
        for (int b = 0; b <= 12; ++b) {
          gp_Pnt p;
          gp_Vec du, dv;
          s->D1(u0 + (u1 - u0) * a / 12, v0 + (v1 - v0) * b / 12, p, du, dv);
          if (std::hypot(p.X(), p.Y()) > 30 || du.Crossed(dv).Magnitude() < 1e-9) continue;
          const Vec3 right = Vec3{-8.0 / 30 * std::cos(p.X() / 30) * std::cos(p.Y() / 35), 8.0 / 35 * std::sin(p.X() / 30) * std::sin(p.Y() / 35), 1}.normalized();
          const gp_Vec is = du.Crossed(dv).Normalized();
          worst = std::max(worst, std::acos(std::min(1.0, std::abs(is.X() * right.x + is.Y() * right.y + is.Z() * right.z))) * 180 / kPi);
          ++looked;
        }
    }
  }
  REQUIRE(looked > 100);
  MESSAGE("crease: worst " << worst << " degrees off");
  CHECK(worst < 15);  // on the hairline itself; a surface that takes the crossing for form stands 60 to 90 degrees off
}

TEST_CASE("AutoSurface puts no crumple round a crumb of rough mesh on a scan") {
  Mesh m;  // the same waving sheet, rough over nine points in the middle
  const int n = 190;
  for (int j = 0; j <= n; ++j)
    for (int i = 0; i <= n; ++i) {
      const double x = i * 2.0 - n, y = j * 2.0 - n;
      double z = 8 * std::sin(x / 30) * std::cos(y / 35);
      const int a = i - n / 2, b = j - n / 2;
      if (std::abs(a) <= 1 && std::abs(b) <= 1) {  // nine points: three of them knocked up or down
        unsigned h = unsigned((a + 2) * 31 + (b + 2) * 7 + 8072) * 2654435761u;
        h ^= h >> 13, h *= 2246822519u, h ^= h >> 16;
        if (h % 3 == 0) z += (double(h % 1000) / 500 - 1) * 3.0;
      }
      m.v.push_back({x, y, z});
    }
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < n; ++i) m.f.push_back({j * (n + 1) + i, j * (n + 1) + i + 1, (j + 1) * (n + 1) + i + 1, (j + 1) * (n + 1) + i});
  Document d;
  Object o;
  o.shape = mesh::toShape(m);
  ObjectId id = 0;
  {
    Transaction tx(d, "add");
    id = d.add(o);
  }
  CommandSession::runLine(d, "AutoSurface #" + std::to_string(id) + " Enter", Plane::worldXY(), [](const std::string&) {});
  int looked = 0;
  double worst = 0;
  for (auto& [key, made] : d.state().objects) {
    if (key == id) continue;
    for (TopExp_Explorer x(made->shape, TopAbs_FACE); x.More(); x.Next()) {
      const Handle(Geom_Surface) s = BRep_Tool::Surface(TopoDS::Face(x.Current()));
      double u0, u1, v0, v1;
      BRepTools::UVBounds(TopoDS::Face(x.Current()), u0, u1, v0, v1);
      for (int a = 0; a <= 100; ++a)
        for (int b = 0; b <= 100; ++b) {
          gp_Pnt p;
          gp_Vec du, dv;
          s->D1(u0 + (u1 - u0) * a / 100, v0 + (v1 - v0) * b / 100, p, du, dv);
          if (std::hypot(p.X(), p.Y()) > 14 || du.Crossed(dv).Magnitude() < 1e-9) continue;
          const Vec3 right = Vec3{-8.0 / 30 * std::cos(p.X() / 30) * std::cos(p.Y() / 35), 8.0 / 35 * std::sin(p.X() / 30) * std::sin(p.Y() / 35), 1}.normalized();
          const gp_Vec is = du.Crossed(dv).Normalized();
          worst = std::max(worst, std::acos(std::min(1.0, std::abs(is.X() * right.x + is.Y() * right.y + is.Z() * right.z))) * 180 / kPi);
          ++looked;
        }
    }
  }
  REQUIRE(looked > 100);
  MESSAGE("crumb: worst " << worst << " degrees off");
  CHECK(worst < 45);  // the crumb is there to be followed; fitted to its flat faces one by one it stands over 60 degrees off
}

TEST_CASE("Wrap finds a surface that folds over gently, a step at a time") {
  namespace wrap = reverse::wrap;
  wrap::Nets N;  // one patch, rolled over through a half circle: no two places a step apart differ by much
  N.cells = 10;
  const int n = N.cells + 3;
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < n; ++i) {
      const double a = kPi * i / (n - 1);
      N.c.push_back({100 * std::sin(a), 10.0 * j, 100 - 100 * std::cos(a)});
    }
  std::vector<int> cells;
  CHECK_FALSE(wrap::foldedCells(N, 0, nullptr, cells));
  CHECK(cells.empty());  // by the surface alone there is nothing to see
  const std::vector<Vec3> mesh(100, Vec3{0, 0, 1});  // but the mesh faces up all over
  CHECK_FALSE(wrap::foldedCells(N, 0, mesh.data(), cells));
  REQUIRE_FALSE(cells.empty());
  for (int c : cells) CHECK(c % 10 >= 4);  // from where it has turned past 75 degrees
  const std::vector<Vec3> unknown(100);
  wrap::foldedCells(N, 0, unknown.data(), cells);
  CHECK(cells.empty());
}

TEST_CASE("Wrap runs an open border straight through a corner of three patches") {
  namespace wrap = reverse::wrap;
  reverse::Soup s;  // a low dome with ripples, its rim an uneven circle
  const int rings = 140, around = 360;
  for (int j = 0; j <= rings; ++j)
    for (int i = 0; i < around; ++i) {
      const double r = 300.0 * (j + 1) / (rings + 1), a = 2 * kPi * i / around;
      s.v.push_back({r * std::cos(a), r * std::sin(a) * .7, 60 * (1 - r * r / 90000) + 6 * std::sin(r / 25) * std::cos(3 * a)});
    }
  for (int j = 0; j < rings; ++j)
    for (int i = 0; i < around; ++i) {
      const int a = j * around + i, b = j * around + (i + 1) % around, c = a + around, d = b + around;
      s.t.push_back({a, c, d});
      s.t.push_back({a, d, b});
    }
  s.v.push_back({0, 0, 60});  // the middle is filled
  for (int i = 0; i < around; ++i) s.t.push_back({int(s.v.size()) - 1, i, (i + 1) % around});
  wrap::Even e = wrap::evenMesh(s, {});
  wrap::setSizes(e, 12, 60, .4, 1);
  const wrap::Layout L = [&] {
    wrap::Layout l = wrap::coarsen(e, {});
    wrap::relax(e, l, {});
    return l;
  }();
  const wrap::Nets N = wrap::solve(e, L, 10, 1e-3, {});
  int three = 0;
  double worst = 0;
  for (std::size_t v = 0; v < std::size_t(L.corners); ++v) {
    if (!L.open[v] || L.fan[v].size() < 3) continue;
    const auto [f0, c0] = L.fan[v].front();
    const auto [f1, c1] = L.fan[v].back();
    double u, w;
    wrap::fromLocal(c0, 0, 0, u, w);
    const Vec3 at = wrap::onNet(N, f0, u, w);
    wrap::fromLocal(c0, .03, 0, u, w);
    const Vec3 one = (wrap::onNet(N, f0, u, w) - at).normalized();
    wrap::fromLocal(c1, 0, .03, u, w);
    const Vec3 two = (wrap::onNet(N, f1, u, w) - at).normalized();
    worst = std::max(worst, 180 - std::acos(std::clamp(one.dot(two), -1.0, 1.0)) * 180 / kPi);
    ++three;
  }
  MESSAGE(three << " border corners of three or more, worst bend " << worst << " degrees");
  REQUIRE(three > 0);
  CHECK(worst < 4);  // left to itself it bends by nine
}

TEST_CASE("Wrap takes a slight edge beside a flat face straight") {
  namespace wrap = reverse::wrap;
  reverse::Soup s;  // a flat wall of a few tall faces, and above it a curved face that leaves it at seven degrees
  const int along = 150, fine = 40;
  const double step = 14, lean = std::tan(7 * kPi / 180);
  std::vector<double> rows{-240, -160, -80};
  for (int j = 0; j <= fine; ++j) rows.push_back(j * 8.0);
  for (double z : rows)
    for (int i = 0; i <= along; ++i) s.v.push_back({z <= 0 ? 0 : -z * lean - z * z / 3000, i * step, z});
  for (int j = 0; j + 1 < int(rows.size()); ++j)
    for (int i = 0; i < along; ++i) {
      const int a = j * (along + 1) + i, b = a + 1, c = a + along + 1, d = c + 1;
      s.t.push_back({a, b, d});
      s.t.push_back({a, d, c});
    }
  // how far the surfaces stand off the wall below the edge, and the edge's points found
  auto fit = [&](bool heeded, int& found, int& astray) {
    wrap::Even e = wrap::evenMesh(s, {});
    found = astray = 0;
    for (std::size_t i = 0; i < e.p.size(); ++i)
      if (e.crease[i] == 1) ++found, astray += std::abs(e.p[i].z) > 1;
    if (!heeded) e.crease.assign(e.p.size(), 0), e.rounded.clear();
    wrap::setSizes(e, 40, 250, .4, 1);
    wrap::Layout L = wrap::coarsen(e, {});
    wrap::relax(e, L, {});
    wrap::straighten(e);
    const wrap::Nets N = wrap::solve(e, L, 10, 1e-3, {});
    double worst = 0;
    for (int f = 0; f < int(L.p.size()); ++f)
      for (int a = 0; a <= 20; ++a)
        for (int b = 0; b <= 20; ++b) {
          const Vec3 q = wrap::onNet(N, f, a / 20.0, b / 20.0);
          if (q.z < -10 && q.z > -200 && q.y > 150 && q.y < 1950) worst = std::max(worst, std::abs(q.x));
        }
    return worst;
  };
  int found = 0, astray = 0;
  const double with = fit(true, found, astray);
  CHECK(found > 100);
  CHECK(astray == 0);
  int f2 = 0, a2 = 0;
  const double without = fit(false, f2, a2);
  MESSAGE("edge points " << found << "; wall stood off by " << with << " mm, " << without << " mm when not heeded");
  CHECK(with < 0.6 * without);
}

TEST_CASE("Wrap mends a place where its surfaces have left the mesh") {
  namespace wrap = reverse::wrap;
  reverse::Soup s;  // a sheet with broad waves
  const int side = 160;
  for (int j = 0; j <= side; ++j)
    for (int i = 0; i <= side; ++i) s.v.push_back({i * 5.0, j * 5.0, 60 * std::sin(i / 20.0) * std::cos(j / 25.0)});
  for (int j = 0; j < side; ++j)
    for (int i = 0; i < side; ++i) {
      const int a = j * (side + 1) + i, b = a + 1, c = a + side + 1, d = c + 1;
      s.t.push_back({a, b, d});
      s.t.push_back({a, d, c});
    }
  wrap::Even e = wrap::evenMesh(s, {});
  wrap::setSizes(e, 20, 100, .4, 1);
  wrap::Layout L = wrap::coarsen(e, {});
  wrap::relax(e, L, {});
  // some points are given places that are not theirs: those of points well away from them
  std::size_t moved = 0;
  const std::vector<wrap::Spot> own = L.at;
  for (std::size_t i = 0; i < e.p.size(); ++i) {
    if ((e.p[i] - Vec3{400, 400, e.p[i].z}).length() >= 25) continue;
    std::size_t far = 0;
    for (std::size_t j = 0; j < e.p.size(); ++j)
      if (std::hypot(e.p[j].x - e.p[i].x - 60, e.p[j].y - e.p[i].y) < std::hypot(e.p[far].x - e.p[i].x - 60, e.p[far].y - e.p[i].y)) far = j;
    L.at[i] = own[far], ++moved;
  }
  REQUIRE(moved > 50);
  const double tolerance = .1;
  const wrap::Nets rough = wrap::solve(e, L, 10, 1e-3, {});
  const std::size_t before = wrap::spoiled(e, L, rough, tolerance).points;
  const wrap::Nets mended = wrap::solve(e, L, 10, 1e-3, {}, wrap::Last{tolerance, {}});
  const std::size_t after = wrap::spoiled(e, L, mended, tolerance).points;
  MESSAGE(moved << " points moved; " << before << " left off before mending, " << after << " after");
  CHECK(before > 100);
  CHECK(after * 20 < before);
  CHECK(mended.stray.size() <= 1);
}

TEST_CASE("Wrap gives a narrow ridge finer cells, with no gap or kink beside the patches that keep theirs") {
  namespace wrap = reverse::wrap;
  reverse::Soup s;  // a sheet with a broad swell, and a narrow ridge crossing it aslant
  const int side = 160;
  const double slant = .5;
  auto off = [&](double x, double y) { return (y - 250 - slant * x) / std::sqrt(1 + slant * slant); };  // from the ridge
  for (int j = 0; j <= side; ++j)
    for (int i = 0; i <= side; ++i) {
      const double x = i * 5.0, y = j * 5.0, d = off(x, y);
      s.v.push_back({x, y, 60 * std::sin(x / 250) * std::cos(y / 300) + 5 * std::exp(-d * d / (2 * 5.0 * 5.0))});
    }
  for (int j = 0; j < side; ++j)
    for (int i = 0; i < side; ++i) {
      const int a = j * (side + 1) + i, b = a + 1, c = a + side + 1, d = c + 1;
      s.t.push_back({a, b, d});
      s.t.push_back({a, d, c});
    }
  wrap::Even e = wrap::evenMesh(s, {});
  wrap::setSizes(e, 90, 100, .4, 1);  // patches too large for the ridge, whatever else
  wrap::Layout L = wrap::coarsen(e, {});
  wrap::relax(e, L, {});
  const double tolerance = .1;
  wrap::Nets N = wrap::solve(e, L, 10, 1e-3, {});
  // how far the surfaces stand from the mesh over the ridge: the farthest point and the mean of all
  auto stands = [&](const wrap::Nets& net) {
    double worst = 0, sum = 0;
    std::size_t count = 0;
    for (std::size_t i = 0; i < e.p.size(); ++i) {
      const Vec3& p = e.p[i];
      if (std::abs(off(p.x, p.y)) > 30 || p.x < 100 || p.x > 700 || p.y < 100 || p.y > 700) continue;
      double away = 0;
      wrap::closest(L, net, p, L.at[i], &away);
      worst = std::max(worst, away), sum += away, ++count;
    }
    REQUIRE(count > 500);
    return std::pair{worst, sum / double(count)};
  };
  const auto before = stands(N);
  const wrap::Nets was = N;
  const std::vector<Vec3>& had = was.c;
  const int finest = wrap::finer(e, L, N, 1e-3, tolerance, {});
  const auto after = stands(N);
  MESSAGE(finest << " of " << L.p.size() << " patches finer; over the ridge the mean went from " << before.second << " to " << after.second << ", the farthest from "
                 << before.first << " to " << after.first);
  REQUIRE(finest > 0);
  CHECK(finest < int(L.p.size()));
  CHECK(after.second * 2 < before.second);
  CHECK(after.first < before.first);
  // patches that were not made finer have not moved at all
  std::size_t moved = 0, beside = 0;
  for (int f = 0; f < int(L.p.size()); ++f)
    if (N.along(f) == 10)
      for (std::size_t i = 0; i < 13 * 13; ++i) moved += (N.of(f)[i] - had[std::size_t(f) * 13 * 13 + i]).length() > 0;
  CHECK(moved == 0);
  // and where a finer patch meets one that was not, the two share their edge and run on into each other
  double gap = 0, kink = 0, added = 0;  // the angle there, and how much of it is new
  for (int f = 0; f < int(L.p.size()); ++f)
    for (int side4 = 0; side4 < 4; ++side4) {
      const int g = L.p[std::size_t(f)].nb[std::size_t(side4)];
      if (g < 0 || N.along(f) <= N.along(g)) continue;
      ++beside;
      for (int q = 0; q <= 40; ++q) {
        double u, v, u2, v2;
        wrap::fromLocal(side4, q / 40.0, 0, u, v);
        wrap::fromLocal(L.p[std::size_t(f)].ns[std::size_t(side4)], 1 - q / 40.0, 0, u2, v2);
        Vec3 a, b, c, d;
        gap = std::max(gap, (wrap::onNet(N, f, u, v, &a, &b) - wrap::onNet(N, g, u2, v2, &c, &d)).length());
        auto angle = [&] { return std::acos(std::clamp(a.cross(b).normalized().dot(c.cross(d).normalized()), -1.0, 1.0)) * 180 / kPi; };
        const double now = angle();
        wrap::onNet(was, f, u, v, &a, &b), wrap::onNet(was, g, u2, v2, &c, &d);
        kink = std::max(kink, now), added = std::max(added, now - angle());
      }
    }
  REQUIRE(beside > 0);
  CHECK(gap < 1e-9);
  MESSAGE(beside << " sides between finer and other patches: angle up to " << kink << " degrees, " << added << " of it new");
  CHECK(added < .05);
  // the surfaces made of it are sound
  reverse::AutoOptions how;
  how.layout.patches = 90, how.layout.follow = 0;  // all alike and too large for the ridge, so that some are made finer
  const auto r = wrap::surfaces(s, how, tolerance, {});
  CHECK(r.valid);
  CHECK(r.folded == 0);
  CHECK(std::any_of(r.notes.begin(), r.notes.end(), [](const std::string& n) { return n.find("finer control points") != std::string::npos; }));
  MESSAGE(r.patches << " patches, " << r.controlPoints << " control points");
  for (const auto& n : r.notes) MESSAGE(n);
}
