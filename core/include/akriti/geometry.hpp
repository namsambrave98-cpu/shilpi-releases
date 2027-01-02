// Akriti core: modelling operations on OpenCASCADE shapes.
//
// Every operation returns a NamedShape so persistent face names flow through.
// Errors are reported by throwing ak::GeometryError with a plain message.
#pragma once

#include <optional>
#include <akriti/naming.hpp>
#include <akriti/shape.hpp>
#include <akriti/types.hpp>

#include <TopoDS_Shape.hxx>

#include <stdexcept>
#include <string>
#include <vector>

class GProp_GProps;
class gp_Trsf;

namespace ak {

struct GeometryError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

namespace geom {

// ---- curves -------------------------------------------------------------
NamedShape point(const Vec3& p);
NamedShape line(const Vec3& a, const Vec3& b);
NamedShape polyline(const std::vector<Vec3>& pts, bool closed = false);
NamedShape circle(const Plane& plane, double radius);
NamedShape arc3pt(const Vec3& a, const Vec3& mid, const Vec3& b);
NamedShape circle3pt(const Vec3& a, const Vec3& b, const Vec3& c);
// The circle that best fits three or more points, in the plane that best fits them (`up` picks its side).
NamedShape fitCircle(const std::vector<Vec3>& points, const Vec3& up);
// A circle in `plane` touching two curves with a radius, or three curves; of those there are, the one
// that touches nearest the places given.
NamedShape tangentCircle(const std::vector<TopoDS_Shape>& curves, const std::vector<Vec3>& near, double radius, const Plane& plane);
Vec3 tangentAt(const TopoDS_Shape& curve, const Vec3& near);   // the way a curve runs, at the place nearest `near`
// From `start` round `centre` by `degrees`, counterclockwise about `normal` (negative: the other way).
NamedShape arcFrom(const Vec3& centre, const Vec3& start, double degrees, const Vec3& normal);
// From `a` to `b`, leaving `a` towards `direction`.
NamedShape arcToward(const Vec3& a, const Vec3& b, const Vec3& direction);
NamedShape rectangle(const Plane& plane, const Vec3& c1, const Vec3& c2);
NamedShape ellipse(const Plane& plane, double r1, double r2);
NamedShape polygon(const Plane& plane, double radius, int sides);
// Interpolated curve through points (Rhino: InterpCrv).
// `knots` spaces the parameters by the distance between points (Chord), evenly, or by its square root.
enum class Knots { Chord, Uniform, SqrtChord };
NamedShape interpCurve(const std::vector<Vec3>& pts, bool closed = false, Knots knots = Knots::Chord);
// The same with a chosen degree, and the way an open curve leaves its start or reaches its end held.
NamedShape interpCurve(const std::vector<Vec3>& pts, bool closed, Knots knots, int degree, const std::optional<Vec3>& leaving,
                       const std::optional<Vec3>& arriving);
// Control-point NURBS curve (Rhino: Curve), degree 3 by default. `periodic` closes it smoothly, the
// points being its control points all the way round.
NamedShape controlPointCurve(const std::vector<Vec3>& pts, int degree = 3, bool periodic = false);
NamedShape offsetCurve(const TopoDS_Shape& planarCurve, double distance, const Plane& plane, bool sharp = true);
// The Offset command's choices, as Rhino names them.
struct OffsetStyle {
  enum class Corner { Sharp, Round, Smooth, Chamfer, None };
  Corner corner = Corner::Sharp;  // what fills an outside corner
  bool loose = false;             // move control points instead of fitting the true offset; corners come apart
  bool trim = true;               // cut back the pieces that cross at inside corners
  double tolerance = 0;           // mm, for refitting free-form pieces; 0 = as the kernel makes them
};
// One or more curves, offset in the curve's own plane; a straight line uses `cplane`.
std::vector<NamedShape> offsetCurves(const TopoDS_Shape& curve, double distance, const Plane& cplane, const OffsetStyle& style);
NamedShape joinCurves(const std::vector<TopoDS_Shape>& curves, double tol);
NamedShape filletCurves(const TopoDS_Shape& planarWire, double radius);

// ---- solids and surfaces ---------------------------------------------------
NamedShape box(const Vec3& c1, const Vec3& c2);
NamedShape boxOnPlane(const Plane& plane, const Vec3& corner, double dx, double dy, double dz);
NamedShape sphere(const Vec3& center, double radius);
NamedShape cylinder(const Plane& base, double radius, double height);
NamedShape cone(const Plane& base, double r1, double r2, double height);
NamedShape torus(const Plane& plane, double majorR, double minorR);
// The regions closed flat curves enclose: a curve inside another is a hole in it.
std::vector<TopoDS_Shape> planarRegions(const std::vector<TopoDS_Shape>& closedCurves);
NamedShape planarSurface(const std::vector<TopoDS_Shape>& closedCurves);
NamedShape planeSurface(const Plane& plane, double w, double h);

NamedShape extrude(const NamedShape& profile, const Vec3& direction, bool cap = true);
NamedShape revolve(const NamedShape& profile, const Vec3& axisPoint, const Vec3& axisDir, double angleDeg);
NamedShape loft(const std::vector<NamedShape>& sections, bool solid = false, bool ruled = false);
NamedShape sweep1(const NamedShape& rail, const NamedShape& profile, bool solid = false);
// endRadius > 0: the radius changes evenly from `radius` at the start to it at the end.
// `along`: radii part way, as (fraction of the rail, radius), for a rail without corners.
NamedShape pipe(const NamedShape& rail, double radius, double endRadius = 0, const std::vector<std::pair<double, double>>& along = {});

// These throw rather than return a shape with nothing in it.
NamedShape booleanUnion(const std::vector<NamedShape>& shapes, bool mergeFaces = true);   // mergeFaces: flat neighbours become one
NamedShape booleanDifference(const NamedShape& a, const std::vector<NamedShape>& tools);
NamedShape booleanIntersection(const NamedShape& a, const NamedShape& b);
// True when a difference took nothing away: no new faces, and the same area and volume.
bool sameExtent(const TopoDS_Shape& before, const TopoDS_Shape& after);
NamedShape fillet(const NamedShape& solid, double radius, const std::vector<std::string>& edgeNames = {});
NamedShape chamfer(const NamedShape& solid, double distance, const std::vector<std::string>& edgeNames = {});
NamedShape shell(const NamedShape& solid, double thickness, const std::vector<std::string>& openFaceNames);
// sharp: where faces come apart they are run on until they meet; otherwise the gap is rounded.
NamedShape offsetSurface(const NamedShape& shape, double distance, bool sharp = false);
NamedShape thickenSurface(const NamedShape& s, double distance, bool sharp = false);  // a closed solid
NamedShape cap(const NamedShape& openShape);
std::vector<NamedShape> explode(const NamedShape& shape);

// Plane cut of a shape: the section curves where the plane meets it.
NamedShape section(const TopoDS_Shape& shape, const Plane& plane);
// Split a shape by a plane into two halves (kept as one compound).
NamedShape splitByPlane(const NamedShape& shape, const Plane& plane);

// ---- transforms ---------------------------------------------------------------
NamedShape transform(const NamedShape& s, const gp_Trsf& t);
NamedShape move(const NamedShape& s, const Vec3& delta);
NamedShape rotate(const NamedShape& s, const Vec3& center, const Vec3& axis, double angleDeg);
NamedShape scale(const NamedShape& s, const Vec3& center, double factor);
NamedShape scaleNonUniform(const NamedShape& s, const Vec3& center, const Vec3& factors);
NamedShape mirror(const NamedShape& s, const Vec3& p, const Vec3& normal);

// ---- analysis ------------------------------------------------------------------
BBox boundingBox(const TopoDS_Shape& s, bool optimal = false);
BBox boundingBox(const Shape& s, bool optimal = false);
double volume(const TopoDS_Shape& s);
double area(const TopoDS_Shape& s);
double length(const TopoDS_Shape& s);
Vec3 centroid(const TopoDS_Shape& s);
// Area (volume = false) or volume, centroid and moments, integrated until they are right to 9 digits. The
// kernel's quick version samples each surface at a fixed set of points and can be far off on spline surfaces.
GProp_GProps massProperties(const TopoDS_Shape& s, bool volume);
double distance(const TopoDS_Shape& a, const TopoDS_Shape& b);
Vec3 closestPoint(const TopoDS_Shape& s, const Vec3& p);  // the point of a curve or surface nearest p
bool isValid(const TopoDS_Shape& s);
std::string describe(const TopoDS_Shape& s);  // "closed solid, 6 faces, 12 edges"

// ---- fabrication -----------------------------------------------------------------
// Flatten curves onto a plane (Rhino: Project to CPlane, here as a copy).
NamedShape flattenToPlane(const TopoDS_Shape& s, const Plane& plane);
// Hidden-line 2D view of shapes, seen along viewDir, laid flat on the XY plane.
// Returns visible edges and, separately, hidden edges.
struct Make2DResult {
  TopoDS_Shape visible;
  TopoDS_Shape hidden;
};
Make2DResult make2D(const std::vector<TopoDS_Shape>& shapes, const Vec3& viewDir, const Vec3& up, bool exact = true);
// Lay a planar face (or the largest planar face of a solid) flat on world XY.
NamedShape flatProfile(const TopoDS_Shape& s);

}  // namespace geom


}  // namespace ak
