// What each edge line of an object is, and the finer meshes of Rendered views.
#include <akriti/commands.hpp>
#include <akriti/tessellate.hpp>

#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <map>

using namespace ak;

namespace {
TopoDS_Shape made(const std::string& line) {
  static Document d;
  const auto ids = CommandSession::runLine(d, line);
  REQUIRE_MESSAGE(!ids.empty(), line);
  return d.get(ids.back())->shape;
}
std::map<LineKind, int> kinds(const DisplayMesh& m) {
  std::map<LineKind, int> n;
  for (auto k : m.edgeKind) ++n[k];
  return n;
}
DisplayMesh fineOf(const TopoDS_Shape& s, double off = 0.05) {
  TessellationOptions t;
  t.fine = true, t.linearDeflection = off;
  return tessellate(s, t);
}
}  // namespace

TEST_CASE("Every edge knows what it is to the faces round it") {
  for (const bool fine : {false, true}) {
    CAPTURE(fine);
    auto of = [&](const TopoDS_Shape& s) { return kinds(fine ? fineOf(s) : tessellate(s)); };
    auto box = of(made("Box 0,0,0 10,10 10"));
    CHECK(box[LineKind::Sharp] == 12);
    CHECK(box.size() == 1);
    auto cyl = of(made("Cylinder 0,0,0 10 20"));
    CHECK(cyl[LineKind::Sharp] == 2);
    CHECK(cyl[LineKind::Seam] == 1);
    CHECK(cyl[LineKind::Naked] == 0);
    auto sheet = of(made("Plane 0,0,0 10,10"));
    CHECK(sheet[LineKind::Naked] == 4);
    CHECK(sheet.size() == 1);
    auto curve = of(made("Circle 0,0,0 10"));
    CHECK(curve[LineKind::Curve] == 1);
  }
}

TEST_CASE("Edges where faces run on into each other are smooth") {
  Document d;
  const auto id = CommandSession::runLine(d, "Box 0,0,0 40,40 40")[0];
  CommandSession::runLine(d, "FilletEdge #" + std::to_string(id) + ".e1 enter 5");
  const TopoDS_Shape shape = d.get(d.objectIds().back())->shape;
  auto n = kinds(tessellate(shape));
  CHECK(n[LineKind::Smooth] == 2);
  CHECK(n[LineKind::Naked] == 0);

  // In a fine mesh the two sides of such an edge have the same normals, so that no line shows.
  const auto m = fineOf(shape);
  std::map<std::tuple<long, long, long>, std::vector<Vec3>> at;
  const std::size_t count = m.positions.size() / 3;
  for (std::size_t i = 0; i < count; ++i)
    at[{std::lround(m.positions[3 * i] * 1000), std::lround(m.positions[3 * i + 1] * 1000), std::lround(m.positions[3 * i + 2] * 1000)}].push_back(
        {m.normals[3 * i], m.normals[3 * i + 1], m.normals[3 * i + 2]});
  int shared = 0;
  for (auto& [p, all] : at) {
    bool same = false;
    for (std::size_t i = 0; i < all.size(); ++i)
      for (std::size_t j = 0; j < i; ++j) {
        const double c = all[i].dot(all[j]);
        CHECK((c > 0.99999 || c < 0.8));   // the same, or a real corner
        same = same || c > 0.99999;
      }
    shared += same;
  }
  CHECK(shared >= 4);
}

TEST_CASE("Fine meshes have the surface's own normals and lie closer to it") {
  const auto ball = made("Sphere 0,0,0 100");
  CHECK(isRound(ball));
  CHECK(!isRound(made("Box 0,0,0 10,10 10")));
  const auto usual = tessellate(ball), fine = fineOf(ball, 0.02);
  CHECK(fine.triangleCount() > usual.triangleCount() * 4);
  double worst = 0;
  for (std::size_t i = 0; i < fine.positions.size() / 3; ++i) {
    const Vec3 p{fine.positions[3 * i], fine.positions[3 * i + 1], fine.positions[3 * i + 2]}, n{fine.normals[3 * i], fine.normals[3 * i + 1], fine.normals[3 * i + 2]};
    worst = std::max(worst, 1 - p.normalized().dot(n));
  }
  CHECK(worst < 1e-5);
}

TEST_CASE("Polygon meshes are shaded smoothly in fine meshes, but for their sharp edges") {
  Document d;
  const auto ball = CommandSession::runLine(d, "MeshSphere 0,0,0 50")[0], box = CommandSession::runLine(d, "MeshBox 100,0,0 150,50 50")[0];
  const auto m = fineOf(d.get(ball)->shape);
  double worst = 0;
  for (std::size_t i = 0; i < m.positions.size() / 3; ++i) {
    const Vec3 p{m.positions[3 * i], m.positions[3 * i + 1], m.positions[3 * i + 2]}, n{m.normals[3 * i], m.normals[3 * i + 1], m.normals[3 * i + 2]};
    worst = std::max(worst, 1 - p.normalized().dot(n));
  }
  CHECK(worst < 0.02);
  auto k = kinds(m);
  CHECK(k[LineKind::Naked] == 0);
  CHECK(k[LineKind::Wire] > 100);
  const auto b = fineOf(d.get(box)->shape);
  for (std::size_t i = 0; i < b.normals.size() / 3; ++i) {   // straight out of its sides
    const double x = std::abs(b.normals[3 * i]), y = std::abs(b.normals[3 * i + 1]), z = std::abs(b.normals[3 * i + 2]);
    CHECK(std::max({x, y, z}) > 0.9999);
  }
  auto q = kinds(b);
  CHECK(q[LineKind::Sharp] >= 12);
}
