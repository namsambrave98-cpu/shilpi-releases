// The plans of the BIM model, drawn at each floor on a locked layer: Lapin's own plan where it has
// been offered (offerPlan, placePlan), else each storey cut 1200 mm above its floor.
#include <akriti/bim_plans.hpp>

#include <akriti/draft/entity.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/naming.hpp>
#include <akriti/onefile.hpp>
#include <akriti/units.hpp>

#include <BRepAlgoAPI_Section.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRep_Tool.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <mutex>
#include <sstream>

namespace ak::bim {
namespace {

using draft::Entity;
using draft::EType;
using draft::P2;

// ---- reading the DXF ---------------------------------------------------------------------------------------------

struct Tag {
  int code = 0;
  std::string value;
};

double number(const std::string& text, double otherwise) {
  std::istringstream in(text);
  in.imbue(std::locale::classic());
  double d = otherwise;
  return (in >> d) ? d : otherwise;
}

struct Item {
  std::string kind;
  std::vector<Tag> tags;
  const std::string* get(int code) const {
    for (auto& t : tags) {
      if (t.code == 1001) break;  // the extended data repeats the codes
      if (t.code == code) return &t.value;
    }
    return nullptr;
  }
  double num(int code, double otherwise = 0) const {
    const std::string* v = get(code);
    return v ? number(*v, otherwise) : otherwise;
  }
  // "guid=..." and the like, from Lapin's extended data.
  std::string said(const std::string& key) const {
    bool in = false;
    for (auto& t : tags) {
      if (t.code == 1001) in = t.value == "LAPIN";
      else if (in && t.code == 1000 && t.value.compare(0, key.size() + 1, key + "=") == 0) return t.value.substr(key.size() + 1);
    }
    return {};
  }
};

struct Block {
  P2 base;
  std::vector<Item> items;
};

struct Drawing {
  std::vector<Item> items;
  std::map<std::string, Block> blocks;
};

Drawing parse(const std::string& dxf) {
  std::istringstream in(dxf);
  auto line = [&](std::string& s) {
    if (!std::getline(in, s)) return false;
    if (!s.empty() && s.back() == '\r') s.pop_back();
    return true;
  };
  Drawing d;
  std::string section, block, code, value;
  Item item;
  auto finish = [&] {
    if (item.kind.empty()) return;
    if (item.kind == "SECTION") {
      if (const std::string* n = item.get(2)) section = *n;
    } else if (item.kind == "ENDSEC") {
      section.clear();
    } else if (section == "BLOCKS") {
      if (item.kind == "BLOCK") {
        block = item.get(2) ? *item.get(2) : std::string();
        d.blocks[block].base = {item.num(10), item.num(20)};
      } else if (item.kind == "ENDBLK") {
        block.clear();
      } else if (!block.empty()) {
        d.blocks[block].items.push_back(std::move(item));
      }
    } else if (section == "ENTITIES") {
      if (item.num(67) == 0) d.items.push_back(std::move(item));  // 67: on a sheet, not in the plan
    }
    item = {};
  };
  while (line(code) && line(value)) {
    const int c = std::atoi(code.c_str());
    if (c == 0) {
      finish();
      item = {};
      item.kind = value;
    } else if (!item.kind.empty()) {
      item.tags.push_back({c, value});
    }
  }
  finish();
  return d;
}

// Where a block's insert puts what is in it: x' = a x + b y + x, y' = c x + d y + y.
struct Place {
  double a = 1, b = 0, c = 0, d = 1, x = 0, y = 0;
  P2 at(P2 p) const { return {a * p.x + b * p.y + x, c * p.x + d * p.y + y}; }
  P2 along(P2 v) const { return {a * v.x + b * v.y, c * v.x + d * v.y}; }
  bool flips() const { return a * d - b * c < 0; }
  double size() const { return std::hypot(a, c); }
  Place then(const Place& in) const {  // `in` first, then this
    Place r;
    r.a = a * in.a + b * in.c, r.b = a * in.b + b * in.d;
    r.c = c * in.a + d * in.c, r.d = c * in.b + d * in.d;
    const P2 o = at({in.x, in.y});
    r.x = o.x, r.y = o.y;
    return r;
  }
};

constexpr double kDeg = draft::kPi / 180;
constexpr std::size_t kMostCurves = 200000;

struct Out {
  const Drawing& d;
  const double unit;  // model units in a millimetre
  std::vector<PlanCurve> curves;

  void put(const Entity& e, const std::string& element, const std::string& name) {
    static const draft::Tables tables;
    if (curves.size() >= kMostCurves) return;
    TopoDS_Shape s = onefile::shapeOf(e, tables, unit);
    if (!s.IsNull()) curves.push_back({std::move(s), element, name});
  }

  void arc(P2 centre, double r, double from, double to, const Place& p, const std::string& element, const std::string& name) {
    double sweep = draft::norm2pi(to - from);
    if (sweep < 1e-9) sweep = 2 * draft::kPi;
    auto point = [&](double t) { return p.at({centre.x + r * std::cos(t), centre.y + r * std::sin(t)}); };
    Entity e;
    e.v = {{p.at(centre)}};
    e.radius = r * p.size();
    if (sweep >= 2 * draft::kPi - 1e-9) {
      e.type = EType::Circle, e.closed = true;
    } else {
      e.type = EType::Arc;
      const P2 c = e.v[0].p, s = point(from), t = point(from + sweep);
      e.a0 = std::atan2(s.y - c.y, s.x - c.x), e.a1 = std::atan2(t.y - c.y, t.x - c.x);
      if (p.flips()) std::swap(e.a0, e.a1);
    }
    put(e, element, name);
  }

  void add(const Item& i, const Place& p, std::string element, std::string name, int depth) {
    if (const std::string g = i.said("guid"); !g.empty()) element = g, name = i.said("name");
    if (i.kind == "LINE") {
      Entity e;
      e.type = EType::Line;
      e.v = {{p.at({i.num(10), i.num(20)})}, {p.at({i.num(11), i.num(21)})}};
      put(e, element, name);
    } else if (i.kind == "LWPOLYLINE") {
      Entity e;
      e.type = EType::Polyline;
      e.closed = (int(i.num(70)) & 1) != 0;
      P2 v;
      bool have = false;
      double bulge = 0;
      auto flush = [&] {
        if (have) e.v.push_back({p.at(v), p.flips() ? -bulge : bulge});
        have = false, bulge = 0;
      };
      for (auto& t : i.tags) {
        if (t.code == 1001) break;
        if (t.code == 10) flush(), v = {number(t.value, 0), 0}, have = true;
        else if (t.code == 20) v.y = number(t.value, 0);
        else if (t.code == 42) bulge = number(t.value, 0);
      }
      flush();
      put(e, element, name);
    } else if (i.kind == "CIRCLE") {
      arc({i.num(10), i.num(20)}, i.num(40), 0, 2 * draft::kPi, p, element, name);
    } else if (i.kind == "ARC") {
      arc({i.num(10), i.num(20)}, i.num(40), i.num(50) * kDeg, i.num(51) * kDeg, p, element, name);
    } else if (i.kind == "ELLIPSE") {
      Entity e;
      e.type = EType::Ellipse;
      e.v = {{p.at({i.num(10), i.num(20)})}};
      e.major = p.along({i.num(11), i.num(21)});
      e.ratio = i.num(40, 1);
      e.a0 = i.num(41, 0), e.a1 = i.num(42, 2 * draft::kPi);
      if (p.flips()) {
        const double a0 = e.a0;
        e.a0 = 2 * draft::kPi - e.a1, e.a1 = 2 * draft::kPi - a0;
      }
      put(e, element, name);
    } else if (i.kind == "INSERT" && depth < 8) {
      const std::string* block = i.get(2);
      const auto found = block ? d.blocks.find(*block) : d.blocks.end();
      if (found == d.blocks.end()) return;
      const double sx = i.num(41, 1), sy = i.num(42, 1), turn = i.num(50) * kDeg;
      Place in;
      in.a = std::cos(turn) * sx, in.b = -std::sin(turn) * sy;
      in.c = std::sin(turn) * sx, in.d = std::cos(turn) * sy;
      const P2 base = in.along(found->second.base);
      in.x = i.num(10) - base.x, in.y = i.num(20) - base.y;
      const Place both = p.then(in);
      for (auto& inner : found->second.items) add(inner, both, element, name, depth + 1);
    }
  }
};

// ---- showing it ----------------------------------------------------------------------------------------------------

std::mutex gLock;
std::map<std::string, std::string> gOffered;

std::string layerOf(const Storey& s) { return "BIM plan::" + (s.name.empty() ? std::string("Storey") : s.name); }
std::string noteKey(const Storey& s) { return "bim.plan." + s.name; }

// The storey's layer, locked. A new one is on only when asked; one already there stays as the person had it.
LayerId planLayer(Document& doc, const Storey& s, bool onWhenNew) {
  const std::string path = layerOf(s);
  const Layer* was = doc.layerByName(path);
  const bool made = !was;
  const LayerId id = was ? was->id : doc.addLayer(path);
  if (const Layer* l = doc.layer(id)) {
    Layer changed = *l;
    changed.locked = true;
    if (made) changed.visible = onWhenNew;
    if (!(changed == *l)) doc.setLayer(changed);
  }
  return id;
}

void addCurve(Document& doc, const PlanCurve& c, LayerId layer, double height) {
  gp_Trsf up;
  up.SetTranslation(gp_Vec(0, 0, height));
  Object o;
  o.shape = BRepBuilderAPI_Transform(c.shape, up, true).Shape();
  o.names = nameFresh(o.shape, nextTag("bim"));
  o.name = c.name.empty() ? std::string("plan") : c.name;
  o.layer = layer;
  o.locked = 1;
  o.userText[kViewKey] = "1";
  if (!c.element.empty()) o.userText["bim.element"] = c.element;  // as link::kElementKey
  doc.add(std::move(o));
}

// What a plan was drawn from, to tell that it has not changed (the DXF's header carries handles and times).
std::string fingerprint(const std::vector<PlanCurve>& curves) {
  unsigned long long h = 1469598103934665603ull;
  auto mix = [&](long long v) { h = (h ^ static_cast<unsigned long long>(v)) * 1099511628211ull; };
  for (auto& c : curves) {
    for (TopExp_Explorer v(c.shape, TopAbs_VERTEX); v.More(); v.Next()) {
      const gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(v.Current()));
      mix(std::llround(p.X() * 1000)), mix(std::llround(p.Y() * 1000));
    }
    mix(static_cast<long long>(c.shape.ShapeType()));
    for (char ch : c.element) mix(ch);
  }
  return std::to_string(curves.size()) + ":" + std::to_string(h);
}

}  // namespace

std::vector<PlanCurve> readPlanDxf(const std::string& dxf, double mmPerModelUnit) {
  const Drawing d = parse(dxf);
  Out out{d, 1.0 / mmPerModelUnit, {}};
  for (auto& i : d.items) out.add(i, Place{}, "", "", 0);
  return std::move(out.curves);
}

void offerPlan(const std::string& storey, std::string dxf) {
  std::lock_guard<std::mutex> lock(gLock);
  gOffered[storey] = std::move(dxf);
}

bool hasOfferedPlans() {
  std::lock_guard<std::mutex> lock(gLock);
  return !gOffered.empty();
}

void forgetOfferedPlans() {
  std::lock_guard<std::mutex> lock(gLock);
  gOffered.clear();
}

bool placePlan(Document& doc, const Storey& storey, const std::string& dxf) {
  const double mm = units::mm(doc);
  const auto curves = readPlanDxf(dxf, mm);
  if (curves.empty()) return false;
  const std::string now = fingerprint(curves);
  const Layer* was = doc.layerByName(layerOf(storey));
  std::vector<ObjectId> old;
  if (was)
    for (auto& [id, o] : doc.state().objects)
      if (o->layer == was->id && o->userText.count(kViewKey)) old.push_back(id);
  const auto seen = doc.state().notes.find(noteKey(storey));
  if (!old.empty() && seen != doc.state().notes.end() && seen->second == now) return false;

  Transaction tx(doc, "BIM plan");
  for (auto id : old) doc.remove(id);
  bool anyOn = false;
  for (auto& l : doc.state().layers)
    if (l.visible && doc.layerPath(l.id).rfind("BIM plan::", 0) == 0) anyOn = true;
  const LayerId layer = planLayer(doc, storey, !anyOn);
  for (auto& c : curves) addCurve(doc, c, layer, storey.elevation / mm);
  doc.setNote(noteKey(storey), now);
  return true;
}

void showPlans(Document& doc, const TopoDS_Shape& all, const std::vector<Storey>& storeys,
               const std::function<void(const TopoDS_Shape&, LayerId)>& put) {
  std::map<std::string, std::string> offered;
  {
    std::lock_guard<std::mutex> lock(gLock);
    offered.swap(gOffered);
  }
  std::vector<Storey> up = storeys;
  std::sort(up.begin(), up.end(), [](auto& a, auto& b) { return a.elevation < b.elevation; });
  const double mm = units::mm(doc);
  bool lowest = true;
  for (auto& s : up) {
    if (const auto found = offered.find(s.name); found != offered.end()) {
      const auto curves = readPlanDxf(found->second, mm);
      if (!curves.empty()) {
        const LayerId layer = planLayer(doc, s, lowest);
        for (auto& c : curves) addCurve(doc, c, layer, s.elevation / mm);
        doc.setNote(noteKey(s), fingerprint(curves));
        lowest = false;
        continue;
      }
      if (found->second.find("EOF") != std::string::npos) continue;  // read to its end: nothing stands on this floor
    }
    const double cut = 1200.0 / mm;
    BRepAlgoAPI_Section section(all, gp_Pln(gp_Pnt(0, 0, s.elevation / mm + cut), gp_Dir(0, 0, 1)));
    section.Build();
    if (!section.IsDone()) continue;
    gp_Trsf down;
    down.SetTranslation(gp_Vec(0, 0, -cut));
    const TopoDS_Shape lines = BRepBuilderAPI_Transform(section.Shape(), down, true).Shape();
    LayerId layer = 0;
    bool any = false;
    for (TopExp_Explorer e(lines, TopAbs_EDGE); e.More(); e.Next()) {
      if (!any) layer = planLayer(doc, s, lowest), any = true;
      put(e.Current(), layer);
    }
    if (!any) continue;
    doc.removeNote(noteKey(s));
    lowest = false;
  }
}

}  // namespace ak::bim
