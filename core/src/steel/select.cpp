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

void fresh(const Document& doc, SelectIndex& x) {
  if (x.of == &doc && x.at == doc.contentCounter()) return;   // picking changes nothing here
  x = {};
  x.of = &doc, x.at = doc.contentCounter();
}

void take(const Document& doc, ObjectId hit, const Switches& s, bool wholeAssembly, SelectIndex& x, std::set<ObjectId>& out) {
  if (!allowed(doc, hit, s)) return;
  auto add = [&](const std::vector<ObjectId>& ids) {
    for (ObjectId id : ids)
      if (const auto o = doc.get(id); o && (id == hit || doc.isSelectable(*o))) out.insert(id);
  };
  if (wholeAssembly || s.level == Switches::Level::Assemblies) {
    if (!x.hasAssemblies) {
      x.hasAssemblies = true;
      for (const Assembly& a : assemblies(doc)) {
        std::vector<ObjectId> all = a.parts;
        all.insert(all.end(), a.bolts.begin(), a.bolts.end());
        all.insert(all.end(), a.welds.begin(), a.welds.end());
        for (ObjectId id : all) x.assembly[id] = x.assemblies.size();
        x.assemblies.push_back(std::move(all));
      }
    }
    if (auto it = x.assembly.find(hit); it != x.assembly.end()) {
      add(x.assemblies[it->second]);
      return;
    }
  } else if (s.level == Switches::Level::Components) {
    if (const ObjectId j = jointOf(doc, hit); j != kNoObject && doc.get(j)) {
      if (!x.hasMade) {
        x.hasMade = true;
        for (ObjectId id : steelObjects(doc))
          if (const ObjectId owner = entityOf(doc, id)->owner; owner != kNoObject) x.made[owner].push_back(id);
      }
      add({j});
      if (auto it = x.made.find(j); it != x.made.end()) add(it->second);
      return;
    }
  }
  out.insert(hit);
}
}  // namespace

std::vector<ObjectId> picked(const Document& doc, ObjectId hit, const Switches& s, bool wholeAssembly, SelectIndex* index) {
  return pickedInWindow(doc, {hit}, s, wholeAssembly, index);
}

std::vector<ObjectId> pickedInWindow(const Document& doc, const std::vector<ObjectId>& inside, const Switches& s,
                                     bool wholeAssembly, SelectIndex* index) {
  SelectIndex mine;
  SelectIndex& x = index ? *index : mine;
  fresh(doc, x);
  std::set<ObjectId> out;
  for (ObjectId id : inside) take(doc, id, s, wholeAssembly, x, out);
  return {out.begin(), out.end()};
}

}  // namespace ak::steel
