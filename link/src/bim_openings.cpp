// Task G (door and window families): families that cut their opening. See docs/BIM_FAMILIES.md and the plan
// "Design Studio and BIM: how the modes should work together".
#include <akriti/link/bim_openings.hpp>

#include <akriti/blocks.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <set>

namespace ak::link {
namespace {

using json = nlohmann::json;
constexpr const char* kGroupName = "Wall openings";

json execute(LapinEngine& lapin, const std::string& command, json args) {
  return json::parse(lapin.call("doc.execute", json{{"command", command}, {"args", std::move(args)}}.dump()), nullptr, false);
}
json query(LapinEngine& lapin, const std::string& name, json args) {
  return json::parse(lapin.call("doc.query", json{{"name", name}, {"args", std::move(args)}}.dump()), nullptr, false);
}
std::string textOf(const json& j, const char* key) {
  return j.is_object() && j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : std::string();
}

// The corners of each of these elements, in metres.
std::map<std::string, std::vector<Vec3>> bodiesOf(LapinEngine& lapin, const std::vector<std::string>& ids) {
  std::map<std::string, std::vector<Vec3>> out;
  if (ids.empty()) return out;
  const json r = query(lapin, "element.bodies", {{"ids", ids}});
  if (!r.is_object() || !r.contains("elements")) return out;
  for (auto& e : r["elements"])
    for (auto& p : e.value("parts", json::array()))
      for (auto& v : p.value("vertices", json::array()))
        if (v.is_array() && v.size() == 3) out[textOf(e, "id")].push_back({v[0].get<double>(), v[1].get<double>(), v[2].get<double>()});
  return out;
}

// A box along a wall: along it, across it and up.
struct Span {
  double lo[3] = {1e30, 1e30, 1e30}, hi[3] = {-1e30, -1e30, -1e30};
};

struct Wall {
  std::string id;
  double ox = 0, oy = 0, dx = 1, dy = 0;  // the line it was drawn on; the world axes without one
  bool straight = false;
  Span span;
};

Span spanOf(const Wall& w, const std::vector<Vec3>& points) {
  Span s;
  for (const Vec3& p : points) {
    const double x = p.x - w.ox, y = p.y - w.oy;
    const double at[3] = {x * w.dx + y * w.dy, y * w.dx - x * w.dy, p.z};
    for (int i = 0; i < 3; ++i) s.lo[i] = std::min(s.lo[i], at[i]), s.hi[i] = std::max(s.hi[i], at[i]);
  }
  return s;
}

// How much two boxes share; nothing when they only touch.
double shared(const Span& a, const Span& b) {
  double volume = 1;
  for (int i = 0; i < 3; ++i) {
    const double both = std::min(a.hi[i], b.hi[i]) - std::max(a.lo[i], b.lo[i]);
    if (both <= 0.001) return 0;
    volume *= both;
  }
  return volume;
}

bool isWall(const json& node) {
  const std::string type = textOf(node, "type");
  return type == "IfcWall" || type == "IfcWallStandardCase";
}

std::vector<Wall> wallsOf(LapinEngine& lapin, const json& nodes) {
  std::vector<Wall> walls;
  std::vector<std::string> ids;
  for (auto& n : nodes) {
    if (!n.is_object() || !isWall(n)) continue;
    Wall w;
    w.id = textOf(n, "id");
    const json props = n.value("props", json::object());
    const json a = props.value("start", json()), b = props.value("end", json());
    if (a.is_array() && b.is_array() && a.size() >= 2 && b.size() >= 2) {
      const double x = b[0].get<double>() - a[0].get<double>(), y = b[1].get<double>() - a[1].get<double>(), length = std::hypot(x, y);
      if (length > 1e-6) {
        w.ox = a[0].get<double>(), w.oy = a[1].get<double>(), w.dx = x / length, w.dy = y / length;
        w.straight = !props.contains("rise") && !props.contains("bulge");
      }
    }
    ids.push_back(w.id);
    walls.push_back(w);
  }
  const auto bodies = bodiesOf(lapin, ids);
  for (auto& w : walls)
    if (const auto it = bodies.find(w.id); it != bodies.end()) w.span = spanOf(w, it->second);
  return walls;
}

// The group an element stands in (empty: none), and what it has been told to cut.
std::pair<std::string, std::vector<std::string>> cutterState(LapinEngine& lapin, const std::string& id) {
  const json r = query(lapin, "studio.cutters", {{"id", id}});
  std::pair<std::string, std::vector<std::string>> out;
  if (!r.is_object()) return out;
  if (r.contains("assembly")) out.first = textOf(r["assembly"], "id");
  if (r.contains("cutOnly") && r["cutOnly"].is_array())
    for (auto& x : r["cutOnly"])
      if (x.is_string()) out.second.push_back(x.get<std::string>());
  return out;
}

// Ours and left with nothing but walls: they stand on their own again.
void dropEmptyGroups(LapinEngine& lapin) {
  const json groups = query(lapin, "group.list", json::object());
  if (!groups.is_array()) return;
  std::map<std::string, int> walls;
  bool asked = false;
  for (auto& g : groups) {
    if (textOf(g, "name").rfind(kGroupName, 0) != 0) continue;
    if (!asked) {
      for (auto& n : json::parse(lapin.nodes()))
        if (n.is_object() && isWall(n)) ++walls[cutterState(lapin, textOf(n, "id")).first];
      asked = true;
    }
    const std::string id = textOf(g, "id");
    if (g.value("members", 0) == walls[id]) execute(lapin, "group.ungroup", {{"ids", {id}}});
  }
}

std::string groupName(LapinEngine& lapin) {
  std::set<std::string> taken;
  const json groups = query(lapin, "group.list", json::object());
  if (groups.is_array())
    for (auto& g : groups) taken.insert(textOf(g, "name"));
  for (int i = 1;; ++i)
    if (const std::string name = std::string(kGroupName) + " " + std::to_string(i); !taken.count(name)) return name;
}

}  // namespace

bool cutsWalls(const std::string& cls) { return cls == "IfcDoor" || cls == "IfcWindow"; }

bool isOpening(const Document& doc, const Object& member) {
  const Layer* l = doc.layer(member.layer);
  return l && l->name == kOpeningLayer;
}

LayerId openingLayer(Document& doc) {
  if (const Layer* l = doc.layerByName(kOpeningLayer)) return l->id;
  const LayerId id = doc.addLayer(kOpeningLayer);
  Layer off = *doc.layer(id);
  off.visible = false;
  doc.setLayer(off);
  return id;
}

std::vector<Vec3> openingCorners(const Document& doc, const Object& use) {
  std::vector<Vec3> out;
  for (const Object& o : blocks::members(doc, use, true)) {
    if (!isOpening(doc, o)) continue;
    const Triangles t = lapinTriangles(doc, o);
    for (std::size_t i = 0; i + 2 < t.vertices.size(); i += 3)
      out.push_back({t.vertices[i] / 1000.0, t.vertices[i + 1] / 1000.0, t.vertices[i + 2] / 1000.0});
  }
  return out;
}

std::vector<std::string> cutWalls(LapinEngine& lapin, const std::vector<Cut>& cuts) {
  std::vector<std::string> tell;
  if (cuts.empty()) return tell;
  const json nodes = json::parse(lapin.nodes());
  const auto walls = wallsOf(lapin, nodes);
  std::vector<std::string> unplaced;
  for (auto& c : cuts)
    if (c.opening.empty()) unplaced.push_back(c.element);
  const auto own = bodiesOf(lapin, unplaced);
  std::map<std::string, std::string> names;
  for (auto& n : nodes)
    if (n.is_object()) names[textOf(n, "id")] = textOf(n, "name");

  for (const Cut& c : cuts) {
    const std::vector<Vec3>* points = &c.opening;
    if (points->empty()) {
      const auto it = own.find(c.element);
      if (it == own.end()) continue;  // deleted
      points = &it->second;
    }
    const std::string label = names[c.element].empty() ? std::string("A door or window") : names[c.element];
    std::vector<std::pair<double, const Wall*>> hosts;
    for (const Wall& w : walls)
      if (const double v = shared(spanOf(w, *points), w.span); v > 0) hosts.push_back({v, &w});
    std::sort(hosts.begin(), hosts.end(), [](auto& a, auto& b) { return a.first > b.first; });
    if (hosts.empty()) {
      tell.push_back(label + " stands in no wall, so it cuts nothing");
      continue;
    }
    for (auto& [v, w] : hosts) {
      if (c.opening.empty() || !w->straight) continue;
      const Span s = spanOf(*w, c.opening);
      if (s.lo[1] > w->span.lo[1] + 0.001 || s.hi[1] < w->span.hi[1] - 0.001)
        tell.push_back(label + ": the solid that cuts does not reach both faces of the wall; make it deeper (EditFamily)");
    }

    // A cutter cuts only within its group, and an element is in one group at most.
    const auto [mine, only] = cutterState(lapin, c.element);
    std::vector<std::string> groupOf, targets, loose;
    std::string group;
    for (auto& [v, w] : hosts) {
      groupOf.push_back(cutterState(lapin, w->id).first);
      if (group.empty()) group = groupOf.back();
    }
    for (std::size_t i = 0; i < hosts.size(); ++i) {
      if (!groupOf[i].empty() && groupOf[i] != group) {
        tell.push_back(label + ": one of the walls it touches is in another group, so that one is not cut");
        continue;
      }
      targets.push_back(hosts[i].second->id);
      if (groupOf[i].empty()) loose.push_back(hosts[i].second->id);
    }
    if (group.empty()) {
      loose.push_back(c.element);
      execute(lapin, "group.create", {{"ids", loose}, {"name", groupName(lapin)}});
    } else {
      if (mine != group) loose.push_back(c.element);
      if (!loose.empty()) execute(lapin, "group.add", {{"id", group}, {"ids", loose}});
    }
    auto sorted = [](std::vector<std::string> v) {
      std::sort(v.begin(), v.end());
      return v;
    };
    if (sorted(only) != sorted(targets)) execute(lapin, "studio.setCutter", {{"ids", {c.element}}, {"cutOnly", targets}});
  }
  return tell;
}

void listOpenings(LapinEngine& lapin) {
  for (auto& n : json::parse(lapin.nodes()))
    if (n.is_object() && textOf(n, "type") == "LapinSchedule" && textOf(n, "name") == kOpeningSchedule) return;
  // The placed one's own width and height (a family's parameters W and H), which may differ from its type's.
  auto size = [](const char* key, const char* heading) {
    return json{{"field", key}, {"heading", heading}, {"aggregate", "list"}, {"unit", "mm"}, {"decimals", 0}};
  };
  const json fields{{"filter", {{"classes", {"IfcDoor", "IfcWindow"}}}},
                    {"groupBy", {"class", "type", "storey.name"}},
                    {"columns", json::array({size("W", "Width (mm)"), size("H", "Height (mm)")})}};
  execute(lapin, "architecture.createSchedule", {{"kind", "fields"}, {"name", kOpeningSchedule}, {"fields", fields}});
}

void refreshOpenings(LapinEngine& lapin) {
  std::vector<Cut> cuts;
  for (auto& n : json::parse(lapin.nodes())) {
    if (!n.is_object()) continue;
    const json params = n.value("props", json::object()).value("params", json::array());
    for (auto& p : params)
      if (textOf(p, "name") == kFamilyParam || textOf(p, "name") == kOldFamilyParam) cuts.push_back({textOf(n, "id"), {}});
  }
  cutWalls(lapin, cuts);
  dropEmptyGroups(lapin);
}

void registerOpeningSteps() {
  static std::once_flag once;
  std::call_once(once, [] { onBimLeave([](LapinEngine& lapin, Document&) { refreshOpenings(lapin); }); });
}

}  // namespace ak::link
