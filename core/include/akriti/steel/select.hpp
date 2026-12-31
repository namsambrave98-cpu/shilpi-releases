// What a click or a window picks on the Structural screen: the selection switches of Tekla.
#pragma once

#include <akriti/document.hpp>

#include <map>
#include <vector>

namespace ak::steel {

struct Switches {
  // One of the four is on: a click takes the whole component, the object in it, the whole
  // assembly or the object in that.
  enum class Level { Components, ComponentObjects, Assemblies, AssemblyObjects };
  Level level = Level::Components;
  // Kinds that can be hit at all. `other` is ordinary 3D objects, like reference models.
  bool parts = true, joints = true, bolts = true, welds = true, grids = true, lines = true, other = true;
  bool all() const { return parts && joints && bolts && welds && grids && lines && other; }
};

// What belongs to what, worked out once for each change of the model and kept by the caller:
// hovering asks this at every move of the pointer, on large models too.
struct SelectIndex {
  std::uint64_t at = ~std::uint64_t(0);              // the document's change count it was made at
  const Document* of = nullptr;
  std::map<ObjectId, std::vector<ObjectId>> made;    // component -> what it made
  std::map<ObjectId, std::size_t> assembly;          // object -> place in `assemblies`
  std::vector<std::vector<ObjectId>> assemblies;
  bool hasMade = false, hasAssemblies = false;
};

// Whether the switches let this object be hit.
bool allowed(const Document& doc, ObjectId id, const Switches& s);
// What a click on `hit` takes; empty: it is switched off and the click goes to what lies behind.
// `wholeAssembly` is Alt held down.
std::vector<ObjectId> picked(const Document& doc, ObjectId hit, const Switches& s, bool wholeAssembly = false,
                             SelectIndex* index = nullptr);
// The same for all that a selection window holds.
std::vector<ObjectId> pickedInWindow(const Document& doc, const std::vector<ObjectId>& inside, const Switches& s,
                                     bool wholeAssembly = false, SelectIndex* index = nullptr);

}  // namespace ak::steel
