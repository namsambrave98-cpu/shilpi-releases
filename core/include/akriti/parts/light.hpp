// The light shape of a part, made straight from its numbers: flat plates with sharp corners,
// notches and drilled holes. No exact solid is built. This is what the screen shows.
#pragma once

#include <akriti/mesh.hpp>
#include <akriti/parts/part.hpp>
#include <akriti/parts/region.hpp>

#include <vector>

namespace ak::parts {

// One plate of a part with the cuts and holes worked in, in its own flat coordinates.
struct Slab {
  Vec3 origin, s, q, n;        // part coordinates of (0,0,0) and the three unit axes
  double thick = 0;
  char face = 'v';             // v web front, o top, u bottom, h web back, B plate
  std::vector<Piece> pieces;   // at the middle of the thickness
  // Planes that cut the ends at a slope: the outline moves along s as one goes through the thickness.
  struct End {
    double a, b, c, k;         // a*s + b*q + c*d = k
  };
  std::vector<End> ends;
  Vec3 point(double sv, double qv, double d) const { return origin + s * sv + q * qv + n * d; }
};
std::vector<Slab> slabs(const Part& part, int holeSides = 12);

// The mesh in part coordinates. Faces that are one flat or round face are grouped (ngons).
// `holeSides` 0 leaves the holes out: very large models show them only in drawings and exports.
Mesh lightMesh(const Part& part, int holeSides = 12);

}  // namespace ak::parts
