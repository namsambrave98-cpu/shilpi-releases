// Faults from the handover list that had been left for later.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/surfaces.hpp>

#include <doctest.h>

#include <cmath>
#include <string>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
std::string id(ObjectId i) { return "#" + std::to_string(i); }
}  // namespace

TEST_CASE("a free-form loft that is developable unrolls with its area kept") {
  Document d;
  auto a = run(d, "Circle 0,0,0 10")[0];
  auto b = run(d, "Circle 0,0,10 5")[0];
  auto s = run(d, "Loft " + id(a) + " " + id(b) + " enter")[0];
  auto flat = run(d, "UnrollSrf " + id(s) + " enter");
  REQUIRE(flat.size() == 1);
  const double cone = 3.141592653589793 * 15 * std::sqrt(125.0);
  CHECK(geom::area(d.get(flat[0])->shape) == doctest::Approx(cone).epsilon(0.002));
  const BBox box = geom::boundingBox(d.get(flat[0])->shape);
  CHECK(box.size().z < 1e-5);
}

TEST_CASE("a twisted surface is refused rather than stretched") {
  Document d;
  auto a = run(d, "Line 0,0,0 10,0,0")[0];
  auto b = run(d, "Line 0,10,0 10,10,8")[0];
  auto s = run(d, "Loft " + id(a) + " " + id(b) + " enter")[0];
  CHECK_THROWS(srf::unrollSrf(d.get(s)->shape));
}

TEST_CASE("Intersect finds where a mesh and a surface cross") {
  Document d;
  auto m = run(d, "MeshBox 0,0,0 10,10,0 10")[0];
  auto p = run(d, "Plane -5,-5,5 15,15,5")[0];
  auto made = run(d, "Intersect " + id(m) + " " + id(p) + " enter");
  REQUIRE(!made.empty());
  double length = 0;
  for (auto i : made) length += geom::length(d.get(i)->shape);
  CHECK(length == doctest::Approx(40).epsilon(0.01));
}

TEST_CASE("SelBoundary takes meshes") {
  Document d;
  auto edge = run(d, "Rectangle -1,-1 11,11")[0];
  auto in = run(d, "MeshBox 0,0,0 10,10,0 10")[0];
  auto across = run(d, "MeshBox 8,8,0 30,30,0 3")[0];
  auto away = run(d, "MeshBox 40,40,0 50,50,0 3")[0];
  d.clearSelection();
  run(d, "SelBoundary " + id(edge) + " Window");
  CHECK(d.selection().count(in) == 1);
  CHECK(d.selection().count(across) == 0);
  d.clearSelection();
  run(d, "SelBoundary " + id(edge) + " Crossing");
  CHECK(d.selection().count(in) == 1);
  CHECK(d.selection().count(across) == 1);
  CHECK(d.selection().count(away) == 0);
}

TEST_CASE("DevLoft says when its surface cannot be developable") {
  Document d;
  std::vector<std::string> said;
  auto log = [&](const std::string& s) { said.push_back(s); };
  auto twisted = [&] {
    for (auto& s : said)
      if (s.find("No exact developable") != std::string::npos) return true;
    return false;
  };
  auto a = run(d, "Line 0,0,0 10,0,0")[0];
  auto b = run(d, "Line 0,10,0 10,10,0")[0];
  CommandSession::runLine(d, "DevLoft " + id(a) + " " + id(b) + " 8", Plane::worldXY(), log);
  CHECK(!twisted());
  auto c = run(d, "Line 0,10,0 10,10,8")[0];
  CommandSession::runLine(d, "DevLoft " + id(a) + " " + id(c) + " 8", Plane::worldXY(), log);
  CHECK(twisted());
}
