#include <akriti/draft/db.hpp>
#include <akriti/draft/dims.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/hatch.hpp>
#include <akriti/draft/text.hpp>

#include <algorithm>
#include <set>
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

Xform insertMatrix(const Entity& e, const BlockDef& b) { return Xform::move(e.p()) * Xform::rotate({}, e.rotation) * Xform::scale({}, e.sx, e.sy) * Xform::move(-b.base); }
std::vector<P2> clipPolygon(const Entity& e, const Tables& t) {
  std::vector<P2> q;
  if (e.type != EType::Insert || e.loops.empty() || e.loops[0].size() < 3) return q;
  auto* b = t.block(e.block);
  if (!b) return q;
  const Xform m = insertMatrix(e, *b);
  for (auto& k : e.loops[0]) q.push_back(m(k.p));
  return q;
}
bool fromXref(const std::string& n) { return n.find('|') != std::string::npos; }

namespace {
// Give everything an entity names a new name.
void renamed(Entity& e, const std::function<std::string(const std::string&, char)>& f) {
  e.props.layer = f(e.props.layer, 'l');
  e.props.linetype = f(e.props.linetype, 't');
  if (e.type == EType::Insert || e.type == EType::Dimension) if (!e.block.empty()) e.block = f(e.block, 'b');
  if (e.type == EType::Text || e.type == EType::MText || e.type == EType::AttDef) e.style = f(e.style, 's');
  if (e.type == EType::Dimension || e.type == EType::Leader) e.style = f(e.style, 'd');
}
}  // namespace

void attachDrawing(Tables& t, const std::string& name, const Tables& from, const std::vector<Entity>& es) {
  auto pre = [&](const std::string& n, char kind) {
    if (n.empty() || (kind == 'l' && n == "0") || (kind == 't' && (sameName(n, "ByLayer") || sameName(n, "ByBlock") || sameName(n, "Continuous")))) return n;
    return name + "|" + n;
  };
  for (auto& l : from.layers) {
    LayerDef k = l;
    k.name = pre(l.name, 'l');
    k.linetype = pre(l.linetype, 't');
    if (!t.layer(k.name)) t.layers.push_back(k);
  }
  for (auto& l : from.linetypes) { LinetypeDef k = l; k.name = pre(l.name, 't'); if (!t.linetype(k.name)) t.linetypes.push_back(k); }
  for (auto& l : from.textStyles) { TextStyleDef k = l; k.name = pre(l.name, 's'); if (!t.textStyleDef(k.name)) t.textStyles.push_back(k); }
  for (auto& l : from.dimStyles) {
    DimStyleDef k = l;
    k.name = pre(l.name, 'd');
    k.textStyle = pre(l.textStyle, 's');
    if (std::none_of(t.dimStyles.begin(), t.dimStyles.end(), [&](auto& q) { return sameName(q.name, k.name); })) t.dimStyles.push_back(k);
  }
  for (auto& [n, b] : from.blocks) {
    BlockDef k = *b;
    k.name = pre(b->name, 'b');
    for (auto& e : k.entities) renamed(e, pre), e.handle.clear();
    auto made = std::make_shared<const BlockDef>(std::move(k));   // by itself: the right side runs first and would empty the name
    t.blocks[made->name] = made;
  }
  BlockDef k;
  if (auto* had = t.block(name)) k = *had;
  k.name = k.name.empty() ? name : k.name;
  k.unloaded = false;
  k.units = from.insunits;
  k.entities = es;
  std::erase_if(k.entities, [](auto& e) { return e.type == EType::AttDef || e.type == EType::Viewport; });
  for (auto& e : k.entities) renamed(e, pre), e.handle.clear(), e.space.clear(), e.group.clear(), e.sources.clear();
  auto made = std::make_shared<const BlockDef>(std::move(k));
  t.blocks[made->name] = made;
}

void bindDrawing(Tables& t, std::vector<Entity*> drawn, const std::string& name) {
  const std::string was = name + "|", now = name + "$0$";
  auto f = [&](const std::string& n, char) { return lower(n.substr(0, was.size())) == lower(was) ? now + n.substr(was.size()) : n; };
  for (auto& l : t.layers) l.name = f(l.name, 'l'), l.linetype = f(l.linetype, 't');
  for (auto& l : t.linetypes) l.name = f(l.name, 't');
  for (auto& l : t.textStyles) l.name = f(l.name, 's');
  for (auto& l : t.dimStyles) l.name = f(l.name, 'd'), l.textStyle = f(l.textStyle, 's');
  std::map<std::string, std::shared_ptr<const BlockDef>> all;
  for (auto& [n, b] : t.blocks) {
    BlockDef k = *b;
    k.name = f(k.name, 'b');
    if (sameName(b->name, name)) k.path.clear(), k.overlay = false;
    for (auto& e : k.entities) renamed(e, f);
    auto made = k == *b ? b : std::make_shared<const BlockDef>(std::move(k));
    all[made->name] = made;
  }
  t.blocks = std::move(all);
  for (auto* e : drawn) renamed(*e, f);
}

std::vector<Entity> expand(const Entity& e, const Tables& t, int depth) {
  std::vector<Entity> out;
  if (depth > 16) return out;
  if (e.type == EType::Dimension) {
    // A dimension from a file is shown with the picture that came with it, until it changes.
    auto* b = e.block.empty() ? nullptr : t.block(e.block);
    if (!b || b->entities.empty()) return drawDimension(e, t);
    for (auto& q : b->entities) {
      Entity c = q;
      if (c.props.layer == "0") c.props.layer = e.props.layer;
      if (sameName(c.props.layer, "Defpoints")) continue;
      if (c.props.color == kByBlock && !c.props.trueColor) c.props.color = e.props.color, c.props.trueColor = e.props.trueColor;
      if (sameName(c.props.linetype, "ByBlock")) c.props.linetype = e.props.linetype;
      if (c.props.lineweight == kLwByBlock) c.props.lineweight = e.props.lineweight;
      if (c.type == EType::Insert) {
        auto sub = expand(c, t, depth + 1);
        out.insert(out.end(), std::make_move_iterator(sub.begin()), std::make_move_iterator(sub.end()));
      } else out.push_back(std::move(c));
    }
    return out;
  }
  if (e.type == EType::Leader) return drawLeader(e, t);
  if (e.type != EType::Insert) return out;
  auto* b = t.block(e.block);
  if (!b) return out;
  const Xform m = insertMatrix(e, *b);
  out.reserve(b->entities.size() + e.attribs.size());
  for (auto& q : b->entities) {
    if (q.type == EType::AttDef) continue;
    if (q.type == EType::Dimension && !q.block.empty()) {
      Entity w = q;
      if (w.props.layer == "0") w.props.layer = e.props.layer;
      if (w.props.color == kByBlock && !w.props.trueColor) w.props.color = e.props.color, w.props.trueColor = e.props.trueColor;
      for (auto& p : expand(w, t, depth + 1)) { transform(p, m); out.push_back(std::move(p)); }
      continue;
    }
    Entity c = q;
    transform(c, m);
    // Objects on layer 0 take the insert's layer; ByBlock takes its properties.
    if (c.props.layer == "0") c.props.layer = e.props.layer;
    if (c.props.color == kByBlock && !c.props.trueColor) c.props.color = e.props.color, c.props.trueColor = e.props.trueColor;
    if (sameName(c.props.linetype, "ByBlock")) c.props.linetype = e.props.linetype;
    if (c.props.lineweight == kLwByBlock) c.props.lineweight = e.props.lineweight;
    // A clipped block inside stays whole here, so whoever draws it can cut it.
    if ((c.type == EType::Insert && c.loops.empty()) || c.type == EType::Dimension || c.type == EType::Leader) {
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
    if (depth < 16) for (auto& q : expand(e, t, depth)) if (q.type != EType::XLine && q.type != EType::Ray) b.add(boundsIn(q, t, depth + 1));
    if (!b.valid()) for (auto& q : e.v) b.add(q.p);
    if (auto cut = clipPolygon(e, t); !cut.empty()) {
      Box2 c;
      for (P2 p : cut) c.add(p);
      b.lo = {std::max(b.lo.x, c.lo.x), std::max(b.lo.y, c.lo.y)};
      b.hi = {std::min(b.hi.x, c.hi.x), std::min(b.hi.y, c.hi.y)};
      if (!b.valid() || b.lo.y > b.hi.y) b = c;
    }
    return b;
  }
  if (e.type == EType::XLine || e.type == EType::Ray) {
    Box2 b;
    b.lo = {-1e300, -1e300};
    b.hi = {1e300, 1e300};
    return b;
  }
  if (e.type == EType::Text || e.type == EType::MText || e.type == EType::AttDef) {
    auto l = layoutText(e, t);
    Box2 b;
    for (P2 p : {l.box.lo, P2{l.box.hi.x, l.box.lo.y}, l.box.hi, P2{l.box.lo.x, l.box.hi.y}}) b.add(l.place(p));
    return b;
  }
  return bounds(e);
}

// How far each part of a block reaches, kept until the drawing's tables change.
static const std::vector<Box2>& reaches(const BlockDef& b, const Tables& t, int depth) {
  static std::uint64_t stamp = 0;
  static std::unordered_map<const BlockDef*, std::vector<Box2>> kept;
  static std::vector<Box2> now[18];
  auto fill = [&](std::vector<Box2>& out) { out.clear(); out.reserve(b.entities.size()); for (auto& q : b.entities) out.push_back(boundsIn(q, t, depth + 1)); };
  if (!t.stamp) { std::vector<Box2> one; fill(one); return now[std::min(depth, 17)] = std::move(one); }
  if (stamp != t.stamp) kept.clear(), stamp = t.stamp;
  auto i = kept.find(&b);
  if (i == kept.end()) { std::vector<Box2> one; fill(one); i = kept.emplace(&b, std::move(one)).first; }
  return i->second;
}
void partsIn(const Entity& e, const Tables& t, const Box2& area, const std::function<void(const Entity&)>& each, int depth) {
  if (depth > 16) return;
  auto* b = e.type == EType::Insert ? t.block(e.block) : nullptr;
  if (!b || e.sx == 0 || e.sy == 0) {
    if (e.type == EType::Insert || e.type == EType::Dimension || e.type == EType::Leader) for (auto& q : expand(e, t, depth)) each(q);
    else each(e);
    return;
  }
  if (auto cut = clipPolygon(e, t); !cut.empty()) {
    Box2 c;
    for (P2 p : cut) c.add(p);
    if (!c.overlaps(area)) return;
  }
  const Xform m = insertMatrix(e, *b);
  const Xform back = Xform::move(b->base) * Xform::scale({}, 1 / e.sx, 1 / e.sy) * Xform::rotate({}, -e.rotation) * Xform::move(-e.p());
  Box2 in;
  for (P2 p : {area.lo, P2{area.hi.x, area.lo.y}, area.hi, P2{area.lo.x, area.hi.y}}) in.add(back(p));
  in = in.grown(1e-9 * (1 + dist(in.lo, in.hi)));
  const auto& r = reaches(*b, t, depth);
  std::vector<std::size_t> hit;                          // first the list: going deeper can move the boxes
  for (std::size_t i = 0; i < r.size() && i < b->entities.size(); ++i) if (r[i].overlaps(in)) hit.push_back(i);
  for (std::size_t i : hit) {
    if (b->entities[i].type == EType::AttDef) continue;
    if (b->entities[i].type == EType::Dimension && !b->entities[i].block.empty()) { for (auto& p : expand(b->entities[i], t, depth + 1)) { transform(p, m); each(p); } continue; }
    Entity q = b->entities[i];
    transform(q, m);
    if (q.type == EType::Insert || q.type == EType::Dimension || q.type == EType::Leader) partsIn(q, t, area, each, depth + 1);
    else each(q);
  }
  for (auto& a : e.attribs) if (!a.value.empty()) each(makeText(a.pos, a.value, a.height, a.rotation));
}

double pickDistance(const Entity& e, const Tables& t, P2 p, double limit) {
  if (e.type == EType::Insert || e.type == EType::Dimension || e.type == EType::Leader) {
    double d = 1e300;
    if (auto cut = clipPolygon(e, t); !cut.empty() && !insidePolygon(cut, p)) return d;
    if (limit < 1e299) { Box2 near; near.add(p); partsIn(e, t, near.grown(limit), [&](const Entity& q) { d = std::min(d, pickDistance(q, t, p, limit)); }); }
    else for (auto& q : expand(e, t)) d = std::min(d, pickDistance(q, t, p));
    if (d > 1e299) for (auto& q : e.v) d = std::min(d, dist(q.p, p));
    return d;
  }
  if (e.type == EType::Text || e.type == EType::MText || e.type == EType::AttDef) {
    auto l = layoutText(e, t);
    P2 q = Xform::rotate({}, -e.rotation)(p - e.p());
    return std::hypot(std::max({l.box.lo.x - q.x, 0.0, q.x - l.box.hi.x}), std::max({l.box.lo.y - q.y, 0.0, q.y - l.box.hi.y}));
  }
  if (e.type == EType::Image) {                          // by its edge, as a picture often lies behind everything
    auto q = imageOutline(e);
    double d = 1e300;
    for (std::size_t i = 0; i < q.size(); ++i) d = std::min(d, distanceTo(makeLine(q[i], q[(i + 1) % q.size()]), p));
    return d;
  }
  if (e.type == EType::Viewport && !e.loops.empty()) {
    auto q = viewportOutline(e);
    double d = 1e300;
    for (std::size_t i = 0; i < q.size(); ++i) d = std::min(d, distanceTo(makeLine(q[i], q[(i + 1) % q.size()]), p));
    return d;
  }
  if (e.type == EType::Viewport) {
    double dx = std::fabs(p.x - e.p().x) - e.sx / 2, dy = std::fabs(p.y - e.p().y) - e.sy / 2;
    return dx > 0 || dy > 0 ? std::hypot(std::max(dx, 0.0), std::max(dy, 0.0)) : std::min(-dx, -dy);
  }
  // A hatch or filled shape is picked on its area, but gives way to lines (see Session::pickAt).
  return distanceTo(e, p);
}

std::optional<BlockDef> openBlock(const Db& db) {
  const OpenBlock& o = db.tables().open;
  const BlockDef* was = o ? db.tables().block(o.name) : nullptr;
  if (!was) return std::nullopt;
  BlockDef b = *was;
  b.entities.clear();
  const Xform back = Xform::move(b.base) * Xform::scale({}, 1 / o.sx, 1 / o.sy) * Xform::rotate({}, -o.rotation) * Xform::move(-o.at);
  for (Id i : db.order()) if (const Entity& q = *db.get(i); q.group == kOpenBlock) {
    Entity e = q;
    e.group.clear(), e.sources.clear(), e.space.clear();
    transform(e, back);
    b.entities.push_back(std::move(e));
  }
  return b;
}

bool Db::visible(Id id) const {
  auto* e = get(id);
  if (!e || away(id)) return false;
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
  auto look = [&](Id id) {
    if (away(id)) return;
    auto [i, fresh] = seen.try_emplace(get(id)->props.layer, true);
    if (fresh) i->second = visible(id);
    if (i->second) out.push_back(id);
  };
  if (std::vector<Id> found; lookUp(b, found)) {
    for (Id id : found) look(id);
  } else if (auto* all = boxes()) {
    for (auto& [q, id] : *all)
      if (q.overlaps(b)) look(id);
  } else {
    for (Id id : order())
      if (box(id).overlaps(b)) look(id);
  }
  return out;
}

const std::vector<std::pair<Box2, Id>>* MemDb::boxes() const {
  // While a command is changing things one after the other, gathering them each time would cost more.
  if (boxesAt_ != change_ || boxesIn_ != space) {
    if (recording_ && boxesAsked_ != change_) {
      boxesAsked_ = change_;
      return nullptr;
    }
    const auto& ids = order();
    boxes_.clear();
    boxes_.reserve(ids.size());
    for (Id id : ids) boxes_.push_back({box(id), id});
    boxesAt_ = change_, boxesIn_ = space;
  }
  return &boxes_;
}

bool MemDb::lookUp(const Box2& b, std::vector<Id>& out) const {
  constexpr std::size_t kLarge = 4000;    // looked through one by one in a few hundredths of a millisecond
  constexpr unsigned kOften = 24;         // making the tree takes as long as looking some seventy times
  Finder& f = finder_;
  if (f.made && (f.space != space || f.changed.size() > std::max<std::size_t>(2000, f.ids.size() / 16))) forgetFinder();
  if (!f.made) {
    const auto& ids = order();
    if (ids.size() < kLarge || ++f.asked < kOften || ids.size() >= kNew) return false;
    std::vector<Box2> all;
    all.reserve(ids.size());
    for (auto& [id, i] : items_) i.seat = kNew;
    for (Id id : ids) items_.find(id)->second.seat = std::uint32_t(all.size()), all.push_back(box(id));
    f.tree.build(all);
    f.ids = ids, f.space = space, f.made = true;
  }
  std::vector<std::uint32_t> at;
  f.tree.find(b, at);
  std::sort(at.begin(), at.end());
  std::vector<std::pair<std::uint32_t, Id>> late;   // what changed since, by its place; new things come last, as they were added
  for (Id id : f.changed) {
    const auto i = items_.find(id);
    if (i != items_.end() && i->second.e->space == space && box(id).overlaps(b)) late.push_back({i->second.seat, id});
  }
  std::sort(late.begin(), late.end());
  auto next = late.begin();
  for (std::uint32_t k : at) {
    const Id id = f.ids[k];
    if (f.changed.count(id) || !box(id).overlaps(b)) continue;
    for (; next != late.end() && next->first < k; ++next) out.push_back(next->second);
    out.push_back(id);
  }
  for (; next != late.end(); ++next) out.push_back(next->second);
  return true;
}

std::vector<Id> Db::withGroups(const std::vector<Id>& ids) const {
  std::set<std::string> g;
  for (Id i : ids) if (auto* e = get(i); e && !e->group.empty() && e->group != kOpenBlock) g.insert(e->group);
  if (g.empty()) return ids;
  std::vector<Id> out = ids;
  std::set<Id> have(ids.begin(), ids.end());
  for (Id i : order()) if (auto* e = get(i); !e->group.empty() && g.count(e->group) && visible(i) && have.insert(i).second) out.push_back(i);
  return out;
}

const Entity* MemDb::get(Id id) const {
  auto i = items_.find(id);
  return i == items_.end() ? nullptr : i->second.e.get();
}
std::uint64_t MemDb::rev(Id id) const {
  auto i = items_.find(id);
  return i == items_.end() ? 0 : i->second.rev;
}
void MemDb::put(Id id, Ptr e) {
  ++change_;
  if (finder_.made) finder_.changed.insert(id);
  if (!e) return void(items_.erase(id));
  auto [i, fresh] = items_.try_emplace(id);
  if (fresh && id + 1 != next_) forgetFinder();   // back again, and not at the end
  i->second.e = std::move(e), i->second.rev = change_, i->second.box.reset();
}
void MemDb::note(Id id) {
  if (!recording_) return;
  auto i = items_.find(id);
  before_.try_emplace(id, i == items_.end() ? nullptr : i->second.e);
}
void MemDb::compact() const {
  if (gone_.empty()) return;
  for (auto& [n, o] : orders_) {
    bool any = false;
    for (Id i : *o) if (gone_.count(i)) { any = true; break; }
    if (!any) continue;
    auto c = std::make_shared<std::vector<Id>>();
    c->reserve(o->size());
    for (Id i : *o) if (!gone_.count(i)) c->push_back(i);
    o = std::move(c);
  }
  gone_.clear();
}
std::vector<Id>& MemDb::own(const std::string& sp) {
  compact();
  auto& o = orders_[sp];
  if (!o) o = std::make_shared<std::vector<Id>>();
  else if (o.use_count() > 1) o = std::make_shared<std::vector<Id>>(*o);
  return *o;
}
const std::vector<Id>& MemDb::orderOf(const std::string& sp) const {
  compact();
  static const std::vector<Id> none;
  auto i = orders_.find(sp);
  return i == orders_.end() ? none : *i->second;
}
const std::vector<Id>& MemDb::order() const { return orderOf(space); }
void MemDb::setOrder(std::vector<Id> ids) { own(space) = std::move(ids); ++change_; forgetFinder(); }
Id MemDb::add(Entity e) {
  Id id = next_++;
  note(id);
  if (e.space.empty()) e.space = space;
  if (recording_ && e.type == EType::Dimension) e.block.clear();
  if (recording_ && !asGiven) e.lift = 0;
  if (recording_ && !asGiven) e.handle.clear();                      // a copy is a new object to the file it came from
  std::string sp = e.space;
  put(id, std::make_shared<const Entity>(std::move(e)));
  own(sp).push_back(id);
  return id;
}
void MemDb::set(Id id, Entity e) {
  auto i = items_.find(id);
  if (i == items_.end()) return;
  note(id);
  e.space = i->second.e->space;
  if (e.type == EType::Dimension && !e.block.empty()) {   // its picture holds only while nothing but layer and colour change
    Entity a = *i->second.e;
    a.props = e.props;
    a.handle = e.handle;
    a.group = e.group;
    if (!(a == e)) e.block.clear();
  }
  put(id, std::make_shared<const Entity>(std::move(e)));
}
void MemDb::setHandle(Id id, const std::string& h) {
  auto i = items_.find(id);
  if (i == items_.end() || i->second.e->handle == h) return;
  Entity e = *i->second.e;
  e.handle = h;
  i->second.e = std::make_shared<const Entity>(std::move(e));
}
void MemDb::erase(Id id) {
  if (!items_.count(id)) return;
  note(id);
  put(id, nullptr);
  gone_.insert(id);
}
// New dimension style settings redraw the dimensions that use them.
void MemDb::dropPictures(const Tables& was, const Tables& is) {
  std::vector<std::string> changed;
  auto look = [&](const std::string& style) {
    const DimStyleDef &a = was.dimStyleDef(style), &b = is.dimStyleDef(style);
    auto *x = was.textStyleDef(a.textStyle), *y = is.textStyleDef(b.textStyle);
    return !(a == b) || !(x ? y && *x == *y : !y);
  };
  for (auto& s : was.dimStyles) if (look(s.name)) changed.push_back(s.name);
  if (changed.empty()) return;
  std::vector<Id> ids;
  for (auto& [id, i] : items_)
    if (i.e->type == EType::Dimension && !i.e->block.empty())
      for (auto& n : changed) if (sameName(n, i.e->style)) { ids.push_back(id); break; }
  for (Id id : ids) {
    note(id);
    Entity e = *items_[id].e;
    e.block.clear();
    put(id, std::make_shared<const Entity>(std::move(e)));
  }
}
void MemDb::setTables(Tables t) {
  if (recording_) dropPictures(*tables_, t);
  static std::uint64_t stamps = 0;
  t.stamp = ++stamps;
  tables_ = std::make_shared<const Tables>(std::move(t));
  ++change_;
  ++tablesRev_;
  for (auto& [id, i] : items_) {
    auto ty = i.e->type;
    if (ty == EType::Insert || ty == EType::Dimension || ty == EType::Leader || ty == EType::Text || ty == EType::MText || ty == EType::AttDef) i.box.reset();
  }
  forgetFinder();
}
const Box2& MemDb::box(Id id) const {
  auto i = items_.find(id);
  static const Box2 none;
  if (i == items_.end()) return none;
  if (!i->second.box) i->second.box = boundsIn(*i->second.e, tables());
  return *i->second.box;
}
void MemDb::begin(const std::string& label) {
  if (recording_) { ++nested_; return; }
  compact();
  now_ = {};
  now_.label = label;
  now_.o0 = orders_;
  now_.t0 = tables_;
  before_.clear();
  copies.clear();
  recording_ = true;
}
static bool sameShape(Entity a, const Entity& b) {
  a.props = b.props, a.handle = b.handle, a.group = b.group;
  return a == b;
}
// Hatches that belong to the objects around them are filled again when those change.
void MemDb::followBoundaries() {
  std::vector<Id> changed, fresh, hatches;
  for (auto& [id, was] : before_) {
    auto i = items_.find(id);
    const Ptr is = i == items_.end() ? nullptr : i->second.e;
    if (was == is) continue;
    changed.push_back(id);
    if (!was && is) fresh.push_back(id);
  }
  if (changed.empty()) return;
  for (auto& [id, i] : items_) if (i.e->type == EType::Hatch && !i.e->sources.empty()) hatches.push_back(id);
  if (hatches.empty()) return;
  std::sort(changed.begin(), changed.end());
  auto touched = [&](Id i) { return std::binary_search(changed.begin(), changed.end(), i); };
  auto was = [&](Id i) -> const Entity* { auto k = before_.find(i); return k == before_.end() ? get(i) : k->second.get(); };
  for (Id id : hatches) {
    Entity h = *get(id);
    const Entity* old = was(id);
    if (!old) {                                            // new: drawn just now, or a copy, which belongs to the copied objects
      if (boundarySources(*this, h.loops, &h.sources.get()).size() == h.sources.size()) continue;
      h.sources = boundarySources(*this, h.loops, &fresh);
      set(id, h);
      continue;
    }
    if (h.sources != old->sources) continue;               // the command saw to it
    const bool moved = std::any_of(h.sources.begin(), h.sources.end(), [&](Id i) { return touched(i) && (!was(i) || !get(i) || !(sameShape(*was(i), *get(i)))); });
    if (!moved) {
      if (h.loops != old->loops) h.sources.clear(), set(id, h);   // taken away from its edge
      continue;
    }
    Entity k = h;
    k.loops = old->loops;
    if (auto l = refill(*this, k, was)) h.loops = std::move(*l);
    else h.sources.clear();
    if (!(h == *get(id))) set(id, h);
  }
}
void MemDb::commit() {
  if (!recording_) return;
  if (nested_) { --nested_; compact(); return; }
  notice.clear();
  followConstraints();
  followBoundaries();
  followFields();
  compact();
  recording_ = false;
  for (auto& [id, was] : before_) {
    auto i = items_.find(id);
    Ptr is = i == items_.end() ? nullptr : i->second.e;
    if (was != is) now_.items.push_back({id, {was, is}});
  }
  before_.clear();
  now_.o1 = orders_;
  now_.t1 = tables_;
  if (now_.items.empty() && now_.o0 == now_.o1 && now_.t0 == now_.t1) return;
  undo_.push_back(std::move(now_));
  if (undo_.size() > 300) undo_.erase(undo_.begin());
  redo_.clear();
}
void MemDb::rollback() {
  if (!recording_) return;
  if (nested_) { --nested_; compact(); return; }
  recording_ = false;
  for (auto& [id, was] : before_) put(id, was);
  before_.clear();
  gone_.clear();
  if (orders_ != now_.o0) forgetFinder();
  orders_ = now_.o0;
  if (tables_ != now_.t0) tables_ = now_.t0, ++tablesRev_;
  ++change_;
}
void MemDb::apply(const Step& s, bool fwd) {
  compact();
  for (auto& [id, p] : s.items) put(id, fwd ? p.second : p.first);
  if (const auto& to = fwd ? s.o1 : s.o0; orders_ != to) forgetFinder(), orders_ = to;
  auto& t = fwd ? s.t1 : s.t0;
  if (tables_ != t) {
    Tables copy = *t;
    setTables(std::move(copy));
    tables_ = t;
  }
  ++change_;
}
bool MemDb::undo() {
  if (undo_.empty() || recording_) return false;
  apply(undo_.back(), false);
  redo_.push_back(std::move(undo_.back()));
  undo_.pop_back();
  return true;
}
bool MemDb::redo() {
  if (redo_.empty() || recording_) return false;
  apply(redo_.back(), true);
  undo_.push_back(std::move(redo_.back()));
  redo_.pop_back();
  return true;
}

std::vector<std::pair<std::string, std::string>> dropUnused(Tables& t, const Db& db, const std::string& only) {
  std::vector<std::pair<std::string, std::string>> gone;
  for (bool more = true; more;) {
    more = false;
    std::set<std::string> layers{lower(t.current.layer), "0", "defpoints"}, lts{"continuous", "bylayer", "byblock", lower(t.current.linetype)}, blocks, dims{lower(t.dimStyle), lower(t.leaderStyle)}, texts{lower(t.textStyle)};
    auto use = [&](const Entity& e) {
      layers.insert(lower(e.props.layer));
      lts.insert(lower(e.props.linetype));
      if (e.type == EType::Insert) blocks.insert(lower(e.block));
      if (e.type == EType::Dimension || e.type == EType::Leader) dims.insert(lower(e.style));
      if (e.type == EType::Text || e.type == EType::MText || e.type == EType::AttDef) texts.insert(lower(e.style));
    };
    if (auto* m = dynamic_cast<const MemDb*>(&db)) {
      for (Id i : m->orderOf("")) use(*db.get(i));
      for (auto& l : t.layouts) for (Id i : m->orderOf(l.name)) use(*db.get(i));
    }
    for (Id i : db.order()) use(*db.get(i));
    for (auto& [n, b] : t.blocks) for (auto& e : b->entities) use(e);
    for (auto& d : t.dimStyles) texts.insert(lower(d.textStyle));
    for (auto& m : t.mlineStyles) for (auto& l : m.lines) lts.insert(lower(l.linetype));
    auto drop = [&](auto& v, const std::set<std::string>& used, const char* what) {
      if (!only.empty() && only != what) return;
      for (auto i = v.begin(); i != v.end();)
        if (!used.count(lower(i->name)) && v.size() > 1) gone.emplace_back(what, i->name), i = v.erase(i), more = true;
        else ++i;
    };
    if (only.empty() || only == "block")
      for (auto i = t.blocks.begin(); i != t.blocks.end();)
        if (blocks.count(lower(i->first))) ++i;
        else gone.emplace_back("block", i->second->name.empty() ? i->first : i->second->name), i = t.blocks.erase(i), more = true;
    drop(t.layers, layers, "layer");
    for (auto& l : t.layers) lts.insert(lower(l.linetype));
    drop(t.linetypes, lts, "linetype");
    drop(t.dimStyles, dims, "dimension style");
    drop(t.textStyles, texts, "text style");
  }
  return gone;
}

}  // namespace ak::draft
