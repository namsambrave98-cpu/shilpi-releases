// Surface commands that the handover list marked High.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include <doctest.h>

#include <string>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
std::string ref(ObjectId i) { return "#" + std::to_string(i); }
}  // namespace

TEST_CASE("Surface commands show what they would make before the last answer, without making it") {
  Document d;
  auto c = run(d, "Circle 0,0 10")[0];
  auto path = run(d, "Line 0,0,0 0,0,50")[0];
  d.clearSelection();
  CommandSession s(d);
  auto shown = [&](const std::string& cmd, const std::vector<std::string>& answers, std::optional<Vec3> cursor) {
    d.clearSelection();
    s.start(cmd);
    for (auto& a : answers) s.feedText(a);
    const std::size_t before = d.objectCount();
    auto p = s.preview(cursor);
    CHECK(d.objectCount() == before);
    s.cancel();
    return p && !p->shapes.empty();
  };
  CHECK(shown("ExtrudeCrvToPoint", {ref(c), "enter"}, Vec3{0, 0, 20}));
  CHECK(shown("ExtrudeCrvTapered", {ref(c), "enter"}, std::nullopt));
  CHECK(shown("Ribbon", {ref(c)}, std::nullopt));
  CHECK(shown("Spiral", {"0,0,0", "0,0,50", "10", "20"}, std::nullopt));
  CHECK(shown("Catenary", {"0,0,0", "100,0,0"}, std::nullopt));
  (void)path;
}

TEST_CASE("Commands that change objects show the change before the last answer") {
  Document d;
  auto rect = run(d, "Rectangle 0,0 20,10")[0];
  auto box = run(d, "Box 40,0 60,20 20")[0];
  auto mesh = run(d, "MeshBox 80,0 90,10 10 XFaces=1 YFaces=1 ZFaces=1")[0];
  CommandSession s(d);
  auto shown = [&](const std::string& line, std::optional<Vec3> cursor) {
    d.clearSelection();
    s.start(line);
    const auto before = d.objectCount();
    const auto shape = d.get(rect)->shape;
    auto p = s.preview(cursor);
    CHECK(d.objectCount() == before);
    CHECK(d.get(rect)->shape.IsEqual(shape));
    s.cancel();
    return p && !p->shapes.empty();
  };
  CHECK(shown("FilletCorners " + ref(rect) + " enter", std::nullopt));
  CHECK(shown("Shell " + ref(box) + ".f1 enter", std::nullopt));
  CHECK(shown("OffsetMesh " + ref(mesh) + " enter", std::nullopt));
  CHECK(shown("MoveEdge " + ref(box) + ".e1 40,0", Vec3{35, -5, 0}));
}

TEST_CASE("Loft and Sweep1 can keep the seams and directions as drawn") {
  Document d;
  auto a = run(d, "Line 0,0,0 10,0,0")[0];
  auto b = run(d, "Line 10,10,0 0,10,0")[0];  // drawn the other way
  auto area = [&](const std::string& line) {
    d.clearSelection();
    return geom::area(d.get(run(d, line)[0])->shape);
  };
  const std::string both = ref(a) + " " + ref(b);
  const double flat = area("Loft " + both + " enter");
  CHECK(flat == doctest::Approx(100).epsilon(0.001));
  CHECK(area("Loft " + both + " enter Seams=AsDrawn") < 90);   // twisted, as the curves run
  CHECK(area("Loft " + both + " enter Seams=AsDrawn FlipCurve=2") == doctest::Approx(100).epsilon(0.001));
  CHECK_THROWS(run(d, "Loft " + both + " enter FlipCurve=3"));
}

TEST_CASE("ExtendSrf, RebuildUV, WireCut, ExtractIsocurve and Section options") {
  Document d;
  auto plane = run(d, "Rectangle 0,0 10,10")[0];
  d.clearSelection();
  auto srfId = run(d, "PlanarSrf " + ref(plane) + " enter")[0];
  auto n = d.objectCount();
  auto part = run(d, "ExtendSrf 10,5 5 Merge=No");
  REQUIRE(d.objectCount() == n + 1);
  CHECK(geom::area(d.get(part.back())->shape) == doctest::Approx(50).epsilon(0.001));
  CHECK(geom::area(d.get(srfId)->shape) == doctest::Approx(100).epsilon(0.001));
  d.remove(part.back());
  run(d, "ExtendSrf 10,5 5 Type=Line");
  CHECK(geom::area(d.get(srfId)->shape) == doctest::Approx(150).epsilon(0.001));

  n = d.objectCount();
  d.clearSelection();
  run(d, "RebuildUV " + ref(srfId) + " enter 4 4 3 DeleteInput=No");
  CHECK(d.objectCount() == n + 1);

  auto box = run(d, "Box 40,0 60,20 20")[0];
  auto wire = run(d, "Line 50,-5 50,25")[0];
  n = d.objectCount();
  d.clearSelection();
  run(d, "WireCut " + ref(wire) + " " + ref(box) + " enter CPlaneNormal Yes DeleteInput=No");
  CHECK(d.objectCount() == n + 2);
  CHECK(std::abs(geom::volume(d.get(box)->shape)) == doctest::Approx(8000).epsilon(0.001));

  n = d.objectCount();
  run(d, "ExtractIsocurve " + ref(srfId) + " 5,5 Both ExtractAll=Yes");
  CHECK(d.objectCount() > n);

  auto block = run(d, "Box 80,0 120,20 20")[0];
  d.clearSelection();
  auto cut = run(d, "Section " + ref(block) + " enter 70,10 100,10 ExtendSection=No");
  REQUIRE(!cut.empty());
  double right = 0;
  for (auto id : cut) right = std::max(right, geom::boundingBox(d.get(id)->shape).max.x);
  CHECK(right == doctest::Approx(100).epsilon(0.001));
}

TEST_CASE("The first press of an option that starts at No turns it on") {
  Document d;
  auto r = run(d, "Rectangle 0,0 10,10")[0];
  d.clearSelection();
  auto face = run(d, "PlanarSrf " + ref(r) + " enter")[0];
  CommandSession s(d);
  d.clearSelection();
  s.start("ExtractIsocurve");
  s.feedText(ref(face));
  s.feedText("5,5");
  REQUIRE(!s.options().empty());
  s.pressOption("ExtractAll");
  for (auto& o : s.options())
    if (o.name == "ExtractAll") CHECK(o.value == "Yes");
}
