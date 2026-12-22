// akriti-mcp: lets Claude Desktop, Claude Code and other AI apps work in the Akriti
// window that is open on this computer. The AI app starts it and talks to it over
// standard input and output; it passes tool calls on to Akriti through a connection
// that never leaves the computer. It holds no keys, opens no network port and keeps
// no files.
#include <akriti/ai/link.hpp>
#include <akriti/ai/mcp.hpp>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

using namespace ak;
using ai::json;

namespace {

std::string dump(const json& j) { return j.dump(-1, ' ', false, json::error_handler_t::replace); }

std::mutex outMutex;
void writeLine(const json& j) {
  std::string s = dump(j) + "\n";
  std::lock_guard g(outMutex);
  std::fwrite(s.data(), 1, s.size(), stdout);
  std::fflush(stdout);
}

// The connection to the app, made when first needed and again after Akriti was closed.
class App {
 public:
  explicit App(std::function<void(const json& id, json result)> done) : done_(std::move(done)) {}
  ~App() { drop(); }

  void call(const json& id, const std::string& tool, const json& args, const ai::ClientInfo& c) {
    for (int attempt = 0; attempt < 2; ++attempt) {
      if (!ensure()) break;
      std::uint64_t n = next_++;
      {
        std::lock_guard g(m_);
        pending_[n] = id;
      }
      json m{{"type", "call"}, {"id", n}, {"client", {{"name", c.name}, {"version", c.version}}}, {"tool", tool}, {"args", args}};
      if (link_->send(dump(m))) return;
      // Akriti closed since the last call. The reader may already have answered this one.
      std::lock_guard g(m_);
      if (!pending_.erase(n)) return;
    }
    done_(id, ai::errorResult("Akriti is not open on this computer, or its AI connection is switched off. Ask the person to open Akriti (and "
                              "check the AI tab if it is open), then try again."));
  }

  void cancel(const json& id) {
    std::uint64_t n = 0;
    {
      std::lock_guard g(m_);
      for (auto it = pending_.begin(); it != pending_.end(); ++it)
        if (it->second == id) {
          n = it->first;
          pending_.erase(it);
          break;
        }
    }
    if (n && link_) link_->send(dump({{"type", "cancel"}, {"id", n}}));
  }

 private:
  bool ensure() {
    if (link_ && open_) return true;
    drop();
    // With several Akriti windows open, use the one the person used last.
    double best = 1e300;
    for (int i = 0; i < link::kSlots; ++i) {
      auto c = link::Client::connect(ai::kChannel, i);
      if (!c || !c->send(R"({"type":"hello"})")) continue;
      std::string l;
      if (c->receive(l, 2000) != link::Client::Got::Line) continue;
      json h = json::parse(l, nullptr, false);
      if (!h.is_object() || !h.contains("app") || h["app"] != "akriti") continue;
      double since = h.contains("since_used") && h["since_used"].is_number() ? h["since_used"].get<double>() : 1e299;
      if (since < best) best = since, link_ = std::move(c);
    }
    if (!link_) return false;
    open_ = true;
    reader_ = std::thread([this] { read(); });
    return true;
  }

  void read() {
    std::string l;
    while (link_->receive(l, -1) == link::Client::Got::Line) {
      json m = json::parse(l, nullptr, false);
      if (!m.is_object() || !m.contains("id") || !m["id"].is_number_integer() || !m.contains("result")) continue;
      json id;
      {
        std::lock_guard g(m_);
        auto it = pending_.find(m["id"].get<std::uint64_t>());
        if (it == pending_.end()) continue;  // cancelled
        id = it->second;
        pending_.erase(it);
      }
      done_(id, m["result"]);
    }
    std::map<std::uint64_t, json> lost;
    {
      std::lock_guard g(m_);
      open_ = false;
      lost.swap(pending_);
    }
    if (!quitting_)
      for (auto& [n, id] : lost) done_(id, ai::errorResult("Akriti was closed before it finished this. Check the model before trying again."));
  }

  void drop() {
    quitting_ = true;
    if (link_) link_->close();
    if (reader_.joinable()) reader_.join();
    link_.reset();
    open_ = false;
    quitting_ = false;
  }

  std::function<void(const json&, json)> done_;
  std::unique_ptr<link::Client> link_;
  std::thread reader_;
  std::atomic<bool> open_{false}, quitting_{false};
  std::mutex m_;
  std::map<std::uint64_t, json> pending_;
  std::uint64_t next_ = 1;
};

}  // namespace

int main(int argc, char** argv) {
  if (argc > 1 && (!std::strcmp(argv[1], "--version") || !std::strcmp(argv[1], "--help"))) {
    std::printf("akriti-mcp %s\nConnects AI apps to the open Akriti window. An AI app starts it; there is nothing to run by hand.\n"
                "Claude Code:  claude mcp add --scope user akriti -- <this program's full path>\n", AKRITI_VERSION);
    return 0;
  }
#if defined(_WIN32)
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  std::ios::sync_with_stdio(false);
  ai::McpServer* server = nullptr;
  App app([&](const json& id, json r) { server->result(id, std::move(r)); });
  ai::McpServer s(AKRITI_VERSION, {writeLine,
                                   [&](const json& id, const std::string& tool, const json& args, const ai::ClientInfo& c) { app.call(id, tool, args, c); },
                                   [&](const json& id) { app.cancel(id); }});
  server = &s;
  for (std::string l; std::getline(std::cin, l);) {
    if (!l.empty() && l.back() == '\r') l.pop_back();
    if (!l.empty()) s.line(l);
  }
  return 0;
}
