// One view of a set of pieces, worked out from their light meshes: the lines seen and the lines
// hidden, in the view's own flat coordinates (mm of model).
#pragma once

#include <akriti/parts/part.hpp>
#include <akriti/types.hpp>

#include <array>
#include <optional>
#include <vector>

namespace ak::steel::view {

struct Flat {
  double x = 0, y = 0;
};
struct Line {
  Flat a, b;
  int piece = -1;
};

// A piece to draw: triangles in model coordinates.
struct Solid {
  std::vector<std::array<Vec3, 3>> tris;
  int piece = -1;
};

struct Camera {
  Vec3 right{1, 0, 0}, up{0, 0, 1};
  Vec3 towards() const { return right.cross(up); }    // to the viewer
  Flat flat(const Vec3& p) const { return {p.dot(right), p.dot(up)}; }
};

// A box in its own axes that the view keeps to (a connection drawing shows only the joint).
struct Zone {
  parts::Frame frame;
  Vec3 lo, hi;
};

struct Drawn {
  std::vector<Line> seen, hidden, cut;   // cut: where the zone's box slices a member
  Flat lo{1e300, 1e300}, hi{-1e300, -1e300};
  bool empty() const { return hi.x < lo.x; }
};

Drawn draw(const std::vector<Solid>& solids, const Camera& camera, bool hidden, const std::optional<Zone>& zone = std::nullopt);

}  // namespace ak::steel::view
