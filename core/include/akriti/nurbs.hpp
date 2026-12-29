// Akriti core: editing curves and surfaces as NURBS (degree, control points, weights, knots,
// seams) and joining them to a set continuity.
//
// Every function takes a curve or a single surface and gives back the same kind. The pieces of a
// polyline or joined curve stay pieces, and its control points are counted through, joints once. Trims
// stay. Where the text says "the shape stays", it stays exactly. Points are used to say where:
// the nearest place on the curve or surface is meant. Errors throw ak::GeometryError.
#pragma once

#include <akriti/types.hpp>

#include <TopoDS_Shape.hxx>

#include <memory>
#include <string>
#include <vector>

class BRepTools_History;

namespace ak::nurbs {

enum class Dir { U, V, Both };  // which way on a surface; curves ignore it

// ---- knots
// A knot where picked. The shape stays. `symmetrical` adds the mirrored one too.
TopoDS_Shape insertKnot(const TopoDS_Shape& s, const Vec3& at, Dir dir = Dir::Both, bool symmetrical = false);
// One knot in the middle of every span. The shape stays.
TopoDS_Shape insertMidKnots(const TopoDS_Shape& s, Dir dir = Dir::Both);
TopoDS_Shape removeKnot(const TopoDS_Shape& s, const Vec3& nearTo, Dir dir = Dir::Both);
// Repeated knots down to one. Full kinks go only when `kinks` is set and the corner is not
// sharper than `maxKinkDegrees`. `removed` counts them.
TopoDS_Shape removeMultiKnots(const TopoDS_Shape& s, bool kinks, double maxKinkDegrees, int& removed);
// Even knots; the control points stay where they are.
TopoDS_Shape makeUniform(const TopoDS_Shape& s, Dir dir = Dir::Both);

// ---- control points
// A control point (on a surface a row) put in where picked, on the control polygon. The other
// control points stay, so the shape changes a little.
TopoDS_Shape insertControlPoint(const TopoDS_Shape& s, const Vec3& at, Dir dir = Dir::Both);
TopoDS_Shape removeControlPoint(const TopoDS_Shape& s, const Vec3& nearTo, Dir dir = Dir::U);
// Control points by number: curves from 0 on; surfaces u-major, i * vCount + j.
struct Points {
  std::vector<Vec3> at;
  std::vector<double> weight;
  int uCount = 0, vCount = 0;             // both 0 for a curve
  bool closedU = false, closedV = false;  // periodic: the last point is followed by the first
};
Points controlPoints(const TopoDS_Shape& s);
int nearestControlPoint(const TopoDS_Shape& s, const Vec3& p);
TopoDS_Shape setControlPoints(const TopoDS_Shape& s, const std::vector<int>& which, const std::vector<Vec3>& to);
TopoDS_Shape setWeights(const TopoDS_Shape& s, const std::vector<int>& which, double weight);
// Moves control points along the surface's own u, v and normal directions, in mm.
TopoDS_Shape moveUVN(const TopoDS_Shape& s, const std::vector<int>& which, double u, double v, double n);
// Each control point moved towards the middle of its neighbours. Open ends and borders stay.
TopoDS_Shape smooth(const TopoDS_Shape& s, double factor, int steps, bool x = true, bool y = true, bool z = true);

// ---- edit points: the points of the curve that belong to its control points, on the curve itself
std::vector<Vec3> editPoints(const TopoDS_Shape& curve);
TopoDS_Shape moveEditPoint(const TopoDS_Shape& curve, int which, const Vec3& to);

// ---- structure
// Raising the degree keeps the shape exactly when `deformable` is off (knots repeat). With it on,
// or when lowering, knots stay single and the shape is followed as closely as they allow.
TopoDS_Shape changeDegree(const TopoDS_Shape& s, int degreeU, int degreeV, bool deformable);
// Closed curves and surfaces: smooth all the way round. Where they already are, the shape stays.
// Otherwise the control points stay put and only the knots change, unless `refit` asks for the
// shape to be followed instead.
TopoDS_Shape makePeriodic(const TopoDS_Shape& s, bool refit);
TopoDS_Shape makeNonPeriodic(const TopoDS_Shape& s);
// Moves the start of a closed curve or the seam of a closed surface. The shape stays.
TopoDS_Shape moveSeam(const TopoDS_Shape& s, const Vec3& to, Dir dir = Dir::U);
// The same untrimmed surface with its U or V running the other way, or the two exchanged.
TopoDS_Shape redirect(const TopoDS_Shape& s, bool reverseU, bool reverseV, bool swapUV);

// ---- continuity
struct Continuity {
  double distance = 0;         // mm
  double angle = 0;            // degrees
  double curvature = 0;        // largest |1/r1 - 1/r2|, per mm
  double curvatureRatio = 0;   // the same as a share: |r1 - r2| / (r1 + r2)
  Vec3 worst;                  // where the angle (or the distance) is largest
  // "G2", "G1", "G0" or "not touching", with these limits.
  std::string grade(double distanceTol = 0.001, double angleTol = 0.1, double curvatureTol = 0.05) const;
};
// Two curves at the ends nearest the given points.
Continuity curveContinuity(const TopoDS_Shape& a, const Vec3& nearA, const TopoDS_Shape& b, const Vec3& nearB);
// Two surface edges, with the faces they belong to, along their length.
Continuity edgeContinuity(const TopoDS_Shape& edgeA, const TopoDS_Shape& faceA, const TopoDS_Shape& edgeB,
                          const TopoDS_Shape& faceB, int samples = 100);

enum class Match { Position = 0, Tangency = 1, Curvature = 2 };
// Match: the end of `a` nearest nearA joined to the end of b nearest nearB. Control points are
// added first when they are needed to leave the other end alone. With `average`, bOut gets the
// second curve, moved to meet halfway.
TopoDS_Shape matchCurve(const TopoDS_Shape& a, const Vec3& nearA, const TopoDS_Shape& b, const Vec3& nearB, Match m,
                        bool preserveOtherEnd, bool average, TopoDS_Shape* bOut = nullptr);
// EndBulge: the end nearest a point leaves with `factor` times its speed. Its tangent direction and
// curvature stay, and so does the other end.
TopoDS_Shape endBulge(const TopoDS_Shape& curve, const Vec3& nearTo, double factor);
// An edge with the face it belongs to; a free curve has no face.
struct EdgeOf {
  TopoDS_Shape edge, face;
};
// Edges that carry on smoothly from `start` on both sides, in order, picked from `among`. Edges
// follow each other when their ends lie within tol and their directions within `degrees`.
std::vector<EdgeOf> chainFrom(const EdgeOf& start, const std::vector<EdgeOf>& among, double tol, double degrees = 1);

// MatchSrf: the untrimmed edge of surface `a` made to meet an edge or a chain of edges of other
// faces (or a free curve; position only). Only the rows of control points next to the edge move.
enum class Isocurves { Automatic, Preserve, Perpendicular };  // which way they cross the edge
struct MatchOptions {
  Match continuity = Match::Tangency;
  Match preserveOtherEnd = Match::Position;
  Isocurves isocurves = Isocurves::Automatic;
  bool closestPoints = false;  // each place of the edge goes to the nearest place of the target, instead of end to end
  bool average = false;        // both surfaces change and meet halfway; the target must be an untrimmed edge too
};
struct Matched {
  TopoDS_Shape surface, other;  // `other` only when averaging
  Continuity reached;
};
Matched matchSurface(const TopoDS_Shape& a, const TopoDS_Shape& edgeA, const std::vector<EdgeOf>& target, const MatchOptions& o);

// A surface made from curves some of which were edges of other surfaces: each side of `made` that lies
// on one of those edges is matched to that surface. `matched` counts the sides done, and `worst` is the
// loosest of them as they ended up. `why` says what could not be matched.
TopoDS_Shape matchNeighbours(const TopoDS_Shape& made, const std::vector<EdgeOf>& neighbours, Match level, int* matched, Continuity* worst,
                             std::string* why);

// BlendSrf: a surface between two edges or chains of edges. Its shape curves can be set at places
// along the edges; between those places the settings change smoothly.
struct BlendShape {
  double t = 0;                 // where along the edges, 0..1
  double bulge[2] = {1, 1};     // strength at each side, 1 = as wide as the gap asks for
  double slide[2] = {0, 0};     // where the second handle sits along the first one's direction
  double turn[2] = {0, 0};      // radians away from the usual direction
};
struct BlendOptions {
  Match continuity[2] = {Match::Curvature, Match::Curvature};
  double bulge[2] = {1, 1};
  bool sameHeight = false;      // the same strength where the gap is wide and where it is narrow
  bool planar = false;          // shape curves lie in planes with this normal
  Vec3 planeNormal;
  std::vector<BlendShape> shapes;  // none: both ends as they come (one place on closed edges)
};
struct BlendHandle {
  int shape = 0, side = 0, order = 1;  // order 1 sets the strength and direction, 2 the curvature's reach
  Vec3 at, axis, normal;  // it moves along the axis, or with turning in the plane with this normal
};
class Blend {
 public:
  Blend(const std::vector<EdgeOf>& first, const std::vector<EdgeOf>& second, const BlendOptions& o);
  Blend(Blend&&) noexcept;
  Blend& operator=(Blend&&) noexcept;
  ~Blend();
  TopoDS_Shape surface() const;
  const std::vector<BlendShape>& shapes() const;
  std::vector<BlendHandle> handles() const;
  std::vector<Vec3> section(double t) const;  // the control points of the shape curve there
  double placeOf(const Vec3& p) const;        // the place along the edges nearest a point of either
  // The shapes after moving a handle, adding a shape or taking one away.
  std::vector<BlendShape> moved(int handle, const Vec3& to, bool symmetric, bool turning) const;
  std::vector<BlendShape> added(double t) const;
  std::vector<BlendShape> removed(int shape) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> p_;
};

// MergeSrf: two untrimmed surfaces that share a side, as one. When they already meet smoothly the
// shape stays; otherwise `smooth` decides between rounding the joint off and keeping the crease.
TopoDS_Shape mergeSurfaces(const TopoDS_Shape& a, const TopoDS_Shape& b, bool smooth, double tol);

// NetworkSrf: a surface through curves in two directions, each family in order. Every curve of one
// must cross every curve of the other. The outermost curves are its sides.
TopoDS_Shape networkSurface(const std::vector<TopoDS_Shape>& first, const std::vector<TopoDS_Shape>& second, double tol);

// Loft: a surface over curves in order; a point may stand first or last. The curves are lined up
// first: they run the same way, and closed ones start at places that face each other.
enum class LoftStyle {
  Normal,    // through the curves, spaced by the distances between them
  Loose,     // the curves' control points become the surface's
  Tight,     // through the curves, spaced by the roots of the distances
  Straight,  // straight from curve to curve
  Uniform    // through the curves, evenly spaced
};
struct LoftOptions {
  LoftStyle style = LoftStyle::Normal;
  bool closed = false;  // from the last curve back to the first; needs three curves
  bool asDrawn = false;  // seams and directions stay as the curves have them (set them with CrvSeam and Flip)
  int flip = 0;          // one curve turned round, counted from 1; 0 for none
};
TopoDS_Shape loftSurface(const std::vector<TopoDS_Shape>& sections, const LoftOptions& o, double tol);

// Sweep1: sections carried along one rail, each from where it stands. Corners of the rail are mitred.
struct SweepOptions {
  bool roadlike = false;  // sections stay upright along `up`; otherwise they turn with the rail and no more
  Vec3 up{0, 0, 1};
  bool closed = false;    // several sections on a closed rail: on from the last one back to the first
  bool asDrawn = false;   // seams and directions of the sections stay as they are
  std::vector<Vec3> tips;  // points the surface comes to, each at the end of an open rail nearer to it
  std::vector<TopoDS_Shape> align;  // surfaces beside the rail: the sections keep their angle to them
};
TopoDS_Shape sweepOneRail(const TopoDS_Shape& rail, const std::vector<TopoDS_Shape>& sections, const SweepOptions& o, double tol);

// Sweep2: sections carried along two rails. The rails are the edges of the result and the sections
// lie on it. The height follows the distance between the rails unless `maintainHeight` is set.
TopoDS_Shape sweepTwoRails(const TopoDS_Shape& rail1, const TopoDS_Shape& rail2, const std::vector<TopoDS_Shape>& sections,
                           bool maintainHeight, double tol);

// ---- edges of joined surfaces
struct EdgeCounts {
  int naked = 0, joined = 0, nonManifold = 0, seams = 0;
};
EdgeCounts countEdges(const TopoDS_Shape& s);
enum class EdgeKind { Naked, NonManifold, All };
std::vector<TopoDS_Shape> edgesOf(const TopoDS_Shape& s, EdgeKind kind);
// Join: surfaces whose edges lie within twice the tolerance become one object; closed ones become
// solids. An edge that already joins two faces takes no third unless `nonManifold` is set.
// The surfaces themselves do not change. `joinedEdges` counts what was joined.
TopoDS_Shape joinSurfaces(const std::vector<TopoDS_Shape>& parts, double tol, bool nonManifold, int* joinedEdges = nullptr,
                          BRepTools_History* history = nullptr);
// UnjoinEdge: the faces on both sides of the given edges let go of each other.
std::vector<TopoDS_Shape> unjoinEdges(const TopoDS_Shape& s, const std::vector<TopoDS_Shape>& edges);
// RemoveMicroEdges: edges shorter and faces narrower than `size` taken out, and their neighbours
// joined in their place. Counts what went. Throws when the object is still not sound after that.
TopoDS_Shape removeMicro(const TopoDS_Shape& s, double size, int& faces, int& edges);

}  // namespace ak::nurbs
