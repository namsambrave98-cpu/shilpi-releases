// Polygon meshes: triangles and quads with shared or split ("unwelded") vertices.
//
// A mesh is an object like any other. Its TopoDS_Shape is one face without a surface that
// carries the mesh, so undo, layers, groups, display and picking need nothing special; the
// functions here take it out and put it back. Meshes are never changed in place: take a copy,
// change it, make a new shape.
#pragma once

#include <akriti/shape.hpp>
#include <akriti/types.hpp>

#include <TopoDS_Shape.hxx>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <set>
#include <vector>

namespace ak {

struct Mesh {
  struct Face {
    int a = 0, b = 0, c = 0, d = 0;  // d == c for a triangle
    Face() = default;
    Face(int a, int b, int c) : a(a), b(b), c(c), d(c) {}
    Face(int a, int b, int c, int d) : a(a), b(b), c(c), d(d) {}
    bool quad() const { return d != c; }
    int size() const { return quad() ? 4 : 3; }
    int operator[](int i) const { return i == 0 ? a : i == 1 ? b : i == 2 ? c : d; }
    int& operator[](int i) { return i == 0 ? a : i == 1 ? b : i == 2 ? c : d; }
    bool operator==(const Face&) const = default;
  };
  std::vector<Vec3> v;
  std::vector<Face> f;
  std::vector<Vec3> n;                      // vertex normals; empty = worked out from the faces
  std::vector<Color> color;                 // vertex colours; empty = none
  std::vector<std::array<double, 2>> uv;    // texture coordinates; empty = none
  std::vector<Color> faceColor;             // empty = none
  std::vector<std::vector<int>> ngons;      // faces that read as one flat face with more sides
  bool operator==(const Mesh&) const = default;
};
using MeshPtr = std::shared_ptr<const Mesh>;

namespace mesh {

TopoDS_Shape toShape(Mesh m);               // throws GeometryError for an empty mesh or a bad index
bool isMesh(const TopoDS_Shape& s);
inline bool isMesh(const Shape& s) { return !s.flat() && isMesh(s.get()); }
MeshPtr of(const TopoDS_Shape& s);          // null when the shape is no mesh

// How the faces hang together. Vertices at the same place count as one here, whether or not
// they are welded; edge numbers are what "#5.e3" means for a mesh (1-based there).
struct Topology {
  struct Edge {
    int a = 0, b = 0;                       // topological vertices, a < b
    std::vector<std::array<int, 2>> uses;   // face, side
  };
  std::vector<int> at;                      // topological vertex of each mesh vertex
  std::vector<int> first;                   // one mesh vertex for each topological vertex
  std::vector<Edge> edges;
  std::vector<std::array<int, 4>> sides;    // edge of each side of each face (-1 for a triangle's fourth)
  explicit Topology(const Mesh& m);
  int count() const { return int(first.size()); }
  std::vector<std::vector<int>> facesAt() const;  // of each topological vertex
};

// The same, worked out once for each mesh object; null when the shape is no mesh.
inline MeshPtr of(const Shape& s) { return s.flat() ? nullptr : of(s.get()); }
std::shared_ptr<const Topology> topologyOf(const TopoDS_Shape& s);
// The parts of a compound with a mesh among them (what a block shows); empty for anything else.
std::vector<TopoDS_Shape> mixed(const TopoDS_Shape& s);
inline std::vector<TopoDS_Shape> mixed(const Shape& s) { return s.flat() ? std::vector<TopoDS_Shape>{} : mixed(s.get()); }
TopoDS_Shape faceShape(const Mesh& m, int face);                  // one face as a mesh of its own
TopoDS_Shape edgeShape(const Mesh& m, const Topology& t, int edge);  // as a line

// ---- looking
Vec3 faceNormal(const Mesh& m, int face);   // zero for a face without area
double faceArea(const Mesh& m, int face);
Vec3 faceCentre(const Mesh& m, int face);
std::vector<Vec3> normals(const Mesh& m);   // the stored ones, or the average of the faces around
BBox box(const Mesh& m);
double area(const Mesh& m);
Vec3 centroid(const Mesh& m);               // of the volume when closed, else of the area
Vec3 closestPoint(const Mesh& m, const Vec3& p, int* face = nullptr);
double volume(const Mesh& m);               // signed; means something for closed meshes only
bool closed(const Mesh& m);
bool manifold(const Mesh& m);
bool oriented(const Mesh& m);               // neighbours agree on the outside
std::string describe(const Mesh& m);
std::vector<std::array<int, 3>> triangles(const Mesh& m, std::vector<int>* face = nullptr);  // quads by the better diagonal
std::vector<std::vector<int>> nakedLoops(const Mesh& m, const Topology& t);  // topological vertices, in order
// Which of those loops are the outer border of an open sheet rather than a hole in something.
std::set<std::size_t> sheetBorders(const Mesh& m, const Topology& t, const std::vector<std::vector<int>>& loops);

// ---- making
Mesh fromShape(const TopoDS_Shape& s, double deflection, double angleDeg, double maxEdge = 0, bool quads = true);
Mesh box(const Plane& p, double x, double y, double z, int nx, int ny, int nz);
Mesh plane(const Plane& p, double x, double y, int nx, int ny);
Mesh revolved(const Plane& p, const std::vector<std::array<double, 2>>& profile, int around, bool capStart, bool capEnd,
              bool smooth);                 // profile: radius and height; radius 0 closes to a point
Mesh ellipsoid(const Plane& p, const Vec3& radii, int around, int along);
Mesh quadBall(const Plane& p, const Vec3& radii, int perSide);
Mesh torus(const Plane& p, double major, double minor, int around, int tube);

// ---- changing. Each gives a new mesh; stored normals are dropped where they no longer fit.
// `now` is an edit of the meshes in `was`: gives it back their texture coordinates, colours and unwelded
// (crisp) edges. A mesh with none of those comes back untouched.
Mesh keptLooks(Mesh now, const std::vector<MeshPtr>& was);
Mesh mapped(const Mesh& m, const std::function<Vec3(const Vec3&)>& f, bool turnsOver = false);
Mesh joined(const std::vector<MeshPtr>& parts);
Mesh withFaces(const Mesh& m, const std::vector<int>& faces);     // only these
Mesh withoutFaces(const Mesh& m, const std::vector<int>& faces);
Mesh compact(const Mesh& m);                                      // drops vertices no face uses
std::vector<std::vector<int>> pieces(const Mesh& m, bool byWeld = false);  // faces that hang together
Mesh flipped(const Mesh& m);
Mesh unified(const Mesh& m, int* turned = nullptr);               // neighbours agree; closed meshes face out
Mesh welded(const Mesh& m, double angleDeg);
Mesh unwelded(const Mesh& m, double angleDeg);
Mesh weldEdges(const Mesh& m, const std::vector<int>& edges);
Mesh unweldEdges(const Mesh& m, const std::vector<int>& edges);
Mesh weldVertices(const Mesh& m, const std::vector<int>& topoVertices);
Mesh unweldVertices(const Mesh& m, const std::vector<int>& topoVertices);
Mesh withoutDegenerate(const Mesh& m, double tol, int* removed = nullptr);
std::vector<int> duplicateFaces(const Mesh& m);
Mesh triangulated(const Mesh& m, double onlyNonPlanar = -1);      // quads out of plane by more than this, or all
Mesh quadrangulated(const Mesh& m, double angleDeg, double minRatio = 0);
Mesh withNgons(const Mesh& m, double angleDeg, int minFaces);
Mesh filled(const Mesh& m, const std::vector<std::vector<int>>& loops);
Mesh matchedEdges(const Mesh& m, double distance, int* closedEdges = nullptr);
Mesh offset(const Mesh& m, double distance, bool solid);
Mesh extruded(const Mesh& m, const std::vector<int>& faces, const Vec3& by, bool keepBase);
Mesh swapEdge(const Mesh& m, int edge);
Mesh splitEdge(const Mesh& m, int edge, const Vec3& at);
Mesh collapseEdges(const Mesh& m, const std::vector<int>& edges);
Mesh collapseFaces(const Mesh& m, const std::vector<int>& faces);
Mesh collapseVertex(const Mesh& m, int topoVertex);
Mesh mergeTwo(const Mesh& m, int faceA, int faceB);
Mesh reduced(const Mesh& m, int faces, bool keepBorder = true);   // fewer triangles, by least change
Mesh subdivided(const Mesh& m, int times);
// The same form in about `faces` even four-sided faces (QuadRemesh). Edges folded more than
// `keepAngle` stay where they are.
struct QuadOptions {
  int faces = 1000;
  double keepAngle = 35;
  bool keepBorder = true;
};
Mesh quads(const Mesh& m, const QuadOptions& how);

// Faces by what they look like (0-based).
enum class By { Area, Aspect, EdgeLength, Draft };
std::vector<int> facesBy(const Mesh& m, By what, double lo, double hi, const Vec3& up = {0, 0, 1});
std::vector<int> connected(const Mesh& m, int face, double angleDeg);  // around `face` while the bend stays below

// Flat faces and straight edges: one face for every mesh face, or one for every flat patch.
TopoDS_Shape toBrep(const Mesh& m, bool mergeFlat);

// ---- meeting other things (mesh_boolean.cpp)
std::vector<std::vector<Vec3>> section(const Mesh& m, const Plane& p);
std::vector<std::vector<Vec3>> meet(const Mesh& a, const Mesh& b);
std::vector<std::vector<Vec3>> selfMeet(const Mesh& m);
enum class Bool { Union, Difference, Intersection };
Mesh boolean(const Mesh& a, const Mesh& b, Bool op);
// `a` cut where `b` passes through it: the pieces, those outside b first in `outside`.
std::vector<Mesh> split(const Mesh& a, const Mesh& b, int* outside = nullptr);
std::vector<std::vector<Vec3>> chained(std::vector<std::array<Vec3, 2>> segments, double tol);

// Triangles over a flat region: `points` with borders (closed loops of indices, the outside and
// the holes in any order) and lines that must be edges. No borders: the hull of the points.
// Where lines cross each other a point is added at the end of `points`.
std::vector<std::array<int, 3>> triangulate(std::vector<std::array<double, 2>>& points,
                                            const std::vector<std::vector<int>>& borders = {},
                                            const std::vector<std::array<int, 2>>& lines = {});

}  // namespace mesh
}  // namespace ak
