// A part: a section along a line, or a flat outline with a thickness, in a material, with a
// list of cuts and holes. Numbers only. The light shape for the screen and the exact solid are
// made from them when asked for and can be thrown away again (see light.hpp and solid.hpp).
//
// Part coordinates. A member: x along it from its start, y up the depth of its section, z
// across its width. A plate: x and y in its own plane, z through its thickness, centred.
#pragma once

#include <akriti/parts/section.hpp>
#include <akriti/types.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace ak::parts {

// Where a part's own axes sit in the model. Right handed, unit axes.
struct Frame {
  Vec3 origin, x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
  Vec3 point(const Vec3& p) const { return origin + x * p.x + y * p.y + z * p.z; }
  Vec3 direction(const Vec3& d) const { return x * d.x + y * d.y + z * d.z; }
  Vec3 localPoint(const Vec3& p) const {
    const Vec3 v = p - origin;
    return {v.dot(x), v.dot(y), v.dot(z)};
  }
  Vec3 localDirection(const Vec3& d) const { return {d.dot(x), d.dot(y), d.dot(z)}; }
  bool operator==(const Frame&) const = default;
};

struct Cut {
  enum Kind {
    Plane,  // everything on the side the normal points to goes
    Prism,  // what lies inside an outline pushed along `dir` from `from` to `to` goes
  };
  Kind kind = Plane;
  Vec3 point, normal;          // Plane
  std::vector<Vec3> outline;   // Prism: a flat polygon
  Vec3 dir;                    // Prism: unit
  double from = -1e5, to = 1e5;
  bool fitting = false;        // Plane: an end plane that may also make the member longer
  int atEnd = -1;              // fitting: 0 the start, 1 the end
  bool operator==(const Cut&) const = default;
};

struct Hole {
  Vec3 at, dir{0, 0, 1};       // a point on the axis and its direction (unit)
  double diameter = 0;
  double slotLength = 0;       // a slot: how far the two half circles lie apart
  Vec3 slotDir{1, 0, 0};
  double from = -1e5, to = 1e5;  // along dir: the stretch that is drilled
  bool operator==(const Hole&) const = default;
};

struct Part {
  enum Form { Member, Plate };
  Form form = Member;
  Section section;              // Member
  double length = 0;            // Member: along x
  std::vector<Vec3> outline;    // Plate: corners in x, y
  double thickness = 0;         // Plate
  std::vector<Cut> cuts;
  std::vector<Hole> holes;
  std::string material;
  bool operator==(const Part&) const = default;
};

// The same numbers give the same key: equal parts share one shape.
std::uint64_t geometryKey(const Part& p);

}  // namespace ak::parts
