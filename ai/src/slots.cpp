#include <akriti/ai/slots.hpp>

#include <algorithm>
#include <cctype>

namespace ak::ai {

namespace {
std::string dumpLine(const json& j) { return j.dump(-1, ' ', false, json::error_handler_t::replace); }
json textResult(const json& data) { return {{"content", json::array({{{"type", "text"}, {"text", dumpLine(data)}}})}, {"isError", false}}; }
}  // namespace

Channel::Channel(std::shared_ptr<Line> line, std::string lost) : line_(std::move(line)), lost_(std::move(lost)) {
  reader_ = std::thread([this] { read(); });
}

Channel::~Channel() {
  line_->stop();
  if (reader_.joinable()) reader_.join();
}

void Channel::stop() { line_->stop(); }

bool Channel::call(const json& tag, const std::string& tool, const json& args, const ClientInfo& c, Done done) {
  std::uint64_t n = 0;
  {
    std::lock_guard g(m_);
    if (!open_) return false;
    n = next_++;
    waiting_[n] = {tag, std::move(done)};
  }
  const json m{{"type", "call"}, {"id", n}, {"client", {{"name", c.name}, {"version", c.version}}}, {"tool", tool}, {"args", args}};
  {
    std::lock_guard g(sending_);
    if (line_->send(dumpLine(m))) return true;
  }
  // The other end is gone. The reader may already have answered this one.
  std::lock_guard g(m_);
  return !waiting_.erase(n);
}

void Channel::cancel(const json& tag) {
  std::uint64_t n = 0;
  {
    std::lock_guard g(m_);
    for (auto it = waiting_.begin(); it != waiting_.end(); ++it)
      if (it->second.tag == tag) {
        n = it->first;
        waiting_.erase(it);
        break;
      }
  }
  if (!n) return;
  std::lock_guard g(sending_);
  line_->send(dumpLine({{"type", "cancel"}, {"id", n}}));
}

void Channel::read() {
  std::string l;
  while (line_->receive(l)) {
    const json m = json::parse(l, nullptr, false);
    // Anything else a library printed on the way is left alone.
    if (!m.is_object() || !m.contains("id") || !m["id"].is_number_integer() || !m.contains("result")) continue;
    Done done;
    {
      std::lock_guard g(m_);
      auto it = waiting_.find(m["id"].get<std::uint64_t>());
      if (it == waiting_.end()) continue;   // cancelled
      done = std::move(it->second.done);
      waiting_.erase(it);
    }
    done(m["result"]);
  }
  std::map<std::uint64_t, Waiting> lost;
  {
    std::lock_guard g(m_);
    open_ = false;
    lost.swap(waiting_);
  }
  for (auto& [n, w] : lost) w.done(errorResult(lost_));
}

const std::vector<ToolInfo>& slotTools() {
  static const std::vector<ToolInfo> t = [] {
    auto tool = [](const char* name, const char* title, Effect e, const char* description, const char* schema) {
      return ToolInfo{name, title, description, json::parse(schema), e};
    };
    return std::vector<ToolInfo>{
        tool("open_slot", "Open a headless slot", Effect::Change,
             "Opens a file, or an empty model, with no window, beside what is on the screen. Returns the slot's number; give it "
             "as \"slot\" to get_model, run_script and see_view. Use for batches and variations.",
             R"({"type":"object","properties":{"file":{"type":"string","description":"Full path; leave out for an empty model"}},"additionalProperties":false})"),
        tool("list_slots", "List headless slots", Effect::Look, "The open slots and their files.",
             R"({"type":"object","properties":{},"additionalProperties":false})"),
        tool("close_slot", "Close a headless slot", Effect::Change, "Closes a slot. What was not saved is gone.",
             R"({"type":"object","properties":{"slot":{"type":"integer"},"save":{"type":"string","description":"Full path to save or export to first"}},"required":["slot"],"additionalProperties":false})")};
  }();
  return t;
}

const char* const kSlotInstructions =
    "\nFor files that are not on the screen, use open_slot: each slot works on its own, without a window, so several can be "
    "open at once. Try one file first before doing many, and close every slot you opened. A slot can only read and write "
    "files in the folders the person named when setting this connection up.";

std::string saveScript(const std::string& path) {
  const auto dot = path.find_last_of('.');
  std::string e = dot == std::string::npos ? "" : path.substr(dot + 1);
  std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  const bool own = e == "ish" || e == "akr" || e == "dwg" || e == "dxf" || e == "akd";
  return std::string(own ? "save(" : "exportTo(") + dumpLine(json(path)) + ")";
}

void Slots::reap() {
  for (auto it = slots_.begin(); it != slots_.end();)
    if (*it->second->closed || !it->second->channel->open()) it = slots_.erase(it);
    else ++it;
}

Slots::Slot* Slots::find(const json& number) {
  if (!number.is_number_integer()) return nullptr;
  auto it = slots_.find(number.get<int>());
  return it == slots_.end() || *it->second->closed ? nullptr : it->second.get();
}

void Slots::cancel(const json& tag) {
  for (auto& [n, s] : slots_) s->channel->cancel(tag);
}

bool Slots::call(const json& tag, const std::string& tool, const json& args, const ClientInfo& client, Channel::Done done) {
  const bool own = tool == "open_slot" || tool == "list_slots" || tool == "close_slot";
  if (!own && (!args.contains("slot") || args["slot"].is_null())) return false;
  auto fail = [&](const std::string& text) {
    done(errorResult(text));
    return true;
  };
  auto missing = [&] {
    std::string open;
    for (auto& [n, s] : slots_)
      if (!*s->closed && s->channel->open()) open += (open.empty() ? "" : ", ") + std::to_string(n);
    return "There is no such slot. " + (open.empty() ? std::string("None is open; use open_slot") : "Open: " + open);
  };

  if (tool == "open_slot") {
    reap();
    if (static_cast<int>(slots_.size()) >= most_)
      return fail(std::to_string(most_) + " slots are open already. Close one with close_slot first");
    std::string file;
    if (args.contains("file") && !args["file"].is_null()) {
      if (!args["file"].is_string()) return fail("\"file\" must be text");
      file = args["file"].get<std::string>();
    }
    std::string why;
    auto line = start_(why);
    if (!line) return fail("A slot could not be started: " + why);
    const int n = next_++;
    auto made = std::make_unique<Slot>();
    Slot* slot = made.get();
    slot->file = file;
    slot->line = std::move(line);
    slot->channel = std::make_unique<Channel>(slot->line, "The slot's program stopped before it answered");
    slots_[n] = std::move(made);
    // The first call shows that the program runs, and opens the file.
    const json first = file.empty() ? json::object() : json{{"code", "open(" + dumpLine(json(file)) + ")"}, {"label", "open"}};
    auto answer = [n, done, line = slot->line, closed = slot->closed](json r) {
      if (r.value("isError", false)) {
        *closed = true;
        line->stop();
      } else {
        // The number first, then what the model or the open had to say.
        const json number{{"type", "text"}, {"text", dumpLine({{"slot", n}})}};
        r["content"].insert(r["content"].begin(), number);   // braces here would insert two lists
      }
      done(std::move(r));
    };
    if (!slot->channel->call(tag, file.empty() ? "get_model" : "run_script", first, client, answer)) {
      *slot->closed = true;
      return fail("A slot could not be started");
    }
    return true;
  }

  if (tool == "list_slots") {
    reap();
    json out = json::array();
    for (auto& [n, s] : slots_) {
      json j{{"slot", n}};
      if (!s->file.empty()) j["opened"] = s->file;
      out.push_back(j);
    }
    done(textResult({{"slots", out}, {"most", most_}}));
    return true;
  }

  Slot* slot = find(args.value("slot", json()));
  if (!slot) return fail(missing());

  if (tool == "close_slot") {
    if (args.contains("save") && !args["save"].is_null()) {
      if (!args["save"].is_string()) return fail("\"save\" must be a full path");
      const std::string path = args["save"].get<std::string>();
      auto answer = [done, line = slot->line, closed = slot->closed](json r) {
        // A slot that could not be saved stays open, with its work.
        if (!r.value("isError", false)) {
          *closed = true;
          line->stop();
        }
        done(std::move(r));
      };
      if (!slot->channel->call(tag, "run_script", {{"code", saveScript(path)}, {"label", "save"}}, client, answer))
        return fail("The slot's program has stopped; what it had not saved is gone");
      return true;
    }
    *slot->closed = true;
    slot->line->stop();
    done(textResult({{"closed", args["slot"]}}));
    return true;
  }

  json rest = args;
  rest.erase("slot"), rest.erase("file");
  if (!slot->channel->call(tag, tool, rest, client, done))
    return fail("The slot's program has stopped; what it had not saved is gone. Open a new slot");
  return true;
}

std::string setupText(const std::string& app, const std::string& program, const std::vector<std::string>& args) {
  const std::string name = AK_APP_SLUG;
  auto server = [&] { return json{{"command", program}, {"args", args}}; };
  auto file = [&](const std::string& where, const json& j) { return "Add this to " + where + ":\n\n" + j.dump(2) + "\n"; };
  if (app == "claude-code") {
    std::string s = "Run once in a terminal:\n\nclaude mcp add --scope user " + name + " -- \"" + program + "\"";
    for (auto& a : args) s += " \"" + a + "\"";
    return s + "\n";
  }
  if (app == "claude-desktop") return file("claude_desktop_config.json (Settings > Developer > Edit Config)", {{"mcpServers", {{name, server()}}}});
  if (app == "gemini") return file("~/.gemini/settings.json", {{"mcpServers", {{name, server()}}}});
  if (app == "cursor") return file("~/.cursor/mcp.json", {{"mcpServers", {{name, server()}}}});
  if (app == "lmstudio") return file("LM Studio's mcp.json (Program > Install > Edit mcp.json)", {{"mcpServers", {{name, server()}}}});
  if (app == "vscode") return file(".vscode/mcp.json in your workspace (GitHub Copilot, Agent mode)", {{"servers", {{name, server()}}}});
  if (app == "codex") {
    // A JSON string is also a TOML basic string.
    std::string list;
    for (auto& a : args) list += (list.empty() ? "" : ", ") + dumpLine(json(a));
    return "Add this to ~/.codex/config.toml:\n\n[mcp_servers." + name + "]\ncommand = " + dumpLine(json(program)) + "\nargs = [" + list + "]\n";
  }
  return {};
}

}  // namespace ak::ai
