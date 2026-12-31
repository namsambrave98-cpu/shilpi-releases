// The component engine: finds the numbered components and hands each its inputs.
#include <akriti/steel/component.hpp>
#include <akriti/steel/steel.hpp>

#include "components/registry.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace ak::steel {

double JointContext::num(const std::string& key, double otherwise) const {
  auto it = joint.values.find(key);
  if (it == joint.values.end() || it->second.empty()) return otherwise;
  char* end = nullptr;
  const double v = std::strtod(it->second.c_str(), &end);
  return end == it->second.c_str() ? otherwise : v;
}
std::string JointContext::text(const std::string& key, const std::string& otherwise) const {
  auto it = joint.values.find(key);
  return it == joint.values.end() || it->second.empty() ? otherwise : it->second;
}
bool JointContext::on(const std::string& key, bool otherwise) const {
  auto it = joint.values.find(key);
  if (it == joint.values.end() || it->second.empty()) return otherwise;
  const std::string& v = it->second;
  return v == "yes" || v == "Yes" || v == "1" || v == "true" || v == "on";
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

JointOutput solveJoint(const Document& doc, ObjectId jointId, const JointData& joint) {
  JointOutput out;
  const ComponentDef* def = componentByNumber(joint.number);
  if (!def) {
    out.fail("There is no component number " + std::to_string(joint.number) + ".");
    return out;
  }
  JointContext c{doc, joint, {}};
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
  return out;
}

}  // namespace ak::steel
