// Where objects of two sets touch, overlap or come too near (the Clash command).
#pragma once

#include <akriti/document.hpp>

#include <cstddef>
#include <vector>

namespace ak {

struct Clashes {
  struct One {
    ObjectId a = 0, b = 0;
    double apart = 0;        // in the document's unit; 0: they meet or overlap
    Vec3 at;                 // between the two nearest places
  };
  std::vector<One> list;     // in the order of the two sets
  std::size_t touching = 0;  // pairs of steel pieces that rest against each other, no more: not in `list`
  std::size_t meshes = 0;    // mesh objects, which cannot be checked
  std::size_t unchecked = 0; // objects or pairs the check failed on: nothing is known of them
};

// `clearance` in the document's unit: how near is too near. Steel is checked with its exact solids, true round holes and
// all. Between two steel pieces and with no clearance, only a shared volume is a clash, since connected
// steel rests against itself everywhere; a bolt group is not held against the parts it bolts, nor is a
// weld, a joint's marker, a grid or a construction line checked. Works on several threads; Esc stops it.
Clashes clashes(const Document& doc, const std::vector<ObjectId>& a, const std::vector<ObjectId>& b, double clearance);

}  // namespace ak
