// SubD objects: smooth surfaces shaped by a cage of points, edges and faces (Catmull-Clark
// subdivision, with creases and corners).
//
// The cage is kept with the object (Object::subd); the object's shape is the smooth surface
// itself as joined NURBS faces, so every command that reads surfaces works on a SubD too. Faces
// and edges are picked on the shape; the form says which part of the cage each one belongs to.
// A shape that is moved, turned, scaled or bent takes its cage along (follow); a shape cut or
// rebuilt by a command is NURBS from then on.
#pragma once

#include <akriti/types.hpp>

#include <TopoDS_Shape.hxx>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ak {

struct Object;
struct Mesh;

// How sharp each creased edge is, by its two points, lower number first. kSharp is a full crease;
// a soft one is above 0 and at most 4, the scale Rhino's 0 to 100 % goes on: the edge is held sharp
// for that many steps of subdivision and is smooth from then on.
using Creases = std::map<std::pair<int, int>, double>;
inline constexpr double kSharp = 5, kSoftest = 4;
// 0 for a smooth edge.
inline double sharpness(const Creases& c, const std::pair<int, int>& k) {
  const auto it = c.find(k);
  return it == c.end() ? 0 : it->second;
}
// Puts an edge's sharpness in; of two that fall on one edge the sharper stays.
inline void sharpen(Creases& c, const std::pair<int, int>& k, double s) {
  auto [it, fresh] = c.try_emplace(k, s);
  if (!fresh && it->second < s) it->second = s;
}

struct SubD {
  std::vector<Vec3> v;
  std::vector<std::vector<int>> f;            // three corners or more, counter-clockwise from outside
  Creases crease;                             // sharp and soft edges; open edges are always sharp
  std::set<int> corner;                       // points the surface goes to with a sharp corner
  std::optional<Plane> mirror;                // Reflect: both sides of this plane stay alike
  std::optional<Plane> around;                // Radiate: the same `turns` times round this plane's normal
  int turns = 0;
  bool flat = false;                          // shown as the cage itself (SubDDisplayToggle)
  bool operator==(const SubD&) const = default;
};

// The smooth surface of a cage. Numbers of faces, edges and vertices of the shape are those of
// TopExp less one.
struct SubDForm {
  SubD cage;
  TopoDS_Shape shape;
  std::vector<int> faceOf, edgeOf, vertexOf;  // in the cage; -1 for what a many-sided face adds inside
};
using SubDFormPtr = std::shared_ptr<const SubDForm>;

namespace subd {

using Key = std::pair<int, int>;
inline Key key(int a, int b) { return a < b ? Key{a, b} : Key{b, a}; }

// How a cage hangs together.
struct Net {
  std::vector<std::array<int, 2>> edges;      // lower number first
  std::vector<std::vector<int>> edgeFaces;
  std::vector<std::vector<int>> faceEdges;    // side i goes from corner i to the next
  std::vector<std::vector<int>> vertexEdges, vertexFaces;
  std::map<Key, int> byEnds;
  explicit Net(const SubD& s);
  int edge(int a, int b) const;               // -1: none
  bool open(int e) const { return edgeFaces[std::size_t(e)].size() < 2; }
};

// ---- the surface
SubD refined(const SubD& s, int times = 1);   // the same surface from a finer cage
std::vector<Vec3> onSurface(const SubD& s, std::vector<Vec3>* normals = nullptr);  // where each point of the cage pulls the surface to
SubD through(SubD s, const std::vector<Vec3>& points);  // moves the cage so that the surface goes through these
SubDFormPtr form(SubD s);                     // throws GeometryError for a cage that makes no surface
Object object(SubD s, const std::string& tag = "subd");
void reshape(Object& o, SubD s);              // gives an object another cage
// The smooth surface of a SubD, also while it is shown as its flat cage; any other object's own shape.
// What measures, meshes or exports an object reads this, for the flat look is a display only.
TopoDS_Shape smoothShape(const Object& o);
void follow(Object& o);                       // the shape was changed: bring the cage along, or let it go
std::string describe(const SubD& s);
bool closed(const SubD& s);
bool oriented(const SubD& s);
std::string trouble(const SubD& s);           // empty when all is well
SubD repaired(const SubD& s, double tol, std::string* did = nullptr);
SubD compact(SubD s);                         // drops points no face uses

// ---- making
SubD fromMesh(const Mesh& m, double creaseAngle = 180, bool corners = false);  // weld first; edges folded more than this are sharp
Mesh cageMesh(const SubD& s);
SubD fromSurface(const TopoDS_Shape& face, int u = 0, int v = 0);   // an untrimmed surface; 0 = by its own spans
SubD sweepRings(const std::vector<std::vector<Vec3>>& rings, bool closedRing, bool closedAlong, bool caps);
SubD pipes(const std::vector<std::vector<Vec3>>& lines, double radius, bool caps, double tol);   // joined where ends meet
SubD joined(const std::vector<const SubD*>& parts, double tol, bool creaseSeams);

// ---- changing. Faces, edges and points are numbers in the cage.
SubD moved(SubD s, const std::set<int>& points, const std::function<Vec3(const Vec3&)>& f);
std::set<int> pointsOf(const SubD& s, const Net& n, const std::set<int>& faces, const std::set<int>& edges, const std::set<int>& points);
SubD withoutFaces(const SubD& s, const std::set<int>& faces);
SubD dissolved(const SubD& s, const std::set<int>& edges);                         // edges go, the faces beside them become one
SubD extruded(const SubD& s, const std::set<int>& faces, const std::set<int>& openEdges, const std::function<Vec3(int, const Vec3&)>& to, std::vector<int>* made = nullptr);
SubD inset(const SubD& s, const std::set<int>& faces, double distance, bool each);
SubD beveled(const SubD& s, const std::set<int>& edges, double distance, int segments, bool keepMiddle, bool* cut = nullptr);   // cut: the distance was cut down somewhere
// InsertEdge. With `distance` above 0 the row lies that far along every face it crosses, and `at` is not used.
SubD withLoop(const SubD& s, int edge, double at, bool ring, bool both = false, double distance = 0);
SubD withPath(const SubD& s, const std::vector<Vec3>& points);                     // InsertPoint
SubD splitFaces(const SubD& s, const std::set<int>& faces);                        // SubDivide some faces
// Points in order. Rings are matched by themselves; of two rows (ring = false) the first of one meets the last of the other.
// `seam` moves the pairing of two rings on by that many points from the one found, which twists the tunnel.
SubD bridged(const SubD& s, const std::vector<int>& loopA, const std::vector<int>& loopB, int segments, bool ring = true, int seam = 0,
             double straightness = 0);   // 0 leaves each side the way its surface goes, 1 goes straight across
SubD filled(const SubD& s, const std::vector<int>& loop);
SubD stitched(const SubD& s, const std::vector<int>& a, const std::vector<int>& b);  // each point of a onto the same one of b
SubD slid(const SubD& s, const std::set<int>& edges, double part, double distance = 0);                 // -1..1, towards the next edge on either side
SubD spun(const SubD& s, int edge);
SubD offset(const SubD& s, double distance, bool solid);
SubD reflected(const SubD& s, const Plane& p, bool keepAlike);
SubD radiated(const SubD& s, const Plane& axis, int turns, bool keepAlike);          // the slice that starts at the plane's X, repeated
SubD foundAround(const SubD& s, int face, int other);                              // made exactly alike round the axis that takes one face to the other
SubD alike(const SubD& now, const SubD& before);    // after an edit of a mirrored cage: the other side follows
std::vector<std::vector<int>> openLoops(const SubD& s);

// ---- rows of edges and faces
std::vector<int> edgeLoop(const SubD& s, const Net& n, int edge);
std::vector<int> edgeRing(const SubD& s, const Net& n, int edge);
std::vector<int> faceLoop(const SubD& s, const Net& n, int edge);   // the faces the ring crosses

}  // namespace subd
}  // namespace ak
