// What a click or a window picks on the Structural screen: the selection switches of Tekla.
#pragma once

#include <akriti/document.hpp>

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

// Whether the switches let this object be hit.
bool allowed(const Document& doc, ObjectId id, const Switches& s);
// What a click on `hit` takes; empty: it is switched off and the click goes to what lies behind.
// `wholeAssembly` is Alt held down.
std::vector<ObjectId> picked(const Document& doc, ObjectId hit, const Switches& s, bool wholeAssembly = false);
// The same for all that a selection window holds.
std::vector<ObjectId> pickedInWindow(const Document& doc, const std::vector<ObjectId>& inside, const Switches& s);

}  // namespace ak::steel
