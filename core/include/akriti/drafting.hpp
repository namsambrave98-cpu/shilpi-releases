// Akriti core: drafting operations for the Draft persona.
//
// Trim and split cut planar curves at other curves; dimensions and text are
// Annotation objects whose lines and arrowheads are rebuilt from their defining
// points; hatches fill closed planar regions with line patterns.
#pragma once

#include <akriti/document.hpp>
#include <akriti/types.hpp>

#include <TopoDS_Shape.hxx>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ak::drafting {

// ---- trim and split ---------------------------------------------------------
// True when every vertex of the curve joins two edges (a closed loop).
bool isClosed(const TopoDS_Shape& curve);
// Cut `curve` where the cutters cross it; returns the pieces in order.
std::vector<TopoDS_Shape> splitCurve(const TopoDS_Shape& curve, const std::vector<TopoDS_Shape>& cutters);
// Cut `curve` at the cutters and drop the piece nearest `pick`; the remaining
// pieces are joined where they still touch.
std::vector<TopoDS_Shape> trimCurve(const TopoDS_Shape& curve, const std::vector<TopoDS_Shape>& cutters,
                                    const Vec3& pick);
// Lengthen an open curve's end nearest `pick` in a straight line by `length`.
TopoDS_Shape extendCurve(const TopoDS_Shape& curve, const Vec3& pick, double length);

// ---- annotations ------------------------------------------------------------
// Points per kind:
//   Text      [position]
//   Linear    [first point, second point, dimension line location]  (horizontal or vertical on the plane)
//   Aligned   [first point, second point, dimension line location]
//   Radius    [centre, point on the circle, text location]
//   Diameter  [centre, point on the circle, text location]
//   Angle     [vertex, point on first leg, point on second leg, arc location]
//   Leader    [arrow tip, bends..., text location]
// Fills in display, textPoint and textDir, and returns the lines and arrowheads.
TopoDS_Shape build(Annotation& a);
// The measured value for a dimension (mm or degrees); 0 for text and leaders.
double measure(const Annotation& a);
// Format a measurement the way drawings show it: "600", "12.5", "R250", "Ø500", "45°".
std::string formatMeasure(const Annotation& a, double value);

// Apply a point mapping (any transform) to an annotation and rebuild it.
using PointMap = std::function<Vec3(const Vec3&)>;
TopoDS_Shape mapAnnotation(Annotation& a, const PointMap& f);

// ---- hatches ----------------------------------------------------------------
// Pattern names: Solid, Lines (45 degrees), Cross, Grid, Horizontal, Vertical, Insulation.
std::vector<std::string> hatchPatterns();
// Fill the region bounded by closed planar curves (holes allowed) with a pattern.
// Returns a face for Solid, otherwise the clipped pattern lines.
TopoDS_Shape hatch(const std::vector<TopoDS_Shape>& boundaries, const std::string& pattern, double scale,
                   double angleDeg);

// ---- construction planes ----------------------------------------------------
// The plane of a planar curve, face or surface, oriented like `hint` where possible.
std::optional<Plane> planeOf(const TopoDS_Shape& s, const Plane& hint);
Plane plane3Pt(const Vec3& origin, const Vec3& xPoint, const Vec3& yPoint);

}  // namespace ak::drafting
