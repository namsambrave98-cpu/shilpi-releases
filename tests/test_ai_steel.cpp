// Structural mode through the AI tools: the `steel` script family, the model summary and the
// pictures of drawings, all without a window.
#include <doctest.h>

#include <akriti/ai/headless.hpp>
#include <akriti/ai/mcp.hpp>
#include <akriti/steel/steel.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>

using namespace ak;
using namespace ak::ai;

namespace {
const Caller claude{"Claude Desktop", "/opt/claude/claude", false};

json run(ToolBox& t, const std::string& code) { return t.call("run_script", {{"code", code}}, claude, {}, true).data; }

const char* const kFrame = R"(
steel.grid({x: '0 6000', y: '0 6000', z: '0 4000'});
const l = steel.column([0, 0], {profile: 'ISMB300', top: 4000, bottom: 0});
const r = steel.column([6000, 0], {profile: 'ISMB300', top: 4000, bottom: 0});
const b = steel.beam([0, 0, 4000], [6000, 0, 4000], {profile: 'ISMB250', depth: 'Behind'});
steel.connect(144, l, b);
const j = steel.connect(146, r, b, {rows: 2});
steel.detail(1004, l, [0, 0, 0]);
)";
}  // namespace

TEST_CASE("AI: the steel family models, connects, numbers, draws and reports") {
  Headless h;
  ToolBox t(h);
  run(t, kFrame);
  auto r = run(t, "({parts: steel.parts().length, beams: steel.parts({type: 'Beam'}).length, joints: steel.joints().length})");
  CHECK(r["result"]["beams"] == 1);
  CHECK(r["result"]["joints"] == 3);
  CHECK(r["result"]["parts"].get<int>() > 5);
  r = run(t, "steel.number(); steel.draw('All'); ({d: steel.drawings(), c: steel.check(), m: steel.report('material')})");
  CHECK(r["result"]["c"].empty());
  CHECK(r["result"]["d"].size() > 4);
  CHECK(r["result"]["m"]["rows"].size() > 2);
  // The summary names the steel, and a drawing can be looked at.
  const json model = t.call("get_model", json::object(), claude).data;
  CHECK(model.dump().find("ISMB250") != std::string::npos);
  std::string mark;
  for (const auto& d : steel::project(h.doc()).drawings)
    if (d.type == 'J') mark = d.mark;
  REQUIRE_FALSE(mark.empty());
  const auto seen = t.call("see_view", {{"view", "drawing:" + mark}}, claude);
  REQUIRE(seen.png.size() > 1000);
  CHECK(seen.png[1] == 'P');
}

TEST_CASE("AI: steel files are written by the script, and a wrong call says what is wrong") {
  const auto dir = std::filesystem::temp_directory_path() / ("akriti-steel-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directories(dir);
  Headless h;
  ToolBox t(h);
  run(t, kFrame);
  const std::string where = dir.generic_string();
  run(t, "steel.number(); steel.exportNc('" + where + "/nc'); steel.exportPlates('" + where + "/dxf'); steel.draw('W'); " +
             "steel.exportDrawings('" + where + "/pdf'); steel.exportDrawings('" + where + "/png', {format: 'png'})");
  auto count = [&](const char* sub) {
    return std::distance(std::filesystem::directory_iterator(dir / sub), std::filesystem::directory_iterator{});
  };
  CHECK(count("nc") > 0);
  CHECK(count("dxf") > 0);
  CHECK(count("pdf") > 0);
  CHECK(count("png") > 0);
  std::string why;
  try {
    run(t, "steel.exportDrawings('" + where + "/x', 'jpg')");
  } catch (const std::exception& e) {
    why = e.what();
  }
  CHECK(why.find("Format can be") != std::string::npos);
  std::filesystem::remove_all(dir);
}
