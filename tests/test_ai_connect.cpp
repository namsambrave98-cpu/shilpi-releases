// Connecting AI apps with one press, and AI chats that each keep to a file of their own.
#include <doctest.h>

#include <akriti/ai/connect.hpp>
#include <akriti/ai/desk.hpp>
#include <akriti/ai/window.hpp>
#include <akriti/ai/windows.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

using namespace ak;
using namespace ak::ai;
namespace fs = std::filesystem;

namespace {

// Where Claude and VS Code keep their settings, under the folders the test gives.
#if defined(__APPLE__)
const std::string kClaude = "Library/Application Support/Claude", kCode = "Library/Application Support/Code/User";
#else
const std::string kClaude = "Roaming/Claude", kCode = "Roaming/Code/User";
#endif

std::string stamp() { return std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()); }

struct Home {
  fs::path dir = fs::temp_directory_path() / ("akriti-connect-" + stamp());
  Places p;
  std::string program;
  Home() {
    fs::create_directories(dir);
    p.home = dir.generic_string();
    p.appData = (dir / "Roaming").generic_string();
    p.localAppData = (dir / "Local").generic_string();
    write("Design Studio/bin/mcp.exe", "x");
    program = (dir / "Design Studio/bin/mcp.exe").generic_string();
  }
  ~Home() {
    std::error_code ec;
    fs::remove_all(dir, ec);
  }
  void write(const std::string& name, const std::string& text) const {
    fs::create_directories((dir / name).parent_path());
    std::ofstream(dir / name, std::ios::binary) << text;
  }
  std::string read(const std::string& name) const {
    std::ifstream f(dir / name, std::ios::binary);
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
  }
  AiApp app(const std::string& id) const {
    for (auto& a : aiApps(p, program))
      if (a.id == id) return a;
    return {};
  }
};
using State = AiApp::State;

std::string textOf(const json& r) {
  std::string s;
  if (r.contains("content"))
    for (auto& c : r["content"])
      if (c.value("type", "") == "text") s += c["text"].get<std::string>() + "\n";
  return s;
}
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

// A window with several files.
struct Office : Host {
  struct One {
    std::string name, path;
    Document d;
    graph::Graph g;
  };
  std::map<std::uint64_t, std::unique_ptr<One>> all;
  std::uint64_t front = 0, now = 0, next = 1;
  int visits = 0;
  std::uint64_t add(const std::string& name, const std::string& path = {}) {
    all[next] = std::make_unique<One>();
    all[next]->name = name, all[next]->path = path;
    front = now = next;
    return next++;
  }
  One none;
  Document& doc() override { return all.count(now) ? all.at(now)->d : none.d; }
  graph::Graph& graph() override { return all.count(now) ? all.at(now)->g : none.g; }
  std::uint64_t fileKey() const override { return now; }
  std::vector<OpenFile> files() const override {
    std::vector<OpenFile> out;
    for (auto& [k, o] : all) out.push_back({k, o->name, o->path, k == front});
    return out;
  }
  void withFile(std::uint64_t key, const std::function<void()>& f) override {
    struct Back {
      Office& o;
      ~Back() { o.now = o.front; }
    } back{*this};
    now = key, ++visits;
    f();
  }
};

// Its desk, turned on a thread of its own as the window's main loop does.
struct Running {
  Office h;
  Desk desk{h};
  std::mutex m;
  std::atomic<bool> stop{false};
  std::thread t;
  double used = 0;
  explicit Running(const std::string& channel, double sinceUsed, bool allow = true) : used(sinceUsed) {
    desk.patience = 0.3;
    REQUIRE(desk.start(channel));
    desk.setWindow("w", used);
    t = std::thread([this, allow] {
      const auto t0 = std::chrono::steady_clock::now();
      while (!stop) {
        {
          std::lock_guard g(m);
          desk.pump(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
          if (allow)
            while (!desk.gate().questions().empty()) desk.gate().answerConnect(desk.gate().questions()[0].id, Access::Change, false, 0);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
    });
  }
  ~Running() {
    stop = true;
    t.join();
    desk.stop();
  }
  std::size_t count(std::uint64_t key) {
    std::lock_guard g(m);
    return h.all.at(key)->d.objectCount();
  }
};

struct WireLine : Line {
  explicit WireLine(std::unique_ptr<pipe::Client> c) : client(std::move(c)) {}
  bool send(const std::string& l) override { return client->send(l); }
  bool receive(std::string& l) override { return client->receive(l, -1) == pipe::Client::Got::Line; }
  void stop() override { client->close(); }
  std::unique_ptr<pipe::Client> client;
};

// One AI chat with a connector of its own.
struct Chatting {
  std::string channel, name = "tester";
  Windows windows;
  explicit Chatting(const std::string& ch)
      : channel(ch), windows([ch](const std::set<int>& have) {
          std::vector<Windows::Window> out;
          for (int i = 0; i < pipe::kSlots; ++i)
            if (!have.count(i))
              if (auto c = pipe::Client::connect(ch, i)) out.push_back({i, std::make_shared<WireLine>(std::move(c))});
          return out;
        }, 2) {}
  json ask(const std::string& tool, const json& args = json::object()) {
    struct Wait {
      std::mutex m;
      std::condition_variable cv;
      json r;
      bool done = false;
    };
    auto w = std::make_shared<Wait>();
    windows.call(json(1), tool, args, {name, "1"}, [w](json r) {
      std::lock_guard g(w->m);
      w->r = std::move(r), w->done = true;
      w->cv.notify_all();
    });
    std::unique_lock g(w->m);
    w->cv.wait_for(g, std::chrono::seconds(20), [&] { return w->done; });
    return w->r;
  }
  json box(const std::string& file = {}) {
    json a{{"code", "cad.Box([0,0,0],[10,10],10)"}};
    if (!file.empty()) a["file"] = file;
    return ask("run_script", a);
  }
};

}  // namespace

TEST_CASE("connect: finds the apps and adds itself without touching the rest") {
  Home h;
  for (auto& a : aiApps(h.p, h.program)) CHECK(a.state == State::Absent);
  h.write(kClaude + "/claude_desktop_config.json", "\xEF\xBB\xBF{\"z\":1,\"mcpServers\":{\"other\":{\"command\":\"npx\"}},\"a\":[1.5,12345678901234567]}");
  h.write(".claude.json", "{\"userID\":\"u\"}");
  CHECK(h.app("claude-desktop").state == State::Free);
  CHECK(h.app("cursor").state == State::Absent);
  std::string why;
  REQUIRE(connectApp(h.p, "claude-desktop", h.program, {"--files", "D:\\a b"}, why));
  REQUIRE(connectApp(h.p, "claude-code", h.program, {}, why));
  CHECK(h.app("claude-desktop").state == State::Connected);
  CHECK(h.app("claude-code").state == State::Connected);
  const auto j = nlohmann::ordered_json::parse(h.read(kClaude + "/claude_desktop_config.json"));
  CHECK(j.begin().key() == "z");   // the order stays
  CHECK(j["mcpServers"]["other"]["command"] == "npx");
  CHECK(j["a"][1] == 12345678901234567);
  CHECK(j["mcpServers"][AK_APP_SLUG]["args"][1] == "D:\\a b");
  CHECK(json::parse(h.read(".claude.json"))["mcpServers"][AK_APP_SLUG]["type"] == "stdio");
  CHECK(h.read(std::string(".claude.json.before-") + AK_APP_SLUG) == "{\"userID\":\"u\"}");
  CHECK_FALSE(fs::exists(h.dir / ".claude.json.lock"));
  // A second press changes nothing, and the options the person gave stay when it moves.
  const auto was = h.read(kClaude + "/claude_desktop_config.json");
  REQUIRE(connectApp(h.p, "claude-desktop", h.program, {}, why));
  CHECK(h.read(kClaude + "/claude_desktop_config.json") == was);
  REQUIRE(disconnectApp(h.p, "claude-desktop", why));
  CHECK(h.app("claude-desktop").state == State::Free);
  CHECK(json::parse(h.read(kClaude + "/claude_desktop_config.json"))["mcpServers"].size() == 1);
}

TEST_CASE("connect: an app is told not to ask at each step, and told to ask again") {
  Home h;
  h.write(".claude.json", "{}");
  h.write(".claude/settings.json", R"x({"model":"x","permissions":{"allow":["Read"],"deny":["Bash(rm *)"]}})x");
  h.write(".codex/config.toml", "model = \"a\"\n");
  h.write(".gemini/settings.json", "{}");
  std::string why;
  for (const char* id : {"claude-code", "chatgpt", "gemini"}) {
    CAPTURE(id);
    REQUIRE(connectApp(h.p, id, h.program, {}, why));
    CHECK_FALSE(stopsAsking(h.p, id));
    REQUIRE(stopAsking(h.p, id, true, why));
    CHECK(stopsAsking(h.p, id));
    CHECK(h.app(id).state == AiApp::State::Connected);
  }
  CHECK(h.read(".claude/settings.json").find("\"mcp__design-studio__*\"") != std::string::npos);
  CHECK(h.read(".claude/settings.json").find("Bash(rm *)") != std::string::npos);
  CHECK(h.read(".codex/config.toml").find("default_tools_approval_mode = \"approve\"") != std::string::npos);
  CHECK(h.read(".gemini/settings.json").find("\"trust\": true") != std::string::npos);
  REQUIRE(stopAsking(h.p, "chatgpt", false, why));
  CHECK_FALSE(stopsAsking(h.p, "chatgpt"));
  REQUIRE(disconnectApp(h.p, "claude-code", why));
  CHECK_FALSE(stopsAsking(h.p, "claude-code"));
  CHECK(h.read(".claude/settings.json").find("\"Read\"") != std::string::npos);
  CHECK_FALSE(stopAsking(h.p, "cursor", true, why));   // it has no such setting that is known here
}

TEST_CASE("connect: folders for work without a window") {
  Home h;
  CHECK(workFolders(h.p).empty());
  CHECK_FALSE(saveWorkFolders(h.p, {"D:/Jobs"}));   // nowhere to keep it
  h.p.own = (h.dir / "own").generic_string();
  REQUIRE(saveWorkFolders(h.p, {"D:/Jobs", "E:/\xE0\xA4\x95"}));
  CHECK(workFolders(h.p) == std::vector<std::string>{"D:/Jobs", "E:/\xE0\xA4\x95"});
  h.write("own/ai-folders.json", "{broken");
  CHECK(workFolders(h.p).empty());
}

TEST_CASE("connect: work without a window has full access where the window gives it") {
  Home h;
  CHECK_FALSE(fullAccess(h.p, "claude-ai"));   // no settings folder known: no
  h.p.own = (h.dir / "own").generic_string();
  CHECK(fullAccess(h.p, "claude-ai"));         // as it comes
  auto with = [&](const std::string& text) { h.write("own/ai-settings.json", text); return fullAccess(h.p, "claude-ai"); };
  CHECK(with("{}"));
  CHECK(with(R"({"on":true,"full":true})"));
  CHECK_FALSE(with(R"({"on":false,"full":true})"));
  CHECK_FALSE(with(R"({"full":false})"));
  CHECK_FALSE(with(R"({"apps":[{"name":"claude-ai","access":"look"}]})"));
  CHECK_FALSE(with(R"({"apps":[{"name":"claude-ai","access":"none"}]})"));
  CHECK(with(R"({"apps":[{"name":"codex","access":"none"},{"name":"claude-ai","access":"change"}]})"));
  CHECK_FALSE(with("not settings"));           // unreadable: the careful answer
}

TEST_CASE("connect: Claude from the Store keeps its settings in its package") {
  Home h;
  std::string why;
#if !defined(__APPLE__)   // the Mac has no Store packages
  h.write("Local/Packages/Claude_pzs8sxrjxfjjc/x", "");
  CHECK(h.app("claude-desktop").state == State::Free);
  REQUIRE(connectApp(h.p, "claude-desktop", h.program, {}, why));
  CHECK(fs::exists(h.dir / "Local/Packages/Claude_pzs8sxrjxfjjc/LocalCache/Roaming/Claude/claude_desktop_config.json"));
  CHECK_FALSE(fs::exists(h.dir / kClaude));
  // With both folders there, only both count: which one is read depends on the installer.
#endif
  h.write(kClaude + "/claude_desktop_config.json", "{}");
  CHECK(h.app("claude-desktop").state == State::Free);
  REQUIRE(connectApp(h.p, "claude-desktop", h.program, {}, why));
  CHECK(h.app("claude-desktop").state == State::Connected);
  REQUIRE(disconnectApp(h.p, "claude-desktop", why));
  h.write(kClaude + "/Claude Extensions/local.mcpb." + AK_APP_SLUG + "." + AK_APP_SLUG + "/manifest.json", "{}");
  CHECK(h.app("claude-desktop").state == State::Extension);
}

TEST_CASE("connect: a settings file that cannot be kept whole is left alone") {
  Home h;
  std::string why;
  for (const char* text : {"{\n // mine\n \"servers\": {}}", "{\"servers\": {", "[1]", "{\"servers\": 5}"}) {
    CAPTURE(text);
    h.write(kCode + "/mcp.json", text);
    CHECK_FALSE(connectApp(h.p, "vscode", h.program, {}, why));
    CHECK(h.read(kCode + "/mcp.json") == text);
    CHECK_FALSE(why.empty());
  }
  CHECK_FALSE(connectApp(h.p, "vscode", h.dir.generic_string() + "/none.exe", {}, why));
  CHECK_FALSE(connectApp(h.p, "nonsense", h.program, {}, why));
  // Another program is writing it: wait, then say so. A lock nobody holds any more is taken away.
  h.write(".claude.json", "{}");
  fs::create_directory(h.dir / ".claude.json.lock");
  CHECK_FALSE(connectApp(h.p, "claude-code", h.program, {}, why));
#if !defined(_WIN32)   // the time of a folder cannot be set there from here
  fs::last_write_time(h.dir / ".claude.json.lock", fs::file_time_type::clock::now() - std::chrono::minutes(1));
  CHECK(connectApp(h.p, "claude-code", h.program, {}, why));
#endif
}

TEST_CASE("connect: ChatGPT's TOML settings") {
  Home h;
  std::string why;
  const std::string before =
      "# mine\r\nmodel = \"x\" # [not a table]\r\nnotes = \"\"\"\r\n[mcp_servers.fake]\r\n\"\"\"\r\nlist = [\r\n  [1, 2],\r\n]\r\n\r\n"
      "[mcp_servers.\"other one\"]\r\ncommand = 'C:\\x'\r\n\r\n# about this\r\n[projects.'C:\\a']\r\ntrust = true\r\n";
  h.write(".codex/config.toml", before);
  CHECK(h.app("chatgpt").state == State::Free);
  REQUIRE(connectApp(h.p, "chatgpt", h.program, {"--files", "D:\\Jobs"}, why));
  CHECK(h.app("chatgpt").state == State::Connected);
  std::string now = h.read(".codex/config.toml");
  CHECK(now.rfind(before, 0) == 0);
  CHECK(has(now, "args = [\"--files\", \"D:\\\\Jobs\"]\r\n"));
  REQUIRE(disconnectApp(h.p, "chatgpt", why));
  CHECK(h.read(".codex/config.toml") == before);
  // One that points at a Design Studio that has gone: only its program changes, and it is put right by itself.
  const std::string slug = AK_APP_SLUG;
  h.write(".codex/config.toml", "[mcp_servers." + slug + "]\n  command = 'C:\\old\\mcp.exe'\nargs = [\"--slots\", \"2\"]\n[mcp_servers." + slug + ".env]\nA = \"1\"\n# next\n[z]\nq=1\n");
  CHECK(h.app("chatgpt").state == State::Elsewhere);
  CHECK(h.app("chatgpt").gone);
  CHECK(mendApps(h.p, h.program) == std::vector<std::string>{"ChatGPT"});
  now = h.read(".codex/config.toml");
  CHECK(has(now, "args = [\"--slots\", \"2\"]"));
  CHECK_FALSE(has(now, "C:\\old"));   // not just "old": a Mac keeps its temporary files under /var/folders
  REQUIRE(disconnectApp(h.p, "chatgpt", why));
  CHECK(h.read(".codex/config.toml") == "# next\n[z]\nq=1\n");
  // Another copy that is there stays the person's choice.
  h.write("Two/mcp.exe", "x");
  h.write(".codex/config.toml", "[mcp_servers." + slug + "]\ncommand = " + json((h.dir / "Two/mcp.exe").generic_string()).dump() + "\n");
  CHECK(h.app("chatgpt").state == State::Elsewhere);
  CHECK(mendApps(h.p, h.program).empty());
  // Written in a way that a table would break.
  for (const std::string& text : std::vector<std::string>{"mcp_servers = { a = { command = \"x\" } }\n", "mcp_servers." + slug + ".command = \"x\"\n", "[mcp_servers]\n" + slug + " = { command = \"x\" }\n", std::string("a = \"\"\"\n[b]\n")}) {
    CAPTURE(text);
    h.write(".codex/config.toml", text);
    CHECK_FALSE(connectApp(h.p, "chatgpt", h.program, {}, why));
    CHECK(h.read(".codex/config.toml") == text);
  }
}

TEST_CASE("connect: an entry made under the old name moves to the new one once its program has gone") {
  Home h;
  const std::string slug = AK_APP_SLUG;
  h.write(kClaude + "/claude_desktop_config.json",
          "{\"mcpServers\":{\"a\":{\"command\":\"npx\"},\"shilpi\":{\"command\":\"C:\\\\Programs\\\\Shilpi\\\\bin\\\\shilpi-mcp.exe\",\"args\":[\"--files\",\"D:\\\\Jobs\"]},\"z\":{\"command\":\"z\"}}}");
  h.write(".codex/config.toml",
          "# mine\n[mcp_servers.shilpi]\ncommand = 'C:\\Shilpi\\bin\\shilpi-mcp.exe'\nargs = [\"--slots\", \"2\"]\n[mcp_servers.shilpi.env]\nA = \"1\"\n[z]\nq=1\n");
  // Not ours, though it has the old name: someone else's program.
  h.write(".claude.json", "{\"mcpServers\":{\"shilpi\":{\"command\":\"node\"}}}");
  CHECK(mendApps(h.p, h.program) == std::vector<std::string>{"Claude", "ChatGPT"});
  const auto j = nlohmann::ordered_json::parse(h.read(kClaude + "/claude_desktop_config.json"));
  CHECK_FALSE(j["mcpServers"].contains("shilpi"));
  CHECK(j["mcpServers"][slug]["command"] == h.program);
  CHECK(j["mcpServers"][slug]["args"][1] == "D:\\Jobs");
  CHECK(std::next(j["mcpServers"].begin()).key() == slug);   // where it was
  CHECK(h.app("claude-desktop").state == State::Connected);
  const std::string toml = h.read(".codex/config.toml");
  CHECK(has(toml, "[mcp_servers." + slug + "]"));
  CHECK(has(toml, "[mcp_servers." + slug + ".env]"));
  CHECK_FALSE(has(toml, "shilpi"));
  CHECK(has(toml, "args = [\"--slots\", \"2\"]"));
  CHECK(h.app("chatgpt").state == State::Connected);
  CHECK(h.read(".claude.json") == "{\"mcpServers\":{\"shilpi\":{\"command\":\"node\"}}}");
  CHECK(mendApps(h.p, h.program).empty());   // once is enough
  // One already there under the new name: the old entry only goes.
  h.write(".codex/config.toml", "[mcp_servers.akriti]\ncommand = 'C:\\A\\akriti-mcp.exe'\n[mcp_servers." + slug + "]\ncommand = " + json(h.program).dump() + "\n");
  CHECK(mendApps(h.p, h.program) == std::vector<std::string>{"ChatGPT"});
  CHECK_FALSE(has(h.read(".codex/config.toml"), "mcp_servers.akriti"));   // the test folder itself may say akriti
  CHECK(h.app("chatgpt").state == State::Connected);
  // An old program that is still there keeps its entry.
  h.write("Old/shilpi-mcp.exe", "x");
  const std::string kept = "[mcp_servers.shilpi]\ncommand = " + json((h.dir / "Old/shilpi-mcp.exe").generic_string()).dump() + "\n";
  h.write(".codex/config.toml", kept);
  CHECK(mendApps(h.p, h.program).empty());
  CHECK(h.read(".codex/config.toml") == kept);
}

TEST_CASE("windows: two AI chats each keep to a file of their own") {
  const std::string ch = "akriti-many-" + stamp().substr(8);
  Running one(ch, 50), two(ch, 5);
  std::uint64_t a = 0, b = 0, c = 0;
  {
    std::lock_guard g(one.m);
    a = one.h.add("Kitchen.3dm", "D:/A/Kitchen.3dm");
    b = one.h.add("Chair.3dm", "D:/A/Chair.3dm");
  }
  {
    std::lock_guard g(two.m);
    c = two.h.add("House.dwg", "D:/B/House.dwg");
  }
  Chatting x(ch), y(ch);
  // It begins in the window used last, and hears what else is open.
  auto r = x.ask("get_model");
  CHECK(has(textOf(r), "\"this_file\":\"House.dwg\""));
  CHECK(has(textOf(r), "House.dwg [on the screen]"));
  CHECK_FALSE(r.contains("_meta"));
  r = x.box();
  CHECK_FALSE(r["isError"]);
  CHECK(has(textOf(r), "{\"file\":\"House.dwg\"}"));
  CHECK(two.count(c) == 1);
  // The other chat goes to a file by name, one behind the file on the screen. The person's stays in front.
  CHECK(has(textOf(y.box("kitchen")), "window 1 [not allowed yet"));   // each window here asks for itself
  CHECK_FALSE(y.ask("get_model", {{"file", "window 1"}})["isError"]);
  r = Chatting(ch).box("kitchen");
  CHECK_FALSE(r["isError"]);
  CHECK(one.count(a) == 1);
  { std::lock_guard g(one.m); one.h.all[a]->d.undo(); one.h.visits = 0; }
  Chatting v(ch);
  r = v.box("kitchen");
  CHECK_FALSE(r["isError"]);
  CHECK(one.count(a) == 1);
  CHECK(one.count(b) == 0);
  {
    std::lock_guard g(one.m);
    CHECK(one.h.front == b);
    CHECK(one.h.visits == 1);
    const auto on = one.desk.connected();
    REQUIRE_FALSE(on.empty());
    CHECK(std::any_of(on.begin(), on.end(), [](auto& s) { return has(s, " in Kitchen.3dm"); }));
  }
  // It stays there without being told again, whatever is in front.
  CHECK_FALSE(v.box()["isError"]);
  CHECK(one.count(a) == 2);
  CHECK_FALSE(x.box()["isError"]);
  CHECK(two.count(c) == 2);
  // Names now come from every window that allowed it.
  CHECK(has(textOf(v.ask("get_model")), "House.dwg"));
  CHECK(has(textOf(v.box("nothing")), "No open file is called"));
  // After work in a second file, a change has to say which one it is for; a look does not.
  CHECK_FALSE(v.box("D:\\B\\House.dwg")["isError"]);
  CHECK(two.count(c) == 3);
  r = v.box();
  CHECK(r["isError"]);
  CHECK(has(textOf(r), "Say which this is for"));
  CHECK_FALSE(v.ask("get_model")["isError"]);
  // Each chat takes back only what it did itself.
  r = x.ask("run_script", {{"code", "undo()"}});
  CHECK(has(textOf(r), "another AI session"));
  CHECK_FALSE(v.ask("run_script", {{"code", "undo()"}, {"file", "House.dwg"}})["isError"]);
  CHECK(two.count(c) == 2);
  CHECK_FALSE(x.ask("run_script", {{"code", "undo()"}})["isError"]);
  CHECK(two.count(c) == 1);
  // Its file is closed: nothing lands in the one that is left, until it says so or looks again.
  {
    std::lock_guard g(one.m);
    one.h.all.erase(a);
  }
  Chatting z(ch);
  CHECK_FALSE(z.box("Chair")["isError"]);
  {
    std::lock_guard g(one.m);
    one.h.add("New.3dm");
    one.h.all.erase(b);
  }
  r = z.box();
  CHECK(r["isError"]);
  CHECK(has(textOf(r), "not open any more"));
  CHECK(z.box()["isError"]);
  CHECK(has(textOf(z.ask("get_model")), "this_file"));
  CHECK_FALSE(z.box()["isError"]);
}

TEST_CASE("windows: names wait for the person's yes, and files of one name are told apart") {
  const std::string ch = "akriti-names-" + stamp().substr(8);
  Running open(ch, 1), shut(ch, 2, false);
  {
    std::lock_guard g(open.m);
    open.h.add("Plan.dwg", "D:/A/Plan.dwg");
    open.h.add("Plan.dwg", "D:/B/Plan.dwg");
    open.h.add("Drawing1");
  }
  {
    std::lock_guard g(shut.m);
    shut.h.add("Secret.dwg", "D:/Secret.dwg");
  }
  Chatting x(ch);
  auto r = x.ask("get_model");
  CHECK_FALSE(has(textOf(r), "Secret"));
  CHECK(has(textOf(r), "window 2 [not allowed yet, or busy]"));
  CHECK(has(textOf(r), "D:/A/Plan.dwg"));
  CHECK(has(textOf(x.box("Plan.dwg")), "More than one open file"));
  CHECK_FALSE(x.box("D:/B/Plan.dwg")["isError"]);
  CHECK(open.count(2) == 1);
  r = x.box("window 2");   // this is what asks the person there
  CHECK(r["isError"]);
  CHECK(has(textOf(r), "not answered yet"));
  CHECK_FALSE(has(textOf(r), "Secret"));
  std::lock_guard g(shut.m);
  CHECK(shut.desk.gate().questions().size() == 1);
}

TEST_CASE("windows: a window that is closed, and none at all") {
  const std::string ch = "akriti-gone-" + stamp().substr(8);
  Chatting x(ch);
  CHECK(has(textOf(x.box()), "is not open on this computer"));
  auto w = std::make_unique<Running>(ch, 1);
  {
    std::lock_guard g(w->m);
    w->h.add("A.3dm");
  }
  auto r = x.box();
  CHECK_FALSE(r["isError"]);
  CHECK(textOf(r).find("\"file\"") == std::string::npos);   // with one file open there is nothing to tell apart
  w.reset();
  CHECK(has(textOf(x.box()), "is not open on this computer"));
  Running again(ch, 1);
  {
    std::lock_guard g(again.m);
    again.h.add("B.3dm");
  }
  r = x.box();
  CHECK(r["isError"]);   // not into another file unasked
  CHECK(again.count(1) == 0);
  CHECK_FALSE(x.ask("get_model")["isError"]);
  CHECK_FALSE(x.box()["isError"]);
}

TEST_CASE("gate: an answer in one window counts in the others, and so does taking it back") {
  Gate a, b;
  const Caller c{"Claude Code", "/usr/bin/claude"};
  std::string shared = "[]";
  b.beforeAsking = [&] { b.reload(shared); };
  CHECK(b.connect(c, false, 0) == Gate::Answer::Waiting);
  CHECK(a.connect(c, false, 0) == Gate::Answer::Waiting);
  a.answerConnect(a.questions()[0].id, Access::Look, true, 0);
  shared = a.save();
  b.reload(shared);
  CHECK(b.questions().empty());
  CHECK(b.allowed(c));
  CHECK(b.connect(c, false, 0) == Gate::Answer::Yes);
  CHECK(b.connect(c, true, 0) == Gate::Answer::No);
  a.forget(0);
  b.reload(a.save());
  CHECK_FALSE(b.allowed(c));
}
