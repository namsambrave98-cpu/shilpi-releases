// Akriti core: SmartTrack. Points remembered while a command asks for points, the temporary
// lines through them, and where the cursor is held on those lines and on guides. It knows
// nothing about windows: the view hands in how a model point falls on the screen.
#pragma once

#include <akriti/types.hpp>

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ak::tracking {

struct Settings {
  bool on = true;              // SmartTrack and guides
  double delayMs = 450;        // rest this long on a snap to remember it
  int maxPoints = 6;           // then the oldest goes
  bool smartOrtho = true;      // the last point is tracked from along the ortho directions
  bool smartTangents = true;   // ...and along the tangent and square to the curve it was picked on
  bool parallels = false;      // lines parallel to those tangents through the other points
  bool semiPermanent = false;  // remembered points outlast each pick of a command
  bool cplaneOrigin = false;   // the construction plane's origin is always tracked from
  bool dotted = true;          // tracking lines are drawn dotted
};

struct Point {
  Vec3 at;
  std::vector<Vec3> tangents;  // unit directions of the curve it lies on, if any
};

// The remembered points, oldest first.
class Points {
 public:
  const std::vector<Point>& all() const { return points_; }
  bool empty() const { return points_.empty(); }
  // Remember a point; one already there moves to the newest place. The oldest go past `max`.
  void add(const Point& p, int max);
  void clear() { points_.clear(); }

 private:
  std::vector<Point> points_;
};

// Snaps that are remembered by resting on them; other places need a tap of Ctrl.
bool restingCaptures(const std::string& snapKind);

struct Line {
  Vec3 at;          // a point on it
  Vec3 dir;         // unit
  int point = -1;   // which tracked point it goes through; -1: a guide
  enum class Kind { Ortho, Tangent, Perp, Parallel, Guide } kind = Kind::Ortho;
};

// The lines through the tracked points: the ortho directions of the construction plane and its
// normal, then tangents, perpendiculars and parallels where the settings ask for them.
std::vector<Line> lines(const std::vector<Point>& points, const Plane& cplane, double orthoAngle, const Settings& s);

// Where a model point falls on the screen, in pixels; false when it cannot be seen.
using Project = std::function<bool(const Vec3&, double&, double&)>;

struct Hold {
  Vec3 point;
  std::vector<int> lines;  // indices into what was handed in: one, or two where they cross
  int tracked = -1;        // the cursor is on this tracked point itself
};

// The cursor at screen (mx, my), looking along the ray: a tracked point under it, else where two
// lines cross under it, else the nearest point of one line within `reach` pixels.
std::optional<Hold> hold(const std::vector<Line>& lines, const std::vector<Point>& points, const Vec3& rayOrigin,
                         const Vec3& rayDir, double mx, double my, double reach, const Project& project);

// The point a typed distance gives on a line, from where the line's point is, towards the cursor.
Vec3 along(const Line& line, const Vec3& cursor, double distance);
// Distance and angle (degrees, counter-clockwise from the plane's x) of the cursor from a point.
std::pair<double, double> polar(const Vec3& from, const Vec3& cursor, const Plane& cplane);

}  // namespace ak::tracking
