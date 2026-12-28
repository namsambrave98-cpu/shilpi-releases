#include <akriti/bim_view.hpp>

#include <akriti/bim.hpp>
#include <akriti/bim_plans.hpp>
#include <akriti/io.hpp>
#include <akriti/naming.hpp>
#include <akriti/units.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <sstream>

namespace ak::bim {
namespace {

// On every plan line: the storeys it was cut for.
constexpr const char* kPlanKey = "bim.plan";

// Element id to floor name, as the engine said for the showModel to come.
std::map<std::string, std::string>& knownFloors() {
  static std::map<std::string, std::string> floors;
  return floors;
}

std::string textOf(const Object& o, const char* key) {
  const auto it = o.userText.find(key);
  return it == o.userText.end() ? std::string() : it->second;
}

// What a solid shows, equal for an element that was exported again unchanged: its corners, the
// middle of each edge and face (to a hundredth of a millimetre), its name, class and colour.
std::string lookOf(const Object& o, double mm) {
  std::vector<std::array<long long, 3>> points;
  auto add = [&](const gp_Pnt& p) {
    points.push_back({std::llround(p.X() * mm * 100), std::llround(p.Y() * mm * 100), std::llround(p.Z() * mm * 100)});
  };
  TopTools_IndexedMapOfShape vertices, edges, faces;
  TopExp::MapShapes(o.shape, TopAbs_VERTEX, vertices);
  TopExp::MapShapes(o.shape, TopAbs_EDGE, edges);
  TopExp::MapShapes(o.shape, TopAbs_FACE, faces);
  for (int i = 1; i <= vertices.Extent(); ++i) add(BRep_Tool::Pnt(TopoDS::Vertex(vertices(i))));
  for (int i = 1; i <= edges.Extent(); ++i) {
    const TopoDS_Edge edge = TopoDS::Edge(edges(i));
    if (BRep_Tool::Degenerated(edge)) continue;
    const BRepAdaptor_Curve c(edge);
    add(c.Value((c.FirstParameter() + c.LastParameter()) / 2));
  }
  for (int i = 1; i <= faces.Extent(); ++i) {
    const TopoDS_Face face = TopoDS::Face(faces(i));
    double u1 = 0, u2 = 0, v1 = 0, v2 = 0;
    BRepTools::UVBounds(face, u1, u2, v1, v2);
    add(BRepAdaptor_Surface(face).Value((u1 + u2) / 2, (v1 + v2) / 2));
  }
  std::sort(points.begin(), points.end());
  std::ostringstream out;
  out << o.name << '\n' << textOf(o, kViewClassKey) << '\n';
  if (o.color) out << int(o.color->r) << ',' << int(o.color->g) << ',' << int(o.color->b);
  out << '\n' << faces.Extent() << ' ' << edges.Extent() << '\n';
  for (auto& p : points) out << p[0] << ' ' << p[1] << ' ' << p[2] << ';';
  return out.str();
}

Bnd_Box boxOf(const std::vector<ObjectPtr>& solids) {
  Bnd_Box box;
  for (auto& o : solids) BRepBndLib::AddOptimal(o->shape, box, Standard_False, Standard_False);
  return box;
}

bool sameBox(const Bnd_Box& a, const Bnd_Box& b, double within) {
  if (a.IsVoid() || b.IsVoid()) return false;
  double p[6], q[6];
  a.Get(p[0], p[1], p[2], p[3], p[4], p[5]);
  b.Get(q[0], q[1], q[2], q[3], q[4], q[5]);
  for (int i = 0; i < 6; ++i)
    if (std::abs(p[i] - q[i]) > within) return false;
  return true;
}

// The highest storey not above the element; a slab hangs below its floor, so its top says which.
std::string floorByHeight(const std::vector<Storey>& storeys, const std::vector<ObjectPtr>& solids, double mm) {
  const Bnd_Box box = boxOf(solids);
  if (box.IsVoid() || storeys.empty()) return {};
  double x0, y0, z0, x1, y1, z1;
  box.Get(x0, y0, z0, x1, y1, z1);
  const double z = (textOf(*solids.front(), kViewClassKey) == "IfcSlab" ? z1 : z0) * mm + 100.0;
  const Storey *best = nullptr, *lowest = &storeys.front();
  for (auto& s : storeys) {
    if (s.elevation < lowest->elevation) lowest = &s;
    if (s.elevation <= z && (!best || s.elevation > best->elevation)) best = &s;
  }
  return (best ? best : lowest)->name;
}

// One list of floors for both sides: the model's storeys become Design Studio's levels too. A level of the
// same name takes the storey's height; a height that already has a level gets no second one.
void addLevels(Document& doc, const std::vector<Storey>& storeys) {
  for (auto& s : storeys) {
    if (s.name.empty()) continue;
    const bool none = !doc.state().notes.count("akriti.levels");  // only the unnamed default
    bool named = false, there = false;
    double was = 0;
    for (auto& l : levels(doc)) {
      if (l.name == s.name) named = true, was = l.elevation;
      if (std::abs(l.elevation - s.elevation) < 10.0) there = true;
    }
    if (named ? std::abs(was - s.elevation) >= 1.0 || none : none || !there) setLevel(doc, s.name, s.elevation);
  }
}

}  // namespace

int showModel(Document& doc, const std::string& stepPath, const std::vector<Storey>& storeys) {
  Document scratch;
  scratch.setUnits(doc.state().units);  // so the millimetre file arrives at its real size
  if (!stepPath.empty()) io::importFile(scratch, stepPath);
  const double mm = units::mm(doc);

  // The model's solids, element by element (a file that names no elements: each solid by itself).
  std::vector<std::vector<ObjectPtr>> elements;
  std::map<std::string, std::size_t> at;
  for (auto& [id, o] : scratch.state().objects) {
    const std::string element = textOf(*o, kViewElementKey);
    if (element.empty()) {
      elements.push_back({o});
      continue;
    }
    const auto [where, added] = at.emplace(element, elements.size());
    if (added) elements.push_back({});
    elements[where->second].push_back(o);
  }

  Transaction tx(doc, "BIM view");
  // What shows the model now, and Design Studio's own objects that were sent to it and are on show.
  std::map<std::string, std::vector<ObjectId>> shown;
  std::map<std::string, ObjectPtr> originals;
  std::vector<ObjectId> plans;
  std::string cutFor;
  for (auto& [id, o] : doc.state().objects) {
    const std::string element = textOf(*o, kViewElementKey);
    if (!o->userText.count(kViewKey)) {
      // One edited in 3D stands for its element even while hidden: hiding it must not bring up a locked copy.
      if (!element.empty() && textOf(*o, "bim.source") == std::to_string(id) && (textOf(*o, "bim.owner") == "shilpi" || doc.isVisible(*o)))
        originals[element] = o;
    } else if (o->userText.count(kPlanKey) || o->kind() == GeomKind::Curve) {
      plans.push_back(id);
      cutFor = textOf(*o, kPlanKey);
    } else {
      shown[element].push_back(id);
    }
  }

  auto put = [&](Object o, LayerId layer) {
    o.id = kNoObject;
    o.names = nameFresh(o.shape, nextTag("bim"));
    o.layer = layer;
    o.userText[kViewKey] = "1";
    doc.add(std::move(o));
  };

  TopoDS_Compound all;
  BRep_Builder build;
  build.MakeCompound(all);
  bool changed = false;
  int solids = 0;
  for (auto& group : elements) {
    for (auto& o : group) build.Add(all, o->shape);
    const std::string element = textOf(*group.front(), kViewElementKey);
    if (const auto own = originals.find(element); !element.empty() && own != originals.end()) {
      // Shown already: a shape is Design Studio's to edit, and a BIM element as long as it still fills the same space.
      if (textOf(*own->second, "bim.owner") == "shilpi" || sameBox(boxOf({own->second}), boxOf(group), 5.0 / mm)) continue;
    }
    solids += int(group.size());
    std::vector<ObjectId>& old = shown[element];
    const auto known = knownFloors().find(element);
    std::string floor = known != knownFloors().end() ? known->second : std::string();

    // The objects of this element that are as they should be, matched by what they show.
    std::vector<std::pair<std::string, ObjectId>> have;
    for (auto id : old) have.emplace_back(lookOf(*doc.get(id), mm), id);
    std::vector<ObjectPtr> fresh;
    std::vector<ObjectId> kept;
    for (auto& o : group) {
      const std::string look = lookOf(*o, mm);
      const auto same = std::find_if(have.begin(), have.end(), [&](const auto& h) { return h.first == look; });
      if (same == have.end()) {
        fresh.push_back(o);
      } else {
        kept.push_back(same->second);
        have.erase(same);
      }
    }
    for (auto id : kept) old.erase(std::find(old.begin(), old.end(), id));
    // With no ids, what is left over may belong to the next solid; it is removed only at the end.
    if (floor.empty() && fresh.empty() && !kept.empty()) {
      const std::string had = textOf(*doc.get(kept.front()), kViewFloorKey);
      if (std::any_of(storeys.begin(), storeys.end(), [&](const Storey& s) { return s.name == had; })) floor = had;
    }
    if (floor.empty()) floor = floorByHeight(storeys, group, mm);
    const std::string together = "BIM " + element;
    auto belong = [&](Object& o) {
      o.userText[kViewFloorKey] = floor;
      if (element.empty()) return;
      // An element of several solids (a wall's layers) is picked whole.
      o.groups.erase(std::remove(o.groups.begin(), o.groups.end(), together), o.groups.end());
      if (group.size() > 1) o.groups.push_back(together);
    };
    for (auto id : kept) {
      Object o = *doc.get(id);
      const auto groups = o.groups;
      const std::string was = textOf(o, kViewFloorKey);
      belong(o);
      if (was != floor || groups != o.groups) doc.replace(id, std::move(o));
    }
    for (auto& now : fresh) {
      changed = true;
      if (!element.empty() && !old.empty()) {
        // Changed in BIM: the same object takes the new shape, so what was picked stays picked.
        const ObjectId id = old.front();
        old.erase(old.begin());
        Object o = *doc.get(id);
        o.shape = now->shape;
        o.names = nameFresh(o.shape, nextTag("bim"));
        o.faceMaterials.clear();
        o.name = now->name;
        o.color = now->color;
        o.userText[kViewClassKey] = textOf(*now, kViewClassKey);
        belong(o);
        doc.replace(id, std::move(o));
      } else {
        Object o = *now;
        belong(o);
        put(std::move(o), doc.addLayer("BIM"));
      }
    }
  }
  for (auto& [element, ids] : shown)
    for (auto id : ids) doc.remove(id), changed = true;

  addLevels(doc, storeys);
  knownFloors().clear();

  // The plans are cut again only when a solid or a storey changed, or Lapin's own have been offered
  // (what changed them in BIM need not have changed a solid).
  std::ostringstream key;
  key << "cut:";
  for (auto& s : storeys) key << s.name << '@' << s.elevation << ';';
  const std::string cut = key.str();
  if (changed || cutFor != cut || hasOfferedPlans() || (elements.empty() && !plans.empty())) {
    for (auto id : plans) doc.remove(id);
    if (!elements.empty())
      showPlans(doc, all, storeys, [&](const TopoDS_Shape& edge, LayerId layer) {
        Object o;
        o.shape = edge;
        o.name = "plan";
        o.locked = 1;
        o.userText[kPlanKey] = cut;
        put(std::move(o), layer);
      });
  }
  forgetOfferedPlans();  // they were for this showing: never for a later one, or another file
  return solids;
}

void setFloors(Document& doc, const std::string& nodes, bool next) {
  using json = nlohmann::json;
  const json all = json::parse(nodes, nullptr, false);
  if (!all.is_array()) return;
  auto text = [](const json& n, const char* k) { return n.contains(k) && n[k].is_string() ? n[k].get<std::string>() : std::string(); };
  std::map<std::string, std::string> storeys;
  for (auto& n : all)
    if (n.is_object() && text(n, "type") == "IfcBuildingStorey") storeys[text(n, "id")] = text(n, "name");
  std::map<std::string, std::string> floors;
  for (auto& n : all)
    if (n.is_object())
      if (const auto s = storeys.find(text(n, "storeyId")); s != storeys.end() && !text(n, "id").empty()) floors[text(n, "id")] = s->second;
  knownFloors() = next ? floors : std::map<std::string, std::string>();

  std::vector<std::pair<ObjectId, std::string>> moved;
  for (auto& [id, o] : doc.state().objects) {
    if (!o->userText.count(kViewKey)) continue;
    const auto f = floors.find(textOf(*o, kViewElementKey));
    if (f != floors.end() && f->second != textOf(*o, kViewFloorKey)) moved.emplace_back(id, f->second);
  }
  if (moved.empty()) return;
  Transaction tx(doc, "BIM floors");
  for (auto& [id, floor] : moved) {
    Object o = *doc.get(id);
    o.userText[kViewFloorKey] = floor;
    doc.replace(id, std::move(o));
  }
}

}  // namespace ak::bim
