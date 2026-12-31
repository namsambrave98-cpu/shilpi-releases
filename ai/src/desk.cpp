#include <akriti/ai/desk.hpp>

#include <akriti/ai/mcp.hpp>
#include <akriti/ai/windows.hpp>

#include <algorithm>
#include <chrono>

namespace ak::ai {

namespace {
std::string dump(const json& j) { return j.dump(-1, ' ', false, json::error_handler_t::replace); }
}  // namespace

bool Desk::start(const std::string& channel) {
  return server_.start(
      channel, [this](const pipe::Peer& p, const std::string& l) { onLine(p, l); },
      [this](const pipe::Peer& p) {
        std::lock_guard g(m_);
        closed_.push_back(p.id);
      });
}

void Desk::stop() {
  server_.stop();
  std::lock_guard g(m_);
  incoming_.clear();
  std::erase_if(queue_, [](auto& c) { return c.peer != 0; });
  live_.clear();
}

void Desk::setWindow(const std::string& title, double since) {
  std::lock_guard g(m_);
  window_ = title;
  sinceUsed_ = since;
}

// Background thread.
void Desk::onLine(const pipe::Peer& p, const std::string& line) {
  json m = json::parse(line, nullptr, false);
  if (!m.is_object() || !m.contains("type") || !m["type"].is_string()) return server_.drop(p.id);
  const std::string type = m["type"].get<std::string>();
  auto text = [&](const json& j, const char* k) { return j.is_object() && j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
  if (type == "hello") {
    json r;
    {
      std::lock_guard g(m_);
      r = {{"type", "hello"}, {"app", "akriti"}, {"since_used", sinceUsed_}};
    }
    server_.send(p.id, dump(r));
    return;
  }
  json said;   // an answer that needs nothing of the main thread
  {
    std::lock_guard g(m_);
    if (type == "cancel") {
      cancelled_.push_back({p.id, m.value("id", json(nullptr))});
    } else if (type == "call" && text(m, "tool") == kFilesCall && (everyone_ || welcome_.count(p.id))) {
      // Which files are open can be said at once, also while a long script of another AI session is running.
      const json at{{"since_used", sinceUsed_}, {"open", known_.size()}, {"files", known_}};
      said = {{"content", json::array()}, {"isError", false}, {"_meta", {{kAt, at}}}};
    } else if (type == "call") {
      Call c;
      c.peer = p.id;
      c.linkId = m.value("id", json(nullptr));
      c.caller.name = text(m.value("client", json::object()), "name");
      // akriti-mcp is only the go-between: what matters is the program that started it.
      const std::string self = pipe::programName(p.program);
      c.caller.program = self == AK_APP_SLUG "-mcp" && !p.launcher.empty() ? p.launcher : p.program;
      c.tool = text(m, "tool");
      c.args = m.value("args", json::object());
      if (!c.args.is_object()) c.args = json::object();
      if (c.args.contains(kAtArg) && c.args[kAtArg].is_number_unsigned()) c.at = c.args[kAtArg].get<std::uint64_t>();
      c.args.erase(kAtArg);
      c.caller.session = p.id;
      if (incoming_.size() < 256) incoming_.push_back(std::move(c));
    }
  }
  if (!said.is_null()) {
    server_.send(p.id, dump({{"type", "result"}, {"id", m.value("id", json(nullptr))}, {"result", said}}));
    return;
  }
  if (wake) wake();
}

std::uint64_t Desk::submit(const Caller& c, const std::string& tool, const json& args, Done done) {
  Call x;
  x.id = next_++;
  x.caller = c;
  x.tool = tool;
  x.args = args;
  x.done = std::move(done);
  queue_.push_back(std::move(x));
  return next_ - 1;
}

void Desk::cancel(std::uint64_t id) {
  std::erase_if(queue_, [&](auto& c) { return c.id == id; });
}

void Desk::finish(Call& c, const json& result) {
  if (c.done) c.done(result);
  else server_.send(c.peer, dump({{"type", "result"}, {"id", c.linkId}, {"result", result}}));
}

void Desk::say(const Call& c, const std::string& what, bool failed, double now) {
  activity_.push_back({now, c.caller.panel ? "AI panel" : Gate::title(c.caller), what, failed});
  ++said_;
  while (activity_.size() > 200) activity_.pop_front();
}

// New files are asked about in one question; one that replaces or reads something gets its own.
static std::vector<FileUse> together(const std::vector<FileUse>& all) {
  std::vector<FileUse> out;
  std::size_t fresh = std::string::npos;
  for (auto& u : all) {
    bool had = false;
    for (auto& o : out)
      had |= o.write == u.write && (!u.folder || o.line == u.line) && (o.path == u.path || std::find(o.also.begin(), o.also.end(), u.path) != o.also.end());
    if (had) continue;
    if (!u.write || u.exists || u.replacesModel || !u.line.empty()) out.push_back(u);
    else if (fresh == std::string::npos) fresh = out.size(), out.push_back(u);
    else if (out[fresh].also.size() < 100) out[fresh].also.push_back(u.path);
  }
  return out;
}

// Which files are open here. Their names are for apps the person has allowed.
json Desk::filesHere(const Call& c) const {
  json at{{"since_used", sinceUsed()}}, all = filesOpen();
  at["open"] = all.size();
  if (c.caller.panel || gate_.allowed(c.caller)) at["files"] = std::move(all);
  return at;
}
json Desk::filesOpen() const {
  json out = json::array();
  for (auto& f : host_.files()) {
    json j{{"key", f.key}, {"name", plainText(f.name, 120)}};
    if (!f.path.empty()) j["path"] = plainText(f.path, 600);
    if (f.front) j["front"] = true;
    out.push_back(j);
  }
  return out;
}

void Desk::remember() {
  json now = filesOpen();
  const bool all = gate_.everyone();
  std::lock_guard g(m_);
  known_ = std::move(now), everyone_ = all;
  if (!all) std::erase_if(welcome_, [&](auto id) { return !live_.count(id); });
}

double Desk::sinceUsed() const {
  std::lock_guard g(m_);
  return sinceUsed_;
}

bool Desk::step(Call& c, double now) {
  if (c.since < 0) c.since = now;
  if (c.tool == kFilesCall) {   // the connector's own question; it never puts one to the person
    finish(c, {{"content", json::array()}, {"isError", false}, {"_meta", {{kAt, filesHere(c)}}}});
    return true;
  }
  const bool outside = !c.caller.panel;
  const bool late = outside && now - c.since > patience;
  const ToolInfo* t = findTool(c.tool);
  bool mayChange = true;
  std::uint64_t key = 0;   // the file it is for, once that is known
  // Every answer says which file it is about, a failed one too, so that the next call goes there again.
  auto answer = [&](json out) {
    if (const auto all = host_.files(); key && c.peer) {
      json at;
      if (c.tool == "get_model") at = filesHere(c);
      at["open"] = all.size();
      at["key"] = key;
      for (auto& f : all)
        if (f.key == key) at["name"] = plainText(f.name, 120);
      live_[c.peer].second = key;
      out["_meta"][kAt] = at;
      remember();   // what was opened or saved counts from the moment it is said
    }
    finish(c, out);
  };
  try {
    if (!t) throw ToolError("This version of " AK_APP_NAME " has no tool called " + plainText(c.tool, 60));
    // Being allowed to look is enough to start: a script that only reads is a look too.
    switch (gate_.connect(c.caller, false, now)) {
      case Gate::Answer::Yes: mayChange = t->effect != Effect::Look && gate_.connect(c.caller, true, now) == Gate::Answer::Yes; break;
      case Gate::Answer::No:
        if (std::lock_guard g(m_); true) welcome_.erase(c.peer);
        throw ToolError("The person has not allowed this app to use " AK_APP_NAME ". They can change that in " AK_APP_NAME "'s AI tab");
      case Gate::Answer::Waiting:
        if (!late) return false;
        throw ToolError(AK_APP_NAME " is asking the person whether this app may connect, and they have not answered yet. Ask them to look at "
                        AK_APP_NAME ", then call this again");
    }
    // The file it is for. A window without tabs has the one.
    key = c.at;
    const auto all = host_.files();
    auto open = [&](std::uint64_t k) { return std::find_if(all.begin(), all.end(), [&](auto& f) { return f.key == k; }); };
    if (key && open(key) == all.end()) {
      std::string names;
      for (auto& f : all) names += (names.empty() ? "" : ", ") + plainText(f.name, 80);
      json r = errorResult("The file you worked in is not open any more. Open now: " + names + ". Say which to use with \"file\"");
      r["_meta"][kAt] = {{"lost", true}};
      finish(c, r);
      return true;
    }
    const auto front = std::find_if(all.begin(), all.end(), [](auto& f) { return f.front; });
    if (!key && front != all.end()) key = front->key;
    const bool behind = front != all.end() && key != front->key;
    if (c.peer) {
      live_[c.peer] = {Gate::title(c.caller), key};
      std::lock_guard g(m_);
      welcome_.insert(c.peer);
    }
    std::vector<std::string> approved;
    for (auto& u : c.wants) {
      switch (gate_.file(c.caller, u, now)) {
        case Gate::Answer::Yes: {
          FileUse one = u;
          one.also.clear();
          approved.push_back(one.key());
          for (auto& p : u.also) one.path = p, approved.push_back(one.key());
          break;
        }
        case Gate::Answer::No: throw ToolError("The person said no to using the file " + plainText(u.path, 260));
        case Gate::Answer::Waiting:
          if (!late) return false;
          throw ToolError(AK_APP_NAME " is asking the person about the file " + plainText(u.path, 260) +
                          ", and they have not answered yet. Ask them to look at " AK_APP_NAME ", then call this again with the same arguments");
      }
    }
    // Looking is always possible; changes wait until the person is not half way through something.
    // A file behind the one on the screen is worked on beside a command that is half way.
    const auto& inTheWay = behind && busyBehind ? busyBehind : busy;
    if ((t->effect != Effect::Look || behind) && inTheWay) {
      std::string b = inTheWay();
      if (!b.empty()) {
        if (!late) return false;
        throw ToolError("The person is in the middle of " + plainText(b, 80) + ". Try again when they have finished");
      }
    }
    for (auto& u : c.wants) gate_.used(c.caller, u);
    ToolResult r;
    try {
      auto run = [&] {
        r = box_.call(c.tool, c.args, c.caller, approved, mayChange);
        key = host_.fileKey();   // another one when the script opened a file
      };
      if (behind) host_.withFile(key, run);
      else run();
    } catch (const NeedFiles& need) {
      // It has done nothing yet. Ask about these too, and run it again with every yes.
      auto more = together(need.uses);
      if (more.empty() || c.wants.size() + more.size() > 20) throw ToolError("This script uses too many files at once");
      c.wants.insert(c.wants.end(), more.begin(), more.end());
      if (wake) wake();
      return false;
    }
    say(c, ToolBox::describe(c.tool, c.args), false, now);
    answer(r.toMcp());
  } catch (const std::exception& e) {
    say(c, "got an error (" + c.tool + "): " + plainText(e.what(), 160), true, now);
    answer(errorResult(plainText(e.what(), 2000)));
  } catch (...) {
    say(c, "got an error (" + plainText(c.tool, 40) + ") from the geometry kernel", true, now);
    answer(errorResult("The geometry kernel reported an error"));
  }
  return true;
}

void Desk::pump(double now) {
  {
    std::lock_guard g(m_);
    for (auto& c : incoming_) c.id = next_++, queue_.push_back(std::move(c));
    incoming_.clear();
    for (auto& [peer, id] : cancelled_) std::erase_if(queue_, [&](auto& c) { return c.peer == peer && c.peer && c.linkId == id; });
    cancelled_.clear();
    for (auto peer : closed_) {
      std::erase_if(queue_, [&](auto& c) { return c.peer == peer; });
      live_.erase(peer);
      welcome_.erase(peer);
    }
    closed_.clear();
  }
  remember();
  // First come, first served for each app; one that waits for an answer does not hold up another. Quick calls of
  // several apps are done in one turn; more than a moment's work a frame would stop the screen.
  const auto began = std::chrono::steady_clock::now();
  std::set<std::uint64_t> held;
  for (auto it = queue_.begin(); it != queue_.end();) {
    if (held.count(it->peer)) {
      ++it;
      continue;
    }
    Call c = std::move(*it);
    if (!step(c, now)) {
      held.insert(c.peer);
      *it = std::move(c);
      ++it;
      continue;
    }
    // finish() may have queued the next call of the panel: the iterator stays good in a list.
    it = queue_.erase(it);
    box_.sync();
    if (it != queue_.end() && std::chrono::steady_clock::now() - began > std::chrono::milliseconds(12)) {
      if (wake) wake();   // the rest in the next frame
      break;
    }
  }
  if (!queue_.empty() && held.empty() && wake) wake();
  box_.sync();
}

std::vector<std::string> Desk::connected() const {
  std::vector<std::string> out;
  const auto all = host_.files();
  for (auto& [id, t] : live_) {
    std::string s = t.first;
    for (auto& f : all)
      if (f.key == t.second && all.size() > 1) s += " in " + plainText(f.name, 60);
    out.push_back(s);
  }
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace ak::ai
