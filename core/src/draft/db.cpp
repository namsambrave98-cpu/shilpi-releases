#include <akriti/draft/db.hpp>
#include <akriti/draft/dims.hpp>
#include <akriti/draft/geom2d.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace ak::draft {

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  return s;
}
bool sameName(const std::string& a, const std::string& b) {
  return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

std::vector<LinetypeDef> standardLinetypes(bool metric) {
  // Simple dash patterns under the names drawings use. Lengths are Akriti's own choice, in inches, times 25.4 for metric.
  double k = metric ? 25.4 : 1;
  std::vector<LinetypeDef> t{
      {"Continuous", "Solid line", {}},
      {"DASHED", "Dashed", {0.5, -0.25}},
      {"DASHED2", "Dashed, half size", {0.25, -0.125}},
      {"DASHEDX2", "Dashed, double size", {1, -0.5}},
      {"HIDDEN", "Hidden edges", {0.25, -0.125}},
      {"HIDDEN2", "Hidden edges, half size", {0.125, -0.0625}},
      {"HIDDENX2", "Hidden edges, double size", {0.5, -0.25}},
      {"CENTER", "Centre line", {1.25, -0.25, 0.25, -0.25}},
      {"CENTER2", "Centre line, half size", {0.75, -0.125, 0.125, -0.125}},
      {"CENTERX2", "Centre line, double size", {2.5, -0.5, 0.5, -0.5}},
      {"DASHDOT", "Dash dot", {0.5, -0.25, 0, -0.25}},
      {"DOT", "Dots", {0, -0.25}},
      {"PHANTOM", "Phantom", {1.25, -0.25, 0.25, -0.25, 0.25, -0.25}},
      {"DIVIDE", "Dash dot dot", {0.5, -0.25, 0, -0.25, 0, -0.25}},
      {"BORDER", "Border", {0.5, -0.25, 0.5, -0.25, 0, -0.25}}};
  for (auto& l : t) for (auto& d : l.dashes) d *= k;
  return t;
}

Tables::Tables() : linetypes{LinetypeDef{}} { current.layer = "0"; }
LayerDef* Tables::layer(const std::string& n) {
  for (auto& l : layers) if (sameName(l.name, n)) return &l;
  return nullptr;
}
const LayerDef* Tables::layer(const std::string& n) const { return const_cast<Tables*>(this)->layer(n); }
const LinetypeDef* Tables::linetype(const std::string& n) const {
  for (auto& l : linetypes) if (sameName(l.name, n)) return &l;
  return nullptr;
}
const TextStyleDef* Tables::textStyleDef(const std::string& n) const {
  for (auto& l : textStyles) if (sameName(l.name, n)) return &l;
  return nullptr;
}
const DimStyleDef& Tables::dimStyleDef(const std::string& n) const {
  for (auto& l : dimStyles) if (sameName(l.name, n)) return l;
  static const DimStyleDef d;
  return dimStyles.empty() ? d : dimStyles.front();
}
const BlockDef* Tables::block(const std::string& n) const {
  auto i = blocks.find(n);
  if (i != blocks.end()) return i->second.get();
  for (auto& [k, b] : blocks) if (sameName(k, n)) return b.get();
  return nullptr;
}

std::uint32_t indexColor(int i) {
  static const std::uint32_t base[10] = {0, 0xFF0000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0000FF, 0xFF00FF, 0xFFFFFF, 0x808080, 0xC0C0C0};
  if (i >= 0 && i < 10) return base[i];
  if (i >= 250 && i <= 255) {
    static const int g[6] = {51, 91, 132, 173, 214, 255};
    std::uint32_t v = std::uint32_t(g[i - 250]);
    return v << 16 | v << 8 | v;
  }
  if (i < 10 || i > 255) return 0xFFFFFF;
  static const double val[5] = {255, 165, 127, 76, 38};
  double h = (i - 10) / 10 * 15.0 / 60, V = val[(i % 10) / 2], S = i % 2 ? 0.5 : 1;
  int k = int(h) % 6;
  double f = h - int(h), p = V * (1 - S), q = V * (1 - S * f), t = V * (1 - S * (1 - f));
  double r = k == 0 || k == 5 ? V : k == 1 ? q : k == 4 ? t : p, g = k == 1 || k == 2 ? V : k == 0 ? t : k == 3 ? q : p, b = k == 3 || k == 4 ? V : k == 2 ? t : k == 5 ? q : p;
  return std::uint32_t(r) << 16 | std::uint32_t(g) << 8 | std::uint32_t(b);
}

static const char* kColorNames[8] = {"ByBlock", "red", "yellow", "green", "cyan", "blue", "magenta", "white"};
std::string colorName(const Props& p) {
  char b[32];
  if (p.trueColor) {
    std::snprintf(b, sizeof b, "%d,%d,%d", int(*p.trueColor >> 16 & 255), int(*p.trueColor >> 8 & 255), int(*p.trueColor & 255));
    return b;
  }
  if (p.color == kByLayer) return "ByLayer";
  if (p.color >= 0 && p.color < 8) return kColorNames[p.color];
  return std::to_string(p.color);
}
bool parseColor(const std::string& s, int& index, std::optional<std::uint32_t>& rgb) {
  std::string t = lower(s);
  if (t == "bylayer") { index = kByLayer; rgb.reset(); return true; }
  for (int i = 0; i < 8; ++i) if (t == lower(kColorNames[i])) { index = i; rgb.reset(); return true; }
  int r, g, b;
  if (std::sscanf(t.c_str(), "%d,%d,%d", &r, &g, &b) == 3 && r >= 0 && g >= 0 && b >= 0 && r < 256 && g < 256 && b < 256) {
    index = 7;
    rgb = std::uint32_t(r) << 16 | std::uint32_t(g) << 8 | std::uint32_t(b);
    return true;
  }
  char* e = nullptr;
  long v = std::strtol(t.c_str(), &e, 10);
  if (e == t.c_str() || *e || v < 1 || v > 255) return false;
  index = int(v);
  rgb.reset();
  return true;
}

// ---- contents ------------------------------------------------------------------------------

std::vector<Entity> expand(const Entity& e, const Tables& t, int depth) {
  std::vector<Entity> out;
  if (depth > 16) return out;
  if (e.type == EType::Dimension) return drawDimension(e, t);
  if (e.type == EType::Leader) return drawLeader(e, t);
  if (e.type != EType::Insert) return out;
  auto* b = t.block(e.block);
  if (!b) return out;
  Xform m = Xform::move(e.p()) * Xform::rotate({}, e.rotation) * Xform::scale({}, e.sx, e.sy) * Xform::move(-b->base);
  out.reserve(b->entities.size() + e.attribs.size());
  for (auto& q : b->entities) {
    if (q.type == EType::AttDef) continue;
    Entity c = q;
    transform(c, m);
    // Objects on layer 0 take the insert's layer; ByBlock takes its properties.
    if (c.props.layer == "0") c.props.layer = e.props.layer;
    if (c.props.color == kByBlock && !c.props.trueColor) c.props.color = e.props.color, c.props.trueColor = e.props.trueColor;
    if (sameName(c.props.linetype, "ByBlock")) c.props.linetype = e.props.linetype;
    if (c.props.lineweight == kLwByBlock) c.props.lineweight = e.props.lineweight;
    if (c.type == EType::Insert || c.type == EType::Dimension || c.type == EType::Leader) {
      auto sub = expand(c, t, depth + 1);
      out.insert(out.end(), std::make_move_iterator(sub.begin()), std::make_move_iterator(sub.end()));
    } else out.push_back(std::move(c));
  }
  for (auto& a : e.attribs) {
    if (a.value.empty()) continue;
    Entity x = makeText(a.pos, a.value, a.height, a.rotation);
    x.props = e.props;
    out.push_back(x);
  }
  return out;
}

Box2 boundsIn(const Entity& e, const Tables& t, int depth) {
  if (e.type == EType::Insert || e.type == EType::Dimension || e.type == EType::Leader) {
    Box2 b;
    if (depth < 16) for (auto& q : expand(e, t, depth)) if (q.type != EType::XLine && q.type != EType::Ray) b.add(bounds(q));
    if (!b.valid()) for (auto& q : e.v) b.add(q.p);
    return b;
  }
  if (e.type == EType::XLine || e.type == EType::Ray) {
    Box2 b;
    b.lo = {-1e300, -1e300};
    b.hi = {1e300, 1e300};
    return b;
  }
  return bounds(e);
}

double pickDistance(const Entity& e, const Tables& t, P2 p) {
  if (e.type == EType::Insert || e.type == EType::Dimension || e.type == EType::Leader) {
    double d = 1e300;
    for (auto& q : expand(e, t)) d = std::min(d, distanceTo(q, p));
    if (d > 1e299) for (auto& q : e.v) d = std::min(d, dist(q.p, p));
    return d;
  }
  // A hatch or filled shape is picked on its area, but gives way to lines (see Session::pickAt).
  return distanceTo(e, p);
}

bool Db::visible(Id id) const {
  auto* e = get(id);
  if (!e || hidden.count(id)) return false;
  auto* l = tables().layer(e->props.layer);
  return !l || (l->on && !l->frozen);
}
bool Db::editable(Id id) const {
  auto* e = get(id);
  if (!e || !visible(id)) return false;
  auto* l = tables().layer(e->props.layer);
  return !l || !l->locked;
}
std::vector<Id> Db::inBox(const Box2& b) const {
  std::vector<Id> out;
  std::map<std::string, bool> seen;
  for (Id id : order())
    if (box(id).overlaps(b)) {
      if (hidden.count(id)) continue;
      auto [i, fresh] = seen.try_emplace(get(id)->props.layer, true);
      if (fresh) i->second = visible(id);
      if (i->second) out.push_back(id);
    }
  return out;
}

std::vector<Id> Db::withGroups(const std::vector<Id>& ids) const {
  std::set<std::string> g;
  for (Id i : ids) if (auto* e = get(i); e && !e->group.empty()) g.insert(e->group);
  if (g.empty()) return ids;
  std::vector<Id> out = ids;
  std::set<Id> have(ids.begin(), ids.end());
  for (Id i : order()) if (auto* e = get(i); !e->group.empty() && g.count(e->group) && visible(i) && have.insert(i).second) out.push_back(i);
  return out;
}

const Entity* MemDb::get(Id id) const {
  auto i = s_.items.find(id);
  return i == s_.items.end() ? nullptr : i->second.e.get();
}
Id MemDb::add(Entity e) {
  Id id = next_++;
  s_.items[id] = {std::make_shared<const Entity>(std::move(e)), {}};
  s_.order.push_back(id);
  return id;
}
void MemDb::set(Id id, Entity e) {
  auto i = s_.items.find(id);
  if (i != s_.items.end()) i->second = {std::make_shared<const Entity>(std::move(e)), {}};
}
void MemDb::erase(Id id) {
  if (s_.items.erase(id)) std::erase(s_.order, id);
}
const Box2& MemDb::box(Id id) const {
  auto i = s_.items.find(id);
  static const Box2 none;
  if (i == s_.items.end()) return none;
  if (!i->second.box) i->second.box = boundsIn(*i->second.e, tables());
  return *i->second.box;
}
void MemDb::commit() {
  undo_.push_back(start_);
  redo_.clear();
}
bool MemDb::undo() {
  if (undo_.empty()) return false;
  redo_.push_back(s_);
  s_ = undo_.back();
  undo_.pop_back();
  return true;
}
bool MemDb::redo() {
  if (redo_.empty()) return false;
  undo_.push_back(s_);
  s_ = redo_.back();
  redo_.pop_back();
  return true;
}

}  // namespace ak::draft
