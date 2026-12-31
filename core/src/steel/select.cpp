#include <akriti/steel/select.hpp>

#include <akriti/steel/assembly.hpp>
#include <akriti/steel/steel.hpp>

#include <algorithm>
#include <map>
#include <set>

namespace ak::steel {

bool allowed(const Document& doc, ObjectId id, const Switches& s) {
  const Entity* e = entityOf(doc, id);
  if (!e) return s.other;
  if (e->as<PartData>()) return s.parts;
  if (e->as<JointData>()) return s.joints;
  if (e->as<BoltData>()) return s.bolts;
  if (e->as<WeldData>()) return s.welds;
  if (e->as<GridData>()) return s.grids;
  return s.lines;
}

namespace {
// The joint an object belongs to: itself when it is one.
ObjectId jointOf(const Document& doc, ObjectId id) {
  const Entity* e = entityOf(doc, id);
  if (!e) return kNoObject;
  if (e->as<JointData>()) return id;
  return e->owner;
}

struct Groups {
  const Document& doc;
  std::vector<Assembly> all;
  std::map<ObjectId, std::size_t> at;  // every object of an assembly, not only its parts
  bool built = false;
  void build() {
    if (built) return;
    built = true;
    all = assemblies(doc);
    for (std::size_t i = 0; i < all.size(); ++i) {
      for (ObjectId id : all[i].parts) at[id] = i;
      for (ObjectId id : all[i].bolts) at[id] = i;
      for (ObjectId id : all[i].welds) at[id] = i;
    }
  }
};

void take(const Document& doc, ObjectId hit, const Switches& s, bool wholeAssembly, Groups& groups, std::set<ObjectId>& out) {
  if (!allowed(doc, hit, s)) return;
  const bool assembly = wholeAssembly || s.level == Switches::Level::Assemblies;
  if (assembly) {
    groups.build();
    if (auto it = groups.at.find(hit); it != groups.at.end()) {
      const Assembly& a = groups.all[it->second];
      out.insert(a.parts.begin(), a.parts.end());
      out.insert(a.bolts.begin(), a.bolts.end());
      out.insert(a.welds.begin(), a.welds.end());
      return;
    }
  } else if (s.level == Switches::Level::Components) {
    if (const ObjectId j = jointOf(doc, hit); j != kNoObject && doc.get(j)) {
      out.insert(j);
      for (ObjectId id : steelObjects(doc))
        if (entityOf(doc, id)->owner == j) out.insert(id);
      return;
    }
  }
  out.insert(hit);
}
}  // namespace

std::vector<ObjectId> picked(const Document& doc, ObjectId hit, const Switches& s, bool wholeAssembly) {
  Groups groups{doc, {}, {}, false};
  std::set<ObjectId> out;
  take(doc, hit, s, wholeAssembly, groups, out);
  return {out.begin(), out.end()};
}

std::vector<ObjectId> pickedInWindow(const Document& doc, const std::vector<ObjectId>& inside, const Switches& s) {
  Groups groups{doc, {}, {}, false};
  std::set<ObjectId> out;
  for (ObjectId id : inside) take(doc, id, s, false, groups, out);
  return {out.begin(), out.end()};
}

}  // namespace ak::steel
