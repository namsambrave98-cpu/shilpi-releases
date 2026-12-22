// Clipping planes: made on the construction plane, flipped, switched on and off; sections.
#include <akriti/clipping.hpp>
#include <akriti/commands.hpp>

#include <doctest.h>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
}

TEST_CASE("Clipping planes cut away the side their normal points to") {
  Document d;
  run(d, "Sphere 0,0,0 30");
  auto c = run(d, "ClippingPlane -60,-60,10 100,60,10")[0];
  auto planes = clip::active(d);
  REQUIRE(planes.size() == 1);
  CHECK(planes[0].normal.z == doctest::Approx(1));
  CHECK(planes[0].origin.z == doctest::Approx(10));
  CHECK(clip::clipped(planes, {0, 0, 20}));
  CHECK(!clip::clipped(planes, {0, 0, 0}));
  run(d, "Flip #" + std::to_string(c) + " enter");
  planes = clip::active(d);
  CHECK(planes[0].normal.z == doctest::Approx(-1));
  CHECK(clip::clipped(planes, {0, 0, 0}));
  run(d, "ClippingSections");
  CHECK(d.objectCount() == 3);
  run(d, "DisableClippingPlane #" + std::to_string(c) + " enter");
  CHECK(clip::active(d).empty());
  run(d, "EnableClippingPlane #" + std::to_string(c) + " enter");
  CHECK(clip::active(d).size() == 1);
  run(d, "Hide #" + std::to_string(c) + " enter");
  CHECK(clip::active(d).empty());  // a hidden clipping plane cuts nothing
}
