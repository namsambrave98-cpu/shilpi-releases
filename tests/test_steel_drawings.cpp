// Drawings worked out from the model: every type renders, fits its sheet and names what it shows.
#include "steel_helpers.hpp"

#include <akriti/steel/drawing.hpp>
#include <akriti/steel/numbering.hpp>

#include <filesystem>

using namespace ak;
using namespace steeltest;

namespace {
std::vector<std::string> texts(const layouts::Page& p) {
  std::vector<std::string> out;
  for (const auto& g : p.groups)
    for (const auto& i : g.items)
      if (i.kind == layouts::Item::Text) out.push_back(i.text);
  return out;
}
bool has(const std::vector<std::string>& all, const std::string& part) {
  for (const auto& t : all)
    if (t.find(part) != std::string::npos) return true;
  return false;
}
// Nothing may be drawn off the paper.
void onPaper(const layouts::Page& p) {
  for (const auto& g : p.groups)
    for (const auto& i : g.items) {
      for (const auto& path : i.paths)
        for (const auto& q : path) {
          CHECK(q[0] >= -0.5);
          CHECK(q[0] <= p.width + 0.5);
          CHECK(q[1] >= -0.5);
          CHECK(q[1] <= p.height + 0.5);
        }
    }
}
}  // namespace

TEST_CASE("part, assembly, connection and arrangement drawings") {
  Document d;
  run(d, "SteelGrid X=\"0 6000\" Y=\"0 5000\" Z=\"0 4000\" 0,0,0");
  const auto c1 = run(d, "SteelColumn Profile=ISMB300 Top=4000 Bottom=0 0,0,0 enter").front();
  const auto c2 = run(d, "SteelColumn Profile=ISMB300 Top=4000 Bottom=0 6000,0,0 enter").front();
  const auto b = run(d, "SteelBeam Profile=ISMB250 Depth=Behind 0,0,4000 6000,0,4000").front();
  run(d, "SteelConnect 144 #" + std::to_string(c1) + " #" + std::to_string(b));
  run(d, "SteelConnect 146 #" + std::to_string(c2) + " #" + std::to_string(b));
  run(d, "SteelDetail 1004 #" + std::to_string(c1) + " 0,0,0");
  CHECK_THROWS(run(d, "SteelCreateDrawings W"));  // not numbered
  run(d, "NumberModified");
  run(d, "SteelCreateDrawings All");
  const auto pr = steel::project(d);
  std::map<char, int> count;
  for (const auto& r : pr.drawings) {
    ++count[r.type];
    CAPTURE(r.type);
    CAPTURE(r.mark);
    CAPTURE(r.view);
    const steel::Sheet s = steel::renderDrawing(d, r);
    CHECK(s.page.width >= 297);
    CHECK(s.notes.empty());
    onPaper(s.page);
    const auto t = texts(s.page);
    CHECK(has(t, r.mark));
    if (r.type == 'W') CHECK(has(t, "OFF"));
    if (r.type == 'A') CHECK(has(t, "PARTS FOR ONE"));
    if (r.type == 'J') CHECK(has(t, "BOLTS"));
    CHECK(steel::drawingState(d, r) == "Up to date");
    CHECK(steel::drawingDxf(s.page).find("ENTITIES") != std::string::npos);
  }
  CHECK(count['W'] >= 4);
  CHECK(count['A'] >= 3);
  CHECK(count['J'] == 3);
  CHECK(count['G'] >= 4);
  // A change shows on the drawing that is out of date, and drawing again keeps its number.
  run(d, "SteelModify #" + std::to_string(b) + " profile ISMB200");
  int stale = 0;
  for (const auto& r : steel::project(d).drawings) stale += steel::drawingState(d, r) != "Up to date";
  CHECK(stale > 0);
  const auto dir = (std::filesystem::temp_directory_path() / "steel_drawings").string();
  run(d, "NumberModified");
  run(d, "SteelCreateDrawings J");
  run(d, "SteelExportDrawings Format=pdf Drawings=1 " + dir);
  CHECK(std::filesystem::exists(dir));
  std::filesystem::remove_all(dir);
}
