#include <akriti/ai/gate.hpp>
#include <akriti/ai/link.hpp>

#include <algorithm>

namespace ak::ai {

namespace {
constexpr double kYesLasts = 300, kNoLasts = 120;  // seconds
}

// The program the operating system reports decides; the name an app gives itself only
// tells two uses of one program apart (an app cannot gain anything by lying about it).
std::string Gate::keyOf(const Caller& c) { return link::programKey(c.program) + "|" + plainText(c.name, 60); }

std::string Gate::title(const Caller& c) {
  std::string name = plainText(c.name, 60), prog = plainText(link::programName(c.program), 60);
  if (prog.empty()) return name.empty() ? "An unknown program" : "A program that calls itself \"" + name + "\"";
  std::string p = prog, n = name;
  for (auto* s : {&p, &n})
    for (auto& ch : *s) ch = char(std::tolower((unsigned char)ch));
  if (name.empty() || n == p) return prog;
  if (n.find(p) != std::string::npos) return name;  // "Claude Code", started by claude
  return name + " (started by " + prog + ")";
}

Gate::Answer Gate::connect(const Caller& c, bool changes, double now) {
  if (c.panel) return Answer::Yes;
  const std::string k = keyOf(c);
  Access a = Access::None;
  bool known = false;
  for (auto& r : remembered_)
    if (r.program + "|" + r.name == k) a = r.access, known = true;
  if (auto s = session_.find(k); s != session_.end()) a = s->second, known = true;
  if (known) return a == Access::Change || (a == Access::Look && !changes) ? Answer::Yes : Answer::No;
  for (auto& q : questions_)
    if (q.kind == Question::Connect && keyOf(q.caller) == k) return Answer::Waiting;
  questions_.push_back({Question::Connect, next_++, c, {}, now});
  return Answer::Waiting;
}

Gate::Answer Gate::file(const Caller& c, const FileUse& u, double now) {
  const std::string k = keyOf(c) + "|" + u.key();
  if (auto i = files_.find(k); i != files_.end()) {
    if (now <= i->second.until) return i->second.yes ? Answer::Yes : Answer::No;
    files_.erase(i);
  }
  for (auto& q : questions_)
    if (q.kind == Question::File && keyOf(q.caller) == keyOf(c) && q.file.key() == u.key()) return Answer::Waiting;
  questions_.push_back({Question::File, next_++, c, u, now});
  return Answer::Waiting;
}

void Gate::used(const Caller& c, const FileUse& u) { files_.erase(keyOf(c) + "|" + u.key()); }

void Gate::answerConnect(std::uint64_t id, Access a, bool remember, double) {
  auto q = std::find_if(questions_.begin(), questions_.end(), [&](auto& x) { return x.id == id && x.kind == Question::Connect; });
  if (q == questions_.end()) return;
  session_[keyOf(q->caller)] = a;
  if (remember) remembered_.push_back({plainText(q->caller.name, 60), link::programKey(q->caller.program), a});
  questions_.erase(q);
}

void Gate::answerFile(std::uint64_t id, bool yes, double now) {
  auto q = std::find_if(questions_.begin(), questions_.end(), [&](auto& x) { return x.id == id && x.kind == Question::File; });
  if (q == questions_.end()) return;
  files_[keyOf(q->caller) + "|" + q->file.key()] = {yes, now + (yes ? kYesLasts : kNoLasts)};
  questions_.erase(q);
}

void Gate::forget(std::size_t i) {
  if (i >= remembered_.size()) return;
  session_.erase(remembered_[i].program + "|" + remembered_[i].name);
  remembered_.erase(remembered_.begin() + std::ptrdiff_t(i));
}

void Gate::forgetSession() {
  session_.clear();
  files_.clear();
}

std::string Gate::save() const {
  json j = json::array();
  for (auto& r : remembered_)
    j.push_back({{"name", r.name}, {"program", r.program}, {"access", r.access == Access::Change ? "change" : r.access == Access::Look ? "look" : "none"}});
  return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

void Gate::load(const std::string& text) {
  remembered_.clear();
  json j = json::parse(text, nullptr, false);
  if (!j.is_array()) return;
  for (auto& x : j) {
    if (!x.is_object() || !x.contains("name") || !x["name"].is_string() || !x.contains("program") || !x["program"].is_string()) continue;
    std::string a = x.contains("access") && x["access"].is_string() ? x["access"].get<std::string>() : "none";
    remembered_.push_back({x["name"].get<std::string>(), x["program"].get<std::string>(),
                           a == "change" ? Access::Change : a == "look" ? Access::Look : Access::None});
  }
}

}  // namespace ak::ai
