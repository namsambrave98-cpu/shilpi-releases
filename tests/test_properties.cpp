// What the Properties panel sets on an object: isocurves and shadows, kept through .akr and .3dm
// and copied by MatchProperties.
#include <akriti/commands.hpp>
#include <akriti/io.hpp>
#include <akriti/tessellate.hpp>

#include <doctest.h>

#include "test_tmp.hpp"

#include <algorithm>
#include <cmath>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
std::size_t isoSegments(const DisplayMesh& m) { return std::size_t(std::count(m.segmentEdge.begin(), m.segmentEdge.end(), 0u)); }
}  // namespace

TEST_CASE("Isocurves are lines on the faces only, beside the edges") {
  Document d;
  const auto ball = run(d, "Sphere 0,0,0 100")[0];
  const auto plain = tessellate(d.get(ball)->shape);
  const auto wired = tessellate(d.get(ball)->shape, {.isocurves = 1});
  CHECK(isoSegments(plain) == 0);
  CHECK(isoSegments(wired) > 100);
  CHECK(wired.edgePolylines.size() == plain.edgePolylines.size());  // nothing new to snap to
  for (std::size_t s = 0; s < wired.segmentEdge.size(); ++s) {
    if (wired.segmentEdge[s]) continue;
    const float* p = &wired.edgePoints[6 * s];
    const Vec3 a = wired.origin + Vec3{p[0], p[1], p[2]};
    CHECK(a.length() == doctest::Approx(100).epsilon(1e-4));
  }
  // A face with a hole: no line runs across the hole.
  const auto plate = run(d, "Rectangle -100,-100,0 100,100,0")[0];
  const auto hole = run(d, "Circle 0,0,0 50")[0];
  d.selectOnly({plate, hole});
  const auto face = run(d, "PlanarSrf #" + std::to_string(plate) + " #" + std::to_string(hole) + " enter");
  REQUIRE(face.size() >= 1);
  const auto cut = tessellate(d.get(face[0])->shape, {.isocurves = 1});
  REQUIRE(isoSegments(cut) > 0);
  for (std::size_t s = 0; s < cut.segmentEdge.size(); ++s) {
    if (cut.segmentEdge[s]) continue;
    const float* p = &cut.edgePoints[6 * s];
    const Vec3 a = cut.origin + Vec3{p[0], p[1], p[2]}, b = cut.origin + Vec3{p[3], p[4], p[5]}, mid = (a + b) * 0.5;
    CHECK(std::hypot(mid.x, mid.y) > 48);
  }
}

TEST_CASE("Isocurves and shadows are kept in files and copied by MatchProperties") {
  Document d;
  const auto box = run(d, "Box 0,0,0 100,100,0 50")[0];
  const auto other = run(d, "Box 200,0,0 300,100,0 50")[0];
  Object o = *d.get(box);
  o.isocurves = 3, o.castsShadows = false, o.receivesShadows = false;
  d.replace(box, o);

  for (const char* name : {"props.akr", "props.3dm"}) {
    const std::string path = std::string(AKRITI_TEST_TMP) + "/" + name;
    io::exportFile(d, path);
    Document back;
    io::importFile(back, path);
    int found = 0;
    for (auto id : back.objectIds()) {
      const auto k = back.get(id);
      const bool set = k->isocurves == 3;
      found += set;
      CHECK(k->castsShadows == !set);
      CHECK(k->receivesShadows == !set);
      CHECK(k->userText.empty());
    }
    CHECK_MESSAGE(found == 1, name);
  }

  run(d, "MatchProperties #" + std::to_string(other) + " enter #" + std::to_string(box) + " enter");
  CHECK(d.get(other)->isocurves == 3);
  CHECK_FALSE(d.get(other)->castsShadows);
  CHECK_FALSE(d.get(other)->receivesShadows);
}
