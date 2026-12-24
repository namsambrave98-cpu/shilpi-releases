#include <akriti/sculpt/bridge.hpp>
#include <akriti/sculpt/session.hpp>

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
  // A hole is closed on the way.
  sc::TriMesh open = ball(4, 100);
  open.t.resize(open.t.size() - 40);
  const auto shut = sc::report(sc::dynamesh(open, o));
  CHECK(shut.closed());
  CHECK(shut.volume == doctest::Approx(sc::volume(ball(4, 100))).epsilon(0.03));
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
