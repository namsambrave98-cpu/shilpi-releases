// Akriti drafting: exact 2D curve geometry.
//
// Every curve has a parameter t running from tMin to tMax:
//   Line 0..1, Arc and Circle by angle, Ellipse by eccentric angle,
//   Polyline 0..number of segments, Spline by knot value.
#pragma once

#include <akriti/draft/entity.hpp>

#include <functional>

namespace ak::draft {

struct Range { double lo = 0, hi = 1; };
Range range(const Entity& e);
bool isClosed(const Entity& e);
P2 pointAt(const Entity& e, double t);
P2 tangentAt(const Entity& e, double t);             // derivative, not unit length
double closest(const Entity& e, P2 p);               // parameter of the nearest point on the curve
double distanceTo(const Entity& e, P2 p);            // any entity type: distance to what is drawn
double length(const Entity& e);
double lengthBetween(const Entity& e, double t0, double t1);
double paramAtLength(const Entity& e, double fromStart);
double area(const Entity& e);                        // closed or open (closed with a chord); always >= 0
std::vector<P2> viewportOutline(const Entity& viewport);
void setViewportOutline(Entity& viewport, const std::vector<P2>& outline);   // on the sheet; the model keeps its place
std::vector<P2> imageOutline(const Entity& image);  // the part of a picture that shows
bool insideLoop(const std::vector<Vertex>& loop, P2 p);
P2 pointInside(const std::vector<Vertex>& loop);    // just off its edge, so loops that touch are told apart
Box2 bounds(const Entity& e);

// The curve as points: chord error stays under tol.
std::vector<P2> flatten(const Entity& e, double tol);
std::vector<P2> flattenLoop(const std::vector<Vertex>& loop, bool closed, double tol);

struct Hit { double t1, t2; P2 p; };
// ext1/ext2: also meet the imaginary extensions of the open ends.
std::vector<Hit> intersect(const Entity& a, const Entity& b, bool ext1 = false, bool ext2 = false);

// The part between two parameters. On a closed curve t0 > t1 goes through the start.
Entity subcurve(const Entity& e, double t0, double t1);
Entity reversed(const Entity& e);

// ---- edits
// Remove the part holding `pick`, bounded by the cutters. nullopt: nothing cuts it there.
std::optional<std::vector<Entity>> trimAt(const Entity& e, P2 pick, const std::vector<const Entity*>& cutters, bool edgeExtend = false);
// Lengthen the end nearest `pick` to the first boundary it meets.
std::optional<Entity> extendTo(const Entity& e, P2 pick, const std::vector<const Entity*>& bounds, bool edgeExtend = false);
// Parallel copy at `d`, on the side of `side`.
std::vector<Entity> offset(const Entity& e, double d, P2 side);
struct FilletResult { Entity first, second; std::optional<Entity> arc; bool joined = false; };
// Round (r > 0) or square off (r = 0) the corner between two curves picked at p1, p2.
std::optional<FilletResult> fillet(const Entity& a, P2 p1, const Entity& b, P2 p2, double r, bool trim);
std::optional<FilletResult> chamfer(const Entity& a, P2 p1, const Entity& b, P2 p2, double d1, double d2, bool trim);
// Every corner of a polyline.
Entity filletPolyline(const Entity& e, double r, int* corners = nullptr, int* tooShort = nullptr);
Entity chamferPolyline(const Entity& e, double d1, double d2, int* corners = nullptr);
std::vector<Entity> explode(const Entity& e);        // polyline to lines and arcs; others unchanged (empty result)
Entity toPolyline(const Entity& e, double tol = 0.01);
// Join touching curves into as few objects as possible; used[i] says which result took item i.
// `gaps`: lines on one infinite line become one also where they do not touch.
std::vector<Entity> join(const std::vector<Entity>& in, double tol, std::vector<int>* used = nullptr, bool gaps = true);
// Move the points inside any of the boxes (STRETCH); true when something moved.
bool stretch(Entity& e, const std::vector<std::vector<P2>>& crossings, P2 delta);

// ---- selection
bool insidePolygon(const std::vector<P2>& poly, P2 p);
bool windowed(const Entity& e, const std::vector<P2>& poly);   // wholly inside
bool crossed(const Entity& e, const std::vector<P2>& poly);    // inside or touching
bool fenced(const Entity& e, const std::vector<P2>& path);     // crossed by an open path

// ---- object snaps
enum Snap : unsigned { SnapEnd = 1, SnapMid = 2, SnapCenter = 4, SnapNode = 8, SnapQuadrant = 16, SnapIntersection = 32, SnapInsertion = 64,
  SnapPerpendicular = 128, SnapTangent = 256, SnapNearest = 512, SnapGeoCenter = 1024, SnapAppInt = 2048, SnapExtension = 4096, SnapParallel = 8192 };
struct SnapPoint { P2 p; Snap kind; };
// Fixed snap points of one entity (everything except intersection, nearest, perpendicular and tangent).
void staticSnaps(const Entity& e, unsigned mask, std::vector<SnapPoint>& out);
// Perpendicular and tangent feet from `from`, and the nearest point to `at`.
void relativeSnaps(const Entity& e, unsigned mask, P2 at, std::optional<P2> from, std::vector<SnapPoint>& out);
const char* snapName(Snap s);

// ---- grips
struct Grip { P2 p; int index; bool mid = false; };
std::vector<Grip> grips(const Entity& e);
void moveGrip(Entity& e, int index, P2 to);

}  // namespace ak::draft
