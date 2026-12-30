// Work without a window: headless slots, design-studio-cli serve and batch.
#include <doctest.h>

#include <akriti/ai/batch.hpp>
#include <akriti/ai/child.hpp>
#include <akriti/ai/serve.hpp>
#include <akriti/ai/slots.hpp>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

using namespace ak;
using namespace ak::ai;
namespace fs = std::filesystem;

namespace {

struct Temp {
  fs::path dir = fs::temp_directory_path() / ("akriti-headless-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  Temp() { fs::create_directories(dir / "jobs"); }
  ~Temp() {
    std::error_code ec;
    fs::remove_all(dir, ec);
  }
  std::string at(const std::string& name) const { return (dir / name).generic_string(); }
  std::string file(const std::string& name) const {
    std::ofstream(dir / name) << "x";
    return at(name);
  }
};

std::string text(const json& result) {
  std::string s;
  for (auto& c : result["content"])
    if (c.value("type", "") == "text") s += c["text"].get<std::string>();
  return s;
}

// A slot's program that lives in the test: answers as told, or not until asked to.
struct FakeLine : Line {
  std::mutex m;
  std::condition_variable cv;
  std::deque<std::string> back;
  std::vector<json> got;
  bool stopped = false, hold = false, fail = false;
  bool send(const std::string& l) override {
    std::lock_guard g(m);
    if (stopped) return false;
    const json q = json::parse(l);
    got.push_back(q);
    if (!hold && q["type"] == "call")
      back.push_back(json{{"id", q["id"]}, {"result", {{"content", json::array({{{"type", "text"}, {"text", q["tool"]}}})}, {"isError", fail}}}}.dump());
    cv.notify_all();
    return true;
  }
  bool receive(std::string& l) override {
    std::unique_lock g(m);
    cv.wait(g, [&] { return stopped || !back.empty(); });
    if (back.empty()) return false;
    l = back.front();
    back.pop_front();
    return true;
  }
  void stop() override {
    std::lock_guard g(m);
    stopped = true;
    cv.notify_all();
  }
};

struct Answer {
  std::mutex m;
  std::condition_variable cv;
  std::vector<json> all;
  Channel::Done done() {
    return [this](json r) {
      std::lock_guard g(m);
      all.push_back(std::move(r));
      cv.notify_all();
    };
  }
  json wait(std::size_t n) {
    std::unique_lock g(m);
    cv.wait_for(g, std::chrono::seconds(10), [&] { return all.size() >= n; });
    return all.size() >= n ? all[n - 1] : json();
  }
};

}  // namespace

TEST_CASE("headless: files only in the folders that were named") {
  Temp t;
  const std::vector<std::string> jobs{t.at("jobs")};
  CHECK(insideFolders(t.at("jobs/a.akr"), jobs));
  CHECK(insideFolders(t.at("jobs/deep/er.akr"), jobs));
  CHECK(insideFolders(t.at("jobs/a.akr"), {t.at("jobs") + "/"}));
  CHECK_FALSE(insideFolders(t.at("a.akr"), jobs));
  CHECK_FALSE(insideFolders(t.at("jobs/../a.akr"), jobs));
  CHECK_FALSE(insideFolders(t.at("jobs-else/a.akr"), jobs));
  CHECK_FALSE(insideFolders(t.at("jobs"), jobs));
  CHECK_FALSE(insideFolders(t.at("jobs/a.akr"), {}));
}

TEST_CASE("headless: a served file saves and opens inside its folder, and nowhere else") {
  Temp t;
  Served h;
  ToolBox box(h);
  ServeOptions o;
  o.folders = {t.at("jobs")};
  const Caller c{"tester", "", false};
  auto run = [&](const std::string& code) { return serveCall(box, o, "run_script", {{"code", code}}, c); };
  auto r = run("cad.Box([0,0,0],[10,10],5); save(" + json(t.at("jobs/a.akr")).dump() + "); exportTo(" + json(t.at("jobs/a.step")).dump() + ")");
  CHECK_MESSAGE(r["isError"] == false, text(r));
  CHECK(fs::exists(t.dir / "jobs" / "a.akr"));
  CHECK(fs::exists(t.dir / "jobs" / "a.step"));
  r = run("save(" + json(t.at("b.akr")).dump() + ")");
  CHECK(r["isError"] == true);
  CHECK(text(r).find("outside") != std::string::npos);
  CHECK_FALSE(fs::exists(t.dir / "b.akr"));
  r = run("open(" + json(t.at("jobs/a.akr")).dump() + "); objects().length");
  CHECK_MESSAGE(r["isError"] == false, text(r));
  CHECK(run("readText(" + json(t.at("jobs/a.akr")).dump() + ")")["isError"] == true);
  o.mayChange = false;
  CHECK(run("cad.Box([0,0,0],[1,1],1)")["isError"] == true);
  o.mayChange = true;
  o.folders.clear();
  CHECK(text(run("save(" + json(t.at("jobs/c.akr")).dump() + ")")).find("Connect AI apps") != std::string::npos);

  std::istringstream in("{\"type\":\"call\",\"id\":7,\"tool\":\"get_model\"}\nnot json\n{\"type\":\"cancel\",\"id\":7}\n");
  std::ostringstream out;
  serve(h, o, in, out);
  const json a = json::parse(out.str());
  CHECK(a["id"] == 7);
  CHECK(a["result"]["isError"] == false);
}

TEST_CASE("headless: with full access any folder will do, and nobody's newer work is saved over") {
  Temp t;
  Served one, two;
  ToolBox a(one), b(two);
  ServeOptions o;
  o.everywhere = true;
  const Caller c{"tester", "", false};
  auto run = [&](ToolBox& box, const std::string& code) { return serveCall(box, o, "run_script", {{"code", code}}, c); };
  const std::string file = json(t.at("b.ish")).dump();
  auto r = run(a, "cad.Box([0,0,0],[10,10],5); save(" + file + ")");
  CHECK_MESSAGE(r["isError"] == false, text(r));
  CHECK_FALSE(run(a, "cad.Box([0,0,0],[1,1],1); save()")["isError"]);   // its own saves are no surprise
  // Two at work on the same file: the one who saves last is told, and loses nothing.
  CHECK_FALSE(run(b, "open(" + file + "); 1")["isError"]);
  CHECK_FALSE(run(b, "cad.Sphere([0,0,0],5); cad.Sphere([9,0,0],5); save()")["isError"]);
  r = run(a, "cad.Box([5,0,0],[1,1],1); save()");
  CHECK(r["isError"] == true);
  CHECK(text(r).find("changed by another") != std::string::npos);
  CHECK_FALSE(run(a, "save(" + json(t.at("c.ish")).dump() + ")")["isError"]);
  CHECK(text(run(b, "open(" + file + "); objects().length")).find("4") != std::string::npos);
}

TEST_CASE("headless: slots are opened, used and closed") {
  std::vector<std::shared_ptr<FakeLine>> lines;
  bool hold = false, fail = false;
  struct Borrow : Line {
    std::shared_ptr<FakeLine> l;
    explicit Borrow(std::shared_ptr<FakeLine> x) : l(std::move(x)) {}
    bool send(const std::string& s) override { return l->send(s); }
    bool receive(std::string& s) override { return l->receive(s); }
    void stop() override { l->stop(); }
  };
  Answer a;   // outlives the slots, which may still answer as they close
  Slots slots(
      [&](std::string&) -> std::unique_ptr<Line> {
        lines.push_back(std::make_shared<FakeLine>());
        lines.back()->hold = hold, lines.back()->fail = fail;
        return std::make_unique<Borrow>(lines.back());
      },
      2);
  const ClientInfo c{"tester", "1"};
  CHECK_FALSE(slots.call(1, "get_model", json::object(), c, a.done()));   // for the window
  CHECK(slots.call(2, "open_slot", {{"file", "/j/a.akr"}}, c, a.done()));
  auto r = a.wait(1);
  CHECK(r["content"][0]["text"] == "{\"slot\":1}");
  CHECK(lines[0]->got[0]["args"]["code"] == "open(\"/j/a.akr\")");
  CHECK(slots.call(3, "get_model", {{"slot", 1}}, c, a.done()));
  CHECK(text(a.wait(2)) == "get_model");
  CHECK_FALSE(lines[0]->got[1]["args"].contains("slot"));
  slots.call(4, "open_slot", json::object(), c, a.done());
  a.wait(3);
  slots.call(5, "open_slot", json::object(), c, a.done());
  CHECK(a.wait(4)["isError"] == true);   // two at most
  slots.call(6, "close_slot", {{"slot", 1}, {"save", "/j/a.step"}}, c, a.done());
  a.wait(5);
  CHECK(lines[0]->got.back()["args"]["code"] == "exportTo(\"/j/a.step\")");
  slots.call(7, "get_model", {{"slot", 1}}, c, a.done());
  CHECK(a.wait(6)["isError"] == true);
  slots.call(8, "close_slot", {{"slot", 2}}, c, a.done());
  CHECK(a.wait(7)["isError"] == false);
  // A file that does not open leaves no slot behind.
  fail = true;
  slots.call(9, "open_slot", {{"file", "/j/none.akr"}}, c, a.done());
  CHECK(a.wait(8)["isError"] == true);
  slots.call(10, "list_slots", json::object(), c, a.done());
  CHECK(text(a.wait(9)).find("\"slots\":[]") != std::string::npos);
  // A program that goes away answers what was waiting.
  fail = false, hold = true;
  slots.call(11, "open_slot", json::object(), c, a.done());
  lines.back()->stop();
  CHECK(a.wait(10)["isError"] == true);
}

TEST_CASE("headless: the MCP list with slots") {
  std::vector<json> out;
  McpServer s("1.0", {[&](const json& j) { out.push_back(j); }, [](const json&, const std::string&, const json&, const ClientInfo&) {}, [](const json&) {}});
  s.offer(slotTools(), kSlotInstructions);
  s.line(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})");
  const json tools = out.back()["result"]["tools"];
  CHECK(tools.size() == toolList().size() + slotTools().size());
  CHECK(tools[0]["inputSchema"]["properties"].contains("slot"));
  CHECK_FALSE(toolList()[0].schema["properties"].contains("slot"));
}

TEST_CASE("headless: how to add it to AI apps") {
  const std::vector<std::string> args{"--files", "C:\\Jobs"};
  for (const char* app : {"claude-code", "claude-desktop", "codex", "gemini", "vscode", "cursor", "lmstudio"}) {
    CAPTURE(app);
    CHECK(setupText(app, "C:\\S\\bin\\design-studio-mcp.exe", args).find("design-studio-mcp.exe") != std::string::npos);
  }
  CHECK(setupText("codex", "C:\\S\\m.exe", args).find("\"C:\\\\Jobs\"") != std::string::npos);
  CHECK(setupText("notepad", "m", {}).empty());
}

TEST_CASE("headless: what a batch would do") {
  Temp t;
  BatchOptions o;
  o.script = t.file("job.js");
  t.file("jobs/a.3dm"), t.file("jobs/b.3dm"), t.file("jobs/b.dwg");
  o.files = {t.at("jobs/*.3dm")};
  auto jobs = planBatch(o);
  REQUIRE(jobs.size() == 2);
  CHECK(jobs[0].out.empty());   // nothing is written unless asked
  o.to = {"step"};
  jobs = planBatch(o);
  CHECK(fs::path(jobs[0].out[0]).filename() == "a.step");
  o.to = {"3dm"};
  CHECK_THROWS(planBatch(o));   // would replace the inputs
  o.overwrite = true;
  CHECK(planBatch(o).size() == 2);
  o.overwrite = false, o.to = {}, o.out = t.at("done");
  CHECK(fs::path(planBatch(o)[1].out[0]).filename() == "b.3dm");
  o.files = {t.at("jobs/b.*")}, o.to = {"step"};
  CHECK_THROWS(planBatch(o));   // two files, one result
  o.files = {t.at("jobs/*.obj")};
  CHECK_THROWS(planBatch(o));

  std::vector<BatchJob> five(5, BatchJob{"x", {}});
  int n = 0;
  auto res = runBatch(five, 1, false, [&](const BatchJob&) { BatchResult r; r.ok = ++n != 2; return r; }, {});
  CHECK(n == 2);
  CHECK_FALSE(res[2].ran);
  res = runBatch(five, 3, true, [&](const BatchJob&) { BatchResult r; r.ok = false; return r; }, {});
  CHECK(res[4].ran);
  CHECK(readRun({"wrote a.step", "{\"result\":3}"}, 0).data["result"] == 3);
  CHECK(readRun({"error: line 2: no"}, 1).error == "line 2: no");
  CHECK_FALSE(readRun({}, -1).error.empty());
}
