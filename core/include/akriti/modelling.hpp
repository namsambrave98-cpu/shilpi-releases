// Akriti core: curve, transform and solid tools that sit beside the surface set
// (Helix, Spiral, Catenary, the conics, curve blends, Divide, ArrayCrv, Orient,
// CreateSolid, BooleanSplit, CurveBoolean, MoveFace, BlendEdge ...).
//
// Command names follow the habits of NURBS modellers; the methods are Akriti's
// own, built on OpenCASCADE. Each function throws ak::GeometryError with a plain
// message when it cannot do what was asked.
#pragma once

#include <akriti/types.hpp>

#include <TopoDS_Shape.hxx>
#include <gp_Trsf.hxx>

#include <optional>
#include <vector>

namespace ak::mdl {

// ---- curves -----------------------------------------------------------------
// Helix around the axis a→b. startDir picks where the first turn starts.
TopoDS_Shape helix(const Vec3& a, const Vec3& b, double radius, double turns, bool leftHanded, const Vec3& startDir);
// Spiral from radius r1 to r2 along the axis a→b. When a and b coincide the
// spiral is flat, on the plane through a with the given normal.
TopoDS_Shape spiral(const Vec3& a, const Vec3& b, double r1, double r2, double turns, const Vec3& normal,
                    const Vec3& startDir, bool clockwise = false);
// Hanging chain between two points; sag is the depth of the lowest point below the lower end.
TopoDS_Shape catenary(const Vec3& a, const Vec3& b, double sag, const Vec3& up);
double catenarySagForLength(const Vec3& a, const Vec3& b, double length, const Vec3& up);
double catenarySagThrough(const Vec3& a, const Vec3& b, const Vec3& through, const Vec3& up);
// Parabola by its vertex and focus, running out to the side of `end`.
TopoDS_Shape parabola(const Vec3& vertex, const Vec3& focus, const Vec3& end, const Vec3& fallbackNormal);
// One branch of a hyperbola by centre, vertex and a point it passes through.
TopoDS_Shape hyperbola(const Vec3& centre, const Vec3& vertex, const Vec3& end, const Vec3& fallbackNormal);
// Conic section from start to end with tangents meeting at apex; rho 0.5 is a parabola,
// below is an ellipse, above a hyperbola.
TopoDS_Shape conic(const Vec3& start, const Vec3& apex, const Vec3& end, double rho);
// Two arcs that join two curves, tangent to both. The ends are the ones nearest the given places;
// with none given, the ends that are nearest each other.
TopoDS_Shape arcBlend(const TopoDS_Shape& c1, const TopoDS_Shape& c2, const Vec3* near1 = nullptr, const Vec3* near2 = nullptr,
                      double ratio = 1);   // the first arc's reach against the second's
// Curve that joins two curves at ends chosen in the same way. Each end matches its curve in position (0),
// tangency (1), curvature (2) or the change of curvature (3).
TopoDS_Shape blendCrv(const TopoDS_Shape& c1, const TopoDS_Shape& c2, int first, int second, double bulge = 1.0, const Vec3* near1 = nullptr,
                      const Vec3* near2 = nullptr);
// Close an open curve, by a straight segment or by moving its end to its start.
TopoDS_Shape closeCrv(const TopoDS_Shape& c, bool moveEnd);
// Points that split a curve into `segments` equal lengths (ends included on open curves).
std::vector<Vec3> divideCount(const TopoDS_Shape& c, int segments);
// A helix or spiral wound round a curve: `turns` times, from `radius` out from it at the start to `radius1` at the end.
TopoDS_Shape coil(const TopoDS_Shape& path, double radius, double radius1, double turns, bool leftHanded);
// Points every `length` along a curve, from its start.
std::vector<Vec3> divideLength(const TopoDS_Shape& c, double length);
// One smooth NURBS curve of the given degree within `tol` of the original.
TopoDS_Shape fitCrv(const TopoDS_Shape& c, int degree, double tol, int* poleCount = nullptr);
// The same, but corners sharper than `kinkDegrees` stay corners: each smooth stretch is fitted on its own.
TopoDS_Shape fitCrvKeeping(const TopoDS_Shape& c, int degree, double tol, double kinkDegrees, int* poleCount = nullptr);
// Offset a curve that lies on a surface, across the surface, by distance (negative: other side).
TopoDS_Shape offsetCrvOnSrf(const TopoDS_Shape& curve, const TopoDS_Shape& surface, double distance);
// Curve with its direction reversed (the geometry itself is rebuilt).
TopoDS_Shape reverseCurve(const TopoDS_Shape& c);
// True when two curves run broadly the same way.
bool sameDirection(const TopoDS_Shape& c, const TopoDS_Shape& ref);
// Start point, end point and length of a curve, honouring edge orientation.
void curveEnds(const TopoDS_Shape& c, Vec3& start, Vec3& end, Vec3& startTangent, Vec3& endTangent);

// ---- transforms -------------------------------------------------------------
enum class FrameMode { Freeform, Roadlike, NoRotation };
// Transforms that carry the start of a path to `count` places spaced evenly along it
// (the first is the identity).
std::vector<gp_Trsf> curveFrames(const TopoDS_Shape& path, int count, FrameMode mode, const Vec3& up);
// Move, rotate and (optionally) scale so a1→a2 lands on b1→b2.
gp_Trsf orient2(const Vec3& a1, const Vec3& a2, const Vec3& b1, const Vec3& b2, bool scale);
// Move and rotate so the frame a1,a2,a3 lands on b1,b2,b3.
gp_Trsf orient3(const Vec3& a1, const Vec3& a2, const Vec3& a3, const Vec3& b1, const Vec3& b2, const Vec3& b3);
// p' = centre + M (p - centre), with M given by rows.
TopoDS_Shape affine(const TopoDS_Shape& s, const Vec3& centre, const double m[3][3]);
// Scale factors along the three axes of a plane, as a matrix for affine().
void planeScaleMatrix(const Plane& p, double fx, double fy, double fz, double m[3][3]);

// ---- solids -----------------------------------------------------------------
TopoDS_Shape ellipsoid(const Plane& p, double rx, double ry, double rz);
TopoDS_Shape pyramid(const Plane& base, double radius, int sides, double height);
// Closed solids bounded by surfaces that cross or meet one another.
std::vector<TopoDS_Shape> createSolid(const std::vector<TopoDS_Shape>& shapes);
// Pieces of a solid inside and outside the cutting objects.
std::vector<TopoDS_Shape> booleanSplit(const TopoDS_Shape& solid, const std::vector<TopoDS_Shape>& tools);
// Outlines of the regions of flat curves that contain the picked points (a second point in a region
// lets it go), or of every region. `used` says which curves bound a region that was taken.
std::vector<TopoDS_Shape> curveBoolean(const std::vector<TopoDS_Shape>& curves, const std::vector<Vec3>& picks,
                                       bool combine, const Plane& fallback, bool everyRegion = false,
                                       std::vector<bool>* used = nullptr);
// What is left of each curve once the stretches that became part of `outlines` are taken out. Nothing for a
// curve that gave no stretch to them (leave it as it is); an empty list for one that gave all of itself.
std::vector<std::optional<std::vector<TopoDS_Shape>>> curveLeftovers(const std::vector<TopoDS_Shape>& curves,
                                                                     const std::vector<TopoDS_Shape>& outlines);
// Move one face of a solid along its normal; the faces around it stretch to follow.
TopoDS_Shape moveFace(const TopoDS_Shape& solid, const TopoDS_Shape& face, double distance);
// Fillet edges with a curvature-continuous blend. `smoothCount` reports how many
// blends became curvature-continuous (others stay round).
TopoDS_Shape blendEdge(const TopoDS_Shape& solid, const std::vector<TopoDS_Shape>& edges, double radius,
                       int* smoothCount = nullptr, int* total = nullptr);

// ---- holes (holes.cpp)
// Drill a round hole into the face nearest `pointOnSurface`, straight in along its
// normal; `depth` <= 0 goes right through.
TopoDS_Shape drillCylinder(const TopoDS_Shape& s, const Vec3& pointOnSurface, double radius, double depth,
                           Vec3* centre = nullptr, Vec3* direction = nullptr, double pointAngle = 180,
                           const Vec3* along = nullptr);   // along: drill this way (towards the surface) instead of square to it
// Cut flat closed curves through a solid or polysurface along `direction`: to `depth`,
// or right through both ways when `bothSides` (or depth <= 0).
TopoDS_Shape cutHoleFromCurves(const TopoDS_Shape& s, const std::vector<TopoDS_Shape>& curves, const Vec3& direction,
                               double depth, bool bothSides);
// Place a flat closed curve's `base` point on the surface at `target`, facing along the
// surface, turned by `turn` radians, and cut it in (depth <= 0: through).
TopoDS_Shape placeHole(const TopoDS_Shape& s, const TopoDS_Shape& profile, const Vec3& base, const Vec3& target,
                       double depth, double turn, const Vec3& up = {0, 0, 1});
// Revolve a profile round its axis into a drill shape and sink it at `target`, the axis
// start on the surface and the axis pointing in.
TopoDS_Shape revolvedHole(const TopoDS_Shape& s, const TopoDS_Shape& profile, const Vec3& axisStart, const Vec3& axisEnd,
                          const Vec3& target);
// An existing hole, found from an edge round its rim: the hole as a solid, the object
// with the hole filled in, the middle of the rim and the direction into the object.
struct HoleParts {
  TopoDS_Shape hole, filled;
  Vec3 rimCentre, direction;
};
HoleParts takeHole(const TopoDS_Shape& s, const TopoDS_Shape& rimEdge);
TopoDS_Shape cutHole(const TopoDS_Shape& s, const TopoDS_Shape& hole);
// A surface or polysurface with every inner trim boundary removed.
TopoDS_Shape untrimHoles(const TopoDS_Shape& s);

}  // namespace ak::mdl
