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
