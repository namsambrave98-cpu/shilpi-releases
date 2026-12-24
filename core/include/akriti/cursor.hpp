// Akriti core: where the next point lands while a command asks for one.
//
// The view gives a ray under the mouse and, when there is one, an object snap. This
// module applies the drawing aids to them: grid snap, ortho, planar, a typed distance or
// angle, the Tab direction lock and elevator mode. It knows nothing about windows, so the
// rules are tested on their own.
#pragma once

#include <akriti/types.hpp>

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ak::cursor {

struct Aids {
  // Switches that stay on
  bool ortho = false;          // hold to multiples of orthoAngle from the last point
  double orthoAngle = 90;
  bool planar = false;         // stay level with the last point
  bool grid = false;
  double gridStep = 1;
  // Set for one point only; clearOnce() after the point is given
  std::optional<double> distance;  // typed: this far from the last point; negative: any multiple of it
  std::optional<double> angle;     // typed as <angle: any multiple of it from the construction plane's x axis
  enum class Lock { None, Line, Circle } lock = Lock::None;  // Tab: once for a line, twice for a circle
  Vec3 lockPoint;                  // where the cursor was when Tab was pressed
  std::optional<Vec3> elevator;    // Ctrl+click: move straight up or down from here
  Vec3 elevatorAxis{0, 0, 1};

  bool anyOnce() const { return distance || angle || lock != Lock::None || elevator; }
  void clearOnce() {
    distance.reset();
    angle.reset();
    lock = Lock::None;
    elevator.reset();
  }
  // The next Tab state: free, line, circle, free.
  void pressTab(const Vec3& at);
};

struct Track {
  Vec3 point;
  std::string kind;                            // what held the point: "Ortho", "Grid", "Lock" ...
  std::vector<std::pair<Vec3, Vec3>> guides;   // a line through these two points shows what holds it
  bool circle = false;                         // the guide is a circle about the last point instead
  double radius = 0;
};

// `base` is the last point given (none before a command's first point). `osnap` is the
// object snap under the cursor, when there is one: it wins over grid snap and ortho, and
// is measured onto a locked line, a typed distance or an elevator.
Track track(const Vec3& rayOrigin, const Vec3& rayDir, const Plane& cplane, const std::optional<Vec3>& base,
            const std::optional<Vec3>& osnap, const Aids& aids);

// Text typed while a point is wanted. "40" sets a distance, "<30" an angle; with an
// elevator set, a number gives the point itself. Returns false when the text is not a
// constraint (coordinates, options).
enum class Typed { No, Constraint, Point };
Typed typed(const std::string& text, const std::optional<Vec3>& base, Aids& aids, Vec3& point,
            LengthUnit units = LengthUnit::Millimetre);  // the file's, for a distance typed with a unit

}  // namespace ak::cursor
