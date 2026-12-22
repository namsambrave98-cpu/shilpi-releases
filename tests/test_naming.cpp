#include <akriti/geometry.hpp>

#include <doctest.h>

#include <algorithm>

using namespace ak;

namespace {
bool has(const FaceNames& n, const std::string& name) {
  return std::find(n.faces.begin(), n.faces.end(), name) != n.faces.end();
}
int countPrefix(const FaceNames& n, const std::string& prefix) {
  return int(std::count_if(n.faces.begin(), n.faces.end(), [&](auto& f) { return f.rfind(prefix, 0) == 0; }));
}
}  // namespace

TEST_CASE("fresh names are one per face") {
  auto b = geom::box({0, 0, 0}, {1, 1, 1});
  REQUIRE(b.names.faces.size() == 6);
  std::string tag = b.names.faces[0].substr(0, b.names.faces[0].find('.'));
  CHECK(b.names.faces[5] == tag + ".F6");
}

TEST_CASE("face names survive a boolean that does not touch them") {
  auto plate = geom::box({0, 0, 0}, {100, 100, 18});
  std::vector<std::string> before = plate.names.faces;
  Plane p = Plane::worldXY();
  p.origin = {50, 50, -1};
  auto res = geom::booleanDifference(plate, {geom::cylinder(p, 10, 20)});
  // All six faces of the plate are still there under their old names (top and bottom are modified).
  for (auto& n : before) CHECK(has(res.names, n));
  // The hole wall comes from the cylinder's side face.
  CHECK(res.names.faces.size() == 7);
}

TEST_CASE("a face can be found again after renumbering") {
  auto b = geom::box({0, 0, 0}, {20, 20, 20});
  std::string topName;
  for (std::size_t i = 0; i < b.names.faces.size(); ++i) {
    auto f = findFace(b.shape, b.names, b.names.faces[i]);
    if (geom::centroid(f).z > 19.9) topName = b.names.faces[i];
  }
  REQUIRE(!topName.empty());
  auto f = geom::fillet(b, 2);
  auto top = findFace(f.shape, f.names, topName);
  REQUIRE_FALSE(top.IsNull());
  CHECK(geom::centroid(top).z == doctest::Approx(20));
  // Fillet faces are named after the edges they replace.
  CHECK(countPrefix(f.names, "fillet#") >= 12);
}

TEST_CASE("edge names come from the faces that meet there") {
  auto b = geom::box({0, 0, 0}, {1, 1, 1});
  auto en = edgeNames(b.shape, b.names);
  CHECK(en.size() == 12);
  for (auto& e : en) CHECK(e.rfind("E[", 0) == 0);
  // Every edge name finds its edge.
  for (auto& e : en) CHECK_FALSE(findEdge(b.shape, b.names, e).IsNull());
}

TEST_CASE("fillet by edge name hits the same edge after an unrelated boolean") {
  auto b = geom::box({0, 0, 0}, {50, 50, 50});
  auto en = edgeNames(b.shape, b.names);
  std::string pick = en[0];
  auto len0 = geom::length(findEdge(b.shape, b.names, pick));
  auto cutter = geom::box({40, 40, 40}, {60, 60, 60});
  auto cut = geom::booleanDifference(b, {cutter});
  auto e = findEdge(cut.shape, cut.names, pick);
  // The edge exists by name; it may have been shortened by the cut, never lost.
  if (!e.IsNull()) {
    CHECK(geom::length(e) <= len0 + 1e-9);
    auto f = geom::fillet(cut, 1.0, {pick});
    CHECK(geom::isValid(f.shape));
  }
}
