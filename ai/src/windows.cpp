#include <akriti/ai/windows.hpp>

#include <akriti/ai/window.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>

namespace ak::ai {

namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
std::string stem(const std::string& s) {
  const auto dot = s.rfind('.');
  return dot == std::string::npos || dot == 0 ? s : s.substr(0, dot);
}
std::string slashes(std::string s) {
  std::replace(s.begin(), s.end(), '\\', '/');
  return lower(s);
}
std::string textOf(const json& j, const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); }
std::string windowName(int slot) { return "window " + std::to_string(slot + 1); }

void addText(json& result, const json& data) {
  if (!result.contains("content") || !result["content"].is_array()) result["content"] = json::array();
  result["content"].push_back({{"type", "text"}, {"text", data.dump(-1, ' ', false, json::error_handler_t::replace)}});
}

const char* const kLost = AK_APP_NAME " was closed before it finished this. Check the model before trying again.";

}  // namespace

void Windows::forget(int slot) {
  open_.erase(slot);
  // Another window may take the same slot: that one is not where the work was.
  std::lock_guard g(place_->m);
  if (place_->slot == slot) place_->lost = true;
}

void Windows::refresh() {
  std::set<int> have, gone;
  for (auto& [slot, c] : open_) (c->open() ? have : gone).insert(slot);
  for (int slot : gone) forget(slot);
  for (auto& w : look_(have)) open_[w.slot] = std::make_unique<Channel>(std::move(w.line), kLost);
}

Windows::Seen Windows::files(const ClientInfo& client) {
  struct Answers {
    std::mutex m;
    std::condition_variable cv;
    std::map<int, json> got;
  };
  auto a = std::make_shared<Answers>();   // a window that answers too late still has somewhere to put it
  std::size_t asked = 0;
  for (auto& [slot, c] : open_)
    asked += c->call(json("files"), kFilesCall, json::object(), client, [a, slot = slot](json r) {
      std::lock_guard g(a->m);
      a->got[slot] = std::move(r);
      a->cv.notify_all();
    });
  std::unique_lock g(a->m);
  a->cv.wait_for(g, std::chrono::duration<double>(patience_), [&] { return a->got.size() >= asked; });
  Seen s;
  double best = 1e300;
  for (auto& [slot, c] : open_) {
    auto it = a->got.find(slot);
    const json at = it != a->got.end() && it->second.contains("_meta") ? it->second["_meta"].value(kAt, json::object()) : json::object();
    const double since = at.contains("since_used") && at["since_used"].is_number() ? at["since_used"].get<double>() : 1e299;
    if (since < best || s.front < 0) best = since, s.front = slot;
    if (!at.contains("files") || !at["files"].is_array()) {
      s.closed.push_back(slot);
      continue;
    }
    for (auto& f : at["files"])
      if (f.is_object() && f.contains("key") && f["key"].is_number_unsigned())
        s.files.push_back({slot, f["key"].get<std::uint64_t>(), textOf(f, "name"), textOf(f, "path"), {}, f.contains("front") && f["front"] == true});
  }
  for (auto& f : s.files) f.front &= f.slot == s.front;
  label(s);
  return s;
}

// The name alone where it is the only one; else the whole path, or the window for one without a file.
void Windows::label(Seen& s) {
  for (auto& f : s.files) {
    auto same = [&](auto get) { return std::count_if(s.files.begin(), s.files.end(), [&](auto& o) { return lower(get(o)) == lower(get(f)); }) > 1; };
    f.label = f.name;
    if (!same([](const File& x) { return x.name; })) continue;
    if (!f.path.empty() && !same([](const File& x) { return x.path; })) f.label = f.path;
    else f.label = f.name + " (" + windowName(f.slot) + ")";
  }
}

json Windows::list(const Seen& s) {
  json out = json::array();
  for (auto& f : s.files) out.push_back(f.label + (f.front ? " [on the screen]" : ""));
  for (int w : s.closed) out.push_back(windowName(w) + " [not allowed yet, or busy]");
  return out;
}

std::string Windows::openHere(const std::string& path, const ClientInfo& client) {
  refresh();
  if (path.empty() || open_.empty()) return {};
  for (auto& f : files(client).files)
    if (!f.path.empty() && slashes(f.path) == slashes(path)) return f.label;
  return {};
}

void Windows::cancel(const json& tag) {
  for (auto& [slot, c] : open_) c->cancel(tag);
}

void Windows::call(const json& tag, const std::string& tool, const json& given, const ClientInfo& client, Channel::Done done) {
  refresh();
  if (open_.empty()) return done(errorResult(kNoWindow));
  json args = given;
  std::string wanted;
  if (args.contains("file")) {
    if (args["file"].is_string()) wanted = args["file"].get<std::string>();
    args.erase("file");
  }
  args.erase(kAtArg);
  const bool looks = tool == "get_model";
  int slot = -1;
  std::uint64_t key = 0;
  Seen seen;
  bool listed = false;
  auto see = [&] {
    if (!listed) seen = files(client), listed = true;
  };
  auto dump = [](const json& j) { return j.dump(-1, ' ', false, json::error_handler_t::replace); };

  if (!wanted.empty()) {
    see();
    std::string w = wanted;
    if (const auto mark = w.find(" [on the screen]"); mark != std::string::npos) w.erase(mark);
    // The label first, then looser: without the ending, or a path written another way.
    std::vector<const File*> hit;
    auto take = [&](auto fits) {
      if (!hit.empty()) return;
      for (auto& f : seen.files)
        if (fits(f)) hit.push_back(&f);
    };
    take([&](const File& f) { return f.label == w; });
    take([&](const File& f) { return lower(f.label) == lower(w); });
    take([&](const File& f) { return !f.path.empty() && slashes(f.path) == slashes(w); });
    take([&](const File& f) { return lower(f.name) == lower(w); });
    take([&](const File& f) { return lower(stem(f.name)) == lower(w); });
    if (hit.size() == 1) slot = hit[0]->slot, key = hit[0]->key;
    else if (hit.empty())
      for (int c : seen.closed)
        if (lower(w).rfind(windowName(c), 0) == 0) slot = c;
    if (slot < 0)
      return done(errorResult((hit.empty() ? "No open file is called " : "More than one open file is called ") + dump(json(w)) + ". Open now: " + dump(list(seen))));
  } else {
    int was = -1;
    bool lost = false, several = false;
    std::string name;
    {
      std::lock_guard g(place_->m);
      was = place_->slot, key = place_->key, name = place_->name;
      lost = place_->lost;
      several = place_->used.size() > 1;
    }
    if (was < 0 || (lost && looks)) {
      // The start of the work: the window the person used last, and what it shows.
      key = 0;
      if (open_.size() == 1) slot = open_.begin()->first;
      else see(), slot = seen.front;
    } else if (lost) {
      see();
      return done(errorResult((name.empty() ? "The file you worked in" : dump(json(name))) + " is not open any more. Open now: " + dump(list(seen)) +
                              ". Say which to use with \"file\""));
    } else if (several && tool == "run_script") {
      see();
      return done(errorResult("You have worked in more than one file. Say which this is for with \"file\". Open now: " + dump(list(seen))));
    } else {
      slot = was;
    }
  }

  if (looks && open_.size() > 1) see();
  if (key) args[kAtArg] = key;   // the window takes it off again before the tool sees it
  const bool many = open_.size() > 1;
  auto finish = [place = place_, done, slot, key, looks, many, listed, seen](json r) {
    json at = r.contains("_meta") && r["_meta"].is_object() ? r["_meta"].value(kAt, json::object()) : json::object();
    if (r.contains("_meta") && r["_meta"].is_object()) {
      r["_meta"].erase(kAt);
      if (r["_meta"].empty()) r.erase("_meta");
    }
    if (at.value("lost", false)) {
      std::lock_guard g(place->m);
      if (place->slot == slot && place->key == key) place->lost = true;
    }
    if (at.contains("key") && at["key"].is_number_unsigned()) {
      const std::uint64_t now = at["key"].get<std::uint64_t>();
      std::lock_guard g(place->m);
      if (key && now != key) place->used.erase({slot, key});   // the script opened another file and went on there
      if (place->lost) place->used.clear();
      place->slot = slot, place->key = now, place->name = textOf(at, "name"), place->lost = false;
      place->used.insert({slot, now});
      const bool more = many || (at.contains("open") && at["open"].is_number_integer() && at["open"].get<int>() > 1);
      if (more && looks) {
        Seen s = listed ? seen : Seen{};
        // This window can say its files now, also when it could not a moment ago.
        std::erase_if(s.files, [&](auto& f) { return f.slot == slot; });
        std::erase(s.closed, slot);
        if (at.contains("files") && at["files"].is_array())
          for (auto& f : at["files"])
            if (f.is_object() && f.contains("key") && f["key"].is_number_unsigned())
              s.files.push_back({slot, f["key"].get<std::uint64_t>(), textOf(f, "name"), textOf(f, "path"), {},
                                 (!listed || seen.front == slot) && f.contains("front") && f["front"] == true});
        label(s);
        std::string here = place->name;
        for (auto& f : s.files)
          if (f.slot == slot && f.key == now) here = f.label;
        addText(r, {{"this_file", here}, {"open_files", list(s)}});
      } else if (more) {
        addText(r, {{"file", place->name}});
      }
    }
    done(std::move(r));
  };
  if (!open_[slot]->call(tag, tool, args, client, finish)) {
    // It was closed since. Nothing was sent, so the call can go round once more.
    forget(slot);
    call(tag, tool, given, client, done);
  }
}

}  // namespace ak::ai
