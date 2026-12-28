#include <akriti/sculpt/bridge.hpp>
#include <akriti/sculpt/session.hpp>

#include "../tools/sculpt_bench/shapes.hpp"

#include <akriti/commands.hpp>
#include <akriti/document.hpp>

#include <doctest.h>

#include <cmath>

using namespace ak;
namespace sc = ak::sculpt;

namespace {

sc::TriMesh ball(int levels, float R) {
  sc::TriMesh m;
  const float t = 1.6180339f;
  const sc::V3 v[12] = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t}, {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
  const int f[20][3] = {{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
                        {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
  for (auto& p : v) m.v.push_back(p.normalized() * R);
  for (auto& x : f) m.t.push_back({x[0], x[1], x[2]});
  for (int i = 0; i < levels; ++i) {
    sc::divide(m, false);
    for (auto& p : m.v) p = p.normalized() * R;
  }
  return m;
}

// One stroke across the top of a ball.
void stroke(sc::Session& s, sc::Brush brush, const sc::Detail& detail = {}, const sc::Symmetry& sym = {}) {
  sc::BrushSettings b;
  b.brush = brush, b.radius = 30, b.intensity = 0.5f;
  s.beginStroke(b, sym, detail);
  for (int i = 0; i < 8; ++i) {
    const sc::V3 from{-20.0f + float(i) * 6, 8, 400};
    sc::Hit h;
    if (!s.raycast(from, {0, 0, -1}, h)) continue;
    sc::Dab d;
    d.centre = h.point, d.view = {0, 0, 1}, d.up = {0, 1, 0};
    d.drag = brush == sc::Brush::Move ? sc::V3{0, float(i), float(i)} : sc::V3{5, 0, 1};
    s.dab(d);
  }
  s.endStroke();
}

float furthest(const sc::TriMesh& a, const sc::TriMesh& b) {
  float d = 0;
  for (std::size_t i = 0; i < a.v.size() && i < b.v.size(); ++i) d = std::max(d, (a.v[i] - b.v[i]).length());
  return d;
}

}  // namespace

TEST_CASE("sculpt: every brush changes the mesh, keeps it closed and can be undone") {
  const sc::TriMesh m = ball(4, 100);
  for (int k = 0; k < int(sc::Brush::Count); ++k) {
    CAPTURE(sc::brushName(sc::Brush(k)));
    sc::Session s(m);
    stroke(s, sc::Brush(k));
    const auto out = s.mesh();
    CHECK(sc::report(out).closed());
    if (sc::Brush(k) == sc::Brush::Mask) {
      CHECK(!out.mask.empty());
      CHECK(furthest(out, m) == 0);
    } else {
      CHECK(furthest(out, m) > 0.3f);
    }
    REQUIRE(s.undo());
    CHECK(furthest(s.mesh(), m) == 0);
    REQUIRE(s.redo());
    CHECK(furthest(s.mesh(), out) == 0);
  }
}

TEST_CASE("sculpt: symmetry mirrors the stroke, and held points stay") {
  const sc::TriMesh m = ball(4, 100);
  sc::Symmetry sym;
  sym.x = true;
  sc::Session s(m);
  sc::BrushSettings b;
  b.radius = 25, b.intensity = 1;
  s.beginStroke(b, sym, {});
  sc::Dab d;
  d.centre = sc::V3{40, 0, 91.65f}, d.view = {0, 0, 1};
  s.dab(d);
  s.endStroke();
  float left = 0, right = 0;
  const auto out = s.mesh();
  for (std::size_t i = 0; i < m.v.size(); ++i) {
    const float moved = (out.v[i] - m.v[i]).length();
    (out.v[i].x < 0 ? left : right) += moved;
  }
  CHECK(right > 1);
  CHECK(left == doctest::Approx(right).epsilon(0.05));
  s.fillMask(1);
  const auto before = s.mesh();
  stroke(s, sc::Brush::Standard);
  CHECK(furthest(s.mesh(), before) == 0);
}

TEST_CASE("sculpt: Sculptris Pro adds detail under the brush and undo takes it back") {
  const sc::TriMesh m = ball(3, 100);
  for (auto brush : {sc::Brush::Standard, sc::Brush::SnakeHook, sc::Brush::Move, sc::Brush::DamStandard}) {
    CAPTURE(sc::brushName(brush));
    sc::Session s(m);
    sc::Detail det;
    det.on = true, det.edge = 4;
    stroke(s, brush, det);
    stroke(s, brush, det);
    const auto out = s.mesh();
    CHECK(out.t.size() > m.t.size() * 3 / 2);
    CHECK(sc::report(out).closed());
    CHECK(sc::report(out).parts == 1);
    CHECK(!s.sameTopology());
    REQUIRE(s.undo());
    REQUIRE(s.undo());
    const auto back = s.mesh();
    CHECK(s.sameTopology());
    CHECK(back.t.size() == m.t.size());
    CHECK(sc::report(back).closed());
    CHECK(sc::volume(back) == doctest::Approx(sc::volume(m)));
    REQUIRE(s.redo());
    REQUIRE(s.redo());
    CHECK(s.mesh().t.size() == out.t.size());
  }
}

TEST_CASE("sculpt: DynaMesh joins overlapping parts into one closed form of quads") {
  sc::TriMesh a = ball(4, 100), b = ball(4, 60);
  for (auto& p : b.v) p += sc::V3{110, 0, 0};
  sc::DynaMeshOptions o;
  o.resolution = 96;
  const auto out = sc::dynamesh(sc::join({&a, &b}), o);
  const auto r = sc::report(out);
  CHECK(r.closed());
  CHECK(r.parts == 1);
  CHECK(r.quads * 2 == r.triangles);
  CHECK(r.volume < sc::volume(a) + sc::volume(b));
  CHECK(r.volume > sc::volume(a));
  // A hole is closed on the way when that is asked for, and stays a hole when not.
  sc::TriMesh open = ball(4, 100);
  open.t.resize(open.t.size() - 40);
  const auto still = sc::report(sc::dynamesh(open, o));
  CHECK(still.holes == sc::report(open).holes);
  CHECK(still.badEdges == 0);
  o.closeHoles = true;
  const auto shut = sc::report(sc::dynamesh(open, o));
  CHECK(shut.closed());
  CHECK(shut.volume == doctest::Approx(sc::volume(ball(4, 100))).epsilon(0.03));
}

TEST_CASE("sculpt: DynaMesh keeps sharp edges, open rims and fine detail where they are") {
  sc::DynaMeshOptions o;
  for (int res : {64, 160}) {
    CAPTURE(res);
    o.resolution = res;
    const sc::TriMesh part = shapes::bracket(20);
    const float cell = 118.0f / float(res);
    const auto out = sc::dynamesh(part, o);
    CHECK(sc::report(out).closed());
    CHECK(sc::report(out).parts == 1);
    CHECK(shapes::off(shapes::onSharpEdges(part, 30), out).most < 0.05 * cell);
    CHECK(shapes::off(part.v, out).most < 0.05 * cell);
    CHECK(sc::volume(out) == doctest::Approx(sc::volume(part)).epsilon(0.001));
  }
  o.resolution = 160;
  const sc::TriMesh leaf = shapes::leaf(150);
  const auto thin = sc::dynamesh(leaf, o);
  CHECK(sc::boundaryLoops(thin).size() == 1);
  CHECK(sc::report(thin).badEdges == 0);
  CHECK(shapes::off(shapes::onRims(leaf), shapes::rimsAsFaces(thin)).most < 0.15 * 200 / 160);
  CHECK(shapes::off(leaf.v, thin).most < 0.2);

  // Again and again does not wear the form down.
  const sc::TriMesh ball = shapes::roughBall(6);
  sc::TriMesh m = sc::dynamesh(ball, o);
  const double once = shapes::off(ball.v, m).mean;
  for (int i = 0; i < 4; ++i) m = sc::dynamesh(m, o);
  CHECK(once < 0.045);
  CHECK(shapes::off(ball.v, m).mean < once * 1.35);
  // More faces where they are needed bring it closer.
  o.detail = sc::extraDetail(100);
  CHECK(shapes::off(ball.v, sc::dynamesh(ball, o)).mean < once * 0.75);
}

TEST_CASE("sculpt: polygroups and creases go through every tool") {
  sc::TriMesh m = shapes::bracket(12);
  m.group.assign(m.t.size(), 0);
  for (std::size_t i = 0; i < m.t.size(); ++i) {
    const auto n = sc::faceVector(m, int(i)).normalized();
    m.group[i] = std::uint16_t(1 + std::lround((n.x + 1) * 3) * 40 + std::lround((n.y + 1) * 3) * 7 + std::lround((n.z + 1) * 3));
  }
  CHECK(sc::creaseByAngle(m, 30) > 100);
  auto areas = [](const sc::TriMesh& x) {
    std::map<int, double> a;
    for (std::size_t i = 0; i < x.t.size(); ++i) a[x.groupAt(i)] += sc::faceVector(x, int(i)).length() / 2;
    return a;
  };
  auto creased = [](const sc::TriMesh& x) {
    double sum = 0;
    for (std::size_t i = 0; i < x.t.size(); ++i)
      for (int k = 0; k < 3; ++k)
        if (x.creased(i, k)) sum += (x.v[std::size_t(x.t[i][k])] - x.v[std::size_t(x.t[i][(k + 1) % 3])]).length() / 2;
    return sum;
  };
  const auto was = areas(m);
  const double length = creased(m);
  sc::TriMesh fine = m;
  sc::divide(fine, true);
  sc::DynaMeshOptions o;
  o.resolution = 96;
  sc::DecimateOptions d;
  d.target = fine.t.size() / 10;
  sc::RemeshOptions z;
  z.target = 6000;
  const std::pair<const char*, sc::TriMesh> made[] = {{"divide", fine}, {"DynaMesh", sc::dynamesh(m, o)}, {"decimate", sc::decimate(fine, d)}, {"ZRemesher", sc::remesh(fine, z)}};
  for (auto& [name, x] : made) {
    CAPTURE(name);
    const auto now = areas(x);
    REQUIRE(now.size() == was.size());
    for (auto& [g, a] : was) CHECK(now.at(g) == doctest::Approx(a).epsilon(0.005));
    CHECK(creased(x) == doctest::Approx(length).epsilon(0.005));
    CHECK(sc::report(x).closed());
  }
}

TEST_CASE("sculpt: levels keep fine detail while the coarse form is changed, and undo is exact") {
  sc::DynaMeshOptions o;
  o.resolution = 32;
  const sc::TriMesh base = sc::dynamesh(ball(4, 100), o);
  sc::Session s(base);
  REQUIRE(s.divide());
  REQUIRE(s.divide());
  CHECK(s.levels() == 3);
  CHECK(s.level() == 3);
  CHECK(s.triangles() == base.t.size() * 16);
  CHECK(sc::report(s.mesh()).quads == base.t.size() * 8);
  stroke(s, sc::Brush::DamStandard);
  const sc::TriMesh fine = s.mesh();

  // Down and up again: the same numbers.
  REQUIRE(s.goTo(1));
  CHECK(s.triangles() == base.t.size());
  CHECK(s.finest().v == fine.v);
  REQUIRE(s.goTo(3));
  CHECK(s.mesh().v == fine.v);
  CHECK(s.mesh().t == fine.t);

  // A pull on the coarse form takes the groove along, and what it did not reach is not touched.
  REQUIRE(s.goTo(1));
  stroke(s, sc::Brush::Move);
  REQUIRE(s.goTo(3));
  const sc::TriMesh pulled = s.mesh();
  CHECK(furthest(pulled, fine) > 3);
  std::size_t still = 0;
  for (std::size_t i = 0; i < fine.v.size(); ++i) still += pulled.v[i] == fine.v[i];
  CHECK(still > fine.v.size() / 2);
  CHECK(s.divide());
  CHECK(s.undo());

  while (s.undoDepth()) REQUIRE(s.undo());
  CHECK(s.levels() == 1);
  CHECK(s.mesh().v == base.v);
  while (s.redoDepth()) REQUIRE(s.redo());
  CHECK(s.levels() == 4);
  REQUIRE(s.undo());
  CHECK(s.mesh().v == pulled.v);
  REQUIRE(s.goTo(2));
  REQUIRE(s.deleteLower());
  CHECK(s.level() == 1);
  REQUIRE(s.deleteHigher());
  CHECK(s.levels() == 1);
  REQUIRE(s.undo());
  REQUIRE(s.undo());
  CHECK(s.level() == 2);
  CHECK(s.levels() == 3);

  // A whole form turned over takes its detail with it.
  const sc::TriMesh rough = shapes::roughBall(6);
  sc::Session r(rough);
  o.resolution = 48;
  r.replaceAndRelevel(sc::dynamesh(rough, o));
  CHECK(r.levels() == 3);
  CHECK(r.triangles() > rough.t.size() / 2);
  CHECK(shapes::off(rough.v, r.mesh()).mean < 0.06);
  CHECK(sc::report(r.mesh()).closed());
  REQUIRE(r.undo());
  CHECK(r.levels() == 1);
  CHECK(r.mesh().v == rough.v);
}

TEST_CASE("sculpt: decimation, remeshing, holes and welding") {
  const sc::TriMesh m = ball(5, 100);
  sc::DecimateOptions d;
  d.target = m.t.size() / 8;
  const auto few = sc::decimate(m, d);
  CHECK(few.t.size() <= d.target);
  CHECK(sc::report(few).closed());
  CHECK(sc::volume(few) == doctest::Approx(sc::volume(m)).epsilon(0.02));

  sc::RemeshOptions z;
  z.target = 3000;
  const auto even = sc::remesh(m, z);
  CHECK(sc::report(even).closed());
  CHECK(even.t.size() > 2000);
  CHECK(even.t.size() < 4500);
  CHECK(sc::report(even).quads > even.t.size() / 4);
  CHECK(sc::volume(even) == doctest::Approx(sc::volume(m)).epsilon(0.03));

  sc::TriMesh cut = m;
  std::erase_if(cut.t, [&](const sc::Tri& f) { return cut.v[std::size_t(f[0])].z > 70; });
  sc::removeDegenerate(cut);
  REQUIRE(sc::boundaryLoops(cut).size() == 1);
  CHECK(sc::closeHoles(cut) == 1);
  CHECK(sc::report(cut).closed());

  sc::TriMesh loose;
  for (auto& f : m.t) {
    const int k = int(loose.v.size());
    for (int i = 0; i < 3; ++i) loose.v.push_back(m.v[std::size_t(f[i])]);
    loose.t.push_back({k, k + 1, k + 2});
  }
  sc::cleanUp(loose);
  CHECK(loose.v.size() == m.v.size());
  CHECK(sc::report(loose).closed());
}

TEST_CASE("sculpt: a mesh goes out as it came in, quads and seams included") {
  const Mesh box = mesh::box(Plane{}, 10, 20, 30, 4, 4, 4);
  std::vector<int> pointOf;
  const auto t = sc::fromMesh(box, {0, 0, 0}, &pointOf);
  CHECK(sc::report(t).closed());
  CHECK(sc::report(t).quads == box.f.size());
  CHECK(sc::toMesh(t, {0, 0, 0}).f.size() == box.f.size());
  auto now = t.v;
  now[0] += sc::V3{1, 1, 1};
  const Mesh moved = sc::moved(box, t, now, pointOf, {0, 0, 0});
  CHECK(moved.f == box.f);
  CHECK(moved.v.size() == box.v.size());
  CHECK(moved.v != box.v);
}

TEST_CASE("sculpt: the whole-mesh tools are commands too") {
  Document doc;
  CommandSession::runLine(doc, "MeshSphere 0,0,0 50");
  CommandSession::runLine(doc, "MeshSphere 40,0,0 30");
  REQUIRE(doc.objectCount() == 2);
  doc.selectOnly(doc.objectIds());
  CommandSession::runLine(doc, "DynaMesh Resolution=64");
  CHECK(doc.objectCount() == 1);
  auto only = [&] { return mesh::of(doc.get(doc.objectIds().front())->shape); };
  CHECK(mesh::closed(*only()));
  const std::size_t quads = only()->f.size();
  doc.selectOnly(doc.objectIds());
  CommandSession::runLine(doc, "ZRemesher TargetFaces=800");
  CHECK(only()->f.size() < quads);
  CHECK(mesh::closed(*only()));
  const std::size_t before = only()->f.size();
  doc.selectOnly(doc.objectIds());
  CommandSession::runLine(doc, "DivideMesh");
  CHECK(only()->f.size() > before * 3);
  doc.selectOnly(doc.objectIds());
  CommandSession::runLine(doc, "DecimationMaster Percent=10");
  CHECK(only()->f.size() < before);
}

TEST_CASE("sculpt: thickness, offset, cut, cap and triangle count") {
  using namespace ak::sculpt;
  TriMesh s;
  {
    const int N = 48;
    for (int j = 0; j <= N; ++j)
      for (int i = 0; i < N; ++i) {
        const float a = 6.2831853f * float(i) / N, b = 3.14159265f * (0.02f + 0.96f * float(j) / N);
        s.v.push_back({50 * std::sin(b) * std::cos(a), 50 * std::sin(b) * std::sin(a), -50 * std::cos(b)});
      }
    for (int j = 0; j < N; ++j)
      for (int i = 0; i < N; ++i) {
        const int p = j * N + i, q = j * N + (i + 1) % N, r = q + N, u = p + N;
        s.t.push_back({p, q, r}), s.t.push_back({p, r, u});
      }
  }
  cleanUp(s);
  TriMesh ball = s;
  closeHoles(ball);
  REQUIRE(report(ball).closed());
  const double v0 = volume(ball);

  const TriMesh out = offsetSurface(ball, 5, 96), in = offsetSurface(ball, -5, 96);
  CHECK(report(out).closed());
  CHECK(report(in).closed());
  CHECK(volume(out) > v0 * 1.2);
  CHECK(volume(in) < v0 * 0.85);
  CHECK(offsetSurface(ball, -60, 96).t.empty());

  // Offset with sharp edges kept: a face moves by the distance, an edge by the mitre.
  const TriMesh block = shapes::bracket(20);
  for (float by : {2.0f, -2.0f, 6.0f}) {
    CAPTURE(by);
    const TriMesh moved = offsetSurface(block, by, 128);
    CHECK(report(moved).closed());
    CHECK(report(moved).parts == 1);
    const auto away = shapes::off(moved.v, block);
    CHECK(away.most < std::abs(by) * 1.9);
    CHECK(shapes::off(block.v, moved).mean == doctest::Approx(std::abs(by)).epsilon(0.08));
  }

  // An open ball gets a wall, a closed one is hollowed: both stay watertight, and the cavity
  // stays facing inwards when the faces are checked again.
  const TriMesh shell = thicken(s, 3, 96);
  CHECK(report(shell).closed());
  CHECK(volume(shell) > 0);
  TriMesh hollow = thicken(ball, 3, 96);
  CHECK(report(hollow).parts == 2);
  const double wall = volume(hollow);
  CHECK(wall < v0 * 0.3);
  orient(hollow);
  CHECK(volume(hollow) == doctest::Approx(wall));

  const TriMesh half = planeCut(ball, 2, 0, true, true);
  CHECK(report(half).closed());
  CHECK(volume(half) == doctest::Approx(v0 / 2).epsilon(0.05));
  CHECK(bounds(half).lo.z == doctest::Approx(0));
  const TriMesh cup = planeCut(hollow, 2, 0, true, true);
  CHECK(report(cup).closed());
  CHECK(report(cup).parts == 1);

  TriMesh capped = s;
  CHECK(capFlat(capped) == 2);
  CHECK(report(capped).closed());

  CHECK(double(setTriangles(ball, 40000).t.size()) == doctest::Approx(40000).epsilon(0.1));
  CHECK(double(setTriangles(ball, 1000).t.size()) == doctest::Approx(1000).epsilon(0.1));

  // every brush has a picture
  for (int b = 0; b < int(Brush::Count); ++b) {
    const auto px = brushPicture(Brush(b), 32);
    CHECK(px.size() == 32 * 32 * 4);
  }
}
