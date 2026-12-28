#include "../app/src/ribbon.hpp"

#include <doctest.h>

#include <set>

using namespace ak::app;

namespace {
void collect(const Tool& t, std::set<std::string>& out) {
  if (t.gap()) return;
  out.insert(t.left);
  if (!t.right.empty()) out.insert(t.right);
  for (auto& m : t.more) collect(m, out);
}
std::set<std::string> commands(const BarLayout& l) {
  std::set<std::string> out;
  for (auto& b : l.bars)
    for (auto& t : b.tools) collect(t, out);
  return out;
}
}  // namespace

TEST_CASE("ribbon: every command of the classic toolbars is on it") {
  for (bool bim : {false, true}) {
    const auto old = commands(standardBars(bim)), now = commands(standardBars(bim, true));
    for (auto& c : old) {
      CAPTURE(c);
      if (!bim) CHECK(now.count(c) == 1);
      else if (c != "Line") CHECK((now.count(c) == 1));
    }
  }
}

TEST_CASE("ribbon: groups have titles, tools have names") {
  for (bool bim : {false, true}) {
    const BarLayout l = standardBars(bim, true);
    CHECK(l.named);
    std::set<std::string> tabs;
    for (auto& name : l.groups[0].bars) {
      CHECK(tabs.insert(name).second);
      const Toolbar* b = l.find(name);
      REQUIRE(b);
      REQUIRE(!b->tools.empty());
      CHECK(b->tools.front().gap());
      std::set<std::string> seen;
      for (auto& t : b->tools) {
        CAPTURE(name);
        CAPTURE(t.left);
        if (t.gap()) {
          CHECK(!t.tip.empty());
          seen.clear();
          continue;
        }
        const std::string n = toolName(t.left, name);
        CHECK(!n.empty());
        CHECK(n.size() <= 20);
        CHECK(n.find("Crv") == std::string::npos);
        CHECK(n.find("Srf") == std::string::npos);
        CHECK(seen.insert(n).second);                        // no two of a group read the same
      }
    }
  }
  CHECK(toolName("BooleanUnion", "Solid") == "Union");
  CHECK(toolName("SubDBox", "Make SubD") == "Box");
  CHECK(toolName("MeshSphere", "Make Meshes") == "Sphere");
  CHECK(toolName("SetView Top", "View") == "Top");
  CHECK(toolName("SculptBrush Clay", "Mesh") == "Clay");
  CHECK(toolName("SplitFace", "Surface") == "Split face");
  CHECK(ribbonTab("Curve Tools") == "Curve");
  CHECK(ribbonTab("Sculpt") == "Mesh");
  CHECK(ribbonTab("Wrap") == "Wrap");
}

TEST_CASE("ribbon: the left side follows its tabs, and changes are kept") {
  BarLayout l = standardBars(false, true);
  const auto left = [](const BarLayout& k) { return k.shownIn(k.groups[std::size_t(k.where("Main").first)]); };
  CHECK(left(l) == "Main");
  for (auto [tab, set] : {std::pair{"Curve", "Make Curves"}, {"Surface", "Make Surfaces"}, {"Solid", "Make Solids"}, {"Mesh", "Make Meshes"}, {"SubD", "Make SubD"}, {"Render", "Make Lights"}, {"Annotate", "Make Notes"}, {"Wrap", kWrapSide}}) {
    l.open(tab);
    CHECK(left(l) == set);
    CHECK(tabOf(set, true) == tab);
  }
  l.side = 162;
  l.insert("Home", 1, Tool{"Box", "", "", "", {}, true, "My box"});
  BarLayout r;
  REQUIRE(r.read(l.text(), standardBars(false, true)));
  CHECK(r.side == 162);
  CHECK(r.find("Home")->tools[1].big);
  CHECK(r.find("Home")->tools[1].name == "My box");
  CHECK(r.text() == l.text());
  r.remove("Home");                                          // back as it was
  CHECK(r.find("Home")->tools == standardBars(false, true).find("Home")->tools);
}
