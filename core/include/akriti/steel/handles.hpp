// The handles of direct modification: the points and middles a person can drag.
#pragma once

#include <akriti/steel/model.hpp>

#include <string>
#include <vector>

namespace ak::steel {

struct Grip {
  // Start and End of a member (or a polybeam's first and later points), a plate's Corner, and
  // the blue ones of direct modification: the Middle of a member, a plate's Edge, a bolt
  // group's Origin.
  enum Kind { Start, End, Corner, Middle, Edge, Origin };
  std::string name;  // "start", "end", "p3", "middle", "edge2", "origin"
  Vec3 at;
  Kind kind = Start;
  bool blue() const { return kind == Middle || kind == Edge || kind == Origin; }
};

// Empty for what a component made (the next solve would put it back) and for grids.
std::vector<Grip> handlesOf(const Entity& e, bool direct = true);

// The entity with that handle taken to `to`. A plate's corner stays in the plate's plane and an
// edge moves square to itself. Throws when the piece would be shorter than 1 mm or a plate
// would cross itself.
Entity moveHandle(const Entity& e, const std::string& name, const Vec3& to);

// Several handles moved by the same step: a plate's corners stay in its plane, and the result is
// held to what one handle is. Throws GeometryError.
Entity moveHandles(const Entity& e, const std::vector<std::string>& names, const Vec3& by);

}  // namespace ak::steel
