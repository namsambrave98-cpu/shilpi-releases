// The `steel` script family: what a script (an AI's or a person's) reads of the Structural model, and
// the pictures of its drawings. What changes the model goes through the Structural commands, so
// that it undoes, is checked and asks before writing files like any other command.
#include "toolbox_impl.hpp"

#include <akriti/units.hpp>
#include <akriti/layouts.hpp>
#include <akriti/parts/section.hpp>
#include <akriti/pictures.hpp>
#include <akriti/steel/handles.hpp>
#include <akriti/steel/assembly.hpp>
#include <akriti/steel/commands.hpp>
#include <akriti/steel/component.hpp>
#include <akriti/steel/joint_settings.hpp>
#include <akriti/steel/select.hpp>
#include <akriti/steel/drawing.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/numbering.hpp>
#include <akriti/steel/report.hpp>
#include <akriti/steel/steel.hpp>

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>

namespace ak::ai::detail {
namespace {

std::string plainer(const std::string& s) { return plainText(s, 200); }

ObjectId idOf(const Document& d, const json& j) {
  const std::string ref = j.is_object() && j.contains("$o") ? j["$o"].get<std::string>() : j.is_string() ? j.get<std::string>() : "#" + j.dump();
  return refObject(refOf(d, ref));
}

// What each component made, worked out once for a list of joints.
std::map<ObjectId, std::vector<ObjectId>> madeBy(const Document& d) {
  std::map<ObjectId, std::vector<ObjectId>> out;
  for (ObjectId x : steel::steelObjects(d))
    if (const ObjectId owner = steel::entityOf(d, x)->owner; owner != kNoObject) out[owner].push_back(x);
  return out;
}

json jointJson(const Document& d, ObjectId id, const std::map<ObjectId, std::vector<ObjectId>>& owners) {
  const steel::JointData& j = *steel::entityOf(d, id)->as<steel::JointData>();
  json out{{"id", refText(id)},
           {"component", j.number},
           {"name", j.name},
           {"state", j.state == steel::JointData::Ok ? "Ok" : j.state == steel::JointData::Problem ? "Problem" : "Failed"}};
  json notes = json::array(), inputs = json::array(), made = json::array(), values = json::object();
  for (const auto& n : j.notes) notes.push_back(plainer(n));
  for (ObjectId in : j.inputs) inputs.push_back(refText(in));
  if (const auto it = owners.find(id); it != owners.end())
    for (ObjectId x : it->second) made.push_back(refText(x));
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
  if (const auto* joint = e->as<steel::JointData>()) {
    json out = jointJson(d, id, madeBy(d));
    // What the blank fields came to, not only what was typed.
    try {
      json used = json::object();
      for (const auto& [k, v] : steel::solveJoint(d, id, *joint).used) used[k] = plainer(v);
      if (!used.empty()) out["used"] = used;
    } catch (const std::exception&) {
    }
    return out;
  }
  json out{{"id", refText(id)}};
  out["kind"] = e->as<steel::PartData>() ? "part" : e->as<steel::BoltData>() ? "bolts" : e->as<steel::WeldData>() ? "weld"
                : e->as<steel::GridData>() ? "grid" : "line";
  for (const auto& [k, v] : steel::properties(*e)) out[k] = plainer(v);
  if (const auto* p = e->as<steel::PartData>()) {
    out["length_mm"] = std::round(steel::cutLength(*e));
    out["weight_kg"] = std::round(steel::weightOf(*e) * 10) / 10;
    out["holes"] = e->holes.size();
    json pts = json::array();
    for (const Vec3& q : p->points) pts.push_back(vec(q / units::mm(d)));  // in the file's unit, as points are given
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

// A long list is given a part at a time, so that it is never cut in the middle of the data.
json page(json rows, const json& a) {
  const std::size_t total = rows.size();
  const auto from = std::size_t(number(a, "from", 0, 0, 1e9));
  const bool asked = a.is_object() && (a.contains("limit") || a.contains("from"));
  auto limit = std::size_t(number(a, "limit", 200, 1, 2000));
  if (!asked && rows.dump().size() < 20000) return rows;
  json items = json::array();
  std::size_t letters = 0;
  for (std::size_t i = from; i < total && items.size() < limit; ++i) {
    letters += rows[i].dump().size();
    if (letters > 20000 && !items.empty()) break;
    items.push_back(std::move(rows[i]));
  }
  const std::size_t shown = items.size();
  return {{"total", total}, {"from", from}, {"shown", shown}, {"items", std::move(items)}, {"more", "give {from: " + std::to_string(from + shown) + "}"}};
}

// The parts a filter takes: profile and material with *, type, mark (part or assembly), phase.
std::vector<ObjectId> partsMatching(const Document& d, const json& a, const std::map<ObjectId, steel::Marks>& marks) {
  const std::string profile = str(a, "profile"), type = lower(str(a, "type")), mark = str(a, "mark"), material = str(a, "material");
  const int phase = int(number(a, "phase", 0, 0, 1e9));
  std::vector<ObjectId> out;
  for (ObjectId id : steel::partIds(d)) {
    const steel::Entity& e = *steel::entityOf(d, id);
    const auto& p = *e.as<steel::PartData>();
    if (!profile.empty() && !like(p.profile, profile)) continue;
    if (!type.empty() && lower(p.type) != type) continue;
    if (!material.empty() && !like(p.material, material)) continue;
    if (phase && e.phase != phase) continue;
    const auto m = marks.find(id);
    if (!mark.empty() && (m == marks.end() || (m->second.part != mark && m->second.assembly != mark))) continue;
    out.push_back(id);
  }
  return out;
}

json numberingJson(const Document& d) {
  const steel::NumberingSettings n = steel::project(d).numbering;
  return {{"tolerance", n.tolerance}, {"separator", n.separator}, {"holes", n.holes}, {"name", n.name}, {"welds", n.welds},
          {"bolts", n.bolts}, {"reuseOld", n.reuseOld}, {"beamOrientation", n.beamOrientation}, {"columnOrientation", n.columnOrientation},
          {"numbered", steel::numbered(d)}};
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
  const auto records = steel::project(d).drawings;
  const auto states = steel::drawingStates(d, records);
  for (std::size_t i = 0; i < records.size(); ++i)
    if (const auto& r = records[i]; states[i] != "Up to date")
      // Nothing carries the mark any more: drawing again cannot bring it back, taking it away can.
      out.push_back({{"problem", "drawing " + r.mark + ": " + lower(states[i])},
                     {"fix", states[i] == "No parts" ? "steel.deleteDrawings([" + std::to_string(r.id) + "])" : "steel.draw('" + std::string(1, r.type) + "')"}});
  return out;
}

}  // namespace

json steelQuery(Document& d, const std::string& what, const json& a) {
  if (what == "get") return objectJson(d, idOf(d, a.at("object")), steel::marks(d));
  if (what == "handles") {
    json out = json::array();
    const steel::Entity* e = steel::entityOf(d, idOf(d, a.at("object")));
    if (!e) throw ToolError("Handles are on steel parts: give a member or a plate");
    for (const steel::Grip& g : steel::handlesOf(*e, true))
      out.push_back({{"name", g.name}, {"at", vec(g.at / units::mm(d))}});
    return out;
  }
  if (what == "parts") {
    const auto marks = steel::marks(d);
    json out = json::array();
    for (ObjectId id : partsMatching(d, a, marks)) {
      const steel::Entity& e = *steel::entityOf(d, id);
      const auto& p = *e.as<steel::PartData>();
      json row{{"id", refText(id)}, {"type", plainer(p.type)}, {"profile", plainer(p.profile)}, {"material", plainer(p.material)},
               {"length_mm", std::round(steel::cutLength(e))}, {"weight_kg", std::round(steel::weightOf(e) * 10) / 10}};
      if (const auto m = marks.find(id); m != marks.end() && !m->second.part.empty()) row["mark"] = m->second.shownPart(), row["assembly"] = m->second.shownAssembly();
      out.push_back(row);
    }
    return page(std::move(out), a);
  }
  if (what == "count") {
    const std::string by = lower(str(a, "by", "profile"));
    if (by != "profile" && by != "type" && by != "material" && by != "mark" && by != "assembly" && by != "phase")
      throw ToolError("steel.count can group by profile, type, material, mark, assembly or phase");
    const auto marks = steel::marks(d);
    struct Sum { int count = 0; double length = 0, weight = 0; };
    std::map<std::string, Sum> groups;
    Sum all;
    for (ObjectId id : partsMatching(d, a, marks)) {
      const steel::Entity& e = *steel::entityOf(d, id);
      const auto& p = *e.as<steel::PartData>();
      const auto m = marks.find(id);
      const std::string key = by == "profile"  ? p.profile
                              : by == "type"   ? p.type
                              : by == "material" ? p.material
                              : by == "phase"  ? std::to_string(e.phase)
                              : m == marks.end() ? "(?)"
                              : by == "mark"   ? m->second.shownPart()
                                               : m->second.shownAssembly();
      const double length = steel::cutLength(e), weight = steel::weightOf(e);
      for (Sum* s : {&groups[plainer(key)], &all}) ++s->count, s->length += length, s->weight += weight;
    }
    auto told = [](const Sum& s) {
      return json{{"count", s.count}, {"length_m", std::round(s.length / 100) / 10}, {"weight_kg", std::round(s.weight * 10) / 10}};
    };
    json rows = json::array();
    for (const auto& [key, s] : groups) {
      json row = told(s);
      row[by] = key;
      rows.push_back(row);
    }
    return {{"by", by}, {"all", told(all)}, {"groups", page(std::move(rows), a)}};
  }
  if (what == "joints") {
    const auto owners = madeBy(d);
    json out = json::array();
    for (ObjectId id : steel::steelObjects(d))
      if (steel::entityOf(d, id)->as<steel::JointData>()) out.push_back(jointJson(d, id, owners));
    return page(std::move(out), a);
  }
  if (what == "numbering") return numberingJson(d);
  if (what == "savedSettings") return steel::savedSettings("", d, int(number(a, "number", 0, 0, 1e9)));
  if (what == "materials") return steel::materialNames();
  if (what == "boltStandards") return steel::boltStandardNames();
  if (what == "project") {
    json out = json::object();
    const steel::Project pr = steel::project(d);
    for (const char* k : {"project", "client", "job"})
      if (const auto it = pr.settings.find(k); it != pr.settings.end()) out[k] = plainer(it->second);
    return out;
  }
  if (what == "pick") {
    steel::Switches s;
    const std::string level = lower(str(a, "level", "components"));
    if (level == "components") s.level = steel::Switches::Level::Components;
    else if (level == "objects" || level == "componentobjects") s.level = steel::Switches::Level::ComponentObjects;
    else if (level == "assemblies") s.level = steel::Switches::Level::Assemblies;
    else if (level == "assemblyobjects") s.level = steel::Switches::Level::AssemblyObjects;
    else throw ToolError("steel.pick takes level: components, objects, assemblies or assemblyObjects");
    if (!a.contains("of")) throw ToolError("steel.pick needs {of: an object or a list of them}");
    std::set<ObjectId> out;
    const json of = a["of"].is_array() ? a["of"] : json::array({a["of"]});
    for (const json& x : of)
      for (ObjectId id : steel::picked(d, idOf(d, x), s)) out.insert(id);
    json ids = json::array();
    for (ObjectId id : out) ids.push_back(refText(id));
    return ids;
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
    return page(std::move(out), a);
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
    if (!c) {
      std::string all;
      for (const auto& x : steel::components()) all += (all.empty() ? "" : ", ") + std::to_string(x.number) + " " + x.name;
      throw ToolError("There is no component " + std::to_string(n) + ". There are: " + all);
    }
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

namespace {

// "b/1001" once numbered, "#12" before that. From what the part holds: cheap, for words about a pick.
std::string markOf(const Document& d, ObjectId id, const std::string& separator) {
  const steel::Entity* e = steel::entityOf(d, id);
  const auto* p = e ? e->as<steel::PartData>() : nullptr;
  if (!p || !p->partMark.number) return "#" + std::to_string(id);
  return plainText(p->partMark.prefix + separator + std::to_string(p->partMark.number), 40);
}

std::string listed(const std::vector<std::string>& v) {
  std::string out;
  const std::size_t shown = std::min<std::size_t>(v.size(), 4);
  for (std::size_t i = 0; i < shown; ++i) out += (i ? (i + 1 == v.size() ? " and " : ", ") : "") + v[i];
  if (v.size() > shown) out += " and " + std::to_string(v.size() - shown) + " more";
  return out;
}

std::string componentName(const steel::JointData& j) {
  const steel::ComponentDef* c = steel::componentByNumber(j.number);
  return plainText(c ? c->name : j.name, 60);
}

std::string jointWords(const Document& d, const steel::JointData& j, const std::string& separator) {
  std::vector<std::string> on;
  for (ObjectId id : j.inputs) on.push_back(markOf(d, id, separator));
  std::string out = lower(componentName(j)) + " " + std::to_string(j.number);
  if (!on.empty()) out += (on.size() == 1 ? " on " : " between ") + listed(on);
  if (j.state == steel::JointData::Problem) out += ", needs checking";
  if (j.state == steel::JointData::Failed) out += ", could not be made";
  return out;
}

}  // namespace

}  // namespace ak::ai::detail

namespace ak::ai {
using namespace detail;

std::string steelWords(const Document& d, const std::vector<ObjectId>& ids) {
  std::vector<ObjectId> steelOnes;
  for (ObjectId id : ids)
    if (steel::entityOf(d, id)) steelOnes.push_back(id);
  if (steelOnes.empty()) return {};
  const std::string sep = steel::project(d).numbering.separator;
  // All of one component: say the component.
  ObjectId joint = kNoObject;
  bool one = steelOnes.size() == ids.size();
  for (ObjectId id : steelOnes) {
    const steel::Entity& e = *steel::entityOf(d, id);
    const ObjectId of = e.as<steel::JointData>() ? id : e.owner;
    if (of == kNoObject || (joint != kNoObject && of != joint)) one = false;
    joint = of;
  }
  if (one)
    if (const steel::Entity* e = steel::entityOf(d, joint))
      if (const auto* j = e->as<steel::JointData>()) return jointWords(d, *j, sep);

  std::map<std::string, std::vector<std::string>> kinds;
  std::vector<std::string> joints;
  for (ObjectId id : steelOnes) {
    const steel::Entity& e = *steel::entityOf(d, id);
    if (const auto* p = e.as<steel::PartData>())
      kinds[p->form == steel::PartData::PlateForm ? "plate" : lower(plainText(p->type, 30))].push_back(
          markOf(d, id, sep) + (steelOnes.size() == 1 ? " " + plainText(p->profile, 40) : ""));
    else if (const auto* j = e.as<steel::JointData>()) joints.push_back(jointWords(d, *j, sep));
    else if (e.as<steel::BoltData>()) kinds["bolt group"].push_back("#" + std::to_string(id));
    else if (e.as<steel::WeldData>()) kinds["weld"].push_back("#" + std::to_string(id));
    else if (e.as<steel::GridData>()) kinds["grid"].push_back("#" + std::to_string(id));
    else kinds["construction line"].push_back("#" + std::to_string(id));
  }
  std::vector<std::string> said;
  for (const auto& [kind, marks] : kinds)
    said.push_back(marks.size() == 1 ? kind + " " + marks.front() : std::to_string(marks.size()) + " " + kind + "s (" + listed(marks) + ")");
  said.insert(said.end(), joints.begin(), joints.end());
  if (const std::size_t other = ids.size() - steelOnes.size()) said.push_back(std::to_string(other) + " other object" + (other == 1 ? "" : "s"));
  return listed(said);
}

}  // namespace ak::ai

namespace ak::ai::detail {

// For get_model: what is in the structure, and what is wrong with it.
json steelSummary(const Document& d) {
  std::map<std::string, int> members, joints;
  int plates = 0, wrong = 0, bolts = 0, parts = 0;
  const steel::GridData* grid = nullptr;
  ObjectId gridId = kNoObject;
  json problems = json::array();
  for (ObjectId id : steel::steelObjects(d)) {
    const steel::Entity& e = *steel::entityOf(d, id);
    if (const auto* p = e.as<steel::PartData>()) {
      ++parts;
      if (p->form == steel::PartData::PlateForm) ++plates;
      else ++members[plainText(p->type, 30) + " " + plainText(p->profile, 40)];
    } else if (const auto* j = e.as<steel::JointData>()) {
      ++joints[std::to_string(j->number) + " " + componentName(*j)];
      if (j->state == steel::JointData::Ok) continue;
      ++wrong;
      if (problems.size() < 10)
        problems.push_back("#" + std::to_string(id) + " " + std::to_string(j->number) + ": " +
                           (j->notes.empty() ? std::string(j->state == steel::JointData::Failed ? "could not be made" : "needs checking")
                                             : plainText(j->notes.front(), 90)));
    } else if (e.as<steel::BoltData>()) bolts += int(e.boltAt.size());
    else if (const auto* g = e.as<steel::GridData>()) {
      if (!grid) grid = g, gridId = id;
    }
  }
  if (!parts && joints.empty() && !grid) return nullptr;
  json out = json::object();
  if (grid) {
    // Grid lines are told in the file's unit, as points are given; levels in millimetres, as Top and Bottom are.
    auto lines = [](const std::vector<double>& at, const std::vector<std::string>& names, double origin, char first, double per = 1) {
      const auto told = [per](double mm) {
        char b[32];
        std::snprintf(b, sizeof b, "%.10g", std::round(mm / per * 1000) / 1000);
        return std::string(b);
      };
      std::string n, v;
      const std::size_t shown = std::min<std::size_t>(at.size(), 16);
      for (std::size_t i = 0; i < shown; ++i) {
        n += (i ? " " : "") + (i < names.size() && !names[i].empty() ? plainText(names[i], 12) : first == '1' ? std::to_string(i + 1) : first ? std::string(1, char(first + i % 26)) : std::string());
        v += (i ? " " : "") + told(at[i] + origin);
      }
      if (at.size() > shown) v += " ... " + std::to_string(at.size()) + " lines, last " + told(at.back() + origin);
      return first ? n + " at " + v : v;
    };
    const double per = units::mm(d);
    out["grid"] = {{"id", "#" + std::to_string(gridId)}, {"x", lines(grid->x, grid->xNames, grid->origin.x, '1', per)},
                   {"y", lines(grid->y, grid->yNames, grid->origin.y, 'A', per)}, {"levels", lines(grid->z, grid->zNames, grid->origin.z, 0)}};
  }
  if (members.size() > 24) out["members"] = std::to_string(parts - plates) + " in " + std::to_string(members.size()) + " kinds (steel.count())";
  else if (!members.empty()) out["members"] = members;
  if (plates) out["plates"] = plates;
  if (!joints.empty()) out["components"] = joints;
  if (wrong) out["to_check"] = std::to_string(wrong) + " (steel.check())", out["problems"] = problems;
  if (bolts) out["bolts"] = bolts;
  if (parts) out["numbered"] = steel::numbered(d);
  if (const auto records = steel::project(d).drawings; !records.empty()) {
    std::map<std::string, int> states;
    for (const std::string& s : steel::drawingStates(d, records)) ++states[lower(s)];
    std::string said;
    for (const auto& [state, n] : states) said += (said.empty() ? "" : ", ") + std::to_string(n) + " " + state;
    out["drawings"] = said;
  }
  return out;
}

}  // namespace ak::ai::detail

namespace ak::ai {
using namespace detail;

std::vector<std::uint8_t> steelPicture(Document& d, const std::string& view, int width) {
  const std::size_t colon = view.find(':');
  const std::string kind = lower(view.substr(0, colon)), name = colon == std::string::npos ? "" : view.substr(colon + 1);
  const steel::Project pr = steel::project(d);
  steel::DrawingRecord made;
  const steel::DrawingRecord* found = nullptr;
  if (kind == "drawing") {
    for (const auto& r : pr.drawings)
      if (lower(r.mark) == lower(name) || std::to_string(r.id) == name) {
        // Marks of parts and assemblies differ only by case: the exact one wins.
        if (!found || r.mark == name) found = &r;
      }
    if (!found) throw ToolError("There is no drawing '" + plainText(name, 40) + "'. steel.drawings() lists them");
  } else if (kind == "joint") {
    const ObjectId id = ObjectId(std::strtoull(name.c_str() + (name.rfind('#', 0) == 0 ? 1 : 0), nullptr, 10));
    const steel::Entity* e = steel::entityOf(d, id);
    const auto* j = e ? e->as<steel::JointData>() : nullptr;
    // A plate or a bolt of the joint names it too.
    ObjectId joint = id;
    if (e && !j)
      if (const steel::Entity* of = steel::entityOf(d, e->owner)) j = of->as<steel::JointData>(), joint = e->owner;
    if (!j) throw ToolError("There is no joint '" + plainText(name, 40) + "'. steel.joints() lists them");
    made.type = 'J', made.mark = "#" + std::to_string(joint), made.name = j->name, made.view = "joint:" + std::to_string(joint);
    found = &made;
  } else if (kind == "assembly") {
    // steel.assemblies() writes "B/1 (?)" for a mark that is out of date.
    const std::string asked = name.size() > 4 && name.compare(name.size() - 4, 4, " (?)") == 0 ? name.substr(0, name.size() - 4) : name;
    for (const auto& [id, m] : steel::marks(d))
      if (m.assembly == asked) {
        made.type = 'A', made.mark = m.assembly, made.name = steel::entityOf(d, id)->as<steel::PartData>()->name;
        found = &made;
        break;
      }
    if (!found) throw ToolError("No assembly has the mark '" + plainText(name, 40) + "'. steel.assemblies() lists them; number first with steel.number()");
  } else {
    const steel::GridData* grid = nullptr;
    for (ObjectId id : steel::steelObjects(d))
      if (!grid) grid = steel::entityOf(d, id)->as<steel::GridData>();
    made.type = 'G', made.mark = plainText(name, 20), made.name = kind == "plan" ? "Plan" : "Elevation";
    char* end = nullptr;
    const double number = std::strtod(name.c_str(), &end);
    const bool isNumber = !name.empty() && end == name.c_str() + name.size();
    if (kind == "plan") {
      if (isNumber) made.view = "plan:" + std::to_string(std::llround(number));
      else if (grid)
        for (std::size_t i = 0; i < grid->z.size() && i < grid->zNames.size(); ++i)
          if (lower(grid->zNames[i]) == lower(name)) made.view = "plan:" + std::to_string(std::llround(grid->z[i] + grid->origin.z));
      if (made.view.empty()) throw ToolError("\"plan:\" takes a level in mm, such as plan:4000");
    } else {
      std::string known;
      auto look = [&](const std::vector<double>& at, const std::vector<std::string>& names, double origin, bool letters, const char* axis) {
        for (std::size_t i = 0; i < at.size(); ++i) {
          const std::string n = i < names.size() && !names[i].empty() ? names[i] : letters ? std::string(1, char('A' + i % 26)) : std::to_string(i + 1);
          if (known.size() < 200) known += (known.empty() ? "" : ", ") + plainText(n, 12);
          if (made.view.empty() && lower(n) == lower(name)) made.view = std::string("elevation:") + axis + ":" + std::to_string(std::llround(at[i] + origin));
        }
      };
      if (grid) look(grid->x, grid->xNames, grid->origin.x, false, "x"), look(grid->y, grid->yNames, grid->origin.y, true, "y");
      if (made.view.empty()) throw ToolError(grid ? "There is no grid line '" + plainText(name, 20) + "'. They are " + known : "There is no grid yet; steel.grid() makes one");
    }
    found = &made;
  }
  steel::Sheet sheet;
  try {
    sheet = steel::renderDrawing(d, *found);
  } catch (const std::exception& e) {
    throw ToolError(e.what());
  }
  const layouts::Picture p = layouts::picture(sheet.page, std::clamp(width, 600, 2400) * 25.4 / sheet.page.width);
  std::vector<std::uint8_t> rgba;
  rgba.reserve(std::size_t(p.width) * std::size_t(p.height) * 4);
  for (std::size_t i = 0; i + 2 < p.rgb.size(); i += 3) rgba.insert(rgba.end(), {p.rgb[i], p.rgb[i + 1], p.rgb[i + 2], 255});
  const std::string png = pictures::png(p.width, p.height, rgba);
  return {png.begin(), png.end()};
}

}  // namespace ak::ai

namespace ak::ai::detail {

namespace {

struct Family {
  const char* name;
  const char* about;
  std::string text;
};

// The calls by family. Defaults come from the program's own values, never written by hand.
std::vector<Family> families() {
  const std::string material = steel::PartData{}.material, standard = steel::BoltData{}.standard;
  const std::string bolt = "M" + std::to_string(int(steel::kJointBoltSize));
  return {
      {"model", "grid, columns, beams, braces, plates",
       "Points ([x,y], [x,y,z]) are in the file's unit. Every size, spacing, offset and level is mm, whatever the unit, and so are steel.set's start and end.\n"
       "steel.grid({x:'0 3*6000',y:'0 2*5000',z:'0 4000',at:[0,0,0]})  // x, y are spacings, z levels\n"
       "steel.column([x,y],{profile:'ISMB300',bottom:0,top:4000,material:'" + material + "',rotation:'Front|Top|Back|Below'})\n"
       "steel.beam([x,y,z],[x,y,z],{profile:'ISMB250',depth:'Middle|Front|Behind',onPlane:'Middle|Left|Right',class:3})  // Behind: top of steel at the points\n"
       "steel.brace(p,q,o) steel.polybeam([p,...],o) steel.plate([p,p,p,...],{profile:'PL10'}) steel.line(p,q) (construction)\n"
       "steel.set(gridId,{y:'0 3*6000'}) respaces a grid (get_model gives its id); members stay where they are, so move them too.\n"
       "cad.Move([objects], from, to), cad.Copy([objects], from, to), cad.Mirror([objects], a, b): no null after a list. Copy members with their joints."},
      {"connect", "numbered connection components, bolts, welds",
       "steel.connect(144, main, secondary | [secondaries], {tp:12,rows:3, settings:'office'})  // 144 end plate, 146 shear plate, 141 clip angle, 77 splice, 11 gusset, 40 haunch\n"
       "steel.detail(1004, part, [x,y,z], {...})  // 1004 base plate, 1002 cap plate, 1003 stiffeners\n"
       "steel.autoConnect(beams?) joins open beam ends. steel.components('end plate'); steel.component(144) gives fields and defaults; find('steel 144') too\n"
       "steel.setJoint(joint|[joints], {tp:12,rows:4})  // one step; an empty value goes back to the default. steel.setJoint(j,'office') applies saved settings\n"
       "steel.saveSettings(144,'office',joint) steel.savedSettings(144) steel.explode(joint)\n"
       "steel.bolts(main,[others],origin,xPoint,{size:20,x:'70',y:'3*60'}) steel.weld(main,[others],{size:6})\n"
       "Joint bolts start at " + bolt + " " + standard + " at every depth; size them with an engineer."},
      {"cut", "fit, cuts, chamfer, split, combine",
       "steel.fit(part, a, b)  // the end nearest the line a-b moves to it\n"
       "steel.lineCut(part, a, b, sidePoint)  // removes the side of the pick  steel.polygonCut(part, [p,...]) steel.partCut(part, cutter, {clearance:5, deleteCutter:true})\n"
       "steel.chamfer(plate, cornerPoint, size) steel.removeCuts(parts) steel.split(part, at) steel.combine(a, b) steel.swapEnds(parts)"},
      {"edit", "change, handles, assemblies, pick",
       "steel.set(objects,{profile:'ISMB300',class:4,material:'" + material + "',name:'RAFTER'}) steel.get(object) (all its numbers)\n"
       "steel.handles(member) steel.moveEnd(member,'end',[x,y,z]) steel.moveHandles(plate, ['p2','p3'], [dx,dy,dz])\n"
       "steel.assembly(main, [parts]) steel.pick({level:'assemblies'|'components'|'objects', of:object}) selects and returns them\n"
       "steel.materials() steel.boltStandards() steel.profiles('isa 75') (search the library)"},
      {"read", "find, count, list, check",
       "steel.parts({profile:'ISMB*',type:'Beam',material:'IS*',mark:'b/1001',phase:1}) steel.count(filter,'profile'|'type'|'material'|'mark'|'assembly') steel.joints() steel.assemblies()\n"
       "Long lists come as {total,shown,items}: ask on with {from, limit}.\n"
       "steel.check() lists what is wrong. steel.report('assembly'|'part'|'material'|'bolt'|'weld'|'connection'|'drawing')"},
      {"drawings", "numbering, drawings, cutting files, lists",
       "steel.number()  // equal pieces share marks; needed before drawings and cutting files. steel.number({only:parts}) steel.number({preview:true})\n"
       "steel.numbering({tolerance:1, name:true}) (read with steel.numbering()) steel.changeNumber(part, n, {assembly:true}) steel.clearNumbers()\n"
       "steel.draw('All'|'W'|'A'|'J'|'G') steel.drawings(); see_view {view:'drawing:B/1'} shows one. steel.issue([numbers],'A') steel.deleteDrawings([numbers])\n"
       "steel.exportDrawings(folder,'pdf'|'dxf'|'svg'|'png') steel.exportNc(folder) steel.exportPlates(folder) exportTo('model.ifc')\n"
       "steel.project({name,client,number})  // the title blocks"}};
}

std::string componentHelp(const steel::ComponentDef& c) {
  std::string out = std::to_string(c.number) + " " + c.name + " (" + c.group + "): " + c.picks + ". " +
                    (c.detail ? "steel.detail(" + std::to_string(c.number) + ", part, point, {...})" : "steel.connect(" + std::to_string(c.number) + ", main, secondary, {...})") + "\nFields:";
  for (const auto& f : c.fields) {
    out += "\n  " + f.key + ": " + f.label + ", default " + f.fallback;
    if (!f.choices.empty()) {
      out += " (";
      for (std::size_t i = 0; i < f.choices.size(); ++i) out += (i ? "|" : "") + f.choices[i];
      out += ")";
    }
  }
  return out;
}

}  // namespace

std::string steelHelp(const std::string& words) {
  const std::string head = "Structural steel (lengths in mm; z is up). Objects made are steel parts, bolts, welds and components with stable ids.\n";
  const auto all = families();
  if (words.empty()) {
    std::string out = head + "find('steel WORD') gives one family, find('steel 144') or a component's name its fields:";
    for (const Family& f : all) out += "\n  " + std::string(f.name) + ": " + f.about;
    return out;
  }
  if (words == "all") {
    std::string out = head;
    for (const Family& f : all) out += f.text + "\n";
    return out;
  }
  for (const Family& f : all)
    if (words == f.name) return head + f.text;
  // A component by number or name.
  if (words.find_first_not_of("0123456789") == std::string::npos) {
    if (const auto* c = steel::componentByNumber(std::atoi(words.c_str()))) return componentHelp(*c);
  } else if (const auto found = steel::findComponents(words); !found.empty() && found.size() <= 3) {
    std::string out;
    for (const auto* c : found) out += (out.empty() ? "" : "\n") + componentHelp(*c);
    return out;
  }
  // Any line that speaks of it.
  std::string lines;
  for (const Family& f : all) {
    std::stringstream ss(f.text);
    std::string line;
    while (std::getline(ss, line))
      if (lower(line).find(words) != std::string::npos) lines += line + "\n";
  }
  if (!lines.empty()) return head + lines;
  return steelHelp("");
}

}  // namespace ak::ai::detail
