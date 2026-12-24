#include <akriti/link/grasshopper.hpp>

#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/link/loopback.hpp>
#include <akriti/version.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace ak::link {

using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

namespace {

constexpr const char* kNote = "akriti.grasshopper";
constexpr const char* kLayer = "Grasshopper";
constexpr int kRhinoVersion = 8;  // what .3dm data is written for: Rhino 8 and everything after reads it

std::string str(const json& j, const char* key) {
  auto it = j.find(key);
  return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}
double num(const json& j, const char* key, double fallback = 0) {
  auto it = j.find(key);
  return it != j.end() && it->is_number() ? it->get<double>() : fallback;
}
bool flag(const json& j, const char* key, bool fallback = false) {
  auto it = j.find(key);
  return it != j.end() && it->is_boolean() ? it->get<bool>() : fallback;
}
const json& list(const json& j, const char* key) {
  static const json none = json::array();
  auto it = j.find(key);
  return it != j.end() && it->is_array() ? *it : none;
}

GhInput::Kind kindFrom(const std::string& s) {
  if (s == "integer") return GhInput::Kind::Integer;
  if (s == "toggle") return GhInput::Kind::Toggle;
  if (s == "choice") return GhInput::Kind::Choice;
  if (s == "text") return GhInput::Kind::Text;
  if (s == "geometry") return GhInput::Kind::Geometry;
  return GhInput::Kind::Number;
}

GhInput readInput(const json& j) {
  GhInput in;
  in.id = str(j, "id");
  in.name = str(j, "name");
  in.group = str(j, "group");
  in.kind = kindFrom(str(j, "kind"));
  in.marked = flag(j, "marked");
  in.slider = flag(j, "slider");
  in.value = num(j, "value");
  in.min = num(j, "min");
  in.max = num(j, "max");
  in.decimals = std::clamp(int(num(j, "decimals", 3)), 0, 12);
  in.on = flag(j, "on");
  in.text = str(j, "text");
  for (auto& c : list(j, "choices"))
    if (c.is_string()) in.choices.push_back(c.get<std::string>());
  in.choice = int(num(j, "choice"));
  in.accepts = str(j, "accepts");
  in.own = int(num(j, "own"));
  return in;
}

int processId() {
#if defined(_WIN32)
  return ::_getpid();
#else
  return int(::getpid());
#endif
}

// Akriti cannot send or show an object that a definition itself makes: it would chase its own tail.
bool isLive(const Object& o) { return o.userText.count(kLiveKey) > 0; }

}  // namespace

// A message from Grasshopper, with its geometry already turned into Akriti shapes.
struct GrasshopperLink::Incoming {
  enum Kind { Connected, Disconnected, Message } kind = Message;
  std::string program;
  json body;
  std::vector<LiveItem> items;
  int skipped = 0;
  std::string problem;
};

// The side that talks: one thread waits for Grasshopper and reads, one writes, so a slow or
// busy Rhino never holds up Akriti's own screen.
struct GrasshopperLink::Net {
  Listener listener;
  std::string myKey = randomKey();     // Grasshopper shows it knows this one ...
  std::string replyKey = randomKey();  // ... and Akriti answers with this one
  std::string filePath;
  std::string fileText;
  std::atomic<bool> stopping{false};
  std::atomic<bool> connected{false};

  std::mutex m;
  std::condition_variable wake;
  std::deque<Incoming> in;
  std::deque<Frame> out;
  std::shared_ptr<Connection> con;
  std::string program;

  std::thread reader, writer;

  Net() {
    filePath = userFolder() + "/grasshopper-link.json";
    json j = {{"protocol", kGrasshopperProtocol}, {"port", listener.port()}, {"pid", processId()},
              {"key", myKey}, {"reply", replyKey}};
    fileText = j.dump(1);
    if (!writePrivateFile(filePath, fileText)) throw std::runtime_error("could not write " + filePath);
    reader = std::thread([this] { readLoop(); });
    writer = std::thread([this] { writeLoop(); });
  }

  ~Net() {
    stopping = true;
    listener.close();
    {
      std::lock_guard lock(m);
      if (con) con->close();
    }
    wake.notify_all();
    reader.join();
    writer.join();
    // Leave the file alone when another Akriti window has taken it over.
    if (std::FILE* f = std::fopen(filePath.c_str(), "rb")) {
      std::string t(fileText.size() + 1, '\0');
      t.resize(std::fread(t.data(), 1, t.size(), f));
      std::fclose(f);
      if (t == fileText) std::remove(filePath.c_str());
    }
  }

  void send(json body, std::vector<std::uint8_t> bytes = {}) {
    Frame f{body.dump(-1, ' ', false, json::error_handler_t::replace), std::move(bytes)};
    {
      std::lock_guard lock(m);
      if (!con) return;
      out.push_back(std::move(f));
    }
    wake.notify_all();
  }

  void push(Incoming i) {
    std::lock_guard lock(m);
    // Only the newest result counts: drop one that has not been looked at yet.
    if (i.kind == Incoming::Message && str(i.body, "type") == "result")
      in.erase(std::remove_if(in.begin(), in.end(),
                              [&](const Incoming& o) {
                                return o.kind == Incoming::Message && str(o.body, "type") == "result" &&
                                       str(o.body, "id") == str(i.body, "id");
                              }),
               in.end());
    in.push_back(std::move(i));
  }

  void readLoop() {
    while (!stopping) {
      auto c = listener.accept(500);
      if (!c) continue;
      if (!welcome(*c)) continue;
      {
        std::lock_guard lock(m);
        con = c;
        out.clear();
      }
      connected = true;
      Incoming hi;
      hi.kind = Incoming::Connected;
      hi.program = program;
      push(std::move(hi));
      Frame f;
      while (!stopping && c->read(f)) receive(f);
      {
        std::lock_guard lock(m);
        con.reset();
        out.clear();
      }
      c->close();
      connected = false;
      Incoming bye;
      bye.kind = Incoming::Disconnected;
      push(std::move(bye));
    }
  }

  // Both sides show that they read the key file, which only this user can open.
  bool welcome(Connection& c) {
    Frame f;
    if (!c.read(f, 3000, 4096)) return false;
    json j = json::parse(f.json, nullptr, false);
    if (!j.is_object() || str(j, "type") != "hello" || !sameKey(str(j, "key"), myKey)) return false;
    int theirs = int(num(j, "protocol"));
    json r = {{"type", "welcome"}, {"key", replyKey}, {"protocol", kGrasshopperProtocol}, {"app", AK_APP_NAME " " + version()}};
    if (!c.write({r.dump(), {}})) return false;
    {
      std::lock_guard lock(m);
      program = str(j, "app");
    }
    if (theirs != kGrasshopperProtocol) {
      Incoming i;
      i.body = {{"type", "error"},
                {"text", "The " AK_APP_NAME " plug-in in Grasshopper is another version than this " AK_APP_NAME ". Install the one that came with it."}};
      push(std::move(i));
      return false;
    }
    return true;
  }

  void receive(Frame& f) {
    Incoming i;
    i.body = json::parse(f.json, nullptr, false);
    if (!i.body.is_object()) return;
    if (str(i.body, "type") == "result" && !f.bytes.empty()) unpack(f.bytes, i);
    push(std::move(i));
  }

  // .3dm data to shapes, away from the screen's thread: a large result takes a while.
  static void unpack(const std::vector<std::uint8_t>& bytes, Incoming& i) {
    try {
      Document scratch;
      auto rep = io::import3dmBytes(scratch, bytes);
      i.skipped = rep.skipped;
      for (auto id : scratch.objectIds()) {
        auto o = scratch.get(id);
        LiveItem it;
        auto text = [&](const char* k) {
          auto f = o->userText.find(k);
          return f == o->userText.end() ? std::string() : f->second;
        };
        it.output = text("akriti.output");
        it.path = text("akriti.path");
        it.index = std::atoi(text("akriti.index").c_str());
        it.name = o->name;
        it.shape = NamedShape{o->shape, o->names};
        i.items.push_back(std::move(it));
      }
    } catch (const std::exception& e) {
      i.problem = e.what();
    }
  }

  void writeLoop() {
    std::unique_lock lock(m);
    while (true) {
      wake.wait(lock, [&] { return stopping || !out.empty(); });
      if (stopping) return;
      Frame f = std::move(out.front());
      out.pop_front();
      auto c = con;
      lock.unlock();
      if (c && !c->write(f)) c->close();
      lock.lock();
    }
  }
};

GrasshopperLink::GrasshopperLink() = default;
GrasshopperLink::~GrasshopperLink() = default;

void GrasshopperLink::start() {
  if (net_) return;
  if (!io::has3dmSupport()) throw std::runtime_error("this build was made without .3dm support, which the link needs");
  net_ = std::make_unique<Net>();
}

void GrasshopperLink::stop() {
  net_.reset();
  documents_.clear();
  clearDefinition();
}

GrasshopperLink::State GrasshopperLink::state() const {
  if (!net_) return State::Off;
  return net_->connected ? State::Connected : State::Waiting;
}

std::string GrasshopperLink::program() const {
  if (state() != State::Connected) return {};
  std::lock_guard lock(net_->m);
  return net_->program;
}

int GrasshopperLink::port() const { return net_ ? net_->listener.port() : 0; }

bool GrasshopperLink::solving() const { return attached_ && state() == State::Connected && (serial_ != applied_ || !dirty_.empty()); }

void GrasshopperLink::clearDefinition() {
  attached_ = false;
  recalled_ = false;
  definition_ = {};
  dirty_.clear();
  sentRevisions_.clear();
  live_.clear();
  notes_.clear();
  values_.clear();
  serial_ = applied_ = 0;
  skipped_ = 0;
  solveMs_ = 0;
}

void GrasshopperLink::documentReplaced() {
  if (attached_ && net_) net_->send({{"type", "unwatch"}, {"id", definition_.id}});
  clearDefinition();
  wantPath_.clear();
  error_.clear();
  seenChange_ = ~std::uint64_t(0);
}

// ---- what the user asks for -----------------------------------------------------------------

void GrasshopperLink::open(const std::string& path) {
  error_.clear();
  if (state() != State::Connected) {
    error_ = "Grasshopper is not connected yet.";
    return;
  }
  wantPath_ = path;
  net_->send({{"type", "open"}, {"path", path}});
}

void GrasshopperLink::attach(const std::string& id) {
  if (!net_) return;
  if (attached_ && definition_.id != id) net_->send({{"type", "unwatch"}, {"id", definition_.id}});
  clearDefinition();
  error_.clear();
  net_->send({{"type", "watch"}, {"id", id}});
}

void GrasshopperLink::detach(Document& doc, bool removeResult) {
  if (attached_ && net_) net_->send({{"type", "unwatch"}, {"id", definition_.id}});
  clearDefinition();
  doc.begin(removeResult ? "Remove Grasshopper result" : "Disconnect Grasshopper");
  for (auto id : doc.objectIds()) {
    auto o = doc.get(id);
    if (!isLive(*o)) continue;
    if (removeResult) {
      doc.remove(id);
    } else {
      Object plain = *o;
      plain.userText.erase(kLiveKey);
      plain.userText.erase(kLivePathKey);
      doc.replace(id, std::move(plain));
    }
  }
  doc.removeNote(kNote);
  doc.commit();
}

GhInput* GrasshopperLink::input(const std::string& idOrName) {
  if (!attached_) return nullptr;
  for (auto& i : definition_.inputs)
    if (i.id == idOrName) return &i;
  for (auto& i : definition_.inputs)
    if (i.name == idOrName) return &i;
  return nullptr;
}

void GrasshopperLink::setNumber(const std::string& id, double v) {
  auto* i = input(id);
  if (!i || !std::isfinite(v)) return;
  if (i->slider) v = std::clamp(v, i->min, std::max(i->min, i->max));
  if (i->kind == GhInput::Kind::Integer) v = std::round(v);
  else if (i->slider) {
    double k = std::pow(10.0, i->decimals);
    v = std::round(v * k) / k;
  }
  if (v == i->value) return;
  i->value = v;
  i->touched = true;
  dirty_.insert(i->id);
}

void GrasshopperLink::setToggle(const std::string& id, bool on) {
  auto* i = input(id);
  if (!i || i->on == on) return;
  i->on = on;
  i->touched = true;
  dirty_.insert(i->id);
}

void GrasshopperLink::setChoice(const std::string& id, int index) {
  auto* i = input(id);
  if (!i || index < 0 || index >= int(i->choices.size()) || i->choice == index) return;
  i->choice = index;
  i->touched = true;
  dirty_.insert(i->id);
}

void GrasshopperLink::setText(const std::string& id, const std::string& text) {
  auto* i = input(id);
  if (!i || i->text == text) return;
  i->text = text;
  i->touched = true;
  dirty_.insert(i->id);
}

std::string GrasshopperLink::setObjects(const Document& doc, const std::string& id, const std::vector<ObjectId>& ids) {
  auto* i = input(id);
  if (!i) return "There is no such input.";
  std::vector<ObjectId> use;
  int live = 0, wrong = 0;
  for (auto o : ids) {
    auto p = doc.get(o);
    if (!p) continue;
    auto k = p->kind();
    if (isLive(*p)) {
      ++live;
    } else if (k == GeomKind::Empty || k == GeomKind::Mesh || p->annotation ||
               (i->accepts == "point" && k != GeomKind::Point) || (i->accepts == "curve" && k != GeomKind::Curve) ||
               (i->accepts == "surface" && k != GeomKind::Surface) ||
               (i->accepts == "polysurface" && k != GeomKind::Surface && k != GeomKind::PolySurface && k != GeomKind::Solid)) {
      ++wrong;
    } else {
      use.push_back(o);
    }
  }
  std::string say;
  if (live) say = "Objects this definition makes cannot also go into it.";
  else if (wrong)
    say = i->name + " takes " +
          (i->accepts == "point"     ? "points"
           : i->accepts == "curve"   ? "curves"
           : i->accepts == "surface" ? "single surfaces"
           : i->accepts == "polysurface" ? "surfaces, polysurfaces and solids"
                                     : "points, curves, surfaces and solids") +
          "; " + std::to_string(wrong) + (wrong == 1 ? " object was" : " objects were") + " left out.";
  if (use.empty() && !ids.empty()) return say;
  i->objects = use;
  sentRevisions_.erase(i->id);
  dirty_.insert(i->id);
  return say;
}

void GrasshopperLink::setShown(const std::string& id, bool shown) {
  if (!attached_ || !net_) return;
  json hidden = json::array();
  for (auto& o : definition_.outputs) {
    if (o.id == id) o.shown = shown;
    if (!o.shown) hidden.push_back(o.id);
  }
  net_->send({{"type", "outputs"}, {"id", definition_.id}, {"hidden", hidden}});
}

void GrasshopperLink::solveAgain() {
  if (attached_ && net_) net_->send({{"type", "solve"}, {"id", definition_.id}});
}

std::vector<ObjectId> GrasshopperLink::bake(Document& doc) {
  std::vector<ObjectId> made;
  Transaction tx(doc, "Bake Grasshopper result");
  for (auto id : doc.objectIds()) {
    auto o = doc.get(id);
    if (!isLive(*o)) continue;
    Object copy = *o;
    copy.id = kNoObject;
    copy.userText.erase(kLiveKey);
    copy.userText.erase(kLivePathKey);
    copy.layer = doc.state().currentLayer;
    copy.color.reset();
    made.push_back(doc.add(std::move(copy)));
  }
  return made;
}

// ---- every frame ------------------------------------------------------------------------------

bool GrasshopperLink::update(Document& doc) {
  if (!net_) return false;
  std::deque<Incoming> in;
  {
    std::lock_guard lock(net_->m);
    in.swap(net_->in);
  }
  bool changed = !in.empty();
  for (auto& m : in) take(m, doc);
  if (!attached_) return changed;
  if (doc.inTransaction()) return changed;

  // Inputs taken from the model follow it.
  if (doc.changeCounter() != seenChange_) {
    for (auto& i : definition_.inputs) {
      if (i.objects.empty()) continue;
      std::map<ObjectId, std::uint64_t> now;
      for (auto id : i.objects)
        if (auto o = doc.get(id)) now[id] = o->revision;
      auto sent = sentRevisions_.find(i.id);
      if (sent == sentRevisions_.end() || sent->second != now) dirty_.insert(i.id);
    }
    // Undo and redo bring back older results; the live ones are put back.
    if (doc.restoreCounter() != seenRestore_ && !live_.empty()) {
      place(doc);
      changed = true;
    }
    seenRestore_ = doc.restoreCounter();
    seenChange_ = doc.changeCounter();
  }
  sendInputs(doc);
  return changed;
}

void GrasshopperLink::sendInputs(const Document& doc) {
  // (No id: the file is being opened again after Rhino was away.)
  if (dirty_.empty() || !net_->connected || definition_.id.empty()) return;
  // One set of inputs at a time; while a slider is dragged through a slow definition, a few a second.
  auto now = Clock::now();
  if (serial_ != applied_ && now - lastSend_ < std::chrono::milliseconds(250)) return;
  json inputs = json::array();
  Document pack;
  bool geometry = false;
  for (auto& id : dirty_) {
    auto* i = input(id);
    if (!i) continue;
    json j = {{"input", i->id}};
    switch (i->kind) {
      case GhInput::Kind::Number:
      case GhInput::Kind::Integer: j["value"] = i->value; break;
      case GhInput::Kind::Toggle: j["on"] = i->on; break;
      case GhInput::Kind::Choice: j["choice"] = i->choice; break;
      case GhInput::Kind::Text: j["text"] = i->text; break;
      case GhInput::Kind::Geometry: {
        auto& sent = sentRevisions_[i->id];
        sent.clear();
        int n = 0;
        for (auto oid : i->objects) {
          auto o = doc.get(oid);
          if (!o) continue;  // deleted: the input goes on with the rest
          sent[oid] = o->revision;
          Object c;
          c.shape = o->shape;
          c.names = o->names;
          c.name = o->name;
          c.userText = {{"akriti.input", i->id}, {"akriti.index", std::to_string(n++)}};
          pack.add(std::move(c));
        }
        // No objects chosen: the definition's own geometry again. Chosen but all deleted: nothing.
        j["geometry"] = !i->objects.empty();
        geometry = geometry || n > 0;
        break;
      }
    }
    inputs.push_back(std::move(j));
  }
  dirty_.clear();
  std::vector<std::uint8_t> bytes;
  if (geometry) {
    try {
      bytes = io::export3dmBytes(pack, {}, kRhinoVersion);
    } catch (const std::exception& e) {
      error_ = e.what();
      return;
    }
  }
  lastSend_ = now;
  net_->send({{"type", "set"}, {"id", definition_.id}, {"serial", ++serial_}, {"inputs", inputs}}, std::move(bytes));
}

void GrasshopperLink::take(Incoming& m, Document& doc) {
  if (m.kind == Incoming::Connected) {
    error_.clear();
    net_->send({{"type", "list"}});
    // Rhino was closed and opened again: pick the same definition up where it was.
    // The file may keep its id, but Grasshopper starts from what is saved in it.
    if (attached_ && !definition_.path.empty()) {
      definition_.id.clear();
      open(definition_.path);
    } else {
      attached_ = false;
    }
    return;
  }
  if (m.kind == Incoming::Disconnected) {
    documents_.clear();
    applied_ = serial_;
    return;
  }
  const std::string type = str(m.body, "type");
  const std::string id = str(m.body, "id");
  if (type == "documents") {
    documents_.clear();
    for (auto& d : list(m.body, "list")) documents_.push_back({str(d, "id"), str(d, "name"), str(d, "path")});
  } else if (type == "error") {
    error_ = str(m.body, "text");
    if (flag(m.body, "open")) wantPath_.clear();
    applied_ = serial_;
  } else if (type == "opened") {
    if (!wantPath_.empty()) {
      wantPath_.clear();
      net_->send({{"type", "watch"}, {"id", id}});
    }
  } else if (type == "definition") {
    bool same = attached_ && (definition_.id == id || (!definition_.path.empty() && definition_.path == str(m.body, "path")));
    bool sameDocument = attached_ && definition_.id == id;
    GhDefinition old = std::move(definition_);
    definition_ = {};
    definition_.id = id;
    definition_.name = str(m.body, "name");
    definition_.path = str(m.body, "path");
    for (auto& i : list(m.body, "inputs")) definition_.inputs.push_back(readInput(i));
    for (auto& o : list(m.body, "outputs"))
      definition_.outputs.push_back({str(o, "id"), str(o, "name"), str(o, "source"), flag(o, "marked"), flag(o, "shown", true),
                                     int(num(o, "count"))});
    for (auto& o : list(m.body, "other"))
      if (o.is_string()) definition_.other.push_back(o.get<std::string>());
    attached_ = true;
    if (same) {
      // Keep what was set here. A value on its way to Grasshopper stays as the user left it.
      for (auto& i : definition_.inputs)
        for (auto& was : old.inputs)
          if (was.id == i.id && was.kind == i.kind) {
            i.objects = was.objects;
            i.touched = was.touched;
            bool ours = sameDocument ? dirty_.count(i.id) > 0 || serial_ != applied_ : was.touched;
            if (ours) {
              i.value = was.value, i.on = was.on, i.text = was.text;
              if (was.choice < int(i.choices.size())) i.choice = was.choice;
            }
            if (!sameDocument && (was.touched || !was.objects.empty())) dirty_.insert(i.id);
          }
      if (!sameDocument) sentRevisions_.clear();
    } else {
      serial_ = applied_ = 0;
      live_.clear();
      notes_.clear();
      values_.clear();
      dirty_.clear();
      sentRevisions_.clear();
    }
    for (auto it = dirty_.begin(); it != dirty_.end();) it = input(*it) ? std::next(it) : dirty_.erase(it);
    if (!recalled_) {
      recalled_ = true;
      if (!same) recall(doc);
    }
    seenChange_ = ~std::uint64_t(0);
  } else if (type == "result" && attached_ && id == definition_.id) {
    applied_ = std::max(applied_, std::uint64_t(std::max(0.0, num(m.body, "applied"))));
    applied_ = std::min(applied_, serial_);
    solveMs_ = num(m.body, "ms");
    skipped_ = m.skipped;
    notes_.clear();
    for (auto& n : list(m.body, "notes")) {
      std::string l = str(n, "level");
      notes_.push_back({l == "error" ? GhNote::Level::Error : l == "warning" ? GhNote::Level::Warning : GhNote::Level::Remark,
                        str(n, "where"), str(n, "text")});
    }
    values_.clear();
    for (auto& v : list(m.body, "values")) {
      GhValue g{str(v, "name"), {}};
      for (auto& l : list(v, "lines"))
        if (l.is_string()) g.lines.push_back(l.get<std::string>());
      values_.push_back(std::move(g));
    }
    for (auto& c : list(m.body, "counts"))
      for (auto& o : definition_.outputs)
        if (o.id == str(c, "id")) o.count = int(num(c, "count"));
    if (!m.problem.empty()) {
      error_ = m.problem;
      return;
    }
    error_.clear();
    live_ = std::move(m.items);
    place(doc);
  } else if (type == "closed" && attached_ && id == definition_.id) {
    // Closed in Grasshopper: the last result stays in the model as it is.
    error_ = definition_.name + " was closed in Grasshopper.";
    applied_ = serial_;
  }
}

// Puts the latest result in the model. Objects keep their ids from one solution to the next, so
// layers, colours and materials given to them stay.
void GrasshopperLink::place(Document& doc) {
  std::map<std::string, ObjectId> have;
  for (auto id : doc.objectIds()) {
    auto o = doc.get(id);
    auto t = o->userText.find(kLiveKey);
    if (t != o->userText.end()) have.emplace(t->second, id);
  }
  std::map<std::string, int> places;
  doc.begin("Grasshopper");
  try {
    LayerId layer = 0;
    bool haveLayer = false;
    for (auto& it : live_) {
      std::string key = it.output + "/" + std::to_string(places[it.output]++);
      auto h = have.find(key);
      if (h != have.end()) {
        auto cur = doc.get(h->second);
        if (!cur->shape.IsEqual(it.shape.shape)) {
          Object o = *cur;
          o.shape = it.shape.shape;
          o.names = it.shape.names;
          o.userText[kLivePathKey] = it.path;
          doc.replace(h->second, std::move(o));
        }
        have.erase(h);
        continue;
      }
      if (!haveLayer) {
        layer = doc.addLayer(kLayer, Color{150, 60, 45});
        haveLayer = true;
      }
      Object o;
      o.shape = it.shape.shape;
      o.names = it.shape.names;
      o.name = it.name;
      o.layer = layer;
      o.userText = {{kLiveKey, key}, {kLivePathKey, it.path}};
      doc.add(std::move(o));
    }
    for (auto& [key, id] : have) doc.remove(id);
    remember(doc);
  } catch (...) {
    doc.rollback();
    throw;
  }
  doc.commitQuiet();
  seenChange_ = doc.changeCounter();
  // Inputs that changed in the same moment are still noticed.
  for (auto& i : definition_.inputs)
    if (!i.objects.empty()) {
      std::map<ObjectId, std::uint64_t> now;
      for (auto id : i.objects)
        if (auto o = doc.get(id)) now[id] = o->revision;
      auto s = sentRevisions_.find(i.id);
      if (s == sentRevisions_.end() || s->second != now) dirty_.insert(i.id);
    }
}

// ---- kept with the model --------------------------------------------------------------------------

void GrasshopperLink::remember(Document& doc) {
  if (definition_.path.empty()) return;
  json j = {{"path", definition_.path}, {"name", definition_.name}, {"inputs", json::object()}};
  for (auto& i : definition_.inputs) {
    if (!i.objects.empty()) j["inputs"][i.id] = {{"objects", i.objects}};
    else if (i.touched) switch (i.kind) {
        case GhInput::Kind::Number:
        case GhInput::Kind::Integer: j["inputs"][i.id] = {{"value", i.value}}; break;
        case GhInput::Kind::Toggle: j["inputs"][i.id] = {{"on", i.on}}; break;
        case GhInput::Kind::Choice: j["inputs"][i.id] = {{"choice", i.choice}}; break;
        case GhInput::Kind::Text: j["inputs"][i.id] = {{"text", i.text}}; break;
        case GhInput::Kind::Geometry: break;
      }
  }
  std::string text = j.dump(-1, ' ', false, json::error_handler_t::replace);
  auto n = doc.state().notes.find(kNote);
  if (n == doc.state().notes.end() || n->second != text) doc.setNote(kNote, text);
}

void GrasshopperLink::recall(const Document& doc) {
  auto n = doc.state().notes.find(kNote);
  if (n == doc.state().notes.end()) return;
  json j = json::parse(n->second, nullptr, false);
  if (!j.is_object() || str(j, "path") != definition_.path || !j.contains("inputs") || !j["inputs"].is_object()) return;
  for (auto& [id, v] : j["inputs"].items()) {
    auto* i = input(id);
    if (!i || !v.is_object()) continue;
    if (i->kind == GhInput::Kind::Geometry) {
      std::vector<ObjectId> ids;
      for (auto& o : list(v, "objects"))
        if (o.is_number_unsigned()) ids.push_back(o.get<ObjectId>());
      if (!ids.empty()) setObjects(doc, id, ids);
      continue;
    }
    i->touched = true;
    if (v.contains("value")) setNumber(id, num(v, "value", i->value));
    if (v.contains("on")) setToggle(id, flag(v, "on"));
    if (v.contains("choice")) setChoice(id, int(num(v, "choice")));
    if (v.contains("text")) setText(id, str(v, "text"));
  }
}

std::string GrasshopperLink::rememberedPath(const Document& doc) {
  auto n = doc.state().notes.find(kNote);
  if (n == doc.state().notes.end()) return {};
  json j = json::parse(n->second, nullptr, false);
  return j.is_object() ? str(j, "path") : std::string();
}

}  // namespace ak::link
