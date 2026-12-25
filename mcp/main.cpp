// akriti-mcp: lets Claude Desktop, Claude Code and other AI apps work in Akriti. The AI app
// starts it and talks to it over standard input and output. It passes tool calls on, either
// to the window that is open on this computer or, for a headless slot, to an akriti-cli of its
// own. It holds no keys, opens no network port and keeps no files.
#include <akriti/ai/child.hpp>
#include <akriti/ai/mcp.hpp>
#include <akriti/ai/pipe.hpp>
#include <akriti/ai/slots.hpp>
#include <akriti/ai/window.hpp>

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

// The connection to the app, made when first needed and again after Akriti was closed.
class App {
 public:
  void call(const json& id, const std::string& tool, const json& args, const ai::ClientInfo& c, const ai::Channel::Done& done) {
    for (int attempt = 0; attempt < 2; ++attempt) {
      if (!window_ || !window_->open()) {
        window_.reset();
        auto link = ai::findWindow();
        if (!link) break;
        window_ = std::make_unique<ai::Channel>(std::make_shared<PipeLine>(std::move(link)),
                                                AK_APP_NAME " was closed before it finished this. Check the model before trying again.");
      }
      if (window_->call(id, tool, args, c, done)) return;
      window_.reset();   // Akriti closed since the last call
    }
    done(ai::errorResult(ai::kNoWindow));
  }
  void cancel(const json& id) {
    if (window_) window_->cancel(id);
  }
  void close() { window_.reset(); }

 private:
  std::unique_ptr<ai::Channel> window_;
};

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
    "  --files <folder>...   folders where headless slots may read and write files (none by default)\n"
    "  --read-only           headless slots may only look\n"
    "  --slots <n>           most headless slots at once (4; 0 = none)\n"
    "  --cli <path>          the " AK_APP_SLUG "-cli that headless slots run, when it is not found by itself\n"
    "  --setup <app>         print how to add this to: claude-code, claude-desktop, codex, gemini,\n"
    "                        vscode, cursor, lmstudio (with the options above)\n"
    "  --version, --help\n";

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> a(argv + 1, argv + argc), folders, kept;
  std::string cli, setup;
  int most = 4;
  bool readOnly = false;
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
    else if (o == "--setup" && i + 1 < a.size()) setup = a[++i];
    else std::fprintf(stderr, AK_APP_SLUG "-mcp: unknown option %s\n", o.c_str());
  }
  if (!folders.empty()) kept.push_back("--files"), kept.insert(kept.end(), folders.begin(), folders.end());
  if (readOnly) kept.push_back("--read-only");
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
  std::vector<std::string> serve{"serve"};
  if (!folders.empty()) serve.push_back("--files"), serve.insert(serve.end(), folders.begin(), folders.end());
  if (readOnly) serve.push_back("--read-only");

  ai::McpServer* server = nullptr;
  App app;
  std::unique_ptr<ai::Slots> slots;
  if (!program.empty() && most > 0)
    slots = std::make_unique<ai::Slots>(
        [program, serve](std::string& why) -> std::unique_ptr<ai::Line> {
          auto child = proc::Child::start(program, serve, why);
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
                       if (ai::findWindow()) return done({{"content", json::array({{{"type", "text"}, {"text", AK_APP_NAME " is open already"}}})}, {"isError", false}});
                       if (!proc::launch(appProgram, why)) return done(ai::errorResult(AK_APP_NAME " could not be started: " + why));
                       return done({{"content", json::array({{{"type", "text"}, {"text", AK_APP_NAME " is starting; give it a few seconds. It asks the person before this app connects"}}})}, {"isError", false}});
                     }
                     if (slots && slots->call(id, tool, args, c, done)) return;
                     json rest = args;
                     rest.erase("slot");
                     app.call(id, tool, rest, c, done);
                   },
                   [&](const json& id) {
                     app.cancel(id);
                     if (slots) slots->cancel(id);
                   }});
  server = &s;
  std::vector<ai::ToolInfo> more;
  std::string about;
  if (slots) more = ai::slotTools(), about = ai::kSlotInstructions;
  if (!appProgram.empty())
    more.push_back({"start_window", "Open " AK_APP_NAME, "Opens " AK_APP_NAME " on this computer when it is not open.",
                    json::parse(R"({"type":"object","properties":{},"additionalProperties":false})"), ai::Effect::Change});
  s.offer(std::move(more), about);
  for (std::string l; std::getline(std::cin, l);) {
    if (!l.empty() && l.back() == '\r') l.pop_back();
    if (!l.empty()) s.line(l);
  }
  // The connections end while the server is still there: what was waiting is answered into nothing.
  leaving = true;
  app.close();
  slots.reset();
  return 0;
}
