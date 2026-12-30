// Sculpt: triangle meshes held in floats, and the operations that work on a whole one.
//
// Nothing here knows about OpenCASCADE, windows or the graphics, so it can be built and timed on its
// own. Meshes of millions of triangles are the normal case: arrays, no per-element allocations.
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ak::sculpt {

struct V3 {
  float x = 0, y = 0, z = 0;
  V3() = default;
  V3(float x, float y, float z) : x(x), y(y), z(z) {}
  V3 operator+(const V3& o) const { return {x + o.x, y + o.y, z + o.z}; }
  V3 operator-(const V3& o) const { return {x - o.x, y - o.y, z - o.z}; }
  V3 operator-() const { return {-x, -y, -z}; }
  V3 operator*(float s) const { return {x * s, y * s, z * s}; }
  V3 operator/(float s) const { return {x / s, y / s, z / s}; }
  V3& operator+=(const V3& o) { x += o.x, y += o.y, z += o.z; return *this; }
  V3& operator-=(const V3& o) { x -= o.x, y -= o.y, z -= o.z; return *this; }
  V3& operator*=(float s) { x *= s, y *= s, z *= s; return *this; }
  bool operator==(const V3&) const = default;
  float operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
  float& operator[](int i) { return i == 0 ? x : i == 1 ? y : z; }
  float dot(const V3& o) const { return x * o.x + y * o.y + z * o.z; }
  V3 cross(const V3& o) const { return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x}; }
  float length2() const { return dot(*this); }
  float length() const { return std::sqrt(length2()); }
  V3 normalized() const {
    const float l = length();
    return l > 1e-20f ? *this / l : V3{};
  }
};

struct Box3 {
  V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
  void add(const V3& p) {
    lo.x = std::fmin(lo.x, p.x), lo.y = std::fmin(lo.y, p.y), lo.z = std::fmin(lo.z, p.z);
    hi.x = std::fmax(hi.x, p.x), hi.y = std::fmax(hi.y, p.y), hi.z = std::fmax(hi.z, p.z);
  }
  void add(const Box3& b) { add(b.lo), add(b.hi); }
  bool valid() const { return lo.x <= hi.x; }
  V3 centre() const { return (lo + hi) * 0.5f; }
  V3 size() const { return valid() ? hi - lo : V3{}; }
  float diagonal() const { return size().length(); }
  float distance2(const V3& p) const {
    float d = 0;
    for (int i = 0; i < 3; ++i) {
      const float e = p[i] < lo[i] ? lo[i] - p[i] : p[i] > hi[i] ? p[i] - hi[i] : 0;
      d += e * e;
    }
    return d;
  }
};

using Tri = std::array<int, 3>;

// Triangles with shared points. Two triangles that are halves of one four-sided face name each
// other in `mate`, so that faces go back out as they came in.
struct TriMesh {
  std::vector<V3> v;
  std::vector<Tri> t;
  std::vector<float> mask;  // per point, 0 = free to move, 1 = held; empty = none
  std::vector<int> mate;    // per triangle, the other half of its quad or -1; empty = all triangles
  std::vector<std::uint16_t> group;   // per triangle, its polygroup; empty = all in group 0
  std::vector<std::uint8_t> crease;   // per triangle, a bit for each side (corner k to k + 1) that must stay sharp

  std::size_t points() const { return v.size(); }
  std::size_t triangles() const { return t.size(); }
  float maskAt(std::size_t i) const { return i < mask.size() ? mask[i] : 0; }
  int groupAt(std::size_t tri) const { return tri < group.size() ? group[tri] : 0; }
  bool creased(std::size_t tri, int side) const { return tri < crease.size() && ((crease[tri] >> side) & 1); }
  void fit();               // per-triangle lists that are in use get as long as `t`
};

Box3 bounds(const TriMesh& m);
V3 faceVector(const TriMesh& m, int tri);       // normal times twice the area
std::vector<V3> vertexNormals(const TriMesh& m);
double area(const TriMesh& m);
double volume(const TriMesh& m);                // signed; means something for closed meshes

// What a mesh is made of and what is wrong with it.
struct Report {
  std::size_t points = 0, triangles = 0, quads = 0;
  std::size_t holes = 0, openEdges = 0, badEdges = 0;  // badEdges: shared by more than two faces
  std::size_t parts = 0, degenerate = 0;
  double area = 0, volume = 0;
  bool closed() const { return openEdges == 0 && badEdges == 0; }
  std::string text() const;
};
Report report(const TriMesh& m);

// ---- repair. Each returns how much it changed.
std::size_t weld(TriMesh& m, float distance);          // points closer than this become one
std::size_t removeDegenerate(TriMesh& m);              // faces with a repeated point, doubled faces, unused points
std::size_t splitNonManifold(TriMesh& m);              // edges of more than two faces and pinched points come apart
std::size_t orient(TriMesh& m);                        // neighbours agree; closed parts face outwards
std::size_t removeSmallParts(TriMesh& m, std::size_t keepAtLeast);  // parts with fewer triangles go (the largest stays)
std::vector<std::vector<int>> boundaryLoops(const TriMesh& m);
std::size_t closeHoles(TriMesh& m, std::size_t maxEdges = SIZE_MAX);  // patches that match the edge length round them
void cleanUp(TriMesh& m);                              // weld exact doubles, degenerate, non-manifold, orient

// ---- changing the whole form
void divide(TriMesh& m, bool smooth);                  // every triangle into four (Loop's rounding when smooth)
void smoothAll(TriMesh& m, int rounds, float strength, bool keepVolume);
void inflateAll(TriMesh& m, float distance);
void blurMask(TriMesh& m, int rounds);
void sharpenMask(TriMesh& m);
void flipInsideOut(TriMesh& m);
TriMesh join(const std::vector<const TriMesh*>& parts);

// ---- progress and cancelling for the long ones
using Progress = std::function<bool(float done)>;      // false: stop

// Lines of a mesh that a remesh has to keep.
struct EdgeRules {
  bool sharp = true;         // folds sharper than `angle`, when they are more than surface roughness
  float angle = 30;          // degrees
  bool creases = true;       // sides marked as creased
  bool groups = true;        // borders between polygroups
};

// DynaMesh: the form again as even four-sided faces on a grid of `resolution` cells along its longest
// side. Overlapping closed parts become one. Sharp edges, creases and open rims stay where they are.
struct DynaMeshOptions {
  int resolution = 256;      // 16 .. 4096
  bool project = true;       // carry the old surface's detail over
  int relax = 1;             // rounds of even spacing afterwards
  EdgeRules keep;
  bool closeHoles = false;   // false: an open part stays open, its rim exactly where it was
  float detail = 0;          // more than 0: triangles are added where the new surface is farther than
                             // this part of a grid cell from the old one
  bool apart = false;        // pieces of different polygroups that do not hang together stay separate
};
// `detail` from a slider that goes from 0 (none added) to 100: a tenth of a cell down to a hundredth.
inline float extraDetail(float percent) { return percent > 0 ? 0.1f * std::pow(0.1f, percent / 100) : 0; }
constexpr int kMaxResolution = 4096;
constexpr std::size_t kMaxTriangles = 60000000;
TriMesh dynamesh(const TriMesh& m, const DynaMeshOptions& opt, const Progress& progress = {});

// ---- thickness, cuts and caps (as Meshmixer has them)
// The surface moved `distance` outwards (inwards when negative), read off a grid of `resolution`
// cells, so that it never folds through itself. Empty when nothing is left.
TriMesh offsetSurface(const TriMesh& m, float distance, int resolution, const Progress& progress = {}, bool sharp = true);
// Which way a wall goes from the surface.
enum class Side { Inside, Outside, Both };
struct ThickenOptions {
  float thickness = 1;
  Side side = Side::Inside;
  bool closeRim = true;      // an open surface: the two sides are joined round the rim
  int resolution = 192;      // a closed surface: the grid the second side is read off
};
// A wall. An open surface gets a second side, moved so that the wall measures the thickness square to
// the faces, also at folds; a closed one is hollowed (or grows a shell). Throws when the shape is too
// small for the wall.
TriMesh thicken(const TriMesh& m, const ThickenOptions& opt);
TriMesh thicken(const TriMesh& m, float thickness, int resolution);  // inwards, rim closed
// The part that is not held (masked) moved `distance` outwards. Without `wall` the mask's soft edge
// makes the slope; with it the faces go straight out and a wall is built round them.
TriMesh offsetPart(const TriMesh& m, float distance, bool wall);
// The held faces copied out as a surface of their own, given a wall when `thickness` is more than 0.
TriMesh extractMasked(const TriMesh& m, float thickness, Side side, int resolution = 192);
// Cut at a plane square to an axis, keeping one side; the cut face is closed flat when `cap`.
TriMesh planeCut(const TriMesh& m, int axis, float position, bool keepAbove, bool cap);
std::size_t capFlat(TriMesh& m);                       // every open rim closed with a flat face

// ---- holes, one at a time
struct Hole {
  std::vector<int> rim;      // its points, as boundaryLoops gives them
  V3 centre;
  float length = 0;          // round the rim
};
std::vector<Hole> holes(const TriMesh& m);             // the longest first
enum class HoleFill { Smooth, Flat, Bulged };
// Closes hole `index` of holes(). `bulge`: how far a bulged patch stands out, in hole radii.
bool fillHole(TriMesh& m, std::size_t index, HoleFill how, float bulge = 0.5f);

// ---- welding, mirroring, parts
std::size_t weldCount(const TriMesh& m, float distance);  // how many points weld() would take away
struct UnweldRules {
  bool groups = false, creases = false;
  float angle = 0;           // degrees; 0: not by angle
};
std::size_t unweld(TriMesh& m, const UnweldRules& rules);  // points added: faces on the two sides of a line get their own
// The plane square to `axis` at `position`. mirrorWeld: the whole mesh and its mirror image, joined where
// they meet. symmetrize: one side cut away and the other mirrored over it. A side alone: planeCut.
TriMesh mirrorWeld(const TriMesh& m, int axis, float position);
TriMesh symmetrize(const TriMesh& m, int axis, float position, bool keepAbove);
std::vector<TriMesh> splitParts(const TriMesh& m);     // the loose parts, the largest first
// About `target` triangles: divided smoothly to go up, decimated to come down.
TriMesh setTriangles(const TriMesh& m, std::size_t target);

// Decimation: fewer triangles with the least change of form (quadric error metric).
struct DecimateOptions {
  std::size_t target = 0;    // triangles to end with
  bool keepBorder = true;    // open edges stay where they are
  bool keepMasked = true;    // held points are not moved
};
TriMesh decimate(const TriMesh& m, const DecimateOptions& opt, const Progress& progress = {});

// Remeshing: triangles of even size (split, collapse, flip, slide, put back on the form), and, when
// asked, joined in pairs into quads. `target` triangles when `edge` is 0.
struct RemeshOptions {
  float edge = 0;            // wanted edge length
  std::size_t target = 0;    // or about this many triangles
  int rounds = 6;
  bool quads = true;
  float sharpAngle = 40;     // folds sharper than this (degrees) stay
  // quadFlow only
  float followForm = 1;      // how much the faces lean to the way the form bends; 0: not at all
  float adapt = 0;           // 0: all faces one size; 1: down to half that where the form bends most
  float maskDensity = 1;     // held (masked) places get this many times the faces, 0.25 .. 4
  bool keepGroups = true;    // borders between polygroups are lines the faces run along
  int mirror = 0;            // axes (1 x, 2 y, 4 z) about whose plane through mirrorAt both sides come out the
  V3 mirrorAt{};             // same; an axis the form is not already alike about is left out
  std::vector<std::vector<V3>> guides;  // lines drawn on the surface for the faces to run along
};
// ZRemesher: only four-sided faces, in rows that follow the form, its sharp edges, creases and guides.
TriMesh quadFlow(const TriMesh& m, const RemeshOptions& opt, const Progress& progress = {});
TriMesh remesh(const TriMesh& m, const RemeshOptions& opt, const Progress& progress = {});
std::size_t pairQuads(TriMesh& m, float maxFold);      // fills `mate`; returns the number of quads

// The detail of one mesh put on another of about the same form: each free point of `target` goes to the
// nearest place of `source` that looks the same way and is no farther than `distance`. Points on creased
// sides go to the sharp lines of `source`. Returns how many points found a place.
std::size_t projectDetail(TriMesh& target, const TriMesh& source, float distance);
// Marks sides where the faces meet more sharply than `angle` degrees as creased. Returns how many.
std::size_t creaseByAngle(TriMesh& m, float angle);

// The nearest point of a surface, asked many times.
class Surface {
 public:
  explicit Surface(const TriMesh& m);                  // keeps a reference
  struct Near {
    V3 point;
    int tri = -1;
    float u = 0, v = 0, w = 0;                         // weights of its corners
    float dist2 = 1e30f;
  };
  Near nearest(const V3& p, float maxDist2 = 1e30f) const;
  // The nearest place that looks about the same way as n: the far wall of a thin part is passed over.
  Near nearestFacing(const V3& p, const V3& n, float minCos, float maxDist2 = 1e30f) const;

 private:
  template <class Accept>
  Near search(const V3& p, float maxDist2, Accept&& accept) const;
  struct Node {
    Box3 b;
    int left = -1, from = 0, to = 0;                   // right child is left + 1
  };
  struct Item {                                        // used while building only
    Box3 b;
    V3 centre;
    int tri = 0;
  };
  // A node over items [from, to); its two children and their descendants are put from `next` on.
  void build(std::vector<Item>& items, int node, int from, int to, int next, int depth, std::vector<std::array<int, 4>>* later);
  const TriMesh& m_;
  std::vector<Node> n_;
  std::vector<int> item_;
};

// Splits [0, n) into ranges done on all cores; small n stays on this thread.
void parallelFor(std::size_t n, std::size_t grain, const std::function<void(std::size_t, std::size_t)>& f);

}  // namespace ak::sculpt
