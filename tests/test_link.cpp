// The local link and the Grasshopper side of it, against a stand-in written here:
// a client that behaves as the plug-in does, with a definition that lofts between
// two heights. tools/grasshopper has a second stand-in that runs the plug-in's own code.
#include <doctest.h>

#include <akriti/bim_plans.hpp>
#include <akriti/bim_view.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/link/grasshopper.hpp>
#include <akriti/link/lapin.hpp>
#include <akriti/link/loopback.hpp>

#include <TopExp_Explorer.hxx>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <optional>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <thread>

using namespace ak;
using namespace ak::link;
using json = nlohmann::json;
using namespace std::chrono_literals;

namespace {

// A folder of its own for each test, so nothing meets a real Akriti's key file.
struct Home {
  std::filesystem::path dir;
  Home() {
    dir = std::filesystem::temp_directory_path() / ("akriti-link-" + randomKey().substr(0, 8));
    std::filesystem::create_directories(dir);
#if defined(_WIN32)
    _putenv_s("AKRITI_HOME", dir.string().c_str());
#else
    setenv("AKRITI_HOME", dir.c_str(), 1);
#endif
  }
  ~Home() {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
  }
  std::filesystem::path file() const { return dir / "grasshopper-link.json"; }
  json info() const {
    std::ifstream f(file());
    return json::parse(f);
  }
};

struct Client {
  std::shared_ptr<Connection> c;
  explicit Client(const Home& h) {
    json i = h.info();
    c = Connection::open(i["port"]);
    REQUIRE(c);
    REQUIRE(c->write({json{{"type", "hello"}, {"key", i["key"]}, {"protocol", 1}, {"app", "Stand-in 1.0"}}.dump(), {}}));
    Frame f;
    REQUIRE(c->read(f, 3000));
    json w = json::parse(f.json);
    CHECK(w["type"] == "welcome");
    CHECK(w["key"] == i["reply"]);
  }
  json next(std::vector<std::uint8_t>* bytes = nullptr) {
    Frame f;
    if (!c->read(f, 3000)) return json{{"type", "nothing"}};
    if (bytes) *bytes = f.bytes;
    return json::parse(f.json);
  }
  void say(const json& j, std::vector<std::uint8_t> b = {}) { c->write({j.dump(), std::move(b)}); }
};

bool until(GrasshopperLink& l, Document& d, const std::function<bool()>& done) {
  for (int i = 0; i < 300; ++i) {
    l.update(d);
    if (done()) return true;
    std::this_thread::sleep_for(10ms);
  }
  return false;
}

json definition(double height) {
  return {{"type", "definition"},
          {"id", "doc-1"},
          {"name", "Loft"},
          {"path", "C:\\files\\loft.gh"},
          {"inputs",
           {{{"id", "h"}, {"name", "Height"}, {"kind", "number"}, {"slider", true}, {"min", 0}, {"max", 100}, {"decimals", 1}, {"value", height}},
            {{"id", "n"}, {"name", "Count"}, {"kind", "integer"}, {"slider", true}, {"min", 1}, {"max", 9}, {"value", 2}},
            {{"id", "t"}, {"name", "Cap"}, {"kind", "toggle"}, {"on", false}},
            {{"id", "c"}, {"name", "Rail"}, {"kind", "geometry"}, {"accepts", "curve"}, {"own", 1}}}},
          {"outputs", {{{"id", "o"}, {"name", "Surface"}, {"source", "Loft"}, {"count", 0}}}},
          {"other", {"Graph Mapper"}}};
}

// Boxes of the given height, as a definition's result.
std::vector<std::uint8_t> boxes(int n, double height) {
  Document d;
  for (int i = 0; i < n; ++i) {
    auto id = CommandSession::runLine(d, "Box " + std::to_string(i * 20) + ",0,0 " + std::to_string(i * 20 + 10) + ",10,0 " + std::to_string(height),
                                      Plane::worldXY(), [](const std::string&) {});
    (void)id;
  }
  int i = 0;
  for (auto id : d.objectIds()) {
    Object o = *d.get(id);
    o.name = "Surface";
    o.userText = {{"akriti.output", "o"}, {"akriti.path", "{0}"}, {"akriti.index", std::to_string(i++)}};
    d.replace(id, o);
  }
  return io::export3dmBytes(d, {}, 8);
}

double topOf(const Document& d, ObjectId id) { return geom::boundingBox(d.get(id)->shape).max.z; }

std::vector<ObjectId> liveIn(const Document& d) {
  std::vector<ObjectId> v;
  for (auto id : d.objectIds())
    if (d.get(id)->userText.count(kLiveKey)) v.push_back(id);
  return v;
}

}  // namespace

TEST_CASE("link: frames cross whole, and nonsense is refused") {
  Listener l;
  auto client = Connection::open(l.port());
  REQUIRE(client);
  auto server = l.accept(2000);
  REQUIRE(server);
  Frame big{"{\"a\":1}", std::vector<std::uint8_t>(5'000'000, 7)};
  std::thread t([&] { CHECK(client->write(big)); });
  Frame got;
  CHECK(server->read(got, 5000));
  t.join();
  CHECK(got.json == big.json);
  CHECK(got.bytes == big.bytes);
  // Over the limit given: refused without reading it.
  CHECK(client->write({std::string(10000, 'x'), {}}));
  CHECK_FALSE(server->read(got, 1000, 4096));
  auto web = Connection::open(l.port());
  auto s2 = l.accept(2000);
  REQUIRE(s2);
  CHECK_FALSE(s2->read(got, 100));  // nothing sent: gives up
  s2->close();
  CHECK_FALSE(s2->read(got));
}

TEST_CASE("link: 3dm data in memory keeps geometry, names and user text") {
  auto bytes = boxes(2, 35);
  REQUIRE(bytes.size() > 1000);
  Document d;
  auto r = io::import3dmBytes(d, bytes);
  CHECK(r.objects == 2);
  auto o = d.get(d.objectIds()[1]);
  CHECK(o->kind() == GeomKind::Solid);
  CHECK(o->userText.at("akriti.index") == "1");
  CHECK(topOf(d, o->id) == doctest::Approx(35));
  CHECK_THROWS(io::import3dmBytes(d, {1, 2, 3}));
}

TEST_CASE("link: the key file is private and goes away, and a wrong key gets nothing") {
  Home home;
  {
    GrasshopperLink link;
    CHECK(link.state() == GrasshopperLink::State::Off);
    link.start();
    CHECK(link.state() == GrasshopperLink::State::Waiting);
    REQUIRE(std::filesystem::exists(home.file()));
#if !defined(_WIN32)
    CHECK((std::filesystem::status(home.file()).permissions() & std::filesystem::perms::others_all) == std::filesystem::perms::none);
    CHECK((std::filesystem::status(home.file()).permissions() & std::filesystem::perms::group_all) == std::filesystem::perms::none);
#endif
    auto c = Connection::open(home.info()["port"]);
    REQUIRE(c);
    c->write({json{{"type", "hello"}, {"key", "guess"}, {"protocol", 1}}.dump(), {}});
    Frame f;
    CHECK_FALSE(c->read(f, 3000));
    CHECK(link.state() == GrasshopperLink::State::Waiting);
    // The right one still gets in afterwards.
    Client ok(home);
    Document d;
    CHECK(until(link, d, [&] { return link.state() == GrasshopperLink::State::Connected; }));
    CHECK(link.program() == "Stand-in 1.0");
  }
  CHECK_FALSE(std::filesystem::exists(home.file()));
}

TEST_CASE("link: a definition's inputs go out and its result follows in the model") {
  Home home;
  GrasshopperLink link;
  link.start();
  Document doc;
  auto quiet = [](const std::string&) {};
  CommandSession::runLine(doc, "Line 0,0,0 100,0,0", Plane::worldXY(), quiet);
  ObjectId line = doc.objectIds()[0];
  Client gh(home);
  REQUIRE(until(link, doc, [&] { return link.state() == GrasshopperLink::State::Connected && !link.program().empty(); }));
  link.update(doc);
  CHECK(gh.next()["type"] == "list");
  gh.say({{"type", "documents"}, {"list", {{{"id", "doc-1"}, {"name", "Loft"}, {"path", ""}}}}});
  REQUIRE(until(link, doc, [&] { return link.documents().size() == 1; }));

  link.attach("doc-1");
  CHECK(gh.next()["type"] == "watch");
  gh.say(definition(35));
  gh.say({{"type", "result"}, {"id", "doc-1"}, {"applied", 0}, {"ms", 12.5},
          {"counts", {{{"id", "o"}, {"count", 2}}}},
          {"notes", {{{"level", "warning"}, {"where", "Loft"}, {"text", "Check me"}}}},
          {"values", {{{"name", "Area"}, {"lines", {"12.5"}}}}}},
         boxes(2, 35));
  REQUIRE(until(link, doc, [&] { return liveIn(doc).size() == 2; }));
  auto undoBefore = doc.undoLabel();
  CHECK(undoBefore != "Grasshopper");  // the result is no undo step of its own
  CHECK(link.definition()->outputs[0].count == 2);
  CHECK(link.notes().size() == 1);
  CHECK(link.values()[0].lines[0] == "12.5");
  CHECK_FALSE(link.solving());
  auto ids = liveIn(doc);
  CHECK(topOf(doc, ids[0]) == doctest::Approx(35));

  SUBCASE("a slider") {
    link.setNumber("Height", 62.349);
    CHECK(link.input("Height")->value == doctest::Approx(62.3));  // the slider's own decimals
    link.setNumber("Height", 500);
    CHECK(link.input("Height")->value == 100);  // and limits
    link.setNumber("Height", 60);
    link.update(doc);
    CHECK(link.solving());
    auto m = gh.next();
    CHECK(m["type"] == "set");
    REQUIRE(m["inputs"].size() == 1);
    CHECK(m["inputs"][0]["value"] == 60);
    gh.say(definition(35));  // an older state of the canvas does not pull the slider back
    gh.say({{"type", "result"}, {"id", "doc-1"}, {"applied", m["serial"]}}, boxes(1, 60));
    REQUIRE(until(link, doc, [&] { return !link.solving() && liveIn(doc).size() == 1; }));
    CHECK(link.input("Height")->value == 60);
    CHECK(liveIn(doc)[0] == ids[0]);  // the same object, so its layer and material stay
    CHECK(topOf(doc, ids[0]) == doctest::Approx(60));

    // Undo takes back the line; the live result is put back at once.
    CHECK(doc.undo());
    REQUIRE(until(link, doc, [&] { return liveIn(doc).size() == 1; }));
    CHECK(doc.get(line) == nullptr);
    CHECK(doc.redo());
    REQUIRE(until(link, doc, [&] { return liveIn(doc).size() == 1 && doc.get(line); }));
    CHECK(topOf(doc, liveIn(doc)[0]) == doctest::Approx(60));
  }

  SUBCASE("geometry from the model, and again when it changes") {
    CHECK_FALSE(link.setObjects(doc, "Rail", {ids[0]}).empty());  // its own result
    CHECK(link.setObjects(doc, "Rail", {line}).empty());
    link.update(doc);
    std::vector<std::uint8_t> bytes;
    auto m = gh.next(&bytes);
    CHECK(m["inputs"][0]["geometry"] == true);
    Document got;
    io::import3dmBytes(got, bytes);
    REQUIRE(got.objectCount() == 1);
    CHECK(got.get(got.objectIds()[0])->userText.at("akriti.input") == "c");
    gh.say({{"type", "result"}, {"id", "doc-1"}, {"applied", m["serial"]}}, boxes(2, 35));
    REQUIRE(until(link, doc, [&] { return !link.solving(); }));
    for (int i = 0; i < 5; ++i) link.update(doc);
    CHECK_FALSE(link.solving());  // the result itself does not send it again

    CommandSession::runLine(doc, "Move #" + std::to_string(line) + " 0,0,0 0,50,0", Plane::worldXY(), quiet);
    link.update(doc);
    CHECK(link.solving());
    m = gh.next(&bytes);
    Document moved;
    io::import3dmBytes(moved, bytes);
    CHECK(geom::boundingBox(moved.get(moved.objectIds()[0])->shape).max.y == doctest::Approx(50).epsilon(0.001));
    gh.say({{"type", "result"}, {"id", "doc-1"}, {"applied", m["serial"]}}, boxes(2, 35));
    REQUIRE(until(link, doc, [&] { return !link.solving(); }));

    // Remembered with the model.
    CHECK(GrasshopperLink::rememberedPath(doc) == "C:\\files\\loft.gh");
    Document again;
    io::fromAkrString(again, io::toAkrString(doc));
    link.documentReplaced();
    link.attach("doc-1");
    CHECK(gh.next()["type"] == "unwatch");
    CHECK(gh.next()["type"] == "watch");
    gh.say(definition(35));
    REQUIRE(until(link, again, [&] { return link.solving(); }));
    CHECK(link.input("Rail")->objects == std::vector<ObjectId>{line});
    m = gh.next(&bytes);
    CHECK(bytes.size() > 0);
    gh.say({{"type", "result"}, {"id", "doc-1"}, {"applied", m["serial"]}}, boxes(2, 35));
    REQUIRE(until(link, again, [&] { return !link.solving(); }));
    CHECK(liveIn(again).size() == 2);  // the ones saved in the file, taken over
  }

  SUBCASE("bake and disconnect") {
    auto made = link.bake(doc);
    CHECK(made.size() == 2);
    CHECK(liveIn(doc).size() == 2);
    CHECK(doc.get(made[0])->userText.count(kLiveKey) == 0);
    CHECK(doc.undoLabel() == "Bake Grasshopper result");
    link.detach(doc, true);
    CHECK(liveIn(doc).empty());
    CHECK(doc.objectCount() == 3);
    CHECK(link.definition() == nullptr);
  }

  SUBCASE("Rhino closes and comes back") {
    link.setNumber("Height", 80);
    link.update(doc);
    gh.next();
    gh.c->close();
    REQUIRE(until(link, doc, [&] { return link.state() == GrasshopperLink::State::Waiting; }));
    CHECK(liveIn(doc).size() == 2);  // the last result stays
    CHECK_FALSE(link.solving());
    Client back(home);
    CHECK(until(link, doc, [&] { return link.state() == GrasshopperLink::State::Connected; }));
    std::this_thread::sleep_for(50ms);
    link.update(doc);
    CHECK(back.next()["type"] == "list");
    auto m = back.next();
    CHECK(m["type"] == "open");
    CHECK(m["path"] == "C:\\files\\loft.gh");
    back.say({{"type", "opened"}, {"id", "doc-1"}});
    json d2 = definition(35);
    d2["id"] = "doc-1";  // the same file has the same id
    std::this_thread::sleep_for(100ms);
    link.update(doc);
    m = back.next();
    CHECK(m["type"] == "watch");
    CHECK(m["id"] == "doc-1");
    back.say(d2);
    REQUIRE(until(link, doc, [&] { return link.solving(); }));
    m = back.next();
    CHECK(m["type"] == "set");
    CHECK(m["inputs"][0]["value"] == 80);  // the value set in Akriti goes to the reopened file
  }
}

#if !defined(_WIN32)
// The whole way through the plug-in's own connection, message and geometry code, when the stand-in is
// built: AKRITI_GH_STANDIN="dotnet akriti-gh-standin.dll" (tools/grasshopper/StandIn).
TEST_CASE("link: with the plug-in's code on the other side" * doctest::skip(std::getenv("AKRITI_GH_STANDIN") == nullptr)) {
  Home home;
  GrasshopperLink link;
  link.start();
  Document doc;
  auto quiet = [](const std::string&) {};
  CommandSession::runLine(doc, "InterpCrv 0,0,0 300,200,0 600,-50,0 1000,100,0", Plane::worldXY(), quiet);
  ObjectId curve = doc.objectIds()[0];
  std::string units = "mm";
  SUBCASE("millimetres") {}
  SUBCASE("a Rhino file in metres") { units = "m"; }
  REQUIRE(std::system((std::string(std::getenv("AKRITI_GH_STANDIN")) + " --units " + units + " >/dev/null 2>&1 & echo $! > " +
                       (home.dir / "pid").string()).c_str()) == 0);
  struct Stop {
    Home& h;
    ~Stop() { (void)!std::system(("kill $(cat " + (h.dir / "pid").string() + ")").c_str()); }
  } stop{home};
  REQUIRE(until(link, doc, [&] { return !link.documents().empty(); }));
  link.attach(link.documents()[0].id);
  REQUIRE(until(link, doc, [&] { return liveIn(doc).size() == 10; }));
  CHECK(link.definition()->inputs.size() == 7);
  BBox own;
  for (auto id : liveIn(doc)) own.add(geom::boundingBox(doc.get(id)->shape));
  CHECK(own.max.x == doctest::Approx(900).epsilon(0.001));
  CHECK(own.max.z == doctest::Approx(300).epsilon(0.001));

  CHECK(link.setObjects(doc, "Base curve", {curve}).empty());
  link.setNumber("Count", 3);
  link.setNumber("Height", 450.5);
  link.setToggle("Top rails", false);
  REQUIRE(until(link, doc, [&] { return !link.solving() && liveIn(doc).size() == 3; }));
  auto first = doc.get(liveIn(doc)[0]);
  CHECK(first->kind() == GeomKind::Surface);
  auto box = geom::boundingBox(first->shape), from = geom::boundingBox(doc.get(curve)->shape);
  CHECK(box.max.z == doctest::Approx(450.5).epsilon(0.0001));
  CHECK(box.max.x == doctest::Approx(from.max.x).epsilon(0.0001));
  // A surface's box is measured on its control points, so the curve it stands on is compared by its lower edge.
  double along = 1e9;
  for (TopExp_Explorer e(first->shape, TopAbs_EDGE); e.More(); e.Next()) {
    auto b = geom::boundingBox(e.Current());
    if (b.max.z < 1) along = std::max(std::abs(b.max.y - from.max.y), std::abs(b.min.y - from.min.y));
  }
  CHECK(along < 0.001);
  link.setObjects(doc, "Base curve", {});
  REQUIRE(until(link, doc, [&] { return !link.solving(); }));
  CHECK(geom::boundingBox(doc.get(liveIn(doc)[0])->shape).max.x == doctest::Approx(900).epsilon(0.001));
}
#endif

TEST_CASE("the Lapin link: base64, the engine's frames and the command") {
  CHECK(ak::link::base64("Man", 3) == "TWFu");
  CHECK(ak::link::base64("Ma", 2) == "TWE=");
  CHECK(ak::link::base64("M", 1) == "TQ==");
  CHECK(ak::link::lapinMessage("{}") == "{}");
  const std::string frame = std::string("LPF1") + std::string("\x04\0\0\0", 4) + "{  }" + "buffers";
  CHECK(ak::link::lapinMessage(frame) == "{  }");
  ak::link::registerLapinCommands();
  CHECK(ak::CommandRegistry::instance().find("SendToLapin") != nullptr);
}

// With a real Lapin engine running (.github/workflows/bim-addon.yml): the calls Design Studio makes of it.
TEST_CASE("the Lapin link: a wall into a real engine, the model kept and shown" * doctest::skip(std::getenv("LAPIN_PORT") == nullptr)) {
  namespace fs = std::filesystem;
  const int port = std::atoi(std::getenv("LAPIN_PORT"));
  const fs::path dir = fs::temp_directory_path() / "design-studio-bim-test";
  fs::create_directories(dir);
  auto engine = ak::link::LapinEngine::connect(port, 2000);
  REQUIRE(engine != nullptr);
  ak::link::registerLapinCommands();
  ak::bim::forgetOfferedPlans();  // the engine tests share a process: an earlier one may have left plans
  ak::link::BimSync sync(std::move(engine), (dir / "model.lapin").string());
  sync.load(nullptr);
  CHECK_FALSE(sync.pull().has_value());  // an empty project is no model

  // An empty floor above, which sending must leave alone.
  sync.engine().call("doc.execute", R"({"command":"storey.create","args":{"name":"Empty","elevation":9}})");
  auto floors = [&] { return sync.engine().state().storeys.size(); };
  const auto before = floors();

  ak::Document doc;
  auto say = [](const std::string& m) { MESSAGE(m); };
  ak::CommandSession::runLine(doc, "Wall 0,0 4000,0", ak::Plane::worldXY(), say);
  REQUIRE(doc.objectCount() > 0);
  const ak::ObjectId wall = doc.objectIds()[0];
  std::optional<std::string> model;
  ak::link::setLapinHooks([port] { return port; }, [&] {
    model = sync.pull();
    if (model) doc.setBimModel(*model);
  });
  struct Unhook {
    ~Unhook() { ak::link::setLapinHooks({}, {}); }
  } unhook;
  CHECK_NOTHROW(ak::CommandSession::runLine(doc, "SendToLapin", ak::Plane::worldXY(), say));
  REQUIRE(model.has_value());
  REQUIRE(doc.get(wall) != nullptr);  // the original is kept, hidden
  CHECK(doc.get(wall)->hidden == 1);
  CHECK(doc.get(wall)->userText.count(ak::link::kElementKey) == 1);
  CHECK(doc.get(wall)->userText.at(ak::link::kOwnerKey) == "bim");  // a straight wall is a real one
  const auto state = sync.engine().state();
  CHECK(state.elements > 0);
  REQUIRE(floors() >= before);
  CHECK(std::any_of(state.storeys.begin(), state.storeys.end(), [](auto& s) { return s.first == "Empty"; }));

  // One undo takes back both sides, one redo puts both back.
  REQUIRE(doc.undo());
  CHECK(doc.get(wall)->hidden == 0);
  CHECK(doc.bimModel() == nullptr);
  REQUIRE(doc.redo());
  CHECK(doc.get(wall)->hidden == 1);
  REQUIRE(doc.bimModel() != nullptr);
  CHECK(*doc.bimModel() == *model);

  // Sending it again adds nothing.
  doc.select(wall);
  ak::Object shown = *doc.get(wall);
  shown.hidden = 0;
  doc.replace(wall, shown);
  doc.select(wall);
  CHECK_THROWS(ak::CommandSession::runLine(doc, "SendToLapin", ak::Plane::worldXY(), say));
  CHECK(sync.engine().state().elements == state.elements);

  // An unusual shape stays in 3D whatever Lapin makes of it.
  doc.clearSelection();
  ak::CommandSession::runLine(doc, "Sphere 8000,0,1000 500", ak::Plane::worldXY(), say);
  const ak::ObjectId ball = doc.objectIds().back();
  ak::Object classed = *doc.get(ball);
  classed.bim = ak::BimComponent{};
  doc.replace(ball, classed);
  doc.clearSelection();
  doc.select(ball);
  CHECK_NOTHROW(ak::CommandSession::runLine(doc, "SendToLapin", ak::Plane::worldXY(), say));
  REQUIRE(doc.get(ball) != nullptr);
  CHECK(doc.get(ball)->userText.at(ak::link::kOwnerKey) == "shilpi");
  CHECK(floors() >= before);

  // A column and a slab become real elements too.
  doc.clearSelection();
  ak::CommandSession::runLine(doc, "Column 12000,0 300 300 3000", ak::Plane::worldXY(), say);
  const ak::ObjectId column = doc.objectIds().back();
  ak::CommandSession::runLine(doc, "Rectangle 0,3000 4000,6000", ak::Plane::worldXY(), say);
  const ak::ObjectId outline = doc.objectIds().back();
  ak::CommandSession::runLine(doc, "Slab #" + std::to_string(outline) + " 150", ak::Plane::worldXY(), say);
  const ak::ObjectId slab = doc.objectIds().back();
  doc.selectOnly({column, slab});
  CHECK_NOTHROW(ak::CommandSession::runLine(doc, "SendToLapin", ak::Plane::worldXY(), say));
  for (const ak::ObjectId id : {column, slab}) CHECK(doc.get(id)->userText.at(ak::link::kOwnerKey) == "bim");

  const std::string step = (dir / "model.step").string();
  CHECK(sync.engine().exportStep(step) > 0);
  std::vector<ak::bim::Storey> storeys;
  for (auto& [name, metres] : state.storeys) storeys.push_back({name, metres * 1000});
  CHECK(ak::bim::showModel(doc, step, storeys) > 0);
  CHECK(doc.objectCount() > 1);  // the solid and its plan lines
  // Lapin's export says what each solid is: the element sent above keeps its id, name, class and colour.
  const std::string sent = doc.get(column)->userText.at(ak::link::kElementKey);
  ak::ObjectPtr mine;
  for (auto& [id, o] : doc.state().objects)
    if (o->userText.count(ak::bim::kViewKey) && o->userText.count(ak::bim::kViewElementKey) && o->userText.at(ak::bim::kViewElementKey) == sent) mine = o;
  REQUIRE(mine);
  CHECK(mine->userText.at(ak::bim::kViewClassKey) == "IfcColumn");
  CHECK_FALSE(mine->name.empty());
  CHECK(mine->color.has_value());
  ak::bim::setFloors(doc, sync.engine().nodes());
  CHECK_FALSE(doc.get(mine->id)->userText.at(ak::bim::kViewFloorKey).empty());
  // Exported again unchanged, nothing is replaced.
  const auto objects = doc.objectIds();
  const auto content = doc.contentCounter();
  CHECK(sync.engine().exportStep(step) > 0);
  ak::bim::showModel(doc, step, storeys);
  CHECK(doc.objectIds() == objects);
  CHECK(doc.contentCounter() == content);

  sync.load(nullptr);
  CHECK(sync.engine().state().elements == 0);
  sync.load(&*model);
  CHECK(sync.engine().state().elements >= state.elements);
  CHECK_FALSE(sync.pull().has_value());  // opening it changed nothing
}

TEST_CASE("the Lapin link: a shape as triangles, in millimetres") {
  ak::Document doc;
  ak::CommandSession::runLine(doc, "Box 0,0,0 100,200,0 300", ak::Plane::worldXY(), {});
  REQUIRE(doc.objectCount() == 1);
  const auto t = ak::link::lapinTriangles(doc, *doc.get(doc.objectIds()[0]));
  CHECK(t.vertices.size() == 8 * 3);
  CHECK(t.corners.size() == 12 * 3);
}

TEST_CASE("undo carries the BIM model only for a step that asked, and only while it is unchanged") {
  ak::Document doc;
  auto step = [&](const char* model) {
    ak::Transaction tx(doc, "send");
    doc.keepBimModelInStep();
    doc.setBimModel(model);
    doc.setNote("sent", model);
  };
  step("one");
  REQUIRE(doc.undo());
  CHECK(doc.bimModel() == nullptr);
  REQUIRE(doc.redo());
  REQUIRE(doc.bimModel() != nullptr);
  CHECK(*doc.bimModel() == "one");
  doc.setBimModel("changed in BIM");
  REQUIRE(doc.undo());
  CHECK(*doc.bimModel() == "changed in BIM");
  REQUIRE(doc.redo());
  CHECK(*doc.bimModel() == "changed in BIM");
}
