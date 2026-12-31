#include <akriti/ai/chat.hpp>
#include <akriti/ai/mcp.hpp>
#include <akriti/ai/secrets.hpp>

#include <algorithm>

namespace ak::ai {

namespace {

constexpr int kMostRounds = 60;  // requests for one message of the person's
constexpr std::size_t kMostBytes = 24u << 20;

const Caller kPanel{"AI panel", "", true};

const std::string& system(bool steel) {
  static const std::string plain =
      instructions() +
      "\n\nYou are working in the AI panel inside " AK_APP_NAME ", beside the person's model. Answer in the language they write in, in a few plain "
      "sentences without headings or tables; the panel is narrow and shows plain text. When they ask for something to be drawn or changed, do it "
      "with the tools rather than explaining how, then say in a sentence or two what you made and its main sizes. When they say \"this\" or "
      "\"these\", they mean what is selected: get_model shows it. If a size you need is missing and a wrong guess would matter, ask; otherwise "
      "choose a sensible one and say which. Only call tools for what they asked.";
  static const std::string withSteel =
      plain +
      "\nThere is structural steel here. Use steel.* (find('steel') lists the calls) and work from the grid and the part marks. After changing steel, "
      "run steel.check() and look once. Number the model before making drawings. Joints are sized by rules of thumb, so never call one safe or strong "
      "enough, and say that an engineer must check them.";
  return steel ? withSteel : plain;
}

std::string dump(const json& j) { return j.dump(-1, ' ', false, json::error_handler_t::replace); }

bool startsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

std::string trimSlash(std::string s) {
  while (!s.empty() && s.back() == '/') s.pop_back();
  return s;
}

std::string text(const json& j, const char* k) { return j.is_object() && j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); }

}  // namespace

std::string Service::keyName() const { return kind == Claude ? "AI key for Claude" : "AI key for " + trimSlash(address); }

Chat::Chat(Desk& desk, Send send) : desk_(desk), send_(std::move(send)) {}

Chat::~Chat() {
  for (auto* j : {job_.get(), modelsJob_.get()})
    if (j) {
      j->stop = true;
      if (j->thread.joinable()) j->thread.join();
    }
}

void Chat::add(Line::Who w, const std::string& t) {
  if (t.empty()) return;
  lines_.push_back({w, t});
  while (lines_.size() > 1000) lines_.pop_front();
  ++changes_;
}

const char* Chat::doing() const {
  if (state_ == Tools) return desk_.gate().questions().empty() ? "Working in the model..." : "Waiting for your answer...";
  return state_ == Asking ? "Thinking..." : "";
}

// ---- talking to the service ---------------------------------------------------------------------

std::unique_ptr<Chat::Job> Chat::start(HttpRequest r) {
  auto j = std::make_unique<Job>();
  Job* p = j.get();
  j->thread = std::thread([this, p, r = std::move(r)]() mutable {
    p->reply = send_(r, p->stop);
    for (auto& [k, v] : r.headers) wipe(v);
    p->done = true;
    if (wake) wake();
  });
  return j;
}

std::vector<std::pair<std::string, std::string>> Chat::headers(bool& missing) const {
  std::vector<std::pair<std::string, std::string>> h{{"Content-Type", "application/json"}};
  std::string key = loadSecret(service.keyName());
  missing = false;
  if (service.kind == Service::Claude) {
    missing = key.empty();
    h.push_back({"x-api-key", key});
    h.push_back({"anthropic-version", "2026-10-21"});
    // When a safety check turns a request down, the service may answer it with another Claude model.
    if (body().contains("fallbacks")) h.push_back({"anthropic-beta", "server-side-fallback-2026-07-01"});
  } else if (!key.empty()) {
    h.push_back({"Authorization", "Bearer " + key});
  }
  wipe(key);
  return h;
}

json Chat::body() const {
  json b;
  b["model"] = service.model;
  json tools = json::array();
  if (service.kind == Service::Claude) {
    const std::string& m = service.model;
    b["max_tokens"] = 16000;
    b["system"] = system(steel_);
    for (auto& t : toolList()) tools.push_back({{"name", t.name}, {"description", t.description}, {"input_schema", t.schema}});
    b["tools"] = tools;
    b["messages"] = messages_;
    b["cache_control"] = {{"type", "ephemeral"}};
    if (!startsWith(m, "claude-haiku-4") && !startsWith(m, "claude-sonnet-4-5")) b["output_config"] = {{"effort", service.effort}};
    if (startsWith(m, "claude-opus-5") || startsWith(m, "claude-fable-5") || m == "claude-sonnet-5-5" || m == "claude-sonnet-5-6") b["fallbacks"] = "default";
  } else {
    json all = json::array({{{"role", "system"}, {"content", system(steel_)}}});
    for (auto& m : messages_) all.push_back(m);
    for (auto& t : toolList()) {
      if (t.name == "see_view" && !service.pictures) continue;
      tools.push_back({{"type", "function"}, {"function", {{"name", t.name}, {"description", t.description}, {"parameters", t.schema}}}});
    }
    b["messages"] = all;
    b["tools"] = tools;
    b["stream"] = false;
  }
  return b;
}

void Chat::ask() {
  failed_ = false;
  std::string why;
  if (!addressAllowed(service.address, &why)) return problem(why);
  if (service.model.empty()) return problem("Choose a model in Settings first.");
  if (++rounds_ > kMostRounds) return problem("I stopped after " + std::to_string(kMostRounds) + " steps. Write \"go on\" if I should continue.");
  bool missing = false;
  HttpRequest r;
  r.headers = headers(missing);
  if (missing) return problem("There is no key for Claude yet. Add one in Settings.");
  r.url = trimSlash(service.address) + (service.kind == Service::Claude ? "/messages" : "/chat/completions");
  r.body = dump(body());
  if (r.body.size() > kMostBytes) return problem("This conversation has become too long to send. Start a new one.");
  state_ = Asking;
  job_ = start(std::move(r));
  ++changes_;
}

void Chat::say(const std::string& t) {
  if (working() || t.empty()) return;
  if (historyKind_ != service.kind) messages_ = json::array();  // the two kinds keep their history differently
  historyKind_ = service.kind;
  steel_ = steel_ || (hasSteel && hasSteel());
  add(Line::Person, t);
  if (service.kind == Service::Claude) messages_.push_back({{"role", "user"}, {"content", json::array({{{"type", "text"}, {"text", t}}})}});
  else messages_.push_back({{"role", "user"}, {"content", t}});
  rounds_ = 0;
  ask();
}

void Chat::retry() {
  if (!canRetry() || messages_.empty() || historyKind_ != service.kind) return;
  rounds_ = 0;
  ask();
}

void Chat::problem(const std::string& t) {
  state_ = Idle;
  failed_ = true;
  add(Line::Problem, t);
}

void Chat::stop() {
  if (state_ == Asking && job_) job_->stop = true;  // pump() sees it end
  if (state_ == Tools) {
    desk_.cancel(toolId_);
    // Every call needs an answer, or the service refuses the conversation from here on.
    while (results_.size() < calls_.size()) results_.push_back(errorResult("The person stopped this."));
    state_ = Idle;
    toolsDone();
    add(Line::Problem, "Stopped.");
  }
}

void Chat::clear() {
  if (working()) return;
  messages_ = json::array();
  lines_.clear();
  failed_ = steel_ = false;
  ++changes_;
}

std::string Chat::errorText(const HttpReply& r) const {
  const std::string who = service.kind == Service::Claude ? "Claude" : isThisComputer(service.address) ? "The model on this computer" : "The AI service";
  if (r.status == 0)
    return r.error == "stopped" ? "Stopped."
           : who + " could not be reached: " + r.error + "." +
                 (isThisComputer(service.address) ? " Is the program that runs the model open?" : "");
  json j = json::parse(r.body, nullptr, false);
  std::string said;
  if (j.is_object() && j.contains("error")) said = j["error"].is_string() ? j["error"].get<std::string>() : text(j["error"], "message");
  std::string key = loadSecret(service.keyName());
  if (key.size() > 6)
    for (std::size_t at; (at = said.find(key)) != std::string::npos;) said.replace(at, key.size(), "(key)");
  wipe(key);
  said = plainText(said, 300);
  std::string s;
  switch (r.status) {
    case 401: s = who + " did not accept the key. Check it in Settings."; break;
    case 402: s = who + " reports a payment problem on the account that the key belongs to."; break;
    case 403: s = who + " does not allow this key to do that."; break;
    case 404: s = who + " does not know the model \"" + plainText(service.model, 80) + "\"."; break;
    case 413: s = "This conversation has become too long. Start a new one."; break;
    case 429: s = who + " says the limit of the key has been reached. Wait a little and try again."; break;
    case 500: case 502: case 503: case 504: case 529: s = who + " is busy or has a fault just now. Try again in a minute."; break;
    default: s = r.status >= 300 && r.status < 400 ? who + " sent the request to another address, which " AK_APP_NAME " does not follow." : who + " refused the request (" + std::to_string(r.status) + ")."; break;
  }
  return said.empty() ? s : s + " It says: " + said;
}

void Chat::pump() {
  if (job_ && job_->done) {
    auto j = std::move(job_);
    j->thread.join();
    if (state_ == Asking) answered(j->reply);
  }
  if (modelsJob_ && modelsJob_->done) {
    auto j = std::move(modelsJob_);
    j->thread.join();
    askingModels_ = false;
    ++changes_;
    json list = json::parse(j->reply.body, nullptr, false);
    models_.clear();
    if (j->reply.status != 200) {
      modelsProblem_ = errorText(j->reply);
    } else if (list.is_object() && list.contains("data") && list["data"].is_array()) {
      for (auto& m : list["data"])
        if (auto id = text(m, "id"); !id.empty() && models_.size() < 300) models_.push_back(plainText(id, 120));
      modelsProblem_ = models_.empty() ? "It answered, but lists no models." : "";
    } else {
      modelsProblem_ = "Something answered, but not in the way an AI service does.";
    }
  }
}

void Chat::askModels() {
  if (askingModels_) return;
  modelsProblem_.clear();
  std::string why;
  if (!addressAllowed(service.address, &why)) {
    modelsProblem_ = why;
    return;
  }
  bool missing = false;
  HttpRequest r;
  r.headers = headers(missing);
  if (missing) {
    modelsProblem_ = "Add a key first.";
    return;
  }
  r.url = trimSlash(service.address) + "/models" + (service.kind == Service::Claude ? "?limit=100" : "");
  askingModels_ = true;
  modelsJob_ = start(std::move(r));
}

// ---- answers ----------------------------------------------------------------------------------------

void Chat::answered(const HttpReply& r) {
  if (r.status != 200) return problem(errorText(r));
  json j = json::parse(r.body, nullptr, false);
  if (!j.is_object()) return problem("The answer could not be read.");
  if (service.kind == Service::Claude) answeredClaude(j);
  else answeredCompatible(j);
}

void Chat::answeredClaude(const json& j) {
  if (!j.contains("content") || !j["content"].is_array()) return problem("The answer could not be read.");
  const std::string why = text(j, "stop_reason");
  if (why == "refusal") return problem("Claude declined this request.");
  if (why == "schema_enforcement_failed") return problem("Claude's answer came out garbled. Try again.");
  if (j["content"].empty()) return problem("Claude sent an empty answer. Try again.");
  messages_.push_back({{"role", "assistant"}, {"content", j["content"]}});  // unchanged, its reasoning blocks included
  std::vector<json> calls;
  for (auto& b : j["content"]) {
    const std::string type = text(b, "type");
    if (type == "text") add(Line::Ai, text(b, "text"));
    if (type == "tool_use") calls.push_back({{"id", b.value("id", json(""))}, {"name", text(b, "name")}, {"input", b.value("input", json::object())}});
  }
  if (why == "tool_use") return runTools(std::move(calls));
  if (!calls.empty()) {  // cut off in the middle of asking for something: say so, and run nothing
    calls_ = std::move(calls);
    results_.assign(calls_.size(), errorResult("Not run: the answer was cut off."));
    state_ = Idle;
    toolsDone();
  }
  if (why == "pause_turn") return ask();
  state_ = Idle;
  if (why == "max_tokens") problem("The answer was cut off because it became too long. Write \"go on\" to continue.");
  if (why == "model_context_window_exceeded") problem("This conversation has become too long. Start a new one.");
  ++changes_;
}

void Chat::answeredCompatible(const json& j) {
  if (!j.contains("choices") || !j["choices"].is_array() || j["choices"].empty() || !j["choices"][0].is_object() || !j["choices"][0].contains("message"))
    return problem("The answer could not be read.");
  const json& m = j["choices"][0]["message"];
  json keep{{"role", "assistant"}, {"content", text(m, "content")}};
  std::vector<json> calls;
  if (m.contains("tool_calls") && m["tool_calls"].is_array()) {
    json kept = json::array();
    for (auto& c : m["tool_calls"]) {
      if (!c.is_object() || !c.contains("function")) continue;
      const json& f = c["function"];
      std::string id = text(c, "id");
      if (id.empty()) id = "call_" + std::to_string(messages_.size()) + "_" + std::to_string(kept.size());
      json input;
      std::string raw;
      if (f.contains("arguments") && f["arguments"].is_string()) raw = f["arguments"].get<std::string>(), input = raw.empty() ? json::object() : json::parse(raw, nullptr, false);
      else input = f.value("arguments", json::object()), raw = dump(input);
      calls.push_back({{"id", id}, {"name", text(f, "name")}, {"input", input.is_object() ? input : json(nullptr)}});
      kept.push_back({{"id", id}, {"type", "function"}, {"function", {{"name", text(f, "name")}, {"arguments", input.is_object() ? raw : "{}"}}}});
    }
    if (!kept.empty()) keep["tool_calls"] = kept;
  }
  if (calls.empty() && text(m, "content").empty()) return problem("The model sent an empty answer. Try again, or try another model.");
  messages_.push_back(keep);
  add(Line::Ai, text(m, "content"));
  if (!calls.empty()) return runTools(std::move(calls));
  state_ = Idle;
  ++changes_;
}

// ---- tools --------------------------------------------------------------------------------------------

void Chat::runTools(std::vector<json> calls) {
  if (calls.empty()) return problem("The answer could not be read.");
  calls_ = std::move(calls);
  results_.clear();
  state_ = Tools;
  nextTool();
}

void Chat::nextTool() {
  while (results_.size() < calls_.size()) {
    const json& c = calls_[results_.size()];
    const std::string name = text(c, "name");
    if (!c["input"].is_object()) {
      results_.push_back(errorResult("The arguments were not valid JSON. Send them again."));
      continue;
    }
    if (!findTool(name)) {
      results_.push_back(errorResult("There is no tool called " + plainText(name, 60)));
      continue;
    }
    const json input = c["input"];
    toolId_ = desk_.submit(kPanel, name, input, [this, name, input](const json& r) {
      if (state_ != Tools) return;
      const bool bad = r.value("isError", false);
      if (!bad) {
        if (findTool(name)->effect != Effect::Look) {
          std::string d = ToolBox::describe(name, input);
          d[0] = char(std::toupper((unsigned char)d[0]));
          // What the script reports: what it made and changed, and the files it wrote.
          std::string touched;
          const json content = r.value("content", json::array());
          if (content.is_array() && !content.empty() && content[0].is_object()) {
            const json out = json::parse(text(content[0], "text"), nullptr, false);
            if (out.is_object()) {
              for (const char* k : {"made", "changed"})
                if (const std::string v = text(out, k); !v.empty()) touched += (touched.empty() ? "" : " ") + v;
              if (out.contains("saved")) d += " (wrote " + plainText(out["saved"].is_string() ? out["saved"].get<std::string>() : dump(out["saved"]), 200) + ")";
            }
          }
          add(Line::Did, d);
          if (!lines_.empty()) lines_.back().touched = touched;
        }
      }
      results_.push_back(r);
      nextTool();
    });
    return;
  }
  toolsDone();
  ask();
}

void Chat::toolsDone() {
  json content = json::array(), pictures = json::array();
  for (std::size_t i = 0; i < calls_.size(); ++i) {
    json parts = json::array();
    std::string words;
    for (auto& p : results_[i]["content"]) {
      if (p["type"] == "text") {
        parts.push_back({{"type", "text"}, {"text", p["text"]}});
        words += p["text"].get<std::string>();
      } else if (p["type"] == "image") {
        parts.push_back({{"type", "image"}, {"source", {{"type", "base64"}, {"media_type", p["mimeType"]}, {"data", p["data"]}}}});
        pictures.push_back({{"type", "image_url"}, {"image_url", {{"url", "data:" + p["mimeType"].get<std::string>() + ";base64," + p["data"].get<std::string>()}}}});
      }
    }
    if (service.kind == Service::Claude) {
      json r{{"type", "tool_result"}, {"tool_use_id", calls_[i]["id"]}, {"content", parts}};
      if (results_[i].value("isError", false)) r["is_error"] = true;
      content.push_back(r);
    } else {
      messages_.push_back({{"role", "tool"}, {"tool_call_id", calls_[i]["id"]}, {"content", words.empty() ? "The picture follows." : words}});
    }
  }
  if (service.kind == Service::Claude) {
    messages_.push_back({{"role", "user"}, {"content", content}});
  } else if (!pictures.empty()) {
    // This kind of service takes pictures only from the person's side.
    json c = json::array({{{"type", "text"}, {"text", "The picture from see_view:"}}});
    for (auto& p : pictures) c.push_back(p);
    messages_.push_back({{"role", "user"}, {"content", c}});
  }
  calls_.clear();
  results_.clear();
}

}  // namespace ak::ai
