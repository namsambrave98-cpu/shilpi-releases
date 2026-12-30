#include <akriti/sculpt/bridge.hpp>
#include <akriti/sculpt/session.hpp>

#include "../tools/sculpt_bench/shapes.hpp"

#include <akriti/commands.hpp>
#include <akriti/document.hpp>
#include <akriti/io.hpp>

#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <tuple>
#include <utility>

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
void stroke(sc::Session& s, sc::Brush brush, const sc::Detail& detail = {}, const sc::Symmetry& sym = {}, float press = 1) {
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
    d.strength = press;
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
    if (sc::Brush(k) == sc::Brush::Morph) continue;  // needs a target: tested on its own
    sc::Session s(m);
    stroke(s, sc::Brush(k));
    const auto out = s.mesh();
    CHECK(sc::report(out).closed());
    if (sc::Brush(k) == sc::Brush::PaintGroup) {
      CHECK(!out.group.empty());
      CHECK(furthest(out, m) == 0);
    } else if (sc::Brush(k) == sc::Brush::Mask) {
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

TEST_CASE("sculpt: a lighter press does less with every brush") {
  sc::TriMesh m = ball(4, 100);
  for (auto& p : m.v) p = p * (1 + 0.01f * std::sin(p.x * 0.6f) * std::sin(p.y * 0.6f));  // something to smooth and polish
  auto done = [&](sc::Brush b, float press) {
    sc::Session s(m);
    if (b == sc::Brush::Morph) s.storeMorph(), stroke(s, sc::Brush::Standard);
    const auto from = s.mesh();
    stroke(s, b, {}, {}, press);
    const auto to = s.mesh();
    double sum = 0;
    for (std::size_t i = 0; i < from.v.size(); ++i) sum += (to.v[i] - from.v[i]).length() + (b == sc::Brush::Mask ? std::abs(to.maskAt(i) - from.maskAt(i)) : 0);
    return sum;
  };
  for (int k = 0; k < int(sc::Brush::Count); ++k) {
    const auto b = sc::Brush(k);
    // Painting a group is all or nothing, and Snake Hook follows the pen: there a lighter press makes it thinner.
    if (b == sc::Brush::PaintGroup || b == sc::Brush::SnakeHook) continue;
    CAPTURE(sc::brushName(b));
    const double light = done(b, 0.2f), middle = done(b, 0.5f), hard = done(b, 1);
    CHECK(light > 0);
    CHECK(light < middle * 0.95);
    CHECK(middle < hard * 0.97);
  }
}

TEST_CASE("sculpt: the Layer brush keeps its height as the pen lifts") {
  const sc::TriMesh m = ball(4, 100);
  sc::Session s(m);
  sc::BrushSettings b;
  b.brush = sc::Brush::Layer, b.radius = 30, b.intensity = 1;
  s.beginStroke(b, {}, {});
  sc::Dab d;
  d.centre = {0, 0, 100}, d.view = {0, 0, 1};
  s.dab(d);
  const float high = furthest(s.mesh(), m);
  d.strength = 0.05f;
  s.dab(d);
  s.endStroke();
  CHECK(high > 1);
  CHECK(furthest(s.mesh(), m) >= high * 0.99f);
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

TEST_CASE("sculpt: quadFlow makes only four-sided faces in long rows, and keeps edges, rims and groups") {
  // Of the points inside the surface, how many have four sides.
  auto regular = [](const sc::TriMesh& m) {
    std::map<std::pair<int, int>, int> side;
    for (std::size_t i = 0; i < m.t.size(); ++i)
      for (int k = 0; k < 3; ++k) {
        const int a = m.t[i][k], b = m.t[i][(k + 1) % 3];
        const auto& o = m.t[std::size_t(m.mate[i])];
        const auto in = [&](int p) { return o[0] == p || o[1] == p || o[2] == p; };
        if (!in(a) || !in(b)) ++side[{std::min(a, b), std::max(a, b)}];
      }
    std::vector<int> n(m.v.size(), 0);
    for (auto& [e, faces] : side)
      for (int p : {e.first, e.second}) n[std::size_t(p)] += faces == 1 ? 1000 : 1;
    double four = 0, inside = 0;
    for (int x : n) inside += x > 0 && x < 1000, four += x == 4;
    return four / inside;
  };
  sc::RemeshOptions o;
  o.target = 4000;
  for (const auto& [name, m, least] : {std::tuple<const char*, sc::TriMesh, double>{"ball", ball(5, 100), 0.93}, {"bracket", shapes::bracket(20), 0.93}, {"leaf", shapes::leaf(100), 0.85}}) {
    CAPTURE(name);
    const auto out = sc::quadFlow(m, o);
    const auto r = sc::report(out);
    CHECK(r.quads * 2 == r.triangles);
    CHECK(double(r.quads) == doctest::Approx(2000).epsilon(0.15));
    CHECK(r.parts == 1);
    CHECK(r.badEdges == 0);
    CHECK(r.holes == sc::report(m).holes);
    CHECK(regular(out) > least);
    CHECK(shapes::off(m.v, out).mean < 0.2);
  }
  const sc::TriMesh part = shapes::bracket(20);
  CHECK(shapes::off(shapes::onSharpEdges(part, 30), sc::quadFlow(part, o)).most < 0.001);
}

TEST_CASE("sculpt: quadFlow: size by bend and mask, both sides alike, guide lines, marks, thin walls") {
  auto areaOf = [](const sc::TriMesh& m, std::size_t i) {
    const auto& f = m.t[i];
    return double((m.v[std::size_t(f[1])] - m.v[std::size_t(f[0])]).cross(m.v[std::size_t(f[2])] - m.v[std::size_t(f[0])]).length()) / 2;
  };
  auto middleOf = [](const sc::TriMesh& m, std::size_t i) {
    const auto& f = m.t[i];
    return (m.v[std::size_t(f[0])] + m.v[std::size_t(f[1])] + m.v[std::size_t(f[2])]) * (1.0f / 3);
  };
  // The middle size of the faces for which `in` holds.
  auto size = [&](const sc::TriMesh& m, auto in) {
    double sum = 0, n = 0;
    for (std::size_t i = 0; i < m.t.size(); ++i)
      if (in(middleOf(m, i))) sum += areaOf(m, i), ++n;
    return sum / n;
  };
  sc::RemeshOptions o;
  o.target = 4000;
  const sc::TriMesh round = ball(5, 100);

  sc::TriMesh egg = round;
  for (auto& p : egg.v) p.x *= 3;
  auto tip = [](const sc::V3& p) { return std::abs(p.x) > 270; };
  auto side = [](const sc::V3& p) { return std::abs(p.x) < 100; };
  const auto even = sc::quadFlow(egg, o);
  o.adapt = 1;
  const auto adapted = sc::quadFlow(egg, o);
  CHECK(sc::report(adapted).closed());
  CHECK(size(adapted, tip) / size(adapted, side) < 0.75 * size(even, tip) / size(even, side));
  o.adapt = 0;

  sc::TriMesh held = round;
  held.mask.assign(held.v.size(), 0);
  for (std::size_t i = 0; i < held.v.size(); ++i) held.mask[i] = held.v[i].z > 0;
  o.maskDensity = 3;
  const auto dense = sc::quadFlow(held, o);
  CHECK(sc::report(dense).closed());
  CHECK(size(dense, [](const sc::V3& p) { return p.z > 40; }) * 2 < size(dense, [](const sc::V3& p) { return p.z < -40; }));
  CHECK(dense.mask.size() == dense.v.size());
  o.maskDensity = 1;

  sc::TriMesh bumpy = round;
  for (auto& p : bumpy.v) p = p * (1 + 0.1f * std::sin(p.y * 0.04f) + 0.0008f * std::abs(p.x));
  o.mirror = 1 | 2;  // alike about x, not about y
  const auto twin = sc::quadFlow(bumpy, o);
  CHECK(sc::report(twin).closed());
  CHECK(double(twin.t.size()) == doctest::Approx(4000).epsilon(0.15));
  auto less = [](const sc::V3& a, const sc::V3& b) { return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z); };
  std::vector<sc::V3> there = twin.v;
  std::sort(there.begin(), there.end(), less);
  std::size_t alone = 0;
  for (sc::V3 p : twin.v) {
    p.x = -p.x;
    alone += !std::binary_search(there.begin(), there.end(), p, less);
  }
  CHECK(alone == 0);
  o.mirror = 0;

  // A line round the ball aslant: the faces beside it run along it.
  std::vector<sc::V3> line;
  for (int i = 0; i <= 60; ++i) {
    const float t = float(i) / 60 * 2.4f - 1.2f;
    line.push_back(sc::V3{std::sin(t), 0.45f * std::sin(2 * t), std::cos(t)}.normalized() * 100);
  }
  o.guides = {line};
  const auto led = sc::quadFlow(round, o);
  double turned = 0;
  int near = 0;
  for (std::size_t i = 0; i < led.t.size(); ++i)
    for (int k = 0; k < 3; ++k) {
      const auto &a = led.v[std::size_t(led.t[i][k])], &b = led.v[std::size_t(led.t[i][(k + 1) % 3])];
      const auto& other = led.t[std::size_t(led.mate[i])];
      const auto in = [&](int p) { return other[0] == p || other[1] == p || other[2] == p; };
      if (in(led.t[i][k]) && in(led.t[i][(k + 1) % 3])) continue;  // the line between the two halves of a face
      for (std::size_t j = 0; j + 1 < line.size(); ++j)
        if (((a + b) * 0.5f - (line[j] + line[j + 1]) * 0.5f).length() < 4) {
          const double d = std::acos(std::min(1.0f, std::abs((b - a).normalized().dot((line[j + 1] - line[j]).normalized())))) * 57.2958;
          turned += std::min(d, 90 - d), ++near;
          break;
        }
    }
  REQUIRE(near > 20);
  CHECK(turned / near < 12);  // by chance: 22.5
  o.guides.clear();

  // Groups: their borders stay where they are, or only the faces are told apart.
  sc::TriMesh part = shapes::bracket(12);
  part.group.assign(part.t.size(), 0);
  double was = 0;
  for (std::size_t i = 0; i < part.t.size(); ++i)
    if (middleOf(part, i).z > 10) part.group[i] = 7, was += areaOf(part, i);
  part.crease.assign(part.t.size(), 0);
  for (bool keep : {true, false}) {
    CAPTURE(keep);
    o.keepGroups = keep;
    const auto out = sc::quadFlow(part, o);
    CHECK(sc::report(out).closed());
    double now = 0;
    for (std::size_t i = 0; i < out.t.size(); ++i)
      if (out.groupAt(i) == 7) now += areaOf(out, i);
    CHECK(now == doctest::Approx(was).epsilon(keep ? 0.01 : 0.08));
  }
  o.keepGroups = true;

  // A wall thinner than a face, and a disc thinner than one.
  const auto wall = sc::quadFlow(sc::thicken(shapes::leaf(50), {.thickness = 1.0f}), o);
  CHECK(sc::report(wall).closed());
  CHECK(sc::report(wall).badEdges == 0);
  CHECK(double(wall.t.size()) == doctest::Approx(4000).epsilon(0.15));
  sc::TriMesh disc = round;
  for (auto& p : disc.v) p.z *= 0.03f;
  const auto flat = sc::quadFlow(disc, o);
  CHECK(sc::report(flat).closed());
  CHECK(shapes::off(disc.v, flat).most < std::sqrt(sc::area(disc) / 2000) * 0.8);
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
  CommandSession::runLine(doc, "ZRemesher TargetFaces=800 AdaptiveSize=50");
  CHECK(only()->f.size() < quads);
  CHECK(std::all_of(only()->f.begin(), only()->f.end(), [](const auto& f) { return f.quad(); }));  // four sides each
  CHECK(mesh::closed(*only()));
  const std::size_t before = only()->f.size();
  doc.selectOnly(doc.objectIds());
  CommandSession::runLine(doc, "DivideMesh");
  CHECK(only()->f.size() > before * 3);
  doc.selectOnly(doc.objectIds());
  CommandSession::runLine(doc, "DecimationMaster Percent=10");
  CHECK(only()->f.size() < before);
  // Mirroring across a world plane, on a ball that stands to one side of it.
  Document side;
  CommandSession::runLine(side, "MeshSphere 100,0,0 20");
  side.selectOnly(side.objectIds());
  const std::size_t one = mesh::of(side.get(side.objectIds().front())->shape)->f.size();
  CommandSession::runLine(side, "MirrorAndWeld Axis=X");
  CHECK(mesh::of(side.get(side.objectIds().front())->shape)->f.size() == one * 2);
  side.selectOnly(side.objectIds());
  CommandSession::runLine(side, "Symmetrize Axis=X KeepPositive=Yes");
  CHECK(mesh::of(side.get(side.objectIds().front())->shape)->f.size() == one * 2);
  // A whole-form tool on a mesh that is not open for sculpting.
  auto tall = [&] {
    BBox b;
    for (auto& p : mesh::of(side.get(side.objectIds().front())->shape)->v) b.add(p);
    return b.size().z;
  };
  const double was = tall();
  side.selectOnly(side.objectIds());
  CommandSession::runLine(side, "DeformMesh Form=Stretch Amount=100 Axis=Z");
  CHECK(tall() == doctest::Approx(was * 2).epsilon(0.001));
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

// A cube of side 2 about the origin, n squares along each side: 12 n n triangles in quads.
namespace {
sc::TriMesh cube(int n) {
  sc::TriMesh m;
  std::map<std::array<int, 3>, int> at;
  auto point = [&](int x, int y, int z) {
    const auto [it, made] = at.try_emplace({x, y, z}, int(m.v.size()));
    if (made) m.v.push_back(sc::V3{float(x), float(y), float(z)} * (2.0f / float(n)) - sc::V3{1, 1, 1});
    return it->second;
  };
  for (int axis = 0; axis < 3; ++axis)
    for (int side = 0; side < 2; ++side)
      for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
          auto c = [&](int a, int b) {
            int p[3];
            p[axis] = side * n, p[(axis + 1) % 3] = a, p[(axis + 2) % 3] = b;
            return point(p[0], p[1], p[2]);
          };
          int a = c(i, j), b = c(i + 1, j), d = c(i, j + 1), e = c(i + 1, j + 1);
          if (!side) std::swap(b, d);
          const int f = int(m.t.size());
          m.t.push_back({a, b, e}), m.t.push_back({a, e, d});
          m.mate.push_back(f + 1), m.mate.push_back(f);
        }
  return m;
}
// Seen from far along +x (axis 0), +z (2): the screen is the two other axes.
sc::ScreenArea boxArea(int axis, float u0, float v0, float u1, float v1) {
  sc::ScreenArea a;
  a.shape = {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
  a.project = [axis](const sc::V3& p, float& x, float& y) {
    x = p[(axis + 1) % 3], y = p[(axis + 2) % 3];
    return true;
  };
  a.view = {}, a.view[axis] = 1;
  return a;
}
std::size_t held(const sc::TriMesh& m) {
  std::size_t n = 0;
  for (float x : m.mask) n += x > 0.5f;
  return n;
}
std::size_t creasedSides(const sc::TriMesh& m) {
  std::size_t n = 0;
  for (auto c : m.crease) n += std::size_t((c & 1) + ((c >> 1) & 1) + ((c >> 2) & 1));
  return n;
}
}  // namespace

TEST_CASE("sculpt: hiding takes faces out of sight and brushes, and keeps them in the mesh") {
  const int n = 8;
  sc::Session s(cube(n));
  const std::size_t all = 12 * n * n;
  CHECK(s.triangles() == all);
  // The half with x > 0, seen along z: all of one side, half of four sides.
  REQUIRE(s.hideArea(boxArea(2, 0, -2, 2, 2), true));
  CHECK(s.hiddenTriangles() == all / 2);
  CHECK(s.mesh().t.size() == all);
  CHECK(s.sameTopology());
  CHECK(s.box().hi.x <= 0.0f);
  sc::Hit h;
  CHECK(!s.raycast({0.5f, 0.1f, 5}, {0, 0, -1}, h));
  CHECK(s.raycast({-0.5f, 0.1f, 5}, {0, 0, -1}, h));
  // A brush does not reach what is hidden, and a whole fill of the mask passes it by.
  s.fillMask(1);
  CHECK(held(s.mesh()) < s.mesh().v.size() * 2 / 3);
  REQUIRE(s.undo());
  std::size_t shown = 0;
  for (std::size_t i = 0; i < s.pieces(); ++i) {
    sc::Session::Piece p;
    s.fillPiece(i, p, false);
    shown += p.faces.size() / 3;
  }
  CHECK(shown == all / 2);
  REQUIRE(s.invertVisible());
  CHECK(s.box().lo.x >= 0.0f);
  REQUIRE(s.undo());
  CHECK(s.box().hi.x <= 0.0f);
  REQUIRE(s.growVisible());
  CHECK(s.hiddenTriangles() < all / 2);
  REQUIRE(s.shrinkVisible());
  CHECK(s.hiddenTriangles() == all / 2);
  REQUIRE(s.showAll());
  CHECK(s.hiddenTriangles() == 0);
  CHECK(!s.showAll());
  // Show only what is in a lasso.
  REQUIRE(s.hideArea(boxArea(2, 0, -2, 2, 2), false));
  CHECK(s.box().lo.x >= 0.0f);
  REQUIRE(s.undo());
  // Front only: of the two sides across z, only the one towards the eye is taken.
  auto front = boxArea(2, -0.9f, -0.9f, 0.9f, 0.9f);
  front.frontOnly = true;
  REQUIRE(s.hideArea(front, true));
  CHECK(s.raycast({0.1f, 0.1f, 5}, {0, 0, -1}, h));
  CHECK(h.point.z == doctest::Approx(-1));
}

TEST_CASE("sculpt: hidden faces can be deleted, and stay hidden up and down the levels") {
  const int n = 4;
  sc::Session s(cube(n));
  REQUIRE(s.hideArea(boxArea(2, 0, -2, 2, 2), true));
  REQUIRE(s.divide());
  CHECK(s.hiddenTriangles() == s.triangles() / 2);
  REQUIRE(s.goTo(1));
  CHECK(s.hiddenTriangles() == 12 * n * n / 2);
  REQUIRE(s.undo());
  CHECK(s.hiddenTriangles() == s.triangles() / 2);
  CHECK(s.deleteHidden() == 0);
  REQUIRE(s.deleteLower());
  const std::size_t was = s.triangles();
  CHECK(s.deleteHidden() == was / 2);
  CHECK(s.triangles() == was / 2);
  CHECK(sc::report(s.mesh()).holes == 1);
  REQUIRE(s.undo());
  CHECK(s.triangles() == was);
  CHECK(s.hiddenTriangles() == was / 2);
}

TEST_CASE("sculpt: polygroups from shape, mask and sight, and painted on") {
  const int n = 8;
  sc::Session s(cube(n));
  CHECK(s.groupsByNormals(45) == 6);
  auto counts = [&] {
    std::map<int, std::size_t> c;
    const auto m = s.mesh();
    for (std::size_t i = 0; i < m.t.size(); ++i) ++c[m.groupAt(i)];
    return c;
  };
  CHECK(counts().size() == 6);
  CHECK(counts().begin()->second == std::size_t(2 * n * n));
  // Hiding one group hides its side; keeping one shows only that.
  const int g = s.mesh().groupAt(0);
  REQUIRE(s.hideGroup(g, true));
  CHECK(s.hiddenTriangles() == std::size_t(10 * n * n));
  CHECK(s.groupVisible() > 0);
  REQUIRE(s.showAll());
  s.maskArea(boxArea(2, -2, -2, 2, 2), 1);
  CHECK(held(s.mesh()) == s.mesh().v.size());
  const int made = s.groupMasked();
  CHECK(made > 0);
  CHECK(counts().size() == 1);
  CHECK(held(s.mesh()) == 0);
  CHECK(s.groupsByNormals(100) == 1);

  const sc::TriMesh big = ball(2, 10);
  sc::TriMesh small = ball(2, 5);
  for (auto& p : small.v) p += sc::V3{40, 0, 0};
  sc::Session parts(sc::join({&big, &small}));
  CHECK(parts.autoGroups() == 2);

  // Painting with the brush: a new group where the stroke goes, undone in one step.
  sc::Session paint(ball(4, 100));
  stroke(paint, sc::Brush::PaintGroup);
  auto m = paint.mesh();
  std::size_t painted = 0;
  for (std::size_t i = 0; i < m.t.size(); ++i) painted += m.groupAt(i) == 1;
  CHECK(painted > 100);
  CHECK(painted < m.t.size() / 2);
  REQUIRE(paint.undo());
  CHECK(paint.mesh().group.empty());
}

TEST_CASE("sculpt: creases by angle and group, held by smoothing and division") {
  const int n = 8;
  sc::Session s(cube(n));
  // Twelve edges of n sides, marked on the two faces of each.
  CHECK(s.creaseByAngle(30) == std::size_t(24 * n));
  CHECK(creasedSides(s.mesh()) == std::size_t(24 * n));
  CHECK(s.groupsByCreases() == 6);
  CHECK(s.uncreaseAll() == std::size_t(24 * n));
  CHECK(creasedSides(s.mesh()) == 0);
  CHECK(s.creaseGroupBorders() == std::size_t(24 * n));
  // Smoothing with the brush leaves the creased edge where it was.
  const auto before = s.mesh();
  sc::BrushSettings b;
  b.brush = sc::Brush::Smooth, b.radius = 3, b.intensity = 1;
  s.beginStroke(b, {}, {});
  sc::Dab d;
  d.centre = {1, 1, 1}, d.view = sc::V3{1, 1, 1}.normalized();
  s.dab(d);
  s.endStroke();
  const auto after = s.mesh();
  for (std::size_t i = 0; i < before.v.size(); ++i) {
    const auto p = before.v[i];
    if ((std::abs(p.x) == 1) + (std::abs(p.y) == 1) + (std::abs(p.z) == 1) == 3) CHECK((after.v[i] - p).length() == 0);
  }
  REQUIRE(s.divide());
  sc::Box3 box = s.box();
  CHECK(box.hi.x == doctest::Approx(1));
}

TEST_CASE("sculpt: the mask grows, shrinks and is made from the shape") {
  const int n = 8;
  sc::Session s(cube(n));
  const std::size_t points = s.mesh().v.size();
  s.maskByLines(false, false, true);
  CHECK(held(s.mesh()) == 0);
  s.creaseByAngle(30);
  s.maskByLines(false, false, true);
  CHECK(held(s.mesh()) == std::size_t(12 * (n - 1) + 8));
  s.fillMask(0);
  // One face of the box, then a ring more and a ring less.
  auto top = boxArea(2, -0.99f, -0.99f, 0.99f, 0.99f);
  top.frontOnly = true;
  s.maskArea(top, 1);
  CHECK(held(s.mesh()) == std::size_t((n - 1) * (n - 1)));
  s.growMask();
  CHECK(held(s.mesh()) > std::size_t((n - 1) * (n - 1)));
  s.shrinkMask();
  CHECK(held(s.mesh()) == std::size_t((n - 1) * (n - 1)));
  s.maskBySmoothness();
  CHECK(held(s.mesh()) > points / 2);
  CHECK(held(s.mesh()) < points);
  // Hollows: none on a box, the whole inside of an open cup of it.
  s.maskByCavity();
  CHECK(held(s.mesh()) == 0);
  sc::TriMesh dented = cube(n);
  for (auto& p : dented.v)
    if (p.z == 1 && std::abs(p.x) < 0.3f && std::abs(p.y) < 0.3f) p.z = 0.6f;
  sc::Session d(dented);
  d.maskByCavity();
  CHECK(held(d.mesh()) > 0);
  CHECK(held(d.mesh()) < points / 4);
}

namespace {
// The farthest a wall's second side is from `want`, at points of flat ground.
float wallError(const sc::TriMesh& shape, const std::vector<sc::V3>& second, float want) {
  const sc::Surface surface(shape);
  const auto edges = shapes::onSharpEdges(shape, 30);
  float worst = 0;
  std::size_t asked = 0;
  for (std::size_t i = 0; i < second.size(); i += 3) {
    float near = 1e30f;
    for (auto& e : edges) near = std::min(near, (e - second[i]).length2());
    if (near < want * want * 4) continue;
    worst = std::max(worst, std::abs(std::sqrt(surface.nearest(second[i]).dist2) - want));
    ++asked;
  }
  return asked > 100 ? worst : 1e30f;
}
}  // namespace

TEST_CASE("sculpt: a wall measures what was asked, on closed and open shapes") {
  const sc::TriMesh block = shapes::bracket(20);
  for (auto side : {sc::Side::Inside, sc::Side::Outside}) {
    const sc::TriMesh hollow = sc::thicken(block, {3, side, true, 192});
    CHECK(sc::report(hollow).closed());
    CHECK(sc::report(hollow).parts == 2);
    const auto parts = sc::splitParts(hollow);
    REQUIRE(parts.size() == 2);
    // The second side is the one that is not on the block.
    const sc::Surface was(block);
    const sc::TriMesh& second = parts[was.nearest(parts[0].v[0]).dist2 > 1 ? 0 : 1];
    CHECK(wallError(block, second.v, 3) < 0.02f);
    CHECK((std::abs(sc::volume(second)) > sc::volume(block)) == (side == sc::Side::Outside));
  }
  CHECK(sc::report(sc::thicken(block, {3, sc::Side::Both, true, 128})).closed());

  // An open one: the block without the face it starts with.
  sc::TriMesh open = block;
  const sc::V3 away = sc::faceVector(open, int(open.t.size()) - 1).normalized();
  std::erase_if(open.t, [&](const sc::Tri& f) { return (open.v[std::size_t(f[1])] - open.v[std::size_t(f[0])]).cross(open.v[std::size_t(f[2])] - open.v[std::size_t(f[0])]).normalized().dot(away) > 0.999f; });
  sc::removeDegenerate(open);
  REQUIRE(!sc::report(open).closed());
  for (auto side : {sc::Side::Inside, sc::Side::Outside, sc::Side::Both}) {
    const sc::TriMesh wall = sc::thicken(open, {3, side, true, 0});
    CHECK(sc::report(wall).closed());
    CHECK(sc::volume(wall) == doctest::Approx(sc::area(open) * 3).epsilon(0.12));  // mitres add or take a little
    const auto middle = wall.v.begin() + std::ptrdiff_t(open.v.size());
    const std::vector<sc::V3> second = side == sc::Side::Inside   ? std::vector<sc::V3>(middle, wall.v.end())
                                       : side == sc::Side::Outside ? std::vector<sc::V3>(wall.v.begin(), middle)
                                                                   : wall.v;
    CHECK(wallError(open, second, side == sc::Side::Both ? 1.5f : 3) < 0.02f);
  }
  CHECK(sc::report(sc::thicken(open, {3, sc::Side::Inside, false, 0})).openEdges > 0);
}

TEST_CASE("sculpt: a masked part stays, the rest is offset, and held faces come out as a part") {
  sc::TriMesh m = ball(4, 100);
  m.mask.assign(m.v.size(), 0);
  for (std::size_t i = 0; i < m.v.size(); ++i) m.mask[i] = m.v[i].z < 0 ? 1.0f : 0.0f;
  for (bool wall : {false, true}) {
    const sc::TriMesh out = sc::offsetPart(m, 10, wall);
    CHECK(sc::report(out).closed());
    CHECK(sc::report(out).parts == 1);
    float lowest = 0, highest = 0;
    for (auto& p : out.v) (p.z < -20 ? lowest : highest) = std::max(p.z < -20 ? lowest : highest, p.length());
    CHECK(lowest == doctest::Approx(100).epsilon(0.001));
    CHECK(highest == doctest::Approx(110).epsilon(0.005));
  }
  const sc::TriMesh shell = sc::extractMasked(m, 5, sc::Side::Outside);
  CHECK(sc::report(shell).closed());
  CHECK(sc::volume(shell) == doctest::Approx(2 * 3.14159 * 102.5 * 102.5 * 5).epsilon(0.06));
  CHECK(sc::report(sc::extractMasked(m, 0, sc::Side::Outside)).holes == 1);
}

TEST_CASE("sculpt: holes are listed and filled smooth, flat or bulged") {
  sc::TriMesh m = ball(4, 100);
  std::erase_if(m.t, [&](const sc::Tri& f) { return m.v[std::size_t(f[0])].z > 80 || m.v[std::size_t(f[0])].z < -95; });
  sc::removeDegenerate(m);
  const auto found = sc::holes(m);
  REQUIRE(found.size() == 2);
  CHECK(found[0].length > found[1].length);
  CHECK(found[0].centre.z > 70);
  auto filled = [&](sc::HoleFill how) {
    sc::TriMesh out = m;
    CHECK(sc::fillHole(out, 0, how));
    CHECK(sc::holes(out).size() == 1);
    CHECK(sc::fillHole(out, 0, sc::HoleFill::Flat));
    CHECK(sc::report(out).closed());
    return sc::volume(out);
  };
  const double flat = filled(sc::HoleFill::Flat);
  CHECK(filled(sc::HoleFill::Smooth) == doctest::Approx(flat).epsilon(0.01));
  CHECK(filled(sc::HoleFill::Bulged) > flat * 1.02);
}

TEST_CASE("sculpt: weld, unweld, mirror, symmetrize and split") {
  const int n = 6;
  const sc::TriMesh c = cube(n);
  sc::TriMesh soup;
  for (auto& f : c.t) {
    const int k = int(soup.v.size());
    for (int i = 0; i < 3; ++i) soup.v.push_back(c.v[std::size_t(f[i])]);
    soup.t.push_back({k, k + 1, k + 2});
  }
  CHECK(sc::weldCount(soup, 0.001f) == soup.v.size() - c.v.size());
  sc::TriMesh apart = c;
  CHECK(sc::unweld(apart, {false, false, 30}) == std::size_t(6 * (n + 1) * (n + 1)) - c.v.size());
  CHECK(sc::report(apart).parts == 6);
  sc::TriMesh byCrease = c;
  sc::creaseByAngle(byCrease, 30);
  CHECK(sc::unweld(byCrease, {false, true, 0}) == std::size_t(6 * (n + 1) * (n + 1)) - c.v.size());

  // Half a ball mirrored is a whole one again.
  const sc::TriMesh half = sc::planeCut(ball(3, 100), 0, 0, true, false);
  const sc::TriMesh whole = sc::mirrorWeld(half, 0, 0);
  CHECK(sc::report(whole).closed());
  CHECK(sc::report(whole).parts == 1);
  CHECK(whole.t.size() == half.t.size() * 2);
  sc::TriMesh lop = ball(3, 100);
  for (auto& p : lop.v)
    if (p.x > 0) p.x *= 2;
  for (bool above : {true, false}) {
    const sc::TriMesh even = sc::symmetrize(lop, 0, 0, above);
    CHECK(sc::report(even).closed());
    CHECK(sc::bounds(even).hi.x == doctest::Approx(above ? 200 : 100).epsilon(0.01));
    CHECK(sc::bounds(even).lo.x == doctest::Approx(above ? -200 : -100).epsilon(0.01));
  }
  sc::TriMesh small = ball(2, 5);
  for (auto& p : small.v) p += sc::V3{40, 0, 0};
  const sc::TriMesh big = ball(3, 10);
  const auto parts = sc::splitParts(sc::join({&small, &big}));
  REQUIRE(parts.size() == 2);
  CHECK(parts[0].t.size() == big.t.size());
  CHECK(sc::report(parts[1]).closed());
}

// ---- stage 5: brushes and the feel of a stroke -------------------------------------------------------
namespace {
// A flat square sheet facing up: n squares along each side, `half` units from the middle to an edge.
sc::TriMesh sheet(int n, float half, float z = 0) {
  sc::TriMesh m;
  for (int j = 0; j <= n; ++j)
    for (int i = 0; i <= n; ++i) m.v.push_back({-half + 2 * half * float(i) / float(n), -half + 2 * half * float(j) / float(n), z});
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < n; ++i) {
      const int a = j * (n + 1) + i, b = a + 1, c = a + n + 2, d = a + n + 1;
      m.t.push_back({a, b, c}), m.t.push_back({a, c, d});
    }
  return m;
}

void stamps(sc::Session& s, const sc::BrushSettings& b, const sc::V3& at, int count, const sc::V3& drag = {}) {
  s.beginStroke(b, {}, {});
  sc::Dab d;
  d.centre = at, d.view = {0, 0, 1}, d.up = {0, 1, 0}, d.drag = drag;
  for (int i = 0; i < count; ++i) s.dab(d);
  s.endStroke();
}

sc::BrushSettings tool(sc::Brush brush, float radius, float intensity) {
  sc::BrushSettings b;
  b.brush = brush, b.radius = radius, b.intensity = intensity;
  return b;
}

// How far the point that began nearest (x, y, z) has moved.
sc::V3 movedAt(const sc::TriMesh& was, const sc::TriMesh& now, float x, float y, float z = 0) {
  std::size_t best = 0;
  for (std::size_t i = 1; i < was.v.size(); ++i)
    if ((was.v[i] - sc::V3{x, y, z}).length2() < (was.v[best] - sc::V3{x, y, z}).length2()) best = i;
  return now.v[best] - was.v[best];
}
}  // namespace

TEST_CASE("sculpt: each falloff curve gives its own profile") {
  const sc::TriMesh m = sheet(80, 40);
  const std::pair<sc::Falloff, float> half[] = {{sc::Falloff::Smooth, 0.5f},   {sc::Falloff::Sphere, 0.866f}, {sc::Falloff::Root, 0.707f},
                                                {sc::Falloff::Sharp, 0.25f},   {sc::Falloff::Linear, 0.5f},   {sc::Falloff::Constant, 1.0f},
                                                {sc::Falloff::Own, 0.3f}};
  for (auto [curve, expected] : half) {
    CAPTURE(int(curve));
    sc::Session s(m);
    auto b = tool(sc::Brush::Standard, 20, 1);
    b.feel.falloff = curve, b.feel.own = {1, 0.6f, 0.3f, 0.1f, 0};
    stamps(s, b, {0, 0, 0}, 1);
    const auto out = s.mesh();
    const float top = movedAt(m, out, 0, 0).z;
    REQUIRE(top > 1);
    CHECK(movedAt(m, out, 10, 0).z / top == doctest::Approx(expected).epsilon(0.02));
    CHECK(movedAt(m, out, 21, 0).z == 0);
  }
}

TEST_CASE("sculpt: without accumulate a stroke goes no higher than one stamp") {
  const sc::TriMesh m = sheet(60, 30);
  for (auto brush : {sc::Brush::Standard, sc::Brush::ClayBuildup, sc::Brush::Inflate}) {
    CAPTURE(sc::brushName(brush));
    auto b = tool(brush, 15, 0.8f);
    sc::Session one(m), many(m), piled(m);
    stamps(one, b, {0, 0, 0}, 1);
    stamps(piled, b, {0, 0, 0}, 12);
    b.feel.accumulate = false;
    stamps(many, b, {0, 0, 0}, 12);
    const float single = movedAt(m, one.mesh(), 0, 0).z;
    CHECK(movedAt(m, many.mesh(), 0, 0).z == doctest::Approx(single).epsilon(0.02));
    CHECK(movedAt(m, piled.mesh(), 0, 0).z > single * 1.5f);
  }
}

TEST_CASE("sculpt: auto masks keep a stroke to its part, group, reach and off the rim") {
  // Two sheets, one a little under the other.
  sc::TriMesh two = sheet(30, 15, 0);
  const sc::TriMesh under = sheet(30, 15, -3);
  const int first = int(two.v.size());
  two.v.insert(two.v.end(), under.v.begin(), under.v.end());
  for (auto t : under.t) two.t.push_back({t[0] + first, t[1] + first, t[2] + first});
  for (int which = 0; which < 3; ++which) {
    CAPTURE(which);
    sc::Session s(two);
    auto b = tool(sc::Brush::Standard, 8, 1);
    b.frontOnly = false;
    if (which == 1) b.feel.byPart = true;
    if (which == 2) b.feel.byReach = true;
    stamps(s, b, {0, 0, 0}, 1);
    const auto out = s.mesh();
    CHECK(movedAt(two, out, 0, 0, 0).z > 0.5f);
    CHECK((movedAt(two, out, 0, 0, -3).z > 0.1f) == (which == 0));
  }
  // The right half is its own polygroup.
  sc::TriMesh halves = sheet(30, 15);
  halves.group.assign(halves.t.size(), 0);
  for (std::size_t f = 0; f < halves.t.size(); ++f)
    if (halves.v[std::size_t(halves.t[f][0])].x + halves.v[std::size_t(halves.t[f][1])].x + halves.v[std::size_t(halves.t[f][2])].x > 0) halves.group[f] = 1;
  {
    sc::Session s(halves);
    auto b = tool(sc::Brush::Standard, 8, 1);
    b.feel.byGroup = true;
    stamps(s, b, {-3, 0, 0}, 1);
    CHECK(movedAt(halves, s.mesh(), -3, 0).z > 0.5f);
    CHECK(movedAt(halves, s.mesh(), 2, 0).z == 0);
    CHECK(movedAt(halves, s.mesh(), 0, 0).z == 0);
  }
  {
    const sc::TriMesh m = sheet(30, 15);
    sc::Session s(m), free(m);
    auto b = tool(sc::Brush::Standard, 8, 1);
    stamps(free, b, {13, 0, 0}, 1);
    b.feel.byRim = true;
    stamps(s, b, {13, 0, 0}, 1);
    CHECK(movedAt(m, free.mesh(), 15, 0).z > 0.3f);
    CHECK(movedAt(m, s.mesh(), 15, 0).z == 0);
    CHECK(movedAt(m, s.mesh(), 12, 0).z > 0.3f);
  }
}

TEST_CASE("sculpt: the new brushes do what their names say") {
  sc::TriMesh bumpy = sheet(60, 30);
  for (auto& p : bumpy.v) p.z = std::sin(p.x * 0.8f) * std::cos(p.y * 0.8f);
  for (auto brush : {sc::Brush::Scrape, sc::Brush::Fill}) {
    CAPTURE(sc::brushName(brush));
    sc::Session s(bumpy);
    stamps(s, tool(brush, 12, 0.8f), {0, 0, 0}, 3);
    const auto out = s.mesh();
    float up = 0, down = 0;
    for (std::size_t i = 0; i < out.v.size(); ++i) up = std::max(up, out.v[i].z - bumpy.v[i].z), down = std::max(down, bumpy.v[i].z - out.v[i].z);
    CHECK((brush == sc::Brush::Fill ? up : down) > 0.3f);
    CHECK((brush == sc::Brush::Fill ? down : up) < 0.05f);
  }
  const sc::TriMesh flat = sheet(60, 30);
  {  // a plane offset lifts the plane the levelling brushes work to
    sc::Session s(flat);
    auto b = tool(sc::Brush::Flatten, 12, 1);
    b.feel.planeOffset = 0.25f;
    stamps(s, b, {0, 0, 0}, 1);  // one stamp: the plane stands a quarter of the radius over the surface
    CHECK(movedAt(flat, s.mesh(), 0, 0).z == doctest::Approx(3).epsilon(0.05));
  }
  {  // strips are square: the corner is raised as the side is
    sc::Session s(flat), round(flat);
    stamps(s, tool(sc::Brush::ClayStrips, 10, 1), {0, 0, 0}, 1);
    stamps(round, tool(sc::Brush::ClayBuildup, 10, 1), {0, 0, 0}, 1);
    CHECK(movedAt(flat, s.mesh(), 7, 7).z > 0.5f * movedAt(flat, s.mesh(), 0, 0).z);
    CHECK(movedAt(flat, round.mesh(), 7, 7).z < 0.2f * movedAt(flat, round.mesh(), 0, 0).z);
  }
  {  // two planes leave a ridge along the stroke
    sc::TriMesh dome = sheet(60, 30);
    for (auto& p : dome.v) p.z = 6 * std::exp(-(p.x * p.x) / 120);
    sc::Session s(dome);
    stamps(s, tool(sc::Brush::ScrapePlanes, 14, 1), {0, 0, 6}, 6);
    const auto out = s.mesh();
    const float mid = 6 + movedAt(dome, out, 0, 0, 6).z, side = dome.v[std::size_t(30 * 61 + 36)].z + movedAt(dome, out, 6, 0, dome.v[std::size_t(30 * 61 + 36)].z).z;
    CHECK(mid - side > 2);
  }
  {
    sc::Session s(flat);
    stamps(s, tool(sc::Brush::Magnify, 12, 1), {0, 0, 0}, 1);
    CHECK(movedAt(flat, s.mesh(), 5, 0).x > 0.1f);
  }
  {
    sc::Session s(flat);
    stamps(s, tool(sc::Brush::Blob, 12, 1), {0, 0, 0}, 1);
    const auto out = s.mesh();
    CHECK(movedAt(flat, out, 0, 0).z > 0.5f);
    CHECK(movedAt(flat, out, 5, 0).x > 0.1f);
  }
  {  // twist turns round the normal and keeps each point as far from the middle
    sc::Session s(flat);
    s.beginStroke(tool(sc::Brush::Twist, 12, 1), {}, {});
    sc::Dab d;
    d.centre = {0, 0, 0}, d.view = {0, 0, 1}, d.up = {0, 1, 0};
    s.dab(d);
    d.drag = {6, 0, 0};
    s.dab(d);
    s.endStroke();
    const sc::V3 m = movedAt(flat, s.mesh(), 5, 0);
    CHECK(std::abs(m.y) > 0.5f);
    CHECK((sc::V3{5, 0, 0} + m).length() == doctest::Approx(5).epsilon(0.001));
  }
  {  // relax evens the triangles and keeps the shape
    sc::TriMesh uneven = sheet(40, 20);
    for (int j = 1; j < 40; ++j)
      for (int i = 1; i < 40; ++i) {
        auto& p = uneven.v[std::size_t(j * 41 + i)];
        p.x += 0.35f * float((i * 7 + j * 3) % 3 - 1), p.y += 0.35f * float((i * 5 + j * 11) % 3 - 1);
      }
    auto spread = [](const sc::TriMesh& m) {
      double sum = 0, squares = 0;
      int n = 0;
      for (auto t : m.t)
        for (int k = 0; k < 3; ++k) {
          const sc::V3 a = m.v[std::size_t(t[k])], b = m.v[std::size_t(t[(k + 1) % 3])];
          if (a.length() > 8 || b.length() > 8) continue;
          const double l = (a - b).length();
          sum += l, squares += l * l, ++n;
        }
      return squares / n - (sum / n) * (sum / n);
    };
    sc::Session s(uneven);
    stamps(s, tool(sc::Brush::Relax, 14, 1), {0, 0, 0}, 4);
    const auto out = s.mesh();
    CHECK(spread(out) < spread(uneven) * 0.7);
    for (auto& p : out.v) CHECK(std::abs(p.z) < 1e-4f);
  }
  {  // the elastic pull reaches past the brush, fading, and the middle goes all the way
    sc::Session s(flat);
    stamps(s, tool(sc::Brush::ElasticMove, 8, 1), {0, 0, 0}, 1, {0, 0, 4});
    const auto out = s.mesh();
    CHECK(movedAt(flat, out, 0, 0).z == doctest::Approx(4).epsilon(0.01));
    CHECK(movedAt(flat, out, 12, 0).z > 0.1f);
    CHECK(movedAt(flat, out, 12, 0).z < movedAt(flat, out, 6, 0).z);
    CHECK(movedAt(flat, out, 29, 0).z == 0);
  }
  {  // a topological move follows the surface, not the distance through the air
    sc::TriMesh two = sheet(30, 15, 0);
    const sc::TriMesh under = sheet(30, 15, -2);
    const int first = int(two.v.size());
    two.v.insert(two.v.end(), under.v.begin(), under.v.end());
    for (auto t : under.t) two.t.push_back({t[0] + first, t[1] + first, t[2] + first});
    sc::Session s(two);
    auto b = tool(sc::Brush::MoveTopological, 8, 1);
    b.frontOnly = false;
    stamps(s, b, {0, 0, 0}, 1, {0, 0, 4});
    CHECK(movedAt(two, s.mesh(), 0, 0, 0).z == doctest::Approx(4).epsilon(0.01));
    CHECK(movedAt(two, s.mesh(), 0, 0, -2).z == 0);
  }
}

TEST_CASE("sculpt: each brush picture can be told from the others") {
  std::vector<std::vector<std::uint8_t>> all;
  for (int b = 0; b < int(sc::Brush::Count); ++b) all.push_back(sc::brushPicture(sc::Brush(b), 64));
  for (std::size_t i = 0; i < all.size(); ++i)
    for (std::size_t j = i + 1; j < all.size(); ++j) {
      CAPTURE(sc::brushName(sc::Brush(i)));
      CAPTURE(sc::brushName(sc::Brush(j)));
      int differ = 0;  // pixels that plainly do
      for (std::size_t p = 0; p < all[i].size(); p += 4) {
        int d = 0;
        for (std::size_t k = 0; k < 4; ++k) d += std::abs(int(all[i][p + k]) - int(all[j][p + k]));
        differ += d > 24;
      }
      CHECK(differ > 64 * 64 / 50);  // two in a hundred
    }
}

TEST_CASE("sculpt: a brush saved under a name comes back the same") {
  sc::BrushPreset p;
  p.name = "Soft skin 2", p.brush = sc::Brush::ClayStrips, p.size = 42, p.intensity = 0.33f, p.focal = -25;
  p.feel.falloff = sc::Falloff::Own, p.feel.own = {1, 0.9f, 0.2f, 0.1f, 0}, p.feel.accumulate = false, p.feel.byGroup = true,
  p.feel.byRim = true, p.feel.planeOffset = -0.2f;
  sc::BrushPreset q;
  REQUIRE(sc::readPreset(sc::writePreset(p), q));
  CHECK(q.name == p.name);
  CHECK(q.brush == p.brush);
  CHECK(q.size == p.size);
  CHECK(q.intensity == p.intensity);
  CHECK(q.focal == p.focal);
  CHECK(q.feel == p.feel);
  CHECK(!sc::readPreset("nonsense", q));
}

// ---- stage 7: whole-form tools and reversible detail --------------------------------------------------
namespace {
sc::TriMesh lumpy() {
  sc::TriMesh m = ball(4, 100);
  for (auto& p : m.v) p = p * (1 + 0.02f * std::sin(p.x * 0.3f) * std::sin(p.y * 0.3f) * std::sin(p.z * 0.3f));
  return m;
}
bool same(const std::vector<sc::V3>& a, const std::vector<sc::V3>& b) { return a == b; }
double roughness(const sc::TriMesh& m) {  // how far points stand from the middle of their neighbours, on the whole
  std::vector<sc::V3> sum(m.v.size());
  std::vector<int> n(m.v.size(), 0);
  for (auto t : m.t)
    for (int k = 0; k < 3; ++k) sum[std::size_t(t[k])] += m.v[std::size_t(t[(k + 1) % 3])], ++n[std::size_t(t[k])];
  double out = 0;
  for (std::size_t i = 0; i < m.v.size(); ++i)
    if (n[i]) out += std::abs((m.v[i] - sum[i] / float(n[i])).dot(m.v[i].normalized()));
  return out;
}
}  // namespace

TEST_CASE("sculpt: each whole-form tool moves the free points only, as one undo step") {
  sc::TriMesh m = lumpy();
  m.mask.assign(m.v.size(), 0);
  for (std::size_t i = 0; i < m.v.size(); ++i)
    if (m.v[i].x < -20) m.mask[i] = 1;
  for (int f = 0; f < int(sc::Form::Count); ++f) {
    CAPTURE(int(f));
    sc::Session s(m);
    sc::FormChange c;
    c.form = sc::Form(f), c.amount = 0.5f;
    REQUIRE(s.deform(c));
    const auto out = s.mesh();
    float held = 0, free = 0;
    for (std::size_t i = 0; i < m.v.size(); ++i) (m.mask[i] > 0.5f ? held : free) = std::max(m.mask[i] > 0.5f ? held : free, (out.v[i] - m.v[i]).length());
    CHECK(held == 0);
    CHECK(free > 0.05f);
    CHECK(s.undoDepth() == 1);
    REQUIRE(s.undo());
    CHECK(same(s.mesh().v, m.v));
  }
}

TEST_CASE("sculpt: the whole-form tools do what their names say") {
  const sc::TriMesh m = lumpy();
  auto with = [&](sc::Form form, float amount, int axis = 2) {
    sc::Session s(m);
    sc::FormChange c;
    c.form = form, c.amount = amount, c.axis = axis;
    s.deform(c);
    return s.mesh();
  };
  const double volume = sc::report(m).volume;
  CHECK(roughness(with(sc::Form::Smooth, 1)) < roughness(m) * 0.6);
  CHECK(roughness(with(sc::Form::Sharpen, 0.5f)) > roughness(m) * 1.2);
  CHECK(roughness(with(sc::Form::Polish, 1)) < roughness(m) * 0.8);
  CHECK(std::abs(sc::report(with(sc::Form::Polish, 1)).volume - volume) < std::abs(sc::report(with(sc::Form::Smooth, 1)).volume - volume));
  CHECK(sc::report(with(sc::Form::Inflate, 0.5f)).volume > volume * 1.01);
  CHECK(sc::report(with(sc::Form::Inflate, -0.5f)).volume < volume * 0.99);
  const sc::V3 centre = (sc::bounds(m).lo + sc::bounds(m).hi) * 0.5f;
  const auto twisted = with(sc::Form::Twist, 1), stretched = with(sc::Form::Stretch, 1), tapered = with(sc::Form::Taper, 0.5f), bent = with(sc::Form::Bend, 0.5f);
  for (std::size_t i = 0; i < m.v.size(); i += 7) {
    CHECK(twisted.v[i].z == m.v[i].z);
    CHECK(std::hypot(twisted.v[i].x - centre.x, twisted.v[i].y - centre.y) == doctest::Approx(std::hypot(m.v[i].x - centre.x, m.v[i].y - centre.y)).epsilon(0.001));
  }
  CHECK(sc::bounds(stretched).hi.z - sc::bounds(stretched).lo.z == doctest::Approx(2 * (sc::bounds(m).hi.z - sc::bounds(m).lo.z)).epsilon(0.001));
  float top = 0, bottom = 0;
  for (auto& p : tapered.v) (p.z > 60 ? top : bottom) = std::max(p.z > 60 ? top : bottom, p.z > 60 || p.z < -60 ? std::hypot(p.x, p.y) : 0);
  CHECK(top > bottom * 1.3f);
  CHECK(furthest(bent, m) > 10);
  // Held by features: where polygroup borders meet, the corners stay.
  sc::TriMesh box = cube(16);
  for (std::size_t i = 0; i < box.v.size(); ++i) box.v[i] = box.v[i] * (1 + 0.01f * float(i % 5));
  sc::Session s(box), plain(box);
  REQUIRE(s.groupsByNormals(40) == 6);
  sc::FormChange c;
  c.form = sc::Form::PolishByFeatures, c.amount = 1;
  s.deform(c);
  c.form = sc::Form::Polish;
  plain.deform(c);
  float held = 0, loose = 0;
  for (std::size_t i = 0; i < box.v.size(); ++i)
    if (std::abs(box.v[i].x) > 0.99f && std::abs(box.v[i].y) > 0.99f && std::abs(box.v[i].z) > 0.99f)
      held = std::max(held, (s.mesh().v[i] - box.v[i]).length()), loose = std::max(loose, (plain.mesh().v[i] - box.v[i]).length());
  CHECK(held == 0);
  CHECK(loose > 0.02f);
  // Noise from an alpha.
  sc::Session noisy(m);
  sc::FormChange n;
  n.form = sc::Form::Noise, n.amount = 1, n.alpha = &sc::builtInAlphas().front(), n.size = 20;
  REQUIRE(noisy.deform(n));
  CHECK(furthest(noisy.mesh(), m) > 0.5f);
}

TEST_CASE("sculpt: the gizmo moves what is not masked") {
  sc::TriMesh m = lumpy();
  m.mask.assign(m.v.size(), 0);
  for (std::size_t i = 0; i < m.v.size(); ++i) m.mask[i] = m.v[i].z < 0 ? 1.0f : 0.0f;
  sc::Session s(m);
  REQUIRE(s.beginTransform());
  s.transform({1, 0, 0, 5, 0, 1, 0, 0, 0, 0, 1, 0});
  s.transform({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 30});  // each from where the drag began
  s.endTransform();
  const auto out = s.mesh();
  for (std::size_t i = 0; i < m.v.size(); i += 5) CHECK((out.v[i] - m.v[i] - sc::V3{0, 0, m.mask[i] > 0.5f ? 0.0f : 30.0f}).length() < 1e-4f);
  CHECK(s.undoDepth() == 1);
  s.undo();
  CHECK(same(s.mesh().v, m.v));
}

TEST_CASE("sculpt: a morph target is stored, switched to and brushed back") {
  const sc::TriMesh m = ball(4, 100);
  sc::Session s(m);
  CHECK(!s.hasMorph());
  CHECK(!s.switchMorph());
  s.storeMorph();
  CHECK(s.hasMorph());
  stroke(s, sc::Brush::ClayBuildup);
  const auto shaped = s.mesh();
  REQUIRE(s.switchMorph());
  CHECK(same(s.mesh().v, m.v));
  REQUIRE(s.switchMorph());
  CHECK(same(s.mesh().v, shaped.v));
  stroke(s, sc::Brush::Morph);
  CHECK(furthest(s.mesh(), m) < furthest(shaped, m));
  s.undo(), s.undo(), s.undo();  // the brush and the two switches
  CHECK(same(s.mesh().v, shaped.v));
  REQUIRE(s.switchMorph());
  CHECK(same(s.mesh().v, m.v));
}

TEST_CASE("sculpt: layers can be turned down, removed and are dropped when the faces change") {
  const sc::TriMesh m = ball(4, 100);
  sc::Session s(m);
  REQUIRE(s.addLayer("Pores") == 0);
  stroke(s, sc::Brush::Standard);
  const auto shaped = s.mesh();
  CHECK(s.layers().at(0).recording);
  s.stopRecording();
  REQUIRE(s.setLayerStrength(0, 0));
  CHECK(furthest(s.mesh(), m) < 1e-4f);
  REQUIRE(s.setLayerStrength(0, 0.5f));
  CHECK(furthest(s.mesh(), m) == doctest::Approx(furthest(shaped, m) / 2).epsilon(0.001));
  REQUIRE(s.setLayerStrength(0, 1));
  CHECK(furthest(s.mesh(), shaped) < 1e-4f);
  REQUIRE(s.deleteLayer(0));
  CHECK(furthest(s.mesh(), m) < 1e-4f);
  CHECK(s.layers().empty());
  REQUIRE(s.undo());
  CHECK(furthest(s.mesh(), shaped) < 1e-4f);
  REQUIRE(s.layers().size() == 1);
  CHECK(s.layers()[0].name == "Pores");
  // Other faces: the layer cannot follow.
  s.replace(ball(3, 100));
  CHECK(s.layers().empty());
  CHECK(!s.takeNote().empty());
  REQUIRE(s.undo());
  CHECK(s.layers().size() == 1);
  CHECK(furthest(s.mesh(), shaped) < 1e-4f);
}

TEST_CASE("sculpt: a mesh takes the shape of another that lies near") {
  const sc::TriMesh flat = sheet(40, 20);
  sc::TriMesh hill = sheet(80, 25);
  for (auto& p : hill.v) p.z = 2 * std::exp(-(p.x * p.x + p.y * p.y) / 100);
  sc::Session s(flat);
  REQUIRE(s.projectFrom(hill, 5));
  CHECK(movedAt(flat, s.mesh(), 0, 0).z == doctest::Approx(2).epsilon(0.03));
  s.undo();
  CHECK(same(s.mesh().v, flat.v));
}

// ---- stage 6: brush families and icons -------------------------------------------------------------
TEST_CASE("sculpt: every brush is in one family, and its icon carries the colour of its kind") {
  std::vector<int> seen(std::size_t(sc::Brush::Count), 0);
  for (const auto& family : sc::brushFamilies()) {
    CHECK(!family.name.empty());
    for (auto b : family.brushes) ++seen[std::size_t(b)];
  }
  for (std::size_t b = 0; b < seen.size(); ++b) {
    CAPTURE(b);
    CHECK(seen[b] == 1);
  }
  std::vector<std::vector<std::uint8_t>> all;
  for (int b = 0; b < int(sc::Brush::Count); ++b) {
    CAPTURE(sc::brushName(sc::Brush(b)));
    all.push_back(sc::brushIcon(sc::Brush(b), 64));
    REQUIRE(all.back().size() == 64 * 64 * 4);
    // The stroke shows in the colour of the brush's kind; the rest of the form is grey.
    const auto want = sc::brushKindColour(sc::brushKind(sc::Brush(b)));
    int tinted = 0, grey = 0;
    for (std::size_t p = 0; p < all.back().size(); p += 4) {
      if (all.back()[p + 3] < 200) continue;
      const float r = all.back()[p], g = all.back()[p + 1], bl = all.back()[p + 2], top = std::max({r, g, bl}), low = std::min({r, g, bl});
      if (top - low < 0.12f * top) {
        ++grey;
        continue;
      }
      if (top < 30) continue;
      // same hue: the chroma points the same way
      const sc::V3 have = sc::V3{r - g, g - bl, bl - r}.normalized(), ask = sc::V3{float(want[0] - want[1]), float(want[1] - want[2]), float(want[2] - want[0])}.normalized();
      tinted += have.dot(ask) > 0.9f;
    }
    CHECK(tinted > 40);
    CHECK(grey > 300);
  }
  for (std::size_t i = 0; i < all.size(); ++i)
    for (std::size_t j = i + 1; j < all.size(); ++j) {
      CAPTURE(sc::brushName(sc::Brush(i)));
      CAPTURE(sc::brushName(sc::Brush(j)));
      int differ = 0;
      for (std::size_t p = 0; p < all[i].size(); p += 4) {
        int d = 0;
        for (std::size_t k = 0; k < 4; ++k) d += std::abs(int(all[i][p + k]) - int(all[j][p + k]));
        differ += d > 24;
      }
      CHECK(differ > 64 * 64 / 50);
    }
}

// ---- found in review -----------------------------------------------------------------------------------
TEST_CASE("sculpt: levels still work after a Sculptris stroke was undone") {
  sc::Session s(ball(3, 100));
  REQUIRE(s.divide(true));
  REQUIRE(s.goTo(1));
  REQUIRE(s.deleteHigher());
  const auto plain = s.mesh();
  sc::Detail det;
  det.on = true, det.edge = 4;
  stroke(s, sc::Brush::Standard, det);
  const auto worked = s.mesh();
  REQUIRE(worked.v.size() > plain.v.size());
  REQUIRE(s.undo());
  CHECK(s.mesh().v.size() == plain.v.size());
  REQUIRE(s.undo());  // the higher level is back
  REQUIRE(s.redo());
  REQUIRE(s.redo());  // and the stroke again, points it added and all
  CHECK(same(s.mesh().v, worked.v));
  CHECK(s.mesh().t == worked.t);
  REQUIRE(s.undo());
  REQUIRE(s.undo());
  CHECK(s.finest().t.size() == plain.t.size() * 4);
  REQUIRE(s.goTo(2));
  CHECK(s.mesh().t.size() == plain.t.size() * 4);
  REQUIRE(s.undo());
  REQUIRE(s.redo());
  CHECK(s.mesh().t.size() == plain.t.size() * 4);
}

TEST_CASE("sculpt: a morph target stored after a change of faces is put aside when that change is undone") {
  sc::Session s(ball(3, 100));
  const auto plain = s.mesh();
  sc::Detail det;
  det.on = true, det.edge = 4;
  stroke(s, sc::Brush::Standard, det);
  s.storeMorph();
  REQUIRE(s.undo());
  CHECK(!s.hasMorph());
  CHECK(!s.switchMorph());
  CHECK(same(s.mesh().v, plain.v));
  REQUIRE(s.redo());
  CHECK(s.hasMorph());  // back with the faces it belongs to
}

TEST_CASE("sculpt: changing another layer while one records stays with that other layer") {
  const sc::TriMesh m = ball(3, 100);
  sc::Session s(m);
  s.addLayer("A");
  stroke(s, sc::Brush::Standard);
  s.stopRecording();
  REQUIRE(furthest(s.mesh(), m) > 0.1f);
  s.addLayer("B");
  REQUIRE(s.setLayerStrength(0, 0));
  CHECK(furthest(s.mesh(), m) < 1e-3f);
  REQUIRE(s.deleteLayer(1));
  CHECK(furthest(s.mesh(), m) < 1e-3f);
  REQUIRE(s.undo());
  s.addLayer("C");  // B recording again after the undo, then C: A off must stay off
  REQUIRE(s.setLayerStrength(0, 1));
  REQUIRE(s.deleteLayer(0));
  CHECK(furthest(s.mesh(), m) < 1e-3f);
}

// ---- polygroups that keep clear of each other ------------------------------------------------------

namespace {
sc::TriMesh ballAt(int levels, float R, const sc::V3& c, int group) {
  sc::TriMesh m = ball(levels, R);
  for (auto& p : m.v) p += c;
  m.group.assign(m.t.size(), std::uint16_t(group));
  return m;
}
// Sides of faces of one group that go through a face of another; faces that share a point are left out.
std::size_t crossings(const sc::TriMesh& m) {
  std::vector<sc::Box3> box(m.t.size());
  std::vector<int> order(m.t.size());
  for (std::size_t f = 0; f < m.t.size(); ++f) {
    order[f] = int(f);
    for (int p : m.t[f]) box[f].add(m.v[std::size_t(p)]);
  }
  std::sort(order.begin(), order.end(), [&](int a, int b) { return box[std::size_t(a)].lo.x < box[std::size_t(b)].lo.x; });
  float wide = 0;
  for (auto& b : box) wide = std::max(wide, b.hi.x - b.lo.x);
  auto pierces = [&](int f, int g) {
    const sc::Tri &a = m.t[std::size_t(f)], &b = m.t[std::size_t(g)];
    const sc::V3 q[3] = {m.v[std::size_t(b[0])], m.v[std::size_t(b[1])], m.v[std::size_t(b[2])]}, n = (q[1] - q[0]).cross(q[2] - q[0]);
    for (int k = 0; k < 3; ++k) {
      const sc::V3 p0 = m.v[std::size_t(a[k])], p1 = m.v[std::size_t(a[(k + 1) % 3])];
      const float d0 = n.dot(p0 - q[0]), d1 = n.dot(p1 - q[0]);
      if (d0 * d1 >= 0) continue;
      const sc::V3 at = p0 + (p1 - p0) * (d0 / (d0 - d1));
      bool in = true;
      for (int j = 0; j < 3; ++j) in = in && n.dot((q[(j + 1) % 3] - q[j]).cross(at - q[j])) > 0;
      if (in) return true;
    }
    return false;
  };
  std::size_t count = 0;
  for (std::size_t i = 0; i < order.size(); ++i)
    for (std::size_t j = i + 1; j < order.size(); ++j) {
      const int f = order[i], g = order[j];
      const sc::Box3 &a = box[std::size_t(f)], &b = box[std::size_t(g)];
      if (b.lo.x > a.hi.x) break;
      if (m.groupAt(std::size_t(f)) == m.groupAt(std::size_t(g)) || a.lo.y > b.hi.y || b.lo.y > a.hi.y || a.lo.z > b.hi.z || b.lo.z > a.hi.z) continue;
      bool joined = false;
      for (int p : m.t[std::size_t(f)])
        for (int q : m.t[std::size_t(g)]) joined = joined || p == q;
      if (!joined && (pierces(f, g) || pierces(g, f))) ++count;
    }
  return count;
}
// The top of the large ball (group 1) worked up into the small one above it.
sc::TriMesh worked(sc::Brush brush, bool wrap, const sc::Detail& detail = {}) {
  const sc::TriMesh a = ballAt(5, 100, {0, 0, 0}, 1), b = ballAt(4, 40, {0, 0, 146}, 2);
  sc::Session s(sc::join({&a, &b}));
  sc::BrushSettings set;
  set.brush = brush, set.radius = 60, set.intensity = 0.7f, set.wrap = wrap;
  s.beginStroke(set, {}, detail);
  for (int i = 0; i < 40; ++i) {
    const sc::V3 out = sc::V3{20, float(i % 20) - 10, 97}.normalized();
    sc::Hit h;
    sc::Dab d;
    d.centre = sc::grabs(brush) ? sc::V3{0, 0, 100} : s.raycast(out * 105.5f, -out, h) ? h.point : out * 100;
    if (brush == sc::Brush::SnakeHook) d.centre = {0, 0, 100 + float(i) * 1.5f};
    d.view = sc::grabs(brush) ? sc::V3{0, -1, 0.3f} : out, d.up = {0, 1, 0};
    d.drag = brush == sc::Brush::Twist ? sc::V3{float(i) * 3, 0, 0} : sc::grabs(brush) ? sc::V3{0, 0, float(i) * 2} : sc::V3{0, 0.5f, 1.5f};
    s.dab(d);
  }
  s.endStroke();
  return s.mesh();
}
}  // namespace

TEST_CASE("sculpt: wrapped strokes never pass through another polygroup") {
  CHECK(crossings(worked(sc::Brush::Move, false)) > 100);        // what it is about
  CHECK(crossings(worked(sc::Brush::ClayBuildup, false)) > 20);
  const sc::TriMesh still = ballAt(4, 40, {0, 0, 146}, 2);
  for (int k = 0; k < int(sc::Brush::Count); ++k) {
    const sc::Brush b = sc::Brush(k);
    if (b == sc::Brush::Mask || b == sc::Brush::PaintGroup || b == sc::Brush::Morph) continue;
    CAPTURE(sc::brushName(b));
    const sc::TriMesh out = worked(b, true);
    CHECK(crossings(out) == 0);
    CHECK(sc::report(out).closed());
    float moved = 0, other = 0;                  // the other piece has not moved, the worked one has
    const std::size_t own = out.v.size() - still.v.size();
    for (std::size_t p = 0; p < still.v.size(); ++p) other = std::max(other, (out.v[own + p] - still.v[p]).length());
    for (std::size_t p = 0; p < own; ++p) moved = std::max(moved, std::abs(out.v[p].length() - 100));
    CHECK(other == 0);
    if (b != sc::Brush::Relax && b != sc::Brush::Twist) CHECK(moved > 0.3f);
  }
  CHECK(crossings(worked(sc::Brush::ClayBuildup, true, {true, 6})) == 0);  // also while triangles are added
  CHECK(crossings(worked(sc::Brush::SnakeHook, true, {true, 6})) == 0);
}

TEST_CASE("sculpt: a pulled piece closes round the one in its way, and undo is exact") {
  const sc::TriMesh a = ballAt(5, 100, {0, 0, 0}, 1), b = ballAt(4, 40, {0, 0, 150}, 2);
  const sc::TriMesh m = sc::join({&a, &b});
  sc::Session s(m);
  sc::BrushSettings set;
  set.brush = sc::Brush::Move, set.radius = 90, set.intensity = 1, set.wrap = true;
  s.beginStroke(set, {}, {});
  for (int i = 0; i < 50; ++i) {
    sc::Dab d;
    d.centre = {0, 0, 100}, d.view = {0, -1, 0.3f}, d.drag = {0, 0, float(i) * 1.8f};
    s.dab(d);
  }
  s.endStroke();
  const sc::TriMesh out = s.mesh();
  CHECK(crossings(out) == 0);
  // Beside the small ball the clay has come up past its lowest point (110); right under it, it has not.
  float beside = 0, under = 0;
  for (std::size_t p = 0; p < a.v.size(); ++p) {
    const float r = std::hypot(out.v[p].x, out.v[p].y);
    if (r > 36) beside = std::max(beside, out.v[p].z);
    if (r < 5 && out.v[p].z > 0) under = std::max(under, out.v[p].z);
  }
  CHECK(beside > 135);
  CHECK(under > 108.5f);
  CHECK(under < 110.5f);
  CHECK(s.undo());
  CHECK(furthest(s.mesh(), m) == 0);
  CHECK(s.redo());
  CHECK(furthest(s.mesh(), out) == 0);
}

TEST_CASE("sculpt: wrapping between groups of one surface, across a mirror and round an open sheet") {
  {  // two balls, one each side of the mirror, pulled together
    const sc::TriMesh a = ballAt(4, 35, {-45, 0, 0}, 1), b = ballAt(4, 35, {45, 0, 0}, 2);
    for (const bool wrap : {false, true}) {
      sc::Session s(sc::join({&a, &b}));
      sc::BrushSettings set;
      set.brush = sc::Brush::Move, set.radius = 45, set.intensity = 1, set.wrap = wrap, set.frontOnly = false;
      sc::Symmetry sym;
      sym.x = true;
      s.beginStroke(set, sym, {});
      for (int i = 0; i < 40; ++i) {
        sc::Dab d;
        d.centre = {-10, 0, 0}, d.view = {0, -1, 0}, d.drag = {float(i), 0, 0};
        s.dab(d);
      }
      s.endStroke();
      CHECK((crossings(s.mesh()) == 0) == wrap);
    }
  }
  {  // a sheet pulled down over a ball
    sc::TriMesh a = shapes::sheet({-90, -90, 50}, {180, 0, 0}, {0, 180, 0}, 60);
    a.group.assign(a.t.size(), 1);
    const sc::TriMesh b = ballAt(4, 45, {0, 0, 0}, 2);
    sc::Session s(sc::join({&a, &b}));
    sc::BrushSettings set;
    set.brush = sc::Brush::Move, set.radius = 95, set.intensity = 1, set.wrap = true;
    s.beginStroke(set, {}, {});
    for (int i = 0; i < 50; ++i) {
      sc::Dab d;
      d.centre = {0, 0, 50}, d.view = {0, 0, 1}, d.drag = {0, 0, -1.4f * float(i)};
      s.dab(d);
    }
    s.endStroke();
    const sc::TriMesh out = s.mesh();
    CHECK(crossings(out) == 0);
    float low = 1e9f, top = -1e9f;
    for (std::size_t p = 0; p < a.v.size(); ++p) {
      low = std::min(low, out.v[p].z);
      if (std::hypot(out.v[p].x, out.v[p].y) < 5) top = std::max(top, out.v[p].z);
    }
    CHECK(low < 15);                             // beside the ball, whose top is at 45
    CHECK(top > 45);
    CHECK(top < 46);
  }
  {  // a plate's two halves are groups of one surface: one is worked, their border and the other stay
    sc::TriMesh m = shapes::sheet({-50, -50, 0}, {100, 0, 0}, {0, 100, 0}, 40);
    m.group.resize(m.t.size());
    for (std::size_t f = 0; f < m.t.size(); ++f) m.group[f] = m.v[std::size_t(m.t[f][0])].x + m.v[std::size_t(m.t[f][1])].x + m.v[std::size_t(m.t[f][2])].x < 0 ? 1 : 2;
    sc::Session s(m);
    sc::BrushSettings set;
    set.brush = sc::Brush::Move, set.radius = 45, set.intensity = 1, set.wrap = true;
    s.beginStroke(set, {}, {});
    for (int i = 0; i < 40; ++i) {
      sc::Dab d;
      d.centre = {-20, 0, 0}, d.view = {0, 0, 1}, d.drag = {float(i) * 1.5f, 0, std::sin(float(i) / 39 * 3.14159f) * 25 - float(i) * 0.2f};
      s.dab(d);
    }
    s.endStroke();
    const sc::TriMesh out = s.mesh();
    CHECK(crossings(out) == 0);
    CHECK(furthest(out, m) > 10);
    for (std::size_t p = 0; p < m.v.size(); ++p)
      if (m.v[p].x > -0.1f) CHECK((out.v[p] - m.v[p]).length() == 0);
  }
}

TEST_CASE("sculpt: what overlapped already can still be worked, and be lifted clear") {
  const sc::TriMesh a = ballAt(4, 40, {0, 0, 120}, 1), b = ballAt(5, 100, {0, 0, 0}, 2);
  const sc::TriMesh m = sc::join({&a, &b});
  CHECK(crossings(m) > 50);
  sc::Session s(m);
  sc::BrushSettings set;
  set.brush = sc::Brush::Move, set.radius = 120, set.intensity = 1, set.wrap = true, set.frontOnly = false;
  s.beginStroke(set, {}, {});
  sc::Dab d;
  d.centre = {0, 0, 160}, d.view = {0, 0, 1}, d.drag = {0, 0, 5};
  s.dab(d);
  s.endStroke();
  CHECK(furthest(s.mesh(), m) > 4);
  s.undo();
  std::size_t left = 0;
  CHECK(s.liftClear(1, 0.5f, &left) > 50);
  CHECK(left == 0);
  const sc::TriMesh out = s.mesh();
  CHECK(crossings(out) == 0);
  float low = 1e9f;
  for (std::size_t p = 0; p < a.v.size(); ++p) low = std::min(low, out.v[p].length());
  CHECK(low > 100);
  CHECK(low < 102);
  CHECK(s.liftClear(1) == 0);                    // nothing more to do
  CHECK(s.undo());
  CHECK(furthest(s.mesh(), m) == 0);
}

TEST_CASE("sculpt: polygroups are listed, named, merged and shown one by one") {
  const sc::TriMesh a = ballAt(2, 10, {0, 0, 0}, 1), b = ballAt(2, 10, {30, 0, 0}, 2), c = ballAt(1, 10, {60, 0, 0}, 3);
  sc::Session s(sc::join({&a, &b, &c}));
  CHECK(s.looseParts() == 3);
  s.nameGroup(2, "Snake"), s.nameGroup(3, "Moon");
  auto list = s.groups();
  REQUIRE(list.size() == 3);
  CHECK(list[1].name == "Snake");
  CHECK(list[1].faces == b.t.size());
  CHECK(s.showGroup(2, false));
  CHECK(s.groups()[1].shown == 0);
  CHECK(s.groups()[0].shown == a.t.size());
  CHECK(s.showGroup(2, true));
  CHECK(s.hiddenTriangles() == 0);
  const int made = s.newGroup("Eye");
  CHECK(made == 4);
  CHECK(s.groups().back().faces == 0);
  CHECK(s.mergeGroups({2, 3}, 2) == c.t.size());
  list = s.groups();
  REQUIRE(list.size() == 3);
  CHECK(list[1].name == "Snake");
  CHECK(list[1].faces == b.t.size() + c.t.size());
  CHECK(s.undo());
  CHECK(s.groups()[2].name == "Moon");
  CHECK(s.groups()[2].faces == c.t.size());
  CHECK(s.redo());
  CHECK(s.groups().size() == 3);
  // Groups made anew take the numbers over, so the names go, and undo brings them back.
  CHECK(s.autoGroups() == 3);
  for (auto& g : s.groups()) CHECK(g.name.empty());
  s.undo();
  CHECK(s.groups()[1].name == "Snake");
}

TEST_CASE("sculpt: DynaMesh keeps polygroups apart when asked") {
  const sc::TriMesh a = ballAt(4, 40, {0, 0, 0}, 1), b = ballAt(4, 40, {0, 0, 79}, 2), c = ballAt(3, 10, {90, 0, 0}, 2);
  const sc::TriMesh m = sc::join({&a, &b, &c});
  sc::DynaMeshOptions o;
  o.resolution = 96;
  const sc::TriMesh fused = sc::dynamesh(m, o);
  o.apart = true;
  const sc::TriMesh apart = sc::dynamesh(m, o);
  CHECK(sc::report(fused).parts == 2);
  const auto r = sc::report(apart);
  CHECK(r.parts == 3);
  CHECK(r.closed());
  CHECK(std::set<std::uint16_t>(apart.group.begin(), apart.group.end()) == std::set<std::uint16_t>{1, 2});
  // One size of face for all: the pieces are not each cut into 96.
  CHECK(double(apart.t.size()) / double(fused.t.size()) > 0.8);
  CHECK(double(apart.t.size()) / double(fused.t.size()) < 1.3);
}

TEST_CASE("sculpt: polygroups are kept with a mesh as text") {
  ak::Mesh m;
  for (int i = 0; i < 12; ++i) m.v.push_back({double(i % 4), double(i / 4), 0});
  for (int j = 0; j < 2; ++j)
    for (int i = 0; i < 3; ++i) m.f.push_back(i ? ak::Mesh::Face{j * 4 + i, j * 4 + i + 1, j * 4 + i + 5, j * 4 + i + 4} : ak::Mesh::Face{j * 4, j * 4 + 1, j * 4 + 4});
  const std::vector<std::uint16_t> of{1, 1, 40000, 0, 2, 2};
  const std::map<int, std::string> names{{1, "Left arm 100%"}, {2, "\xe0\xa4\xa8\xe0\xa4\xbe\xe0\xa4\x97"}};
  const std::string text = sc::writeGroups(m, of, names);
  std::vector<std::uint16_t> back;
  std::map<int, std::string> called;
  REQUIRE(sc::readGroups(text, m, back, called));
  CHECK(back == of);
  CHECK(called == names);
  ak::Mesh other = m;
  std::swap(other.f[0], other.f[3]);
  CHECK(!sc::readGroups(text, other, back, called));
  CHECK(!sc::readGroups("1 6 zz 1.zzzz", m, back, called));
  CHECK(!sc::readGroups("nonsense", m, back, called));
  CHECK(sc::writeGroups(m, std::vector<std::uint16_t>(6, 0), {}).empty());
  // The way there and back through a sculpt: each face finds its triangle again.
  std::vector<int> faceOf, triOf;
  const sc::TriMesh t = sc::fromMesh(m, {}, nullptr, &faceOf);
  REQUIRE(faceOf.size() == t.t.size());
  const ak::Mesh out = sc::toMesh(t, {}, &triOf);
  REQUIRE(triOf.size() == out.f.size());
  for (std::size_t f = 0; f < triOf.size(); ++f) CHECK(faceOf[std::size_t(triOf[f])] == int(f));
}

TEST_CASE("sculpt: polygroups come back with the mesh from a 3dm file") {
  const sc::TriMesh a = ballAt(3, 40, {0, 0, 0}, 1), b = ballAt(2, 20, {80, 0, 0}, 2);
  sc::DynaMeshOptions o;                         // quads and triangles, as sculpts come out
  o.resolution = 48, o.apart = true;
  for (const sc::TriMesh& t : {sc::join({&a, &b}), sc::dynamesh(sc::join({&a, &b}), o)}) {
    std::vector<int> triOf;
    const ak::Mesh m = sc::toMesh(t, {1000, 2000, 0}, &triOf);
    std::vector<std::uint16_t> of;
    for (int f : triOf) of.push_back(std::uint16_t(t.groupAt(std::size_t(f))));
    Document doc;
    Object obj;
    obj.shape = mesh::toShape(m);
    obj.userText[sc::kGroupsKey] = sc::writeGroups(m, of, {{2, "Moon"}});
    doc.add(std::move(obj));
    const auto file = std::filesystem::temp_directory_path() / "sculpt_groups.3dm";
    Document back;
    if (!io::has3dmSupport()) return;
    io::save3dm(doc, file.string(), {});
    io::importFile(back, file.string());
    REQUIRE(back.objectIds().size() == 1);
    const auto kept = back.get(back.objectIds().front());
    std::vector<std::uint16_t> read;
    std::map<int, std::string> names;
    REQUIRE(sc::readGroups(kept->userText.at(sc::kGroupsKey), *mesh::of(kept->shape), read, names));
    CHECK(read == of);
    CHECK(names[2] == "Moon");
    std::filesystem::remove(file);
  }
}
