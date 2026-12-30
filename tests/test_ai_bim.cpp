// The BIM model through the AI tools and the command line. The tests that need Lapin's engine run when
// SHILPI_BIM names a folder that holds it (.github/workflows/bim-addon.yml).
#include <doctest.h>

#include <akriti/ai/bim.hpp>
#include <akriti/ai/headless.hpp>
#include <akriti/ai/js.hpp>
#include <akriti/bim_view.hpp>
#include <akriti/draft/files.hpp>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace ak;
using namespace ak::ai;

namespace {
namespace fs = std::filesystem;
const Caller caller{"Claude Desktop", "", false};
bool noEngine() { return std::getenv("SHILPI_BIM") == nullptr; }
json run(ToolBox& t, const std::string& code) { return t.call("run_script", {{"code", code}}, caller).data; }
int shown(const Document& d) {
  int n = 0;
  for (auto& [id, o] : d.state().objects) n += o->userText.count(bim::kViewKey) ? 1 : 0;
  return n;
}
// A headless host as a slot has it: nothing is trusted.
struct Slot : Headless {
  bool trusted() const override { return false; }
};
}  // namespace

TEST_CASE("BIM calls a program may not make") {
  CHECK(bimRefused("doc.execute", {{"command", "architecture.addWall"}, {"args", {{"x1", 0}}}}).empty());
  CHECK(!bimRefused("doc.execute", {{"command", "drafting.importDxf"}, {"args", {{"path", "/etc/passwd"}}}}).empty());
  CHECK(!bimRefused("doc.execute", {{"command", "scripting.save"}, {"args", json::object()}}).empty());
  const json batch = {{"command", "edit.batch"}, {"args", {{"steps", json::array({{{"command", "speckle.receive"}}})}}}};
  CHECK(!bimRefused("doc.execute", batch).empty());
  CHECK(!bimRefused("doc.query", {{"name", "references.scan"}, {"args", json::object()}}).empty());
  // A wall's path of points is not a file.
  CHECK(bimRefused("doc.execute", {{"command", "rebar.add"}, {"args", {{"path", json::array({json::array({0, 0})})}}}}).empty());
}

TEST_CASE("time a script waits for something to start is not its own") {
  double waited = 0;
  JsLimits l;
  l.seconds = 0.3;
  l.waited = [&] { return waited; };
  auto slow = [&](const std::string&, const std::string&) {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    waited += 0.5;
    return std::string("1");
  };
  CHECK(runJs("__n('x'); let n = 0; for (let i = 0; i < 1000; i++) n += i; n", "", slow, l).ok);
  waited = 0;
  CHECK_FALSE(runJs("__n('x'); for (;;) {}", "", slow, l).ok);
}

TEST_CASE("BIM services in a script: a bathroom connected, seen in a picture" * doctest::skip(noEngine())) {
  Slot h;
  ToolBox t(h);
  const json r = run(t, R"(
    const s = bim.model().storeys[0].id, w = (x1,y1,x2,y2) => bim.architecture.addWall({storeyId:s,x1,y1,x2,y2,height:3}).id
    const south = w(0,0,4,0); w(4,0,4,3); w(4,3,0,3); w(0,3,0,0)
    bim.architecture.addDoor({wallId:south, along:1})
    bim.architecture.addRoom({storeyId:s, x:2, y:1.5, name:'Bath', function:'Bath'})
    for (const [kind,x,y] of [['toilet',3.8,1],['washbasin',3.8,2],['shower',0.5,2.5]]) bim.furniture.place({storeyId:s, kind, x, y, against:true})
    bim.mep.placeDevice({storeyId:s, role:'light', x:2, y:1.5}); bim.mep.placeDevice({storeyId:s, role:'exhaustFan', x:0.1, y:1})
    const plan = bim.query('mep.planConnect', {storeyId:s}), made = bim.mep.connectFixtures({storeyId:s, standard:'india'})
    return {planned: plan.connected, made: made.connected, boards: bim.query('mep.boards').length})");
  INFO(r.dump());
  const json& v = r.contains("result") ? r["result"] : r;
  CHECK(v.value("made", 0) >= 5);
  CHECK(v.value("made", 0) == v.value("planned", -1));
  CHECK(v.value("boards", 0) == 1);
  if (!draft::dwgReady()) {
    MESSAGE("the plan is read by the DWG part, which is not next to these tests");
    return;
  }
  const auto seen = t.call("see_view", {{"view", "bim:"}, {"width", 900}}, caller);
  CHECK(seen.png.size() > 4000);
  if (const char* to = std::getenv("AK_TEST_PICTURES")) std::ofstream(std::string(to) + "/bim-plan.png", std::ios::binary).write(reinterpret_cast<const char*>(seen.png.data()), std::streamsize(seen.png.size()));
  CHECK_THROWS(t.call("see_view", {{"view", "bim:Nowhere"}}, caller));
}

TEST_CASE("BIM in a script: walls and a door, one undo, saved in the .ish file" * doctest::skip(noEngine())) {
  Slot h;
  ToolBox t(h);
  json r = run(t, "const w = bim.architecture.addWall({x1:0, y1:0, x2:5, y2:0}); return w");
  INFO(r.dump());
  REQUIRE(h.doc().bimModel());
  CHECK(shown(h.doc()) > 0);
  const json model = t.call("get_model", json::object(), caller).data;
  INFO(model.dump());
  CHECK(model["bim"]["elements"].value("IfcWall", 0) == 1);
  CHECK(model["bim"]["storeys"].size() >= 1);

  const json found = run(t, "find('bim add door')");
  INFO(found.dump());
  CHECK(found.dump().find("bim.architecture.addDoor(") != std::string::npos);

  const std::string one = *h.doc().bimModel();
  r = run(t, "const [wall] = bim.objects({class:'IfcWall'}); bim.architecture.addDoor({wallId: wall.id, along: 2.5, width: 0.8, height: 1.2}); return bim.model()");
  INFO(r.dump());
  CHECK(r["result"]["elements"].value("IfcDoor", 0) == 1);
  CHECK(*h.doc().bimModel() != one);

  // A script that fails leaves the model as it was, in the engine too.
  CHECK_THROWS(run(t, "bim.architecture.addWall({x1:0, y1:3, x2:5, y2:3}); throw new Error('no')"));
  CHECK(run(t, "bim.objects({class:'IfcWall'}).length")["result"] == 1);

  // Taking back the door's script takes it out of the model.
  run(t, "undo()");
  CHECK(*h.doc().bimModel() == one);
  CHECK(run(t, "bim.objects({class:'IfcDoor'}).length")["result"] == 0);

  const fs::path dir = fs::temp_directory_path() / "design-studio-ai-bim";
  fs::create_directories(dir);
  h.write((dir / "house.ish").string());
  Headless again;
  again.load((dir / "house.ish").string());
  ToolBox t2(again);
  CHECK(run(t2, "bim.objects({class:'IfcWall'}).length")["result"] == 1);
  // The IFC of a file that holds only a BIM model is Lapin's.
  again.exportTo((dir / "house.ifc").string(), false);
  std::ifstream in(dir / "house.ifc");
  const std::string ifc{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  CHECK(ifc.find("IFCWALL") != std::string::npos);
  std::error_code ec;
  fs::remove_all(dir, ec);
}

TEST_CASE("BIM from Design Studio's own objects, and only looking" * doctest::skip(noEngine())) {
  Slot h;
  ToolBox t(h);
  const json r = run(t, "const b = cad.Box([0,0,0],[4000,200],3000); b.layer = 'Walls'; cad.IfcClass([b], 'IfcWall'); cad.SendToLapin(); return bim.model()");
  INFO(r.dump());
  CHECK(!r["result"]["elements"].empty());
  CHECK(h.doc().bimModel());
  CHECK_THROWS(t.call("run_script", {{"code", "bim.architecture.addWall({x1:0, y1:5, x2:4, y2:5})"}}, caller, {}, false));
}

// With the Revit reader too (tools/rvt): a made-up Revit file, a wall and a pipe, into the BIM model.
TEST_CASE("BIM from a Revit file: a wall, and a pipe made an MEP run" * doctest::skip(noEngine() || std::getenv("SHILPI_RVT_SAMPLE") == nullptr)) {
  const std::string sample = std::getenv("SHILPI_RVT_SAMPLE");
  Headless h;
  ToolBox t(h);
  json r = run(t, "cad.ImportRVT(" + json(sample).dump() +
                      "); return {model: bim.model(), walls: bim.objects({class:'IfcWall'}), pipes: bim.objects({class:'IfcPipeSegment'})}");
  MESSAGE(r.dump());
  REQUIRE(h.doc().bimModel());
  CHECK(r["result"]["model"]["elements"].value("IfcWall", 0) == 1);
  REQUIRE(r["result"]["walls"].size() == 1);
  CHECK(r["result"]["walls"][0]["props"].contains("height"));  // a real wall, not a kept shape
  REQUIRE(r["result"]["pipes"].size() == 1);
  CHECK(r["result"]["pipes"][0]["props"].contains("systemId"));  // made a run of Lapin's MEP
  CHECK(shown(h.doc()) > 0);
}

// The app's window with the BIM screen up: Lapin there holds the file's model, and App::bimReady and bimPull keep the two together.
struct OnScreen : Slot {
  std::unique_ptr<BimEngine> lapin = BimEngine::start();
  std::shared_ptr<const std::string> loaded;
  bool up = false;
  int loads = 0;
  void frame() {
    if (up && loaded == doc().bimModel()) return;
    ++loads;
    lapin->sync().load(doc().bimModel().get());
    loaded = doc().bimModel(), up = true;
  }
  BimScreen bimScreen() override { return up && loaded == doc().bimModel() ? BimScreen{&lapin->sync(), lapin->port()} : BimScreen{}; }
  void bimRefresh() override {
    if (bimScreen().sync && bimTake(lapin->sync(), doc())) loaded = doc().bimModel();
  }
  void bimTaken() override { loaded = doc().bimModel(); }
};

TEST_CASE("BIM while its screen is up: changes, a failed script and undo reach both the screen and the file" * doctest::skip(noEngine())) {
  OnScreen h;
  ToolBox t(h);
  const std::string count = "bim.objects({class:'IfcWall'}).length";
  auto wall = [&](int y) { h.frame(); return run(t, "bim.architecture.addWall({x1:0,y1:" + std::to_string(y) + ",x2:5,y2:" + std::to_string(y) + "}); " + count)["result"].get<int>(); };
  auto walls = [&] { return run(t, count)["result"].get<int>(); };
  auto onScreen = [&] { return h.lapin->sync().engine().state().elements; };
  CHECK(wall(0) == 1);
  CHECK(wall(1) == 2);
  CHECK(wall(2) == 3);
  h.frame();
  CHECK(h.loads == 1);   // the screen holds what was made there: it is not loaded again, with its views and history lost
  const auto three = onScreen();
  CHECK_THROWS(run(t, "bim.architecture.addWall({x1:0,y1:7,x2:5,y2:7}); throw new Error('no')"));
  h.frame();
  CHECK(onScreen() == three);
  run(t, "undo()");
  CHECK(walls() == 2);   // at once, before the screen has caught up
  h.frame();
  CHECK(walls() == 2);
  CHECK(onScreen() == three - 1);
  h.doc().setNote("anything", "1");   // a step of the window's or the person's on top, which has nothing to do with it
  run(t, "undo()");
  CHECK(h.doc().state().notes.count("anything") == 1);
  h.frame();
  CHECK(walls() == 1);
  CHECK(wall(4) == 2);
  // Together with an object of its own: both go.
  h.frame();
  const auto had = h.doc().objectCount();
  run(t, "bim.architecture.addWall({x1:0,y1:5,x2:5,y2:5}); cad.Box([0,0,0],[1,1],1); draft.LINE([0,0],[1,1]); 1");
  h.frame();
  run(t, "undo()");
  CHECK(h.doc().objectCount() == had);
  h.frame();
  CHECK(walls() == 2);
  CHECK(h.loads == 1);
  // What the person did on the BIM screen since is not taken back with it.
  h.frame();
  bimCall(h.lapin->sync().engine(), "doc.execute", {{"command", "architecture.addWall"}, {"args", {{"x1", 0}, {"y1", 9}, {"x2", 5}, {"y2", 9}}}});
  CHECK_THROWS(run(t, "undo()"));
  CHECK(walls() == 3);
  CHECK(shown(h.doc()) > 0);
}

TEST_CASE("BIM without a window: undo twice in a row" * doctest::skip(noEngine())) {
  Slot h;
  ToolBox t(h);
  for (int y : {0, 1, 2}) run(t, "bim.architecture.addWall({x1:0,y1:" + std::to_string(y) + ",x2:5,y2:" + std::to_string(y) + "}); cad.Box([0,0,0],[1,1],1); 1");
  for (int left : {2, 1, 0}) {
    run(t, "undo()");
    CHECK(run(t, "bim.objects({class:'IfcWall'}).length")["result"] == left);
    CHECK(run(t, "objects({kind:'solid'}).length")["result"] == 4 * left);   // the box and the wall's three layers
  }
}
