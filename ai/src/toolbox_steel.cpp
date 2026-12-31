// The `steel` script family: what a script (an AI's or a person's) reads of the Structural model, and
// the pictures of its drawings. What changes the model goes through the Structural commands, so
// that it undoes, is checked and asks before writing files like any other command.
#include "toolbox_impl.hpp"

#include <akriti/layouts.hpp>
#include <akriti/parts/section.hpp>
#include <akriti/pictures.hpp>
#include <akriti/steel/handles.hpp>
#include <akriti/steel/assembly.hpp>
#include <akriti/steel/commands.hpp>
#include <akriti/steel/component.hpp>
#include <akriti/steel/drawing.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/numbering.hpp>
#include <akriti/steel/report.hpp>
#include <akriti/steel/steel.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>

namespace ak::ai::detail {
namespace {

std::string plainer(const std::string& s) { return plainText(s, 200); }

ObjectId idOf(const Document& d, const json& j) {
  const std::string ref = j.is_object() && j.contains("$o") ? j["$o"].get<std::string>() : j.is_string() ? j.get<std::string>() : "#" + j.dump();
  return refObject(refOf(d, ref));
}

json jointJson(const Document& d, ObjectId id) {
  const steel::JointData& j = *steel::entityOf(d, id)->as<steel::JointData>();
  json out{{"id", refText(id)},
           {"component", j.number},
           {"name", j.name},
           {"state", j.state == steel::JointData::Ok ? "Ok" : j.state == steel::JointData::Problem ? "Problem" : "Failed"}};
  json notes = json::array(), inputs = json::array(), made = json::array(), values = json::object();
  for (const auto& n : j.notes) notes.push_back(plainer(n));
  for (ObjectId in : j.inputs) inputs.push_back(refText(in));
  for (ObjectId x : steel::steelObjects(d))
    if (steel::entityOf(d, x)->owner == id) made.push_back(refText(x));
  for (const auto& [k, v] : j.values) values[k] = plainer(v);
  if (!notes.empty()) out["notes"] = notes;
  out["inputs"] = inputs;
  out["made"] = made;
  if (!values.empty()) out["settings"] = values;
  return out;
}

json objectJson(const Document& d, ObjectId id, const std::map<ObjectId, steel::Marks>& marks) {
  const steel::Entity* e = steel::entityOf(d, id);
  if (!e) throw ToolError(refText(id) + " is not a steel object");
  if (e->as<steel::JointData>()) return jointJson(d, id);
  json out{{"id", refText(id)}};
  out["kind"] = e->as<steel::PartData>() ? "part" : e->as<steel::BoltData>() ? "bolts" : e->as<steel::WeldData>() ? "weld"
                : e->as<steel::GridData>() ? "grid" : "line";
  for (const auto& [k, v] : steel::properties(*e)) out[k] = plainer(v);
  if (const auto* p = e->as<steel::PartData>()) {
    out["length_mm"] = std::round(steel::cutLength(*e));
    out["weight_kg"] = std::round(steel::weightOf(*e) * 10) / 10;
    out["holes"] = e->holes.size();
    json pts = json::array();
    for (const Vec3& q : p->points) pts.push_back(vec(q));
    out["points"] = pts;
    if (const auto m = marks.find(id); m != marks.end()) out["mark"] = m->second.shownPart(), out["assembly"] = m->second.shownAssembly();
  }
  if (e->as<steel::BoltData>()) out["bolts"] = e->boltAt.size(), out["length_mm"] = e->boltLength, out["grip_mm"] = std::round(e->grip * 10) / 10;
  if (e->owner != kNoObject) out["component"] = refText(e->owner);
  return out;
}

// '*' stands for any run of characters.
bool like(const std::string& text, const std::string& pattern) {
  const std::string t = lower(text), p = lower(pattern);
  std::size_t i = 0, j = 0, star = std::string::npos, back = 0;
  while (i < t.size()) {
    if (j < p.size() && (p[j] == t[i])) ++i, ++j;
    else if (j < p.size() && p[j] == '*') star = j++, back = i;
    else if (star != std::string::npos) j = star + 1, i = ++back;
    else return false;
  }
  while (j < p.size() && p[j] == '*') ++j;
  return j == p.size();
}

json drawingsJson(const Document& d) {
  json out = json::array();
  for (const auto& r : steel::project(d).drawings) {
    out.push_back({{"number", r.id},
                   {"type", std::string(1, r.type)},
                   {"mark", r.mark},
                   {"name", plainer(r.name)},
                   {"state", steel::drawingState(d, r)},
                   {"issued", r.issued},
                   {"revision", plainer(r.revision)}});
  }
  return out;
}

json checkJson(const Document& d) {
  json out = json::array();
  int unnumbered = 0;
  for (const auto& [id, m] : steel::marks(d))
    if (!m.partCurrent || !m.assemblyCurrent) ++unnumbered;
  if (unnumbered) out.push_back({{"problem", std::to_string(unnumbered) + " part(s) have no up to date mark"}, {"fix", "steel.number()"}});
  for (ObjectId id : steel::steelObjects(d)) {
    const steel::Entity& e = *steel::entityOf(d, id);
    if (const auto* j = e.as<steel::JointData>(); j && j->state != steel::JointData::Ok) {
      json notes = json::array();
      for (const auto& n : j->notes) notes.push_back(plainer(n));
      out.push_back({{"problem", "component " + std::to_string(j->number) + (j->state == steel::JointData::Failed ? " failed" : " needs checking")},
                     {"object", refText(id)},
                     {"notes", notes}});
    }
    if (e.as<steel::BoltData>() && e.boltAt.empty()) out.push_back({{"problem", "a bolt group bolts nothing"}, {"object", refText(id)}});
  }
  for (const auto& r : steel::project(d).drawings)
    if (const std::string s = steel::drawingState(d, r); s != "Up to date")
      out.push_back({{"problem", "drawing " + r.mark + ": " + lower(s)}, {"fix", "steel.draw('" + std::string(1, r.type) + "')"}});
  return out;
}

}  // namespace

json steelQuery(Document& d, const std::string& what, const json& a) {
  if (what == "get") return objectJson(d, idOf(d, a.at("object")), steel::marks(d));
  if (what == "handles") {
    json out = json::array();
    for (const steel::Grip& g : steel::handlesOf(*steel::entityOf(d, idOf(d, a.at("object"))), true))
      out.push_back({{"name", g.name}, {"at", {g.at.x, g.at.y, g.at.z}}});
    return out;
  }
  if (what == "parts") {
    const auto marks = steel::marks(d);
    const std::string profile = str(a, "profile"), type = lower(str(a, "type")), mark = str(a, "mark"), material = str(a, "material");
    const int phase = int(number(a, "phase", 0, 0, 1e9));
    json out = json::array();
    for (ObjectId id : steel::partIds(d)) {
      const steel::Entity& e = *steel::entityOf(d, id);
      const auto& p = *e.as<steel::PartData>();
      if (!profile.empty() && !like(p.profile, profile)) continue;
      if (!type.empty() && lower(p.type) != type) continue;
      if (!material.empty() && !like(p.material, material)) continue;
      if (phase && e.phase != phase) continue;
      const auto m = marks.find(id);
      if (!mark.empty() && (m == marks.end() || (m->second.part != mark && m->second.assembly != mark))) continue;
      json row{{"id", refText(id)}, {"type", plainer(p.type)}, {"profile", plainer(p.profile)}, {"material", plainer(p.material)},
               {"length_mm", std::round(steel::cutLength(e))}, {"weight_kg", std::round(steel::weightOf(e) * 10) / 10}};
      if (m != marks.end() && !m->second.part.empty()) row["mark"] = m->second.shownPart(), row["assembly"] = m->second.shownAssembly();
      out.push_back(row);
    }
    return out;
  }
  if (what == "joints") {
    json out = json::array();
    for (ObjectId id : steel::steelObjects(d))
      if (steel::entityOf(d, id)->as<steel::JointData>()) out.push_back(jointJson(d, id));
    return out;
  }
  if (what == "assemblies") {
    const auto marks = steel::marks(d);
    json out = json::array();
    for (const auto& g : steel::assemblies(d)) {
      json parts = json::array();
      for (ObjectId id : g.parts) parts.push_back(refText(id));
      const auto m = marks.find(g.main);
      out.push_back({{"main", refText(g.main)}, {"parts", parts}, {"mark", m == marks.end() ? "(?)" : m->second.shownAssembly()}});
    }
    return out;
  }
  if (what == "components") {
    const std::string words = str(a, "words");
    json out = json::array();
    std::vector<const steel::ComponentDef*> found;
    if (words.empty())
      for (const auto& c : steel::components()) found.push_back(&c);
    else found = steel::findComponents(words);
    for (const auto* c : found) out.push_back({{"number", c->number}, {"name", c->name}, {"group", c->group}, {"picks", c->picks}});
    return out;
  }
  if (what == "component") {
    const int n = int(number(a, "number", 0, 0, 1e9));
    const steel::ComponentDef* c = steel::componentByNumber(n);
    if (!c) throw ToolError("There is no component " + std::to_string(n) + ". steel.components() lists them");
    json fields = json::array();
    for (const auto& f : c->fields) {
      json j{{"key", f.key}, {"label", f.label}, {"tab", f.tab}, {"default", f.fallback}};
      if (!f.choices.empty()) j["choices"] = f.choices;
      fields.push_back(j);
    }
    return {{"number", c->number}, {"name", c->name}, {"picks", c->picks}, {"fields", fields}};
  }
  if (what == "profiles") return parts::Catalogue::instance().search(str(a, "text"), 60);
  if (what == "report") {
    const steel::Table t = steel::report(d, str(a, "kind", "assembly"));
    return {{"name", t.name}, {"columns", t.columns}, {"rows", t.rows}};
  }
  if (what == "drawings") return drawingsJson(d);
  if (what == "check") return checkJson(d);
  throw ToolError("steel has no '" + what + "'. find('steel') lists what there is");
}

json steelSummary(const Document& d) {
  std::map<std::string, int> types, profiles;
  int joints = 0, wrong = 0, bolts = 0;
  for (ObjectId id : steel::steelObjects(d)) {
    const steel::Entity& e = *steel::entityOf(d, id);
    if (const auto* p = e.as<steel::PartData>()) ++types[plainText(p->type, 30)], ++profiles[plainText(p->profile, 40)];
    else if (const auto* j = e.as<steel::JointData>()) ++joints, wrong += j->state != steel::JointData::Ok;
    else if (e.as<steel::BoltData>()) bolts += int(e.boltAt.size());
  }
  if (types.empty() && !joints) return nullptr;
  json out{{"parts", types}, {"profiles", profiles.size() > 30 ? json(std::to_string(profiles.size()) + " profiles") : json(profiles)}};
  if (joints) out["components"] = std::to_string(joints) + (wrong ? ", " + std::to_string(wrong) + " to check (steel.check())" : ", all ok");
  if (bolts) out["bolts"] = bolts;
  out["numbered"] = !types.empty() && steel::numbered(d);
  if (const auto n = steel::project(d).drawings.size()) out["drawings"] = n;
  return out;
}

std::vector<std::uint8_t> steelPicture(Document& d, const std::string& mark, int width) {
  const steel::Project pr = steel::project(d);
  const steel::DrawingRecord* found = nullptr;
  for (const auto& r : pr.drawings)
    if (lower(r.mark) == lower(mark) || std::to_string(r.id) == mark) {
      // Marks of parts and assemblies differ only by case: the exact one wins.
      if (!found || r.mark == mark) found = &r;
    }
  if (!found) throw ToolError("There is no drawing '" + plainText(mark, 40) + "'. steel.drawings() lists them");
  const steel::Sheet sheet = steel::renderDrawing(d, *found);
  const layouts::Picture p = layouts::picture(sheet.page, std::clamp(width, 600, 2400) * 25.4 / sheet.page.width);
  std::vector<std::uint8_t> rgba;
  rgba.reserve(std::size_t(p.width) * std::size_t(p.height) * 4);
  for (std::size_t i = 0; i + 2 < p.rgb.size(); i += 3) rgba.insert(rgba.end(), {p.rgb[i], p.rgb[i + 1], p.rgb[i + 2], 255});
  const std::string png = pictures::png(p.width, p.height, rgba);
  return {png.begin(), png.end()};
}

const char* const kSteelHelp =
    "Structural steel (lengths in mm; z is up). Objects made are steel parts, bolts, welds and components with stable ids.\n"
    "steel.grid({x:'0 3*6000',y:'0 2*5000',z:'0 4000',at:[0,0,0]})  // x, y are spacings, z levels\n"
    "steel.column([x,y],{profile:'ISMB300',bottom:0,top:4000,material:'E250BR',rotation:'Front|Top|Back|Below'})\n"
    "steel.beam([x,y,z],[x,y,z],{profile:'ISMB250',depth:'Middle|Front|Behind',onPlane:'Middle|Left|Right',class:3})  // Behind: top of steel at the points\n"
    "steel.brace(p,q,o) steel.polybeam([p,...],o) steel.plate([p,p,p,...],{profile:'PL10'})\n"
    "steel.connect(144, main, secondary | [secondaries], {tp:12,rows:3})  // 144 end plate, 146 shear plate, 141 clip angle, 77 splice, 11 gusset, 40 haunch\n"
    "steel.detail(1004, part, [x,y,z], {...})  // 1004 base plate, 1002 cap plate, 1003 stiffeners\n"
    "steel.bolts(main,[others],origin,xPoint,{size:20,x:'70',y:'3*60'}) steel.weld(main,[others],{size:6})\n"
    "steel.set(objects,{profile:'ISMB300',class:4}) steel.get(object) steel.parts({profile:'ISMB*',type:'Beam',mark:'b/1001'})\n"
    "steel.autoConnect(beams?) joins open beam ends. steel.components('end plate') steel.component(144)  // fields and defaults; steel.joints() steel.assemblies() steel.profiles('isa 75') steel.check()\n"
    "steel.number()  // equal pieces share marks; needed before drawings and cutting files\n"
    "steel.draw('All'|'W'|'A'|'J'|'G') steel.drawings() ; see_view {view:'drawing:B/1'} shows one; steel.report('assembly'|'part'|'material'|'bolt'|'weld'|'connection')\n"
    "steel.exportDrawings(folder,'pdf'|'dxf') steel.exportNc(folder) steel.exportPlates(folder) exportTo('model.ifc')";

}  // namespace ak::ai::detail
