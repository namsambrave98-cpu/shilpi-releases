// Akriti core: the construction planes that CPlane and Auto CPlane make, as plain geometry.
#pragma once

#include <akriti/types.hpp>

#include <optional>
#include <string>

namespace ak::cplanes {

// A plane square to `normal`. Its x axis is level (square to the world's z) where that means
// something, and the world's x where the plane itself is level.
Plane fromNormal(const Vec3& origin, const Vec3& normal);
// The six standard planes, by name (Top, Bottom, Front, Back, Left, Right), any case.
std::optional<Plane> standard(const std::string& name);
// The same plane moved along its normal: by a distance, or until it passes through a point.
Plane elevated(const Plane& p, double distance);
Plane through(const Plane& p, const Vec3& point);
// Turned about the line a->b, by degrees counter-clockwise looking down the line from b.
Plane rotated(const Plane& p, const Vec3& a, const Vec3& b, double degrees);
// The normal the other way; x stays.
Plane flipped(const Plane& p);
// Square to `current`, holding the line origin->xPoint, with y along the current normal.
std::optional<Plane> vertical(const Plane& current, const Vec3& origin, const Vec3& xPoint);
// z from the origin towards the point.
std::optional<Plane> zAxis(const Vec3& origin, const Vec3& zPoint);

// How Auto CPlane turns the axes on a picked face.
enum class Align { Object, World, View };
// `objectX`: the face's or curve's own first direction. `viewUp`: up on the screen.
Plane aligned(const Vec3& origin, const Vec3& normal, Align mode, const Vec3& objectX, const Vec3& viewUp);

}  // namespace ak::cplanes
