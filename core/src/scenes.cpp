// Scenes: see scenes.hpp.
#include <akriti/scenes.hpp>

#include <akriti/clipping.hpp>
#include <akriti/layers.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <set>
#include <sstream>
#include <stdexcept>

namespace ak::scenes {

using nlohmann::json;

namespace {
const std::string kView = "view:", kPlaneNote = "viewplane:", kScene = "scene:", kPicture = "scenepic:", kList = "scenes", kSunNote = "render.sun";

const std::string* note(const Document& d, const std::string& key) {
  const auto it = d.state().notes.find(key);
  return it == d.state().notes.end() ? nullptr : &it->second;
}
json parsed(const std::string* s) {
  if (!s) return json::object();
  auto j = json::parse(*s, nullptr, false);
  return j.is_object() ? j : json::object();
}
std::string lowered(std::string s) {
  for (char& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

constexpr const char* k64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
std::string to64(const std::string& s) {
  std::string out;
  for (std::size_t i = 0; i < s.size(); i += 3) {
    std::uint32_t v = 0;
    const std::size_t n = std::min<std::size_t>(3, s.size() - i);
    for (std::size_t k = 0; k < 3; ++k) v = v << 8 | (k < n ? std::uint8_t(s[i + k]) : 0);
    for (std::size_t k = 0; k < 4; ++k) out += k <= n ? k64[v >> (18 - 6 * k) & 63] : '=';
  }
  return out;
}
std::string from64(const std::string& s) {
  std::string out;
  std::uint32_t v = 0;
  int bits = 0;
  for (char c : s) {
    const auto at = std::string_view(k64).find(c);
    if (at == std::string_view::npos) continue;
    v = v << 6 | std::uint32_t(at), bits += 6;
    if (bits >= 8) bits -= 8, out += char(v >> bits & 255);
  }
  return out;
}

void setOrder(Document& doc, const std::vector<std::string>& order) {
  json j = parsed(note(doc, kList));
  j["order"] = order;
  const std::string text = j.dump();
  if (const auto* was = note(doc, kList); !was || *was != text) doc.setNote(kList, text);
}
void setOrDrop(Document& doc, const std::string& key, const std::string& value) {
  const auto* was = note(doc, key);
  if (value.empty()) {
    if (was) doc.removeNote(key);
  } else if (!was || *was != value) {
    doc.setNote(key, value);
  }
}
}  // namespace

const std::vector<KeepName>& keepNames() {
  static const std::vector<KeepName> all = {
      {kCamera, "Camera", "Camera", "Where the view looks from, and its zoom and lens"},
      {kHidden, "Hidden", "Hidden objects", "Which objects are hidden"},
      {kLayers, "Layers", "Layers on and off", "Which layers are on"},
      {kSections, "Sections", "Clipping planes", "Which clipping planes cut the model"},
      {kLook, "Style", "Display mode", "Shaded, Rendered and so on, with grid, edges, shadows and ground"},
      {kSun, "Sun", "Sun and shadows", "Where the sun stands"},
      {kPlane, "CPlane", "Construction plane", "The view's construction plane"},
  };
  return all;
}
std::string keepText(unsigned keep) {
  std::string s;
  for (auto& k : keepNames())
    if (keep & k.what) s += (s.empty() ? "" : ",") + std::string(k.key);
  return s;
}
std::optional<unsigned> keepFrom(const std::string& text) {
  std::string t = lowered(text);
  for (char& c : t)
    if (c == ',' || c == '+') c = ' ';
  std::istringstream in(t);
  unsigned out = 0;
  for (std::string w; in >> w;) {
    if (w == "all") {
      out = kAll;
      continue;
    }
    const auto& all = keepNames();
    const auto it = std::find_if(all.begin(), all.end(), [&](auto& k) { return lowered(k.key) == w; });
    if (it == all.end()) return std::nullopt;
    out |= it->what;
  }
  return out;
}

std::vector<std::string> names(const Document& doc) {
  std::vector<std::string> left, out;
  for (auto& [k, v] : doc.state().notes)
    if (k.rfind(kView, 0) == 0) left.push_back(k.substr(kView.size()));
  const json j = parsed(note(doc, kList));
  if (const auto it = j.find("order"); it != j.end() && it->is_array())
    for (auto& n : *it) {
      if (!n.is_string()) continue;
      const auto at = std::find(left.begin(), left.end(), n.get<std::string>());
      if (at != left.end()) out.push_back(*at), left.erase(at);
    }
  std::sort(left.begin(), left.end(), layers::naturalLess);   // named views that have never been put in an order
  out.insert(out.end(), left.begin(), left.end());
  return out;
}

std::optional<Scene> get(const Document& doc, const std::string& name) {
  const auto* camera = note(doc, kView + name);
  if (!camera) return std::nullopt;
  Scene s;
  s.name = name, s.camera = *camera;
  if (const auto* p = note(doc, kPlaneNote + name)) s.plane = *p;
  if (const auto* p = note(doc, kPicture + name)) s.picture = from64(*p);
  const auto* rest = note(doc, kScene + name);
  if (!rest) {   // a named view: the camera and nothing else
    s.keep = kCamera;
    return s;
  }
  try {
    const json j = parsed(rest);
    s.keep = j.value("keep", unsigned(kAll)) & kAll, s.about = j.value("about", std::string()), s.play = j.value("play", true);
    s.sun = j.value("sun", std::string());
    if (auto it = j.find("hidden"); it != j.end()) s.hidden = it->get<std::vector<ObjectId>>();
    if (auto it = j.find("cuts"); it != j.end()) s.cuts = it->get<std::vector<ObjectId>>();
    if (auto it = j.find("layers"); it != j.end()) s.layers = it->get<std::map<std::string, bool>>();
    if (auto it = j.find("look"); it != j.end() && it->is_object()) {
      Look k;
      k.mode = it->value("mode", k.mode), k.grid = it->value("grid", true), k.axes = it->value("axes", true), k.edges = it->value("edges", true);
      k.shadows = it->value("shadows", true), k.ground = it->value("ground", true);
      s.look = k;
    }
  } catch (const json::exception&) {   // written by something else: what could be read is used
  }
  return s;
}

std::string freeName(const Document& doc) {
  for (int i = 1;; ++i)
    if (const std::string n = "Scene " + std::to_string(i); !note(doc, kView + n)) return n;
}

void take(const Document& doc, Scene& s) {
  s.hidden.clear(), s.cuts.clear(), s.layers.clear();
  for (auto& [id, o] : doc.state().objects) {
    if (o->space != 0) continue;
    if (o->hidden) s.hidden.push_back(id);
    if (clip::isClippingPlane(*o) && clip::isEnabled(*o)) s.cuts.push_back(id);
  }
  for (auto& l : doc.state().layers) s.layers[doc.layerPath(l.id)] = l.visible;
  const auto* sun = note(doc, kSunNote);
  s.sun = sun ? *sun : std::string();
}

void put(Document& doc, const Scene& s, const std::string& after) {
  if (s.name.empty()) throw std::runtime_error("a scene needs a name");
  if (s.camera.empty()) throw std::runtime_error("a scene needs a view");
  json j = {{"keep", s.keep & kAll}, {"play", s.play}};
  if (!s.about.empty()) j["about"] = s.about;
  if (!s.sun.empty()) j["sun"] = s.sun;
  if (!s.hidden.empty()) j["hidden"] = s.hidden;
  if (!s.cuts.empty()) j["cuts"] = s.cuts;
  if (!s.layers.empty()) j["layers"] = s.layers;
  j["look"] = {{"mode", s.look.mode}, {"grid", s.look.grid}, {"axes", s.look.axes}, {"edges", s.look.edges}, {"shadows", s.look.shadows}, {"ground", s.look.ground}};
  Transaction tx(doc, "Scene");
  auto order = names(doc);
  if (std::find(order.begin(), order.end(), s.name) == order.end()) {
    const auto at = std::find(order.begin(), order.end(), after);
    order.insert(at == order.end() ? at : at + 1, s.name);
  }
  setOrDrop(doc, kView + s.name, s.camera);
  setOrDrop(doc, kPlaneNote + s.name, s.plane);
  setOrDrop(doc, kScene + s.name, j.dump());
  setOrDrop(doc, kPicture + s.name, to64(s.picture));
  setOrder(doc, order);
}

bool apply(Document& doc, const Scene& s, bool quiet) {
  std::vector<std::pair<ObjectId, Object>> changed;
  const std::set<ObjectId> hidden(s.hidden.begin(), s.hidden.end()), cuts(s.cuts.begin(), s.cuts.end());
  for (auto& [id, o] : doc.state().objects) {
    if (o->space != 0) continue;
    const bool hide = s.keep & kHidden ? hidden.count(id) > 0 : bool(o->hidden);
    const bool plane = (s.keep & kSections) && clip::isClippingPlane(*o), cut = cuts.count(id) > 0;
    if (hide == bool(o->hidden) && !(plane && cut != clip::isEnabled(*o))) continue;
    Object n = *o;
    n.hidden = hide ? 1 : 0;
    if (plane) n.userText[clip::kKey] = cut ? "on" : "off";
    changed.push_back({id, std::move(n)});
  }
  std::vector<LayerId> on, off;
  if (s.keep & kLayers)
    for (auto& l : doc.state().layers) {
      const auto it = s.layers.find(doc.layerPath(l.id));
      if (it == s.layers.end() || it->second == l.visible) continue;
      (it->second ? on : off).push_back(l.id);
    }
  // The current layer is always on: when the scene has it off, one that is on becomes the current one.
  std::optional<LayerId> current;
  if (std::find(off.begin(), off.end(), doc.state().currentLayer) != off.end()) {
    for (auto& l : doc.state().layers)
      if (!current && std::find(off.begin(), off.end(), l.id) == off.end() && (l.visible || std::find(on.begin(), on.end(), l.id) != on.end()) && l.parent == kNoLayer) current = l.id;
    if (!current) std::erase(off, doc.state().currentLayer);
  }
  const auto* sun = note(doc, kSunNote);
  const bool sunMoves = (s.keep & kSun) && (sun ? *sun : std::string()) != s.sun;
  if (changed.empty() && on.empty() && off.empty() && !sunMoves) return false;
  doc.begin("Scene " + s.name);
  try {
    for (auto& [id, o] : changed) doc.replace(id, std::move(o));
    if (!on.empty() || !off.empty()) {
      const std::set<LayerId> lit(on.begin(), on.end()), dark(off.begin(), off.end());
      doc.editState("Layers", [&](Document::State& st) {
        for (auto& l : st.layers)
          if (lit.count(l.id)) l.visible = true;
          else if (dark.count(l.id)) l.visible = false;
        if (current) st.currentLayer = *current;
      });
    }
    if (sunMoves) setOrDrop(doc, kSunNote, s.sun);
  } catch (...) {
    doc.rollback();
    throw;
  }
  if (quiet) doc.commitQuiet();
  else doc.commit();
  return true;
}

void rename(Document& doc, const std::string& from, const std::string& to) {
  if (to.empty()) throw std::runtime_error("a scene needs a name");
  if (!note(doc, kView + from)) throw std::runtime_error("there is no scene called " + from);
  if (from == to) return;
  if (note(doc, kView + to)) throw std::runtime_error("there is already a scene called " + to);
  auto order = names(doc);
  std::replace(order.begin(), order.end(), from, to);
  Transaction tx(doc, "Rename scene");
  for (auto& k : {kView, kPlaneNote, kScene, kPicture})
    if (const auto* v = note(doc, k + from)) {
      const std::string text = *v;
      doc.removeNote(k + from), doc.setNote(k + to, text);
    }
  setOrder(doc, order);
}

bool remove(Document& doc, const std::string& name) {
  if (!note(doc, kView + name)) return false;
  auto order = names(doc);
  std::erase(order, name);
  Transaction tx(doc, "Delete scene");
  for (auto& k : {kView, kPlaneNote, kScene, kPicture})
    if (note(doc, k + name)) doc.removeNote(k + name);
  setOrder(doc, order);
  return true;
}

void move(Document& doc, const std::string& name, int to) {
  auto order = names(doc);
  const auto at = std::find(order.begin(), order.end(), name);
  if (at == order.end()) throw std::runtime_error("there is no scene called " + name);
  const int place = std::clamp(to, 0, int(order.size()) - 1);
  if (place == int(at - order.begin())) return;
  order.erase(at), order.insert(order.begin() + place, name);
  Transaction tx(doc, "Move scene");
  setOrder(doc, order);
}

void picture(Document& doc, const std::string& name, const std::string& file) {
  if (note(doc, kView + name)) setOrDrop(doc, kPicture + name, to64(file));
}

std::string beside(const Document& doc, const std::string& name, int step, bool playing) {
  auto all = names(doc);
  if (playing) std::erase_if(all, [&](auto& n) { return n != name && !get(doc, n)->play; });
  if (all.empty()) return {};
  const auto at = std::find(all.begin(), all.end(), name);
  const int n = int(all.size());
  if (at == all.end()) return step < 0 ? all.back() : all.front();
  const std::string next = all[std::size_t(((int(at - all.begin()) + step) % n + n) % n)];
  return playing && next == name && !get(doc, name)->play ? std::string() : next;
}

Pace pace(const Document& doc) {
  Pace p;
  try {
    const json j = parsed(note(doc, kList));
    p.change = std::clamp(j.value("change", p.change), 0.0, 30.0), p.wait = std::clamp(j.value("wait", p.wait), 0.0, 600.0);
  } catch (const json::exception&) {
  }
  return p;
}
void setPace(Document& doc, const Pace& p) {
  if (pace(doc) == p) return;
  json j = parsed(note(doc, kList));
  j["change"] = p.change, j["wait"] = p.wait;
  doc.setNote(kList, j.dump());
}

}  // namespace ak::scenes
