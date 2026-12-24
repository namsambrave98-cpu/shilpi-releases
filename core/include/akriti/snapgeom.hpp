// Akriti core: exact points on edges for object snaps (nearest, perpendicular, tangent,
// quadrant, knot, centre, intersection). The view finds which edges are near the cursor
// from their display polylines; these functions then work on the true curves.
#pragma once

#include <akriti/types.hpp>

#include <TopoDS_Shape.hxx>

#include <optional>
#include <vector>

namespace ak::snapgeom {

// Edge `index` (1-based, TopExp order) of a shape; null when there is none.
TopoDS_Shape edgeOf(const TopoDS_Shape& shape, int index);

std::optional<Vec3> nearest(const TopoDS_Shape& edge, const Vec3& p);
// Points where a line from `from` meets the curve at a right angle.
std::vector<Vec3> perpendicular(const TopoDS_Shape& edge, const Vec3& from);
// Points where a line from `from`, seen along the plane's normal, touches the curve.
std::vector<Vec3> tangent(const TopoDS_Shape& edge, const Vec3& from, const Plane& plane);
// Highest, lowest, leftmost and rightmost points of a curve in a plane (not of straight lines).
std::vector<Vec3> quadrants(const TopoDS_Shape& edge, const Plane& plane);
std::vector<Vec3> knots(const TopoDS_Shape& edge);
// Unit directions of the curves of a shape that pass through `p` (within `tol`).
std::vector<Vec3> tangentsAt(const TopoDS_Shape& shape, const Vec3& p, double tol = 1e-3);
// Centre of a circle, arc or ellipse.
std::optional<Vec3> centre(const TopoDS_Shape& edge);
std::optional<Vec3> middle(const TopoDS_Shape& edge);
// Where two edges cross, starting from a guess.
std::optional<Vec3> intersection(const TopoDS_Shape& a, const TopoDS_Shape& b, const Vec3& guess, double tol = 1e-3);
// The corners' average of a closed planar polyline (a wire of straight edges).
std::optional<Vec3> polylineCentre(const TopoDS_Shape& wire);

}  // namespace ak::snapgeom
