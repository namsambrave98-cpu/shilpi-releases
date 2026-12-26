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
std::vector<TopoDS_Shape> splitCurve(const TopoDS_Shape& curve, const std::vector<TopoDS_Shape>& cutters, double tolerance = 1e-6);
// Cut `curve` at the cutters and drop the piece nearest `pick`; the remaining
// pieces are joined where they still touch.
std::vector<TopoDS_Shape> trimCurve(const TopoDS_Shape& curve, const std::vector<TopoDS_Shape>& cutters,
                                    const Vec3& pick, double tolerance = 1e-6);
// Lengthen an open curve's end nearest `pick` in a straight line by `length`.
TopoDS_Shape extendCurve(const TopoDS_Shape& curve, const Vec3& pick, double length);

// ---- annotations ------------------------------------------------------------
// Points per kind:
//   Text        [position]
//   Dot         [position]                      a label that always faces you, the same size on screen
//   Linear      [first point, second point, dimension line location]  (horizontal or vertical on the plane)
//   Aligned     [first point, second point, dimension line location]
//   Rotated     [first point, second point, dimension line location, first point + measuring direction]
//   Radius      [centre, point on the circle, text location]
//   Diameter    [centre, point on the circle, text location]
//   Angle       [vertex, point on first leg, point on second leg, arc location]; measures the side the arc is on
//   Ordinate    [base point, measured point, end of the leader, base point + measuring direction]
//   CentreMark  [centre, point on the circle]
//   ArcLength   [centre, start of the arc, end of the arc, dimension line location]; anticlockwise on the plane
//   Jogged      [centre, point on the circle, text location, centre shown instead, where the line bends]
//   Leader      [arrow tip, bends..., text location]
//   Area, CurveLength, Volume   as Text or Leader; measured from `refs`
//   Table       [top left corner]; `text` holds rows on lines and cells between tabs
// Fills in everything below "Filled in by" and returns the lines. annotation::resolve first
// takes the style and the measured objects from the document.
TopoDS_Shape build(Annotation& a);
// The same as plain lines and arcs, for the drafting screen.
struct Stroke {
  enum Kind { Line, Arc, Curve, Point } kind = Line;
  Vec3 a, b;                          // from, to
  Vec3 centre;                        // Arc: anticlockwise on the annotation's plane
  double sweep = 0;                   // Arc: degrees
  std::vector<Vec3> through;          // Curve
};
std::vector<Stroke> draw(Annotation& a);
// The way a Linear dimension from p to q measures when its line goes through `at`.
Vec3 linearAxis(const Plane& pl, const Vec3& p, const Vec3& q, const Vec3& at);
// The measured value for a dimension (mm, mm2, mm3 or degrees); 0 for text and leaders.
double measure(const Annotation& a);
// The measurement as it is written: "600", "4'-1 1/4\"", "R250", "\u00D8500", "45\u00B0".
std::string formatMeasure(const Annotation& a, double value);
// Kinds that measure something.
bool isDimension(const Annotation& a);
int pieces(const TopoDS_Shape& curve);  // how many edges a curve is made of

// Apply a point mapping (any transform) to an annotation and rebuild it.
using PointMap = std::function<Vec3(const Vec3&)>;
TopoDS_Shape mapAnnotation(Annotation& a, const PointMap& f);

// The filled arrowheads at the ends of a curve that has them (DraftingComponent::arrows).
std::vector<std::vector<Vec3>> curveArrows(const Object& o);

// ---- construction planes ----------------------------------------------------
// The plane of a planar curve, face or surface, oriented like `hint` where possible.
std::optional<Plane> planeOf(const TopoDS_Shape& s, const Plane& hint);
Plane plane3Pt(const Vec3& origin, const Vec3& xPoint, const Vec3& yPoint);

}  // namespace ak::drafting
