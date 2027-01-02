// The component engine: finds the numbered components and hands each its inputs.
#include <akriti/steel/component.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/steel.hpp>

#include "components/registry.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace ak::steel {

namespace {
std::string plain(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.2f", v);
  std::string out = b;
  out.erase(out.find_last_not_of('0') + 1);
  if (!out.empty() && out.back() == '.') out.pop_back();
  return out;
}
}  // namespace

double JointContext::num(const std::string& key, double otherwise) const {
  auto it = joint.values.find(key);
  double v = otherwise;
  if (it != joint.values.end() && !it->second.empty()) {
    char* end = nullptr;
    const double typed = std::strtod(it->second.c_str(), &end);
    while (*end && std::isspace(static_cast<unsigned char>(*end))) ++end;
    if (end != it->second.c_str() && !*end) v = typed;
    else unread[key] = it->second;
  }
  used[key] = plain(v);
  return v;
}
std::string JointContext::text(const std::string& key, const std::string& otherwise) const {
  auto it = joint.values.find(key);
  const std::string v = it == joint.values.end() || it->second.empty() ? otherwise : it->second;
  used[key] = v;
  return v;
}
bool JointContext::on(const std::string& key, bool otherwise) const {
  auto it = joint.values.find(key);
  bool out = otherwise;
  if (it != joint.values.end() && !it->second.empty()) {
    const std::string& v = it->second;
    out = v == "yes" || v == "Yes" || v == "1" || v == "true" || v == "on";
  }
  used[key] = out ? "yes" : "no";
  return out;
}

const std::vector<ComponentDef>& components() {
  static const std::vector<ComponentDef> all = [] {
    std::vector<ComponentDef> v;
    joint::addPlateComponents(v);
    joint::addColumnComponents(v);
    joint::addSpliceComponents(v);
    joint::addBraceComponents(v);
    std::sort(v.begin(), v.end(), [](const ComponentDef& a, const ComponentDef& b) { return a.number < b.number; });
    return v;
  }();
  return all;
}

const ComponentDef* componentByNumber(int number) {
  for (auto& c : components())
    if (c.number == number) return &c;
  return nullptr;
}

std::vector<const ComponentDef*> findComponents(const std::string& words) {
  auto low = [](std::string s) {
    for (auto& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return s;
  };
  std::vector<std::string> want;
  std::string w;
  for (char ch : low(words) + " ") {
    if (ch == ' ') {
      if (!w.empty()) want.push_back(w);
      w.clear();
    } else {
      w += ch;
    }
  }
  std::vector<const ComponentDef*> out;
  for (auto& c : components()) {
    const std::string hay = std::to_string(c.number) + " " + low(c.name) + " " + low(c.group);
    if (std::all_of(want.begin(), want.end(), [&](const std::string& x) { return hay.find(x) != std::string::npos; })) out.push_back(&c);
  }
  return out;
}

namespace {
// A plate given a thickness of 0 is left out, with the welds and bolts that would hang on nothing.
void dropPlates(JointOutput& out) {
  std::vector<bool> gone(out.made.size(), false);
  bool any = false;
  for (std::size_t i = 0; i < out.made.size(); ++i)
    if (const PartData* p = out.made[i].entity.as<PartData>(); p && p->form == PartData::PlateForm && plateThickness(p->profile) <= 0)
      gone[i] = any = true;
  if (!any) return;
  auto lost = [&](ObjectId id) { return id >= kMade && id - kMade < gone.size() && gone[std::size_t(id - kMade)]; };
  for (std::size_t i = 0; i < out.made.size(); ++i) {
    Made& m = out.made[i];
    if (BoltData* b = m.entity.as<BoltData>()) {
      std::erase_if(b->others, lost);
      if (lost(b->boltTo)) {
        if (b->others.empty()) gone[i] = true;
        else b->boltTo = b->others.front(), b->others.erase(b->others.begin());
      }
      if (!gone[i] && b->others.empty()) gone[i] = true;   // bolts through one thing only hold nothing
    }
    if (WeldData* w = m.entity.as<WeldData>()) {
      std::erase_if(w->others, lost);
      if (lost(w->main) || w->others.empty()) gone[i] = true;
    }
  }
  // Placeholders count places in the list: those that stay are numbered afresh.
  std::vector<ObjectId> now(gone.size(), kNoObject);
  std::vector<Made> kept;
  for (std::size_t i = 0; i < out.made.size(); ++i)
    if (!gone[i]) now[i] = kMade + kept.size(), kept.push_back(std::move(out.made[i]));
  auto turned = [&](ObjectId& id) {
    if (id >= kMade && id - kMade < now.size()) id = now[std::size_t(id - kMade)];
  };
  for (Made& m : kept) {
    if (BoltData* b = m.entity.as<BoltData>()) {
      turned(b->boltTo);
      for (ObjectId& o : b->others) turned(o);
    }
    if (WeldData* w = m.entity.as<WeldData>()) {
      turned(w->main);
      for (ObjectId& o : w->others) turned(o);
    }
  }
  out.made = std::move(kept);
}
}  // namespace

JointOutput solveJoint(const Document& doc, ObjectId jointId, const JointData& joint) {
  JointOutput out;
  const ComponentDef* def = componentByNumber(joint.number);
  if (!def) {
    out.fail("There is no component number " + std::to_string(joint.number) + ".");
    return out;
  }
  JointContext c{doc, joint, {}, {}, {}};
  for (ObjectId id : joint.inputs) {
    const Entity* e = entityOf(doc, id);
    const PartData* p = e ? e->as<PartData>() : nullptr;
    if (!p) {
      out.fail("An input of this joint is not a steel part.");
      return out;
    }
    InputPart in;
    in.id = id;
    in.entity = *e;
    std::erase_if(in.entity.as<PartData>()->cuts, [&](const Cut& k) { return k.owner == jointId; });
    in.part = *in.entity.as<PartData>();
    if (p->form == PartData::Beam) {
      in.frame = memberFrame(in.part, 0, &in.length);
      const auto s = sectionFor(p->profile);
      if (!s) {
        out.fail("The profile '" + p->profile + "' is not known.");
        return out;
      }
      in.section = *s;
    } else {
      in.frame = plateFrame(in.part);
      out.fail("Joints take members, not plates.");
      return out;
    }
    c.in.push_back(std::move(in));
  }
  if (c.in.empty()) {
    out.fail("The joint has no parts.");
    return out;
  }
  if (!def->detail && int(c.in.size()) - 1 < def->minSecondaries) {
    out.fail(def->name + " needs " + def->picks + ".");
    return out;
  }
  def->solve(c, out);
  out.used = c.used;
  for (const auto& [key, typed] : c.unread)
    for (const Field& f : def->fields)
      if (f.key == key) out.problem(f.label + ": '" + typed + "' is not a number, so " + c.used[key] + " is used.");
  dropPlates(out);
  return out;
}

}  // namespace ak::steel
