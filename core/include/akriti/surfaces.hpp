// Akriti core: surface modelling (the Surface menu of a NURBS modeller).
//
// Command names follow the habits of NURBS modellers (Sweep2, EdgeSrf,
// NetworkSrf, Patch, BlendSrf ...); the methods are Akriti's own, built on
// OpenCASCADE. Each function throws ak::GeometryError with a plain message.
#pragma once

#include <akriti/types.hpp>

#include <TopoDS_Shape.hxx>

#include <string>
#include <array>
#include <functional>
#include <vector>

#include <utility>

namespace ak::srf {

// Sweep cross sections along two rails. Sections should touch both rails.
// maintainHeight keeps the sections' height while their width follows the rails.
TopoDS_Shape sweep2(const TopoDS_Shape& rail1, const TopoDS_Shape& rail2, const std::vector<TopoDS_Shape>& sections,
                    bool maintainHeight = false);
// Surface from 2, 3 or 4 edge curves that meet at their ends (2 curves: ruled).
TopoDS_Shape edgeSrf(const std::vector<TopoDS_Shape>& curves);
// Surface through a network of curves in two directions.
TopoDS_Shape networkSrf(const std::vector<TopoDS_Shape>& curves, std::string* note = nullptr);
// Surface fitted through curves and points (untrimmed).
// `note` gets a word where Trim was asked for and the patch could not be trimmed.
// `tangentTo`: surface edges among the curves, each with its face; a patch filled inside them leaves them tangent.
// Meshes count by their points.
TopoDS_Shape patch(const std::vector<TopoDS_Shape>& curvesAndPoints, int spans = 10, bool trim = true, std::string* note = nullptr,
                   const std::vector<std::pair<TopoDS_Shape, TopoDS_Shape>>& tangentTo = {},
                   const TopoDS_Shape& start = {}, int samples = 12);   // a surface to begin from; points taken along each curve
// Surface from 3 or 4 corner points.
TopoDS_Shape srfPt(const std::vector<Vec3>& corners);
// Extrude surfaces into solids (or open polysurfaces when the surface is open on its own).
TopoDS_Shape extrudeSrf(const TopoDS_Shape& surface, const Vec3& direction);
// The profile (curve or surface) extruded until it meets the boundary surface; `cap` closes what closed
// curves make into a solid. The direction is turned round when the boundary is the other way.
TopoDS_Shape extrudeToBoundary(const TopoDS_Shape& profile, const Vec3& direction, const TopoDS_Shape& boundary, bool cap);
// With cap a closed curve gives a solid; the apex must then lie outside the curve's plane.
TopoDS_Shape extrudeCrvToPoint(const TopoDS_Shape& curve, const Vec3& apex, bool cap = true);
// The way a curve is extruded, as a unit vector: square to its own plane when it is flat, on the side the
// construction plane's normal points to. Straight and crooked curves, and faces, go along that normal.
Vec3 extrudeDirection(const TopoDS_Shape& curve, const Vec3& cplaneNormal);
// Extrude a closed flat curve by `distance` along its extrudeDirection, with a draft angle in degrees:
// positive narrows, whichever way the distance goes.
TopoDS_Shape extrudeCrvTapered(const TopoDS_Shape& curve, const Vec3& normal, double distance, double angleDeg);
// The same for an open flat curve: walls that lean to one side of it (a negative angle: the other).
TopoDS_Shape extrudeOpenTapered(const TopoDS_Shape& curve, const Plane& cplane, double distance, double angleDeg);
// Revolve a profile about an axis while it follows a rail curve, which sets its distance from the axis and
// lifts it along the axis. Exact: corners of either curve stay corners.
TopoDS_Shape railRevolve(const TopoDS_Shape& profile, const TopoDS_Shape& rail, const Vec3& axisStart,
                         const Vec3& axisEnd);

// Rebuild with exactly this number of control points and this degree (curves and single surfaces), as near the
// old shape as they allow. Curve ends, trims and the side a surface faces stay; smooth closed shapes stay so.
TopoDS_Shape rebuild(const TopoDS_Shape& s, int pointCount, int degree);
// Isocurves of the surface under `at`: direction "U", "V" or "Both"; trimmed to the face.
// The isocurves through `at`, or with `all` at every knot inside; `ignoreTrims` runs them across holes and cuts.
std::vector<TopoDS_Shape> extractIsocurve(const TopoDS_Shape& surface, const Vec3& at, const std::string& direction, bool all = false,
                                          bool ignoreTrims = false);
// Copy edges as curves; naked (border) edges joined into curves.
std::vector<TopoDS_Shape> dupEdges(const TopoDS_Shape& s);
std::vector<TopoDS_Shape> dupBorder(const TopoDS_Shape& s);
// Remove every trim of a single surface, or shrink its underlying surface to the trims.
TopoDS_Shape untrim(const TopoDS_Shape& surface);
// Takes away only the loop of trims that `edge` is part of. Returns the new surface and the loop (null: not found).
std::pair<TopoDS_Shape, TopoDS_Shape> untrimLoop(const TopoDS_Shape& surface, const TopoDS_Shape& edge);
TopoDS_Shape shrinkTrimmedSrf(const TopoDS_Shape& surface);
TopoDS_Shape flip(const TopoDS_Shape& s);
// Lengthen an untrimmed surface past the edge nearest `at`.
// `smooth` carries the curvature on; otherwise the added part runs straight on. `added`, if given, gets that part alone.
TopoDS_Shape extendSrf(const TopoDS_Shape& surface, const Vec3& at, double length, bool smooth = false, TopoDS_Shape* added = nullptr);
// Cut surfaces, polysurfaces and solids with cutters. Curves cut along `projection`
// (the construction plane's normal), like drawing a knife line in a top view.
// Cut a surface along its own isocurves through the given points ("U", "V" or "Both").
std::vector<TopoDS_Shape> splitAtIsocurves(const TopoDS_Shape& surface, const std::vector<Vec3>& at, const std::string& direction);
std::vector<TopoDS_Shape> splitSurface(const TopoDS_Shape& s, const std::vector<TopoDS_Shape>& cutters,
                                       const Vec3& projection);
// Split and drop the piece nearest `pick`.
std::vector<TopoDS_Shape> trimSurface(const TopoDS_Shape& s, const std::vector<TopoDS_Shape>& cutters,
                                      const Vec3& projection, const Vec3& pick);
// Section curves at even spacing from `base` along `direction`.
std::vector<TopoDS_Shape> contour(const TopoDS_Shape& s, const Vec3& base, const Vec3& direction, double interval);

// ---- second set
// ExtractSrf: the object without the given faces, and the faces on their own.
std::pair<TopoDS_Shape, std::vector<TopoDS_Shape>> extractFaces(const TopoDS_Shape& s, const std::vector<TopoDS_Shape>& faces);
// DupFaceBorder: the outer and inner loops of one face.
std::vector<TopoDS_Shape> dupFaceBorder(const TopoDS_Shape& face);
// ExtrudeSrfToPoint: a surface or open polysurface with walls from all its borders, holes too, to an apex.
TopoDS_Shape extrudeSrfToPoint(const TopoDS_Shape& surface, const Vec3& apex);
// ExtrudeSrfTapered: a single flat surface pushed along its own normal, on the side `normal` points to, with
// a draft angle. Holes stay, and widen as the solid narrows.
TopoDS_Shape extrudeSrfTapered(const TopoDS_Shape& surface, const Vec3& normal, double distance, double angleDeg);
// ExtrudeSrfAlongCrv / ExtrudeCrvAlongCrv along a path curve (the profile is moved, not rotated).
TopoDS_Shape extrudeAlongCurve(const TopoDS_Shape& profile, const TopoDS_Shape& path);
// Intersect: curves and points where shapes meet.
// `tolerance`: how far apart the ends of two pieces may be and still make one curve.
std::vector<TopoDS_Shape> intersect(const std::vector<TopoDS_Shape>& shapes, double tolerance = 1e-6);
std::vector<TopoDS_Shape> intersectTwoSets(const std::vector<TopoDS_Shape>& a, const std::vector<TopoDS_Shape>& b, double tolerance = 1e-6);
// Project: curves projected along a direction onto surfaces (Rhino projects along the CPlane normal).
std::vector<TopoDS_Shape> project(const std::vector<TopoDS_Shape>& curves, const std::vector<TopoDS_Shape>& targets,
                                  const Vec3& direction);
// Pull: curves pulled onto a surface along its normals (closest points).
std::vector<TopoDS_Shape> pull(const std::vector<TopoDS_Shape>& curves, const TopoDS_Shape& target);

// FilletSrf / ChamferSrf between two crossing surfaces. keepA / keepB are points on the parts to keep.
// Returns the trimmed first surface, the trimmed second surface, then the fillet (or chamfer) faces.
struct FilletResult {
  TopoDS_Shape a, b;
  std::vector<TopoDS_Shape> blend;
};
// `second`: for a chamfer, another distance along the second surface; 0 takes `radius` on both.
FilletResult filletSrf(const TopoDS_Shape& a, const Vec3& keepA, const TopoDS_Shape& b, const Vec3& keepB, double radius,
                       bool chamfer = false, double second = 0);

// ---- third set
// Fin: a strip standing out from a surface along a curve on it, along the surface normals.
TopoDS_Shape fin(const TopoDS_Shape& curve, const TopoDS_Shape& surface, double distance);
// Ribbon: a flat strip between a planar curve and its offset in the given plane normal's plane.
TopoDS_Shape ribbon(const TopoDS_Shape& curve, const Vec3& planeNormal, double distance);
// InterpCrvOnSrf: a smooth curve through points, lying on the surface.
TopoDS_Shape interpCrvOnSrf(const TopoDS_Shape& surface, const std::vector<Vec3>& points, bool closed = false);
// The curve with each of its control points put where `move` says, so that it keeps its make-up (Loose).
TopoDS_Shape movedPoles(const TopoDS_Shape& curve, const std::function<Vec3(const Vec3&)>& move);
// The greatest distance from sampled points of `from` to `to` (two curves, or two surfaces).
double farthest(const TopoDS_Shape& from, const TopoDS_Shape& to);
// Where the line through `p` along `direction` meets the targets, the nearest first. Empty: it misses.
std::vector<Vec3> alongLine(const std::vector<TopoDS_Shape>& targets, const Vec3& p, const Vec3& direction);

// UnrollSrf: a developable surface (plane, cylinder or cone, trimmed or not) laid flat on the world XY plane.
TopoDS_Shape unrollSrf(const TopoDS_Shape& surface);
// Every flat, cylindrical and conical face laid flat on the XY plane, kept joined along shared edges where the pieces
// do not overlap. `skipped` counts the faces that cannot be laid flat. `labels` gets the middle of every edge,
// on the model and on the flat piece (`piece` is its place in the result), so the two can be numbered alike.
struct UnrollLabel {
  TopoDS_Shape edge;
  Vec3 model, flat;
  int piece = 0;
};
// Curves and points lying on the surfaces that go flat with them. `along` is the sampled curve (one point for a point);
// `flat` gets the runs of it that lie on faces that unroll, each with the piece it lies on.
struct UnrollCarry {
  std::vector<Vec3> along;
  std::vector<std::pair<int, std::vector<Vec3>>> flat;
};
std::vector<TopoDS_Shape> unrollJoined(const TopoDS_Shape& shape, int* skipped = nullptr, std::vector<UnrollLabel>* labels = nullptr,
                                       std::vector<UnrollCarry>* carry = nullptr);
// CurvatureGraph: comb lines (point, tip) along a curve; scale is in mm per unit of curvature x 1000.
std::vector<std::pair<Vec3, Vec3>> curvatureComb(const TopoDS_Shape& curve, int samples, double scale);

// ---- fourth set
TopoDS_Shape untrimAll(const TopoDS_Shape& s);                       // every face back to its full surface
TopoDS_Shape rebuildUV(const TopoDS_Shape& s, int uCount, int vCount, int degree);
TopoDS_Shape mergeAllEdges(const TopoDS_Shape& s);                     // edges that meet smoothly become one
TopoDS_Shape rebuildEdges(const TopoDS_Shape& s);                      // 3D edge curves rebuilt from the trims
std::vector<TopoDS_Shape> createUVCrv(const TopoDS_Shape& surface);    // trim curves laid flat in (u, v) on XY
std::pair<double, double> evaluateUV(const TopoDS_Shape& surface, const Vec3& p);
TopoDS_Shape srfPtGrid(const std::vector<Vec3>& points, int rows);    // a surface through rows of points
// Heightfield: a surface from an image's brightness; size in mm, height for white.
TopoDS_Shape heightfield(const std::string& imagePath, const Plane& on, double width, double depth, double height,
                         int samplesU, int samplesV);


// ---- fifth set
TopoDS_Shape srfControlPtGrid(const std::vector<Vec3>& points, int rows, int degree);  // points become control points
TopoDS_Shape reparameterize(const TopoDS_Shape& s, double u0, double u1, double v0, double v1);  // curves use u only
double naturalLength(const TopoDS_Shape& s, bool vDirection);  // for "Automatic": the length along u (or v)
TopoDS_Shape applyCrv(const TopoDS_Shape& curve, const TopoDS_Shape& surface);  // x, y of the curve read as (u, v)
TopoDS_Shape curveThroughSrfControlPt(const TopoDS_Shape& surface, const Vec3& near, bool vDirection);
TopoDS_Shape shrinkTrimmedSrfToEdge(const TopoDS_Shape& s);
// Cut one face of `owner` along its own U or V lines through the points (direction "U", "V" or "Both").
TopoDS_Shape splitFaceAtIsocurves(const TopoDS_Shape& owner, const TopoDS_Shape& face, const std::vector<Vec3>& at, const std::string& direction);
TopoDS_Shape splitFace(const TopoDS_Shape& owner, const TopoDS_Shape& face, const std::vector<TopoDS_Shape>& curves,
                       const Vec3& direction);  // curves projected along direction cut that face only
TopoDS_Shape splitEdge(const TopoDS_Shape& owner, const TopoDS_Shape& edge, const Vec3& at);
TopoDS_Shape mergeEdge(const TopoDS_Shape& owner);  // edges that meet smoothly along one face become one
// Only the picked edge and what runs on smoothly from its ends.
TopoDS_Shape mergeEdge(const TopoDS_Shape& owner, const TopoDS_Shape& picked);
// deform for a single untrimmed surface with its edges held where they are; null for anything else.
TopoDS_Shape deformInside(const TopoDS_Shape& s, const std::function<Vec3(const Vec3&)>& f, int refine);
TopoDS_Shape drape(const std::vector<TopoDS_Shape>& targets, const Vec3& corner0, const Vec3& corner1,
                   const Vec3& down, int samplesU, int samplesV);
// A single surface at this degree with few control points, within the tolerance or not at all. Trims stay.
TopoDS_Shape fitSrf(const TopoDS_Shape& s, int degree, double tolerance);
struct SurfaceFrame { Vec3 origin, xAxis, yAxis, normal; };
SurfaceFrame frameAt(const TopoDS_Shape& surface, const Vec3& near);
// Even places over a surface. The seam of a closed one is not used twice, and a pole counts once.
std::vector<SurfaceFrame> frameGrid(const TopoDS_Shape& surface, int uCount, int vCount);

// ---- sixth set
std::vector<TopoDS_Shape> silhouette(const TopoDS_Shape& s, const Vec3& viewDirection);  // outline curves on the object
// Curves across faces where the draft angle to the pull direction is `degrees` (0: where faces turn side-on).
std::vector<TopoDS_Shape> draftCurves(const TopoDS_Shape& s, const Vec3& pull, double degrees);
TopoDS_Shape connectSrf(const TopoDS_Shape& a, const Vec3& nearEdgeA, const TopoDS_Shape& b, const Vec3& nearEdgeB,
                        TopoDS_Shape& bOut);  // both extended and trimmed to meet; returns a, sets b
TopoDS_Shape devLoft(const TopoDS_Shape& rail1, const TopoDS_Shape& rail2, int rulings, std::string* note = nullptr);
TopoDS_Shape fitCurveToSurface(const TopoDS_Shape& curve, const TopoDS_Shape& surface);
// Edges with a face on one side only.
int openEdges(const TopoDS_Shape& s);
TopoDS_Shape setSurfaceTangent(const TopoDS_Shape& surface, const TopoDS_Shape& edge, const Vec3& direction);
// Flattening of doubly curved surfaces: the surface is meshed and the mesh relaxed flat so its edge lengths
// change as little as possible (Squish), or simply laid out by arc length in (u, v) (Smash).
struct FlatResult {
  TopoDS_Shape flat;                       // the flat face (holes kept), on the world XY plane
  std::vector<TopoDS_Shape> outline;       // one flat curve per edge of the original face, in the same order
  double worstStretch = 0;                 // largest relative change of a mesh edge's length
  std::vector<Vec3> from, laid;            // points on the surface and where they lie in the flat pattern
  std::vector<std::array<int, 3>> tris;    // triangles between them
};
FlatResult flatten(const TopoDS_Shape& surface, bool relax);
// Rolling-ball fillet between a surface and a curve: tangent to the surface, through the curve.
TopoDS_Shape filletSrfCrv(const TopoDS_Shape& surface, const TopoDS_Shape& curve, double radius);
// Fillet that leaves surface A along a rail curve on it and meets surface B tangentially.
TopoDS_Shape filletSrfToRail(const TopoDS_Shape& rail, const TopoDS_Shape& surfaceA, const TopoDS_Shape& surfaceB);
// The face rebuilt so a trim edge that crosses it from side to side becomes a natural (untrimmed) edge.
TopoDS_Shape refitTrim(const TopoDS_Shape& owner, const TopoDS_Shape& edge, double& deviation);
// The edge's trim recomputed from its 3D curve (repairs bad trims).
TopoDS_Shape replaceEdge(const TopoDS_Shape& owner, const TopoDS_Shape& edge);

// ---- space warps (FlowAlongSrf, Bend, Twist, Taper, Flow): the shape is turned into NURBS, refined, and its
// control points are moved through the warp, as other NURBS modellers do. Faces keep their trims.
using Warp = std::function<Vec3(const Vec3&)>;
TopoDS_Shape deform(const TopoDS_Shape& s, const Warp& warp, int minSpans = 16);
struct SrfFlowOptions {
  bool reverseU = false, reverseV = false, swap = false, otherSide = false;
  Vec3 upright{};   // ConstrainNormal: heights go this way everywhere, not square to the target
};
// Past the border of the base, places go on past the border of the target.
Warp flowAlongSrfWarp(const TopoDS_Shape& base, const TopoDS_Shape& target, const SrfFlowOptions& o = {});
// Which corner of a surface a picked point is nearest, as 0 or 1 along U and along V.
std::pair<int, int> cornerNear(const TopoDS_Shape& surface, const Vec3& at);
Warp twistWarp(const Vec3& a, const Vec3& b, double degrees, bool infinite = false);  // infinite: on past both ends of the axis
// flat: only across this direction's perpendicular (the plane stays as thick as it was); infinite: the
// taper goes on past both ends of the axis.
Warp taperWarp(const Vec3& a, const Vec3& b, double endScale, const Vec3& flat = {}, bool infinite = false);
// symmetric: what lies behind the start bends the same way; limit: straight on past the end of the spine.
Warp bendWarp(const Vec3& a, const Vec3& b, const Vec3& planeNormal, double degrees, bool symmetric = false, bool limit = true);
struct FlowOptions {
  bool stretch = true;  // the whole base goes on the whole target; otherwise lengths stay true
  bool baseFromEnd = false, targetFromEnd = false;  // measured from the curve's end
};
Warp flowWarp(const TopoDS_Shape& baseCurve, const TopoDS_Shape& targetCurve, const Vec3& up, const FlowOptions& o = {});
bool nearEnd(const TopoDS_Shape& curve, const Vec3& p);  // p is nearer the end of the curve than its start, by length

// ---- control points (Rhino's PointsOn editing)
// The control points of a one-edge curve or a one-face surface, as NURBS. For a surface they run U-major:
// index = i * vCount + j. uCount / vCount are 0 for a curve.
struct ControlNet {
  std::vector<Vec3> points;
  int uCount = 0, vCount = 0;
  bool closedU = false, closedV = false;  // periodic: the last point is followed by the first
};
ControlNet controlPoints(const TopoDS_Shape& s);
bool hasControlPoints(const TopoDS_Shape& s);
// The same shape with the given control points moved by delta. Trims of a surface are kept.
TopoDS_Shape moveControlPoints(const TopoDS_Shape& s, const std::vector<int>& indices, const Vec3& delta);

}  // namespace ak::srf
