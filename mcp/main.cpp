// akriti-mcp: lets Claude Desktop, Claude Code and other AI apps work in Akriti. The AI app
// starts it and talks to it over standard input and output. It passes tool calls on, either
// to the window that is open on this computer or, for a headless slot, to an akriti-cli of its
// own. It holds no keys, opens no network port and keeps no files.
#include <akriti/ai/child.hpp>
#include <akriti/ai/connect.hpp>
#include <akriti/ai/mcp.hpp>
#include <akriti/ai/pipe.hpp>
#include <akriti/ai/slots.hpp>
#include <akriti/ai/window.hpp>
#include <akriti/ai/windows.hpp>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#endif

using namespace ak;
using ai::json;
namespace fs = std::filesystem;

namespace {

std::mutex outMutex;
std::atomic<bool> leaving{false};
void writeLine(const json& j) {
  if (leaving) return;
  std::string s = j.dump(-1, ' ', false, json::error_handler_t::replace) + "\n";
  std::lock_guard g(outMutex);
  std::fwrite(s.data(), 1, s.size(), stdout);
  std::fflush(stdout);
}

struct PipeLine : ai::Line {
  explicit PipeLine(std::unique_ptr<pipe::Client> c) : client(std::move(c)) {}
  bool send(const std::string& l) override { return client->send(l); }
  bool receive(std::string& l) override { return client->receive(l, -1) == pipe::Client::Got::Line; }
  void stop() override { client->close(); }
  std::unique_ptr<pipe::Client> client;
};

struct ChildLine : ai::Line {
  explicit ChildLine(std::unique_ptr<proc::Child> c) : child(std::move(c)) {}
  bool send(const std::string& l) override { return child->send(l); }
  bool receive(std::string& l) override { return child->receive(l); }
  void stop() override { child->kill(); }
  std::unique_ptr<proc::Child> child;
};

// The windows that are open now and that this program is not connected to yet.
std::vector<ai::Windows::Window> openWindows(const std::set<int>& have) {
  std::vector<ai::Windows::Window> out;
  for (auto& [slot, c] : ai::findWindows(have)) out.push_back({slot, std::make_shared<PipeLine>(std::move(c))});
  return out;
}

std::string utf8(const fs::path& p) {
  const auto s = p.u8string();
  return {s.begin(), s.end()};
}
fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string beside(const std::string& program, const char* name) {
  if (program.empty()) return {};
#if defined(_WIN32)
  const fs::path p = u8(program).parent_path() / (std::string(name) + ".exe");
#else
  const fs::path p = u8(program).parent_path() / name;
#endif
  std::error_code ec;
  return fs::is_regular_file(p, ec) ? utf8(p) : std::string();
}

// The akriti-cli that headless slots run. An AI app may have copied this program into a folder
// of its own, so on Windows the setup's own note of where Akriti is comes last.
std::string findCli(const std::string& given) {
  if (!given.empty()) return given;
  if (const char* e = std::getenv("AKRITI_CLI"); e && *e) return e;
  if (auto p = beside(proc::ownProgram(), AK_APP_SLUG "-cli"); !p.empty()) return p;
#if defined(_WIN32)
  wchar_t folder[2048];
  DWORD size = sizeof folder;
  const std::string key = "Software\\" AK_APP_NAME;
  if (RegGetValueW(HKEY_CURRENT_USER, std::wstring(key.begin(), key.end()).c_str(), L"InstallDir", RRF_RT_REG_SZ, nullptr, folder, &size) == ERROR_SUCCESS) {
    const fs::path p = fs::path(folder) / "bin" / (std::string(AK_APP_SLUG "-cli") + ".exe");
    std::error_code ec;
    if (fs::is_regular_file(p, ec)) return utf8(p);
  }
#endif
  return {};
}

const char* kHelp =
    AK_APP_SLUG "-mcp %s\nConnects AI apps to " AK_APP_NAME ". An AI app starts it.\n\n"
    "  --files <folder>...   folders where headless slots may read and write files, beside those chosen in " AK_APP_NAME "\n"
    "  --read-only           headless slots may only look\n"
    "  --slots <n>           most headless slots at once (8; 0 = none)\n"
    "  --cli <path>          the " AK_APP_SLUG "-cli that headless slots run, when it is not found by itself\n"
    "  --apps                list the AI apps on this computer and whether they are connected\n"
    "  --connect <app>       add this to an AI app's settings, with the options above (all = every app found), and where\n"
    "                        that app can be told to, let it work here without a question at each step\n"
    "  --keep-asking         with --connect: leave the app's own questions on\n"
    "  --disconnect <app>    take it out again\n"
    "  --setup <app>         print how to add this to: claude-code, claude-desktop, codex, gemini,\n"
    "                        vscode, cursor, lmstudio (with the options above)\n"
    "  --version, --help\n";

// --apps, --connect and --disconnect, for whoever prefers to type. The window's buttons do the same.
int apps(const std::string& what, const std::string& id, const std::vector<std::string>& args, bool quiet) {
  using State = ai::AiApp::State;
  const ai::Places p = ai::Places::ofThisUser();
  const std::string program = proc::ownProgram();
  bool any = false, bad = false;
  for (auto& a : ai::aiApps(p, program)) {
    if (what == "--apps") {
      const char* how = a.state == State::Absent ? "not on this computer" : a.state == State::Free ? "not connected" : a.state == State::Connected ? "connected"
                        : a.state == State::Extension ? "connected, as an extension" : a.gone ? "connected to a copy that is gone" : "connected to another copy";
      std::printf("%-15s %-18s %s\n", a.id.c_str(), a.title.c_str(), how);
      continue;
    }
    if (id == "all" ? a.state == State::Absent || a.state == State::Extension : a.id != id) continue;
    any = true;
    std::string why;
    const bool on = what == "--connect";
    bool ok = on ? ai::connectApp(p, a.id, program, args, why) : ai::disconnectApp(p, a.id, why);
    if (ok && on && quiet && ai::mayStopAsking(a.id) && !ai::stopAsking(p, a.id, true, why)) std::fprintf(stderr, "%s still asks at each step: %s\n", a.title.c_str(), why.c_str());
    if (ok) std::printf("%s %s. %s\n", a.title.c_str(), on ? "is connected" : "is disconnected", a.after.c_str());
    else std::fprintf(stderr, "%s: %s\n", a.title.c_str(), why.c_str()), bad = true;
  }
  if (what != "--apps" && !any) std::fprintf(stderr, id == "all" ? "no AI app was found on this computer\n" : "unknown app %s; --apps lists them\n", id.c_str());
  return bad || (what != "--apps" && !any) ? 2 : 0;
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> a(argv + 1, argv + argc), folders, kept;
  std::string cli, setup, act, app;
  int most = 8;
  bool readOnly = false, quiet = true;
  for (std::size_t i = 0; i < a.size(); ++i) {
    const std::string o = a[i];
    if (o == "--version" || o == "--help") {
      std::printf(kHelp, AKRITI_VERSION);
      return 0;
    }
    if (o == "--files") {
      // A setting an AI app left empty arrives as nothing, or as its own unfilled name.
      while (i + 1 < a.size() && a[i + 1].rfind("--", 0) != 0) {
        const std::string f = a[++i];
        if (f.empty() || f.rfind("${", 0) == 0) continue;
        std::error_code ec;
        folders.push_back(utf8(fs::absolute(u8(f), ec)));
      }
    } else if (o == "--read-only") readOnly = true;
    else if (o == "--slots" && i + 1 < a.size()) most = std::atoi(a[++i].c_str()), kept.insert(kept.end(), {o, a[i]});
    else if (o == "--cli" && i + 1 < a.size()) cli = a[++i], kept.insert(kept.end(), {o, a[i]});
    else if (o == "--apps") act = o;
    else if (o == "--keep-asking") quiet = false;
    else if ((o == "--connect" || o == "--disconnect") && i + 1 < a.size()) act = o, app = a[++i];
    else if (o == "--setup" && i + 1 < a.size()) setup = a[++i];
    else std::fprintf(stderr, AK_APP_SLUG "-mcp: unknown option %s\n", o.c_str());
  }
  if (!folders.empty()) kept.push_back("--files"), kept.insert(kept.end(), folders.begin(), folders.end());
  if (readOnly) kept.push_back("--read-only");
  if (!act.empty()) return apps(act, app, kept, quiet);
  if (!setup.empty()) {
    const std::string text = ai::setupText(setup, proc::ownProgram(), kept);
    if (text.empty()) {
      std::fprintf(stderr, "unknown app %s: claude-code, claude-desktop, codex, gemini, vscode, cursor, lmstudio\n", setup.c_str());
      return 2;
    }
    std::fputs(text.c_str(), stdout);
    return 0;
  }
#if defined(_WIN32)
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  std::ios::sync_with_stdio(false);
  const std::string program = findCli(cli);
  const std::string appProgram = beside(program, AK_APP_SLUG);
  // Read anew for each slot, so that a folder chosen in the app counts without starting the AI app again.
  // With full access a slot may use any file, as the window does, unless folders were named for this connection.
  std::string who;   // the AI app, as it calls itself
  auto serve = [&who, folders, readOnly] {
    std::vector<std::string> all = folders, s{"serve"};
    const ai::Places here = ai::Places::ofThisUser();
    if (folders.empty() && ai::fullAccess(here, who)) {
      s.push_back("--all-files");
      if (readOnly) s.push_back("--read-only");
      return s;
    }
    for (auto& f : ai::workFolders(here)) all.push_back(f);
    if (!all.empty()) s.push_back("--files"), s.insert(s.end(), all.begin(), all.end());
    if (readOnly) s.push_back("--read-only");
    return s;
  };

  ai::McpServer* server = nullptr;
  ai::Windows windows(openWindows);
  std::unique_ptr<ai::Slots> slots;
  if (!program.empty() && most > 0)
    slots = std::make_unique<ai::Slots>(
        [program, serve](std::string& why) -> std::unique_ptr<ai::Line> {
          auto child = proc::Child::start(program, serve(), why);
          if (!child) return nullptr;
          return std::make_unique<ChildLine>(std::move(child));
        },
        most);
  ai::McpServer s(AKRITI_VERSION,
                  {writeLine,
                   [&](const json& id, const std::string& tool, const json& args, const ai::ClientInfo& c) {
                     auto done = [&server, id](json r) { server->result(id, std::move(r)); };
                     if (tool == "start_window") {
                       std::string why;
                       if (!(args.contains("another") && args["another"] == true) && ai::findWindow()) return done({{"content", json::array({{{"type", "text"}, {"text", AK_APP_NAME " is open already; \"another\":true opens one more window"}}})}, {"isError", false}});
                       if (!proc::launch(appProgram, why)) return done(ai::errorResult(AK_APP_NAME " could not be started: " + why));
                       return done({{"content", json::array({{{"type", "text"}, {"text", AK_APP_NAME " is starting; give it a few seconds"}}})}, {"isError", false}});
                     }
                     who = c.name;
                     // One file, one place: a copy in a slot and the one on the screen would save over each other.
                     if (slots && tool == "open_slot" && args.contains("file") && args["file"].is_string())
                       if (const std::string at = windows.openHere(args["file"].get<std::string>(), c); !at.empty())
                         return done(ai::errorResult("That file is open in " AK_APP_NAME "'s window. Work on it there: call run_script with \"file\": " + json(at).dump() + " and no slot"));
                     if (slots && slots->call(id, tool, args, c, done)) return;
                     json rest = args;
                     rest.erase("slot");
                     windows.call(id, tool, rest, c, done);
                   },
                   [&](const json& id) {
                     windows.cancel(id);
                     if (slots) slots->cancel(id);
                   }});
  server = &s;
  std::vector<ai::ToolInfo> more;
  std::string about;
  if (slots) more = ai::slotTools(), about = ai::kSlotInstructions;
  if (!appProgram.empty())
    more.push_back({"start_window", "Open " AK_APP_NAME, "Opens " AK_APP_NAME " on this computer when it is not open.",
                    json::parse(R"({"type":"object","properties":{"another":{"type":"boolean","description":"One more window, beside those open"}},"additionalProperties":false})"), ai::Effect::Change});
  s.offer(std::move(more), about);
  for (std::string l; std::getline(std::cin, l);) {
    if (!l.empty() && l.back() == '\r') l.pop_back();
    if (!l.empty()) s.line(l);
  }
  // The connections end while the server is still there: what was waiting is answered into nothing.
  leaving = true;
  windows.close();
  slots.reset();
  return 0;
}
