// Structural mode through the AI tools: the `steel` script family, the model summary and the
// pictures of drawings, all without a window.
#include <doctest.h>

#include <akriti/ai/headless.hpp>
#include <akriti/ai/mcp.hpp>
#include <akriti/steel/steel.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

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

TEST_CASE("AI: cuts, assemblies, joint settings, numbering and drawings are all callable") {
  Headless h;
  ToolBox t(h);
  run(t, kFrame);
  auto r = run(t, R"(
    const beam = steel.parts({type: 'Beam'})[0].id;
    const extra = steel.beam([0, 3000, 0], [3000, 3000, 0], {profile: 'ISMB200', depth: 'Middle'});
    steel.fit(extra, [2800, 2900, 0], [2800, 3100, 0]);
    steel.lineCut(extra, [1000, 2900, 0], [1000, 3100, 0], [500, 3000, 0]);
    const short = steel.get(extra).length_mm;
    steel.removeCuts(extra);
    const whole = steel.get(extra).length_mm;
    const half = steel.split(extra, [1500, 3000, 0]);
    steel.combine(extra, half);
    steel.swapEnds(extra);
    const pl = steel.plate([[0, 5000, 0], [200, 5000, 0], [200, 5200, 0], [0, 5200, 0]], {profile: 'PL10'});
    steel.chamfer(pl, [0, 5000, 0], 25);
    steel.polygonCut(pl, [[80, 5080, 0], [120, 5080, 0], [120, 5120, 0]]);
    steel.partCut(pl, extra, {clearance: 2});
    steel.line([0, 0, 0], [0, 1000, 0]);
    steel.assembly(extra, [pl]);
    ({short, whole, together: steel.assemblies().some(a => a.parts.includes(pl.toString()) && a.parts.includes(extra.toString()))}))");
  CHECK(r["result"]["whole"].get<int>() == 3000);
  CHECK(r["result"]["short"].get<int>() < 3000);
  CHECK(r["result"]["together"] == true);

  r = run(t, R"(
    const plates = steel.joints().filter(j => j.component === 144).map(j => j.id);
    steel.setJoint(plates, {tp: 16, rows: 2});
    steel.saveSettings(144, 'office', plates[0]);
    const after = steel.get(plates[0]);
    steel.setJoint(plates, {tp: ''});
    const blank = steel.get(plates[0]);
    steel.setJoint(plates, 'office');
    ({after: after.settings.tp, used: blank.used.tp, again: steel.get(plates[0]).settings.tp, saved: steel.savedSettings(144),
      bolt: steel.get(plates[0]).used.d}))");
  CHECK(r["result"]["after"] == "16");
  CHECK(r["result"]["again"] == "16");
  CHECK_FALSE(r["result"]["used"].get<std::string>().empty());
  CHECK(r["result"]["saved"].size() == 2);
  CHECK(r["result"]["bolt"] == "16");

  r = run(t, R"(
    steel.number();
    const b = steel.parts({type: 'Beam'})[0];
    steel.changeNumber(b.id, 1042);
    const changed = steel.get(b.id).mark;
    steel.clearNumbers();
    const n = steel.numbering({tolerance: 2, name: false});
    steel.number({only: [b.id]});
    const one = steel.get(b.id).mark;
    steel.number();
    steel.project({name: 'Shed', client: 'Works', number: 'J-7'});
    steel.draw('W');
    const all = steel.drawings();
    steel.issue([all[0].number], 'B');
    steel.deleteDrawings([all[1].number]);
    ({changed, one, n, left: steel.drawings().length, was: all.length, rev: steel.drawings()[0].revision, project: steel.project(),
      beams: steel.count({type: 'Beam'}, 'profile'), page: steel.parts({limit: 2}), picked: steel.pick({level: 'assemblies', of: b.id}).length,
      materials: steel.materials()[0], bolts: steel.boltStandards()[0]}))");
  CHECK(r["result"]["changed"] == "b/1042");
  CHECK(r["result"]["n"]["tolerance"] == 2);
  CHECK(r["result"]["n"]["name"] == false);
  CHECK(r["result"]["one"] != "(?)");
  CHECK(r["result"]["left"].get<int>() == r["result"]["was"].get<int>() - 1);
  CHECK(r["result"]["rev"] == "B");
  CHECK(r["result"]["project"]["project"] == "Shed");
  CHECK(r["result"]["beams"]["all"]["count"].get<int>() >= 2);
  CHECK(r["result"]["page"]["shown"] == 2);
  CHECK(r["result"]["page"]["total"].get<int>() > 2);
  CHECK(r["result"]["picked"].get<int>() > 1);
  CHECK(r["result"]["materials"] == "IS2062");

  r = run(t, "steel.explode(steel.joints().filter(j => j.component === 146)[0].id); steel.joints().length");
  CHECK(r["result"] == 2);
}

TEST_CASE("AI: find answers the words asked, and a wrong name says the right ones") {
  Headless h;
  ToolBox t(h);
  auto find = [&](const std::string& what) { return run(t, "find('" + what + "')")["result"].get<std::string>(); };
  const std::string front = find("steel");
  CHECK(front.size() < 900);
  CHECK(front.find("cut:") != std::string::npos);
  CHECK(find("steel cut").find("steel.partCut") != std::string::npos);
  CHECK(find("steel cut").find("steel.grid") == std::string::npos);
  CHECK(find("steel gusset").find("11 Bolted gusset") != std::string::npos);
  CHECK(find("steel 144").find("tp:") != std::string::npos);
  CHECK(find("steel changeNumber").find("steel.changeNumber") != std::string::npos);
  CHECK(find("steel 144").find("by beam depth") != std::string::npos);
  CHECK(find("steel connect").find("M16 IS1364-8.8") != std::string::npos);
  auto why = [&](const std::string& code) -> std::string {
    try {
      run(t, code);
    } catch (const std::exception& e) {
      return e.what();
    }
    return "";
  };
  run(t, kFrame);
  CHECK(why("steel.connect(145, steel.parts({type: 'Column'})[0].id, steel.parts({type: 'Beam'})[0].id)").find("144 End plate") != std::string::npos);
  CHECK(why("steel.component(145)").find("144 End plate") != std::string::npos);
  CHECK(why("steel.setJoint(steel.joints()[0].id, {tpp: 3})").find("Its settings:") != std::string::npos);
  CHECK(why("steel.setJoint(steel.joints()[0].id, {type: 'round'})").find("partial") != std::string::npos);
  CHECK(why("steel.set(steel.parts()[0].id, {profile: 'ISMB31'})").find("Close:") != std::string::npos);
}

TEST_CASE("AI: change, bolt, weld, auto connect and a two sided joint go through") {
  Headless h;
  ToolBox t(h);
  auto r = run(t, R"(
    const b = steel.beam([0, 0, 0], [3000, 0, 0]);
    const c = steel.beam([0, 0, 500], [3000, 0, 500]);
    steel.set(b, {class: 5});
    steel.set([b, c], {profile: 'ISMB300', name: 'R'});
    steel.bolts(b, [c], [500, 0, 0], [600, 0, 0]);
    steel.weld(b, [c], {size: 6});
    steel.autoConnect([b]);
    const s = steel.beam([0, 3000, 0], [3000, 3000, 0], {profile: 'ISMB400'});
    const x = steel.beam([0, 3000, 0], [0, 4500, 0]), y = steel.beam([0, 3000, 0], [0, 1500, 0]);
    const j = steel.connect(142, s, [x, y]);
    ({class: steel.get(b).class, profile: steel.get(c).profile, name: steel.get(b).name, inputs: j.inputs.length}))");
  CHECK(r["result"]["class"] == "5");
  CHECK(r["result"]["profile"] == "ISMB300");
  CHECK(r["result"]["name"] == "R");
  CHECK(r["result"]["inputs"] == 3);
}

TEST_CASE("AI: the summary, words for a pick and the drawn views") {
  Headless h;
  ToolBox t(h);
  run(t, kFrame);
  run(t, "steel.number()");
  auto summary = [&] { return t.call("get_model", json::object(), claude).data; };
  const json model = summary();
  CHECK(model["steel"]["grid"]["x"] == "1 2 at 0 6000");
  CHECK(model["steel"]["grid"]["y"] == "A B at 0 6000");
  CHECK(model["steel"]["members"]["Column ISMB300"] == 2);
  CHECK(model["steel"]["components"]["144 End plate"] == 1);
  CHECK(model["steel"].dump().size() < 1500);
  // A pick is said in words: the whole component, then one member.
  run(t, "select(steel.pick ? steel.joints()[0].id : null)");
  CHECK(summary()["picked"].get<std::string>().rfind("end plate 144 between ", 0) == 0);
  run(t, "select(steel.parts({type: 'Beam'})[0].id)");
  CHECK(summary()["picked"] == "beam b/1001 ISMB250");

  const std::string joint = run(t, "steel.joints()[0].id")["result"].get<std::string>();
  for (const std::string& view : {"joint:" + joint, std::string("assembly:B/1"), std::string("elevation:A"), std::string("plan:4000")}) {
    CAPTURE(view);
    CHECK(t.call("see_view", {{"view", view}}, claude).png.size() > 1000);
  }
  CHECK_THROWS_WITH_AS(t.call("see_view", {{"view", "elevation:Z"}}, claude), doctest::Contains("They are"), ToolError);
  CHECK_THROWS_WITH_AS(t.call("see_view", {{"view", "assembly:Q/9"}}, claude), doctest::Contains("steel.assemblies()"), ToolError);
  CHECK_THROWS_WITH_AS(t.call("see_view", {{"view", "joint:#99999"}}, claude), doctest::Contains("steel.joints()"), ToolError);

  // Labels change the picture where they are written, and only there.
  std::vector<std::uint8_t> px(200 * 100 * 4, 128);
  writeLabels(px, 200, 100, {{{50.0, 50.0}, "b/1001"}, {{50.0, 50.0}, "c/1001"}, {{-20.0, 10.0}, "off"}});
  CHECK(px[0] == 128);
  CHECK(std::count(px.begin(), px.end(), std::uint8_t(255)) > 500);
}

TEST_CASE("AI: steel members are made when the app is not one that needs no asking") {
  // In the window the AI panel and outside apps are not "trusted": a command that uses a file
  // asks first, and "Profile" must not count as a file.
  struct Asked : Headless {
    bool trusted() const override { return false; }
  } h;
  ToolBox t(h);
  const json r = run(t, "steel.column([0, 0], {profile: 'ISMB300', top: 4000, bottom: 0}); steel.beam([0, 0, 4000], [5000, 0, 4000], {profile: 'ISMB250'}); steel.parts().length");
  CHECK(r["result"] == 2);
}

TEST_CASE("AI: a new joint elsewhere is not reported as changing the old ones") {
  Headless h;
  ToolBox t(h);
  run(t, kFrame);
  const json r = run(t, "const c = steel.column([0, 6000], {profile: 'ISMB300', top: 4000, bottom: 0}); steel.detail(1004, c, [0, 6000, 0]); c");
  const std::string made = r["made"].get<std::string>(), changed = r.value("changed", std::string());
  CHECK_FALSE(made.empty());
  CHECK(changed.empty());
}

namespace {

// As the window's host: an app is not trusted, so a file asks first.
struct Asked : Headless {
  bool trusted() const override { return false; }
};

std::string refusal(ToolBox& t, const std::string& code, bool mayChange) {
  try {
    t.call("run_script", {{"code", code}}, claude, {}, mayChange);
  } catch (const NeedFiles&) {
    return "needs files";
  } catch (const std::exception& e) {
    return e.what();
  }
  return "";
}

// The frame with its ids at hand, numbered and drawn.
const char* const kIds = R"(
const P = t => steel.parts({type: t})[0].id, J = () => steel.joints()[0].id;
)";

}  // namespace

TEST_CASE("AI: an app that may only look changes no steel, by any call") {
  Asked h;
  ToolBox t(h);
  run(t, kFrame);
  run(t, "steel.beam([0, 0, 4000], [0, 6000, 4000])");   // an open end, for autoConnect to take up
  run(t, "steel.number(); steel.draw('All')");
  const auto step = h.doc().undoLabel();
  const std::size_t objects = h.doc().objectCount();
  const auto project = steel::project(h.doc());
  const char* const calls[] = {
      "steel.grid({x: '0 3000'})",
      "steel.column([9000, 0])",
      "steel.beam([0, 9000, 0], [3000, 9000, 0])",
      "steel.brace([0, 9000, 0], [3000, 9000, 3000])",
      "steel.polybeam([[0, 9000, 0], [3000, 9000, 0], [3000, 12000, 0]])",
      "steel.plate([[0, 9000, 0], [200, 9000, 0], [200, 9200, 0]])",
      "steel.bolts(P('Beam'), [P('Column')], [500, 0, 4000], [600, 0, 4000])",
      "steel.weld(P('Beam'), [P('Column')])",
      "const s = steel.beam([0, 9000, 0], [3000, 9000, 0]), e = steel.beam([0, 9000, 0], [0, 12000, 0]); steel.connect(144, s, e)",
      "steel.autoConnect()",
      "steel.detail(1004, '#3', [6000, 0, 0])",
      "steel.set(P('Beam'), {class: 7})",
      "steel.setJoint(J(), {tp: 16})",
      "steel.saveSettings(144, 'office', J())",
      "steel.fit(P('Beam'), [100, 0, 4000], [100, 100, 4000])",
      "steel.lineCut(P('Beam'), [100, -200, 4000], [100, 200, 4000], [0, 0, 4000])",
      "steel.polygonCut(P('Beam'), [[100, 0, 3800], [200, 0, 3800], [200, 0, 4200]])",
      "steel.partCut(P('Beam'), P('Column'))",
      "steel.chamfer(steel.parts({type: 'Plate'})[0].id, 0, 10)",
      "steel.removeCuts(P('Beam'))",
      "steel.split(P('Beam'), [3000, 0, 4000])",
      "const a = steel.beam([0, 9000, 0], [3000, 9000, 0]), b = steel.beam([3000, 9000, 0], [6000, 9000, 0]); steel.combine(a, b)",
      "steel.swapEnds(P('Beam'))",
      "steel.line([0, 0, 0], [100, 0, 0])",
      "steel.assembly(P('Column'), [P('Beam')])",
      "steel.explode(J())",
      "steel.moveHandles(P('Beam'), ['start'], [0, 500, 0])",
      "steel.moveEnd(P('Beam'), 'end', [6000, 500, 4000])",
      "steel.pick({level: 'assemblies', of: P('Beam')})",
      "steel.project({name: 'Shed'})",
      "steel.changeNumber(P('Beam'), 1500)",
      "steel.clearNumbers()",
      "steel.numbering({tolerance: 3})",
      "steel.draw('J'); steel.issue(undefined, 'B')",
      "steel.issue(undefined, 'B')",
      "steel.deleteDrawings()",
  };
  for (const char* code : calls) {
    CAPTURE(std::string(code));
    const std::string said = refusal(t, std::string(kIds) + code, false);
    CHECK(said.find("only to look") != std::string::npos);
  }
  CHECK(h.doc().objectCount() == objects);
  CHECK(h.doc().undoLabel() == step);
  CHECK(steel::project(h.doc()) == project);
  // Reading stays allowed.
  for (const char* code : {"steel.parts().length", "steel.joints()", "steel.assemblies()", "steel.count()", "steel.check()", "steel.report('material')",
                           "steel.drawings()", "steel.numbering()", "steel.project()", "steel.savedSettings(144)", "steel.get(steel.joints()[0].id)",
                           "steel.component(144)", "steel.profiles('ISMB')", "steel.number({preview: true})"}) {
    CAPTURE(std::string(code));
    CHECK(refusal(t, code, false) == "");
  }
  CHECK(t.call("get_model", json::object(), claude, {}, false).data.contains("steel"));
}

TEST_CASE("AI: one script is one undo, and a failed one leaves nothing, numbers included") {
  Headless h;
  ToolBox t(h);
  run(t, "steel.grid({x: '0 6000', y: '0 6000', z: '0 4000'})");
  const std::size_t before = h.doc().objectCount();
  const std::string make = std::string(kFrame).substr(std::string(kFrame).find("const l")) + "steel.number(); steel.draw('All');";
  CHECK_FALSE(refusal(t, make + "throw Error('stop')", true).empty());
  CHECK(h.doc().objectCount() == before);
  CHECK(steel::project(h.doc()).numbers.empty());
  CHECK(steel::project(h.doc()).drawings.empty());
  run(t, make);
  CHECK(h.doc().objectCount() > before);
  CHECK_FALSE(steel::project(h.doc()).drawings.empty());
  h.doc().undo();
  CHECK(h.doc().objectCount() == before);
  CHECK(steel::project(h.doc()).numbers.empty());
  CHECK(steel::project(h.doc()).drawings.empty());
}

TEST_CASE("AI: steel files are asked for before anything is written") {
  Asked h;
  ToolBox t(h);
  run(t, kFrame);
  run(t, "steel.number(); steel.draw('All')");
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("akriti-steel-ask-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directories(dir);
  const std::string where = json(dir.string()).dump();
  for (const std::string& code : {"steel.exportNc(" + where + ")", "steel.exportPlates(" + where + ")", "steel.exportDrawings(" + where + ")"}) {
    CAPTURE(code);
    CHECK(refusal(t, code, true) == "needs files");
    CHECK(refusal(t, code, false).find("only to look") != std::string::npos);
    CHECK(std::filesystem::is_empty(dir));
    // One yes for the folder, and the files are there.
    std::vector<std::string> yes;
    try {
      t.call("run_script", {{"code", code}}, claude);
    } catch (const NeedFiles& n) {
      REQUIRE(n.uses.size() == 1);
      CHECK(n.uses[0].folder);
      yes.push_back(n.uses[0].key());
    }
    t.call("run_script", {{"code", code}}, claude, yes);
    CHECK_FALSE(std::filesystem::is_empty(dir));
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
  }
  std::filesystem::remove_all(dir);
}

TEST_CASE("AI: more bolt rows than the section holds are reported") {
  Headless h;
  ToolBox t(h);
  run(t, kFrame);
  CHECK(run(t, "steel.check().length")["result"] == 1);   // only that it is not numbered
  const json r = run(t, "steel.setJoint(steel.joints()[0].id, {rows: 9}); JSON.stringify(steel.check())");
  CHECK(r["result"].get<std::string>().find("rows do not fit") != std::string::npos);
}

TEST_CASE("AI: no file is written by a way round the question") {
  Asked h;
  ToolBox t(h);
  run(t, kFrame);
  run(t, "steel.number(); steel.draw('All')");
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("akriti-steel-round-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directories(dir);
  auto js = [&](const std::filesystem::path& p) { return json(p.string()).dump(); };
  // An option typed inside the text that answers a prompt.
  const std::string inside = "cad.SteelReport(" + json("File=" + (dir / "a.csv").string()).dump() + ")";
  for (const bool mayChange : {true, false}) {
    CAPTURE(mayChange);
    const std::string said = refusal(t, inside, mayChange);
    CHECK((said == "needs files" || said.find("only to look") != std::string::npos));
    CHECK(std::filesystem::is_empty(dir));
  }
  // A report file that is there is asked about as written over, not as read.
  std::ofstream(dir / "old.csv") << "keep";
  try {
    t.call("run_script", {{"code", "cad.SteelReport('part', {File: " + js(dir / "old.csv") + "})"}}, claude);
    FAIL("not asked");
  } catch (const NeedFiles& n) {
    REQUIRE(n.uses.size() == 1);
    CHECK(n.uses[0].write);
    CHECK(n.uses[0].exists);
  }
  CHECK(std::filesystem::file_size(dir / "old.csv") == 4);
  // A folder left at its default is not written without one being named.
  for (const char* code : {"steel.exportDrawings(null)", "cad.SteelExportDrawings()", "cad.ExportNC()", "cad.ExportPlateDXF()"}) {
    CAPTURE(std::string(code));
    const std::string said = refusal(t, code, true);
    CHECK(said.find("full path") != std::string::npos);
    CHECK_FALSE(std::filesystem::exists("Drawings"));
    CHECK_FALSE(std::filesystem::exists("NC_Files"));
    CHECK_FALSE(std::filesystem::exists("Plates"));
  }
  // A yes for one command's folder is not one for the next.
  const std::string where = js(dir);
  std::vector<std::string> yes;
  try {
    t.call("run_script", {{"code", "steel.exportDrawings(" + where + ", 'dxf')"}}, claude);
  } catch (const NeedFiles& n) {
    for (const auto& u : n.uses) yes.push_back(u.key());
  }
  try {
    t.call("run_script", {{"code", "steel.exportDrawings(" + where + ", 'dxf'); steel.exportNc(" + where + ")"}}, claude, yes);
    FAIL("the second folder command was not asked about");
  } catch (const NeedFiles& n) {
    REQUIRE(n.uses.size() == 1);
    CHECK(n.uses[0].line == "ExportNC");
  }
  CHECK_FALSE(refusal(t, "steel.handles(cad.Box([0,0,0],[10,10],10))", true).empty());
  std::filesystem::remove_all(dir);
}
