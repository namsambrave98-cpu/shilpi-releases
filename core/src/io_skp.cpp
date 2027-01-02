// SketchUp .skp files, read through OpenSKP (MIT) and rebuilt as the model's own geometry.
//
//   faces (with holes)      exact flat faces, joined where they share edges; closed ones are solids
//   circles and arcs        true curves (ellipses where a use was scaled unevenly)
//   smoothed round shapes   true cylinders, cones and spheres, where every corner lies on one
//   large free shapes       meshes
//   components              blocks;  groups: objects in a group
//   tags                    layers
//   materials, textures     render materials, pictures and their placement
//   scenes, section planes, guides, text, dimensions
//                           named views, clipping planes (switched off), guides, notes
//
// SketchUp's lengths are inches; here everything is made in millimetres.
#include <akriti/scenes.hpp>
#include <akriti/annotation.hpp>
#include <akriti/blocks.hpp>
#include <akriti/clipping.hpp>
#include <akriti/drafting.hpp>
#include <akriti/io.hpp>
#include <akriti/mapping.hpp>
#include <akriti/materials.hpp>
#include <akriti/mesh.hpp>
#include <akriti/naming.hpp>
#include <akriti/units.hpp>

#include <openskp/model.hpp>
#include <openskp/parser.hpp>

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepLib.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <ElSLib.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GC_MakeArcOfEllipse.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <Poly_Triangulation.hxx>
#include <Precision.hxx>
#include <ShapeFix_Face.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeFix_Shell.hxx>
#include <ShapeBuild_ReShape.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Circ.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Elips.hxx>
#include <gp_Pln.hxx>
#include <gp_Sphere.hxx>

#include <algorithm>
#include <deque>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>

namespace ak::io {
namespace {

constexpr double kInch = 25.4;
constexpr double kPi = 3.14159265358979323846;
// A circle or arc is kept as a true curve when its segments turn at most this much each.
// SketchUp's own circles (24 segments) and arcs (12) do; its polygons of 12 sides and fewer don't.
constexpr double kRoundStep = 23.0 * kPi / 180;
constexpr std::size_t kMeshFaces = 1500;  // a smoothed free shape with more faces than this comes in as a mesh

using openskp::EntityId;

Vec3 vec(const openskp::Vec3& p) { return {p[0], p[1], p[2]}; }
gp_Pnt pnt(const Vec3& p) { return {p.x, p.y, p.z}; }
gp_Dir dirOf(const Vec3& v) { return {v.x, v.y, v.z}; }

// p' = M p + t, the matrix by rows and t in millimetres: the form of BlockRef::at.
using Map = blocks::Matrix;
constexpr Map kIdentity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};

Map mapOf(const std::vector<double>& m) {
  Map out = kIdentity;
  if (m.size() < 12) return out;
  const double s = m.size() > 12 && m[12] != 1.0 && m[12] != 0.0 ? m[12] : 1.0;  // SketchUp's spare scale term
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) out[std::size_t(r) * 4 + std::size_t(c)] = m[std::size_t(r) * 3 + std::size_t(c)] * s;
    out[std::size_t(r) * 4 + 3] = m[std::size_t(9 + r)] * s * kInch;
  }
  return out;
}
Vec3 turned(const Map& m, const Vec3& v) {
  return {m[0] * v.x + m[1] * v.y + m[2] * v.z, m[4] * v.x + m[5] * v.y + m[6] * v.z, m[8] * v.x + m[9] * v.y + m[10] * v.z};
}

// Is it only turned, mirrored, moved and scaled by one number?
bool evenly(const Map& m) {
  const Vec3 x{m[0], m[4], m[8]}, y{m[1], m[5], m[9]}, z{m[2], m[6], m[10]};
  const double s = x.dot(x);
  return std::abs(y.dot(y) - s) < 1e-6 * s && std::abs(z.dot(z) - s) < 1e-6 * s && std::abs(x.dot(y)) < 1e-6 * s && std::abs(y.dot(z)) < 1e-6 * s &&
         std::abs(z.dot(x)) < 1e-6 * s;
}

// m as a stretch followed by a turn and a move (the polar parts). The geometry library is slow and
// unsure with uneven scaling of a finished shape, so the stretch is built into the part instead.
bool split(const Map& m, Map& stretch, Map& rest) {
  using M3 = std::array<double, 9>;
  const M3 a{m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10]};
  M3 r = a;
  for (int step = 0; step < 100; ++step) {
    const M3 c{r[4] * r[8] - r[5] * r[7], r[5] * r[6] - r[3] * r[8], r[3] * r[7] - r[4] * r[6],
               r[2] * r[7] - r[1] * r[8], r[0] * r[8] - r[2] * r[6], r[1] * r[6] - r[0] * r[7],
               r[1] * r[5] - r[2] * r[4], r[2] * r[3] - r[0] * r[5], r[0] * r[4] - r[1] * r[3]};  // cofactors
    const double det = r[0] * c[0] + r[1] * c[1] + r[2] * c[2];
    if (std::abs(det) < 1e-12) return false;
    double change = 0;
    for (std::size_t i = 0; i < 9; ++i) {
      const double next = 0.5 * (r[i] + c[i] / det);  // the mean of r and its inverse turned over
      change += std::abs(next - r[i]), r[i] = next;
    }
    if (change < 1e-12) break;
  }
  stretch = rest = kIdentity;
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) {
      double p = 0;
      for (int k = 0; k < 3; ++k) p += r[std::size_t(k * 3 + i)] * a[std::size_t(k * 3 + j)];
      stretch[std::size_t(i * 4 + j)] = p;
      rest[std::size_t(i * 4 + j)] = r[std::size_t(i * 3 + j)];
    }
  rest[3] = m[3], rest[7] = m[7], rest[11] = m[11];
  return true;
}

struct Union {
  std::vector<int> up;
  explicit Union(std::size_t n) : up(n) { std::iota(up.begin(), up.end(), 0); }
  int find(int i) {
    while (up[std::size_t(i)] != i) i = up[std::size_t(i)] = up[std::size_t(up[std::size_t(i)])];
    return i;
  }
  void join(int a, int b) { up[std::size_t(find(a))] = find(b); }
};

// The eigenvector of the smallest eigenvalue of a symmetric 3x3 (xx xy xz yy yz zz), by turning it
// until it is diagonal.
Vec3 smallestDirection(std::array<double, 6> c, double* value = nullptr) {
  double a[3][3] = {{c[0], c[1], c[2]}, {c[1], c[3], c[4]}, {c[2], c[4], c[5]}};
  double v[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  for (int sweep = 0; sweep < 50; ++sweep) {
    int p = 0, q = 1;
    if (std::abs(a[0][2]) > std::abs(a[p][q])) p = 0, q = 2;
    if (std::abs(a[1][2]) > std::abs(a[p][q])) p = 1, q = 2;
    if (std::abs(a[p][q]) < 1e-15) break;
    const double th = 0.5 * std::atan2(2 * a[p][q], a[q][q] - a[p][p]);
    const double cs = std::cos(th), sn = std::sin(th);
    for (int k = 0; k < 3; ++k) {
      const double x = a[k][p], y = a[k][q];
      a[k][p] = cs * x - sn * y, a[k][q] = sn * x + cs * y;
    }
    for (int k = 0; k < 3; ++k) {
      const double x = a[p][k], y = a[q][k];
      a[p][k] = cs * x - sn * y, a[q][k] = sn * x + cs * y;
    }
    for (int k = 0; k < 3; ++k) {
      const double x = v[k][p], y = v[k][q];
      v[k][p] = cs * x - sn * y, v[k][q] = sn * x + cs * y;
    }
  }
  int m = 0;
  for (int i = 1; i < 3; ++i)
    if (a[i][i] < a[m][m]) m = i;
  if (value) *value = a[m][m];
  return Vec3{v[0][m], v[1][m], v[2][m]}.normalized();
}

// The point closest to all the planes n . x = d, in the least squares sense.
bool meetPoint(const std::vector<std::pair<Vec3, double>>& planes, Vec3& out) {
  double a[3][4] = {};
  for (auto& [n, d] : planes) {
    const double row[3] = {n.x, n.y, n.z};
    for (int i = 0; i < 3; ++i) {
      for (int j = 0; j < 3; ++j) a[i][j] += row[i] * row[j];
      a[i][3] += row[i] * d;
    }
  }
  for (int i = 0; i < 3; ++i) {
    int best = i;
    for (int r = i + 1; r < 3; ++r)
      if (std::abs(a[r][i]) > std::abs(a[best][i])) best = r;
    if (std::abs(a[best][i]) < 1e-9) return false;
    for (int k = 0; k < 4; ++k) std::swap(a[i][k], a[best][k]);
    for (int r = 0; r < 3; ++r) {
      if (r == i) continue;
      const double f = a[r][i] / a[i][i];
      for (int k = i; k < 4; ++k) a[r][k] -= f * a[i][k];
    }
  }
  out = {a[0][3] / a[0][0], a[1][3] / a[1][1], a[2][3] / a[2][2]};
  return true;
}

// How far round an axis a direction is, counted from the same place whichever way the axis points:
// full circles start there, and so do the round faces between them, so that their seams meet.
double roundAngle(Vec3 n, const Vec3& d) {
  const double lead = std::abs(n.z) > 1e-6 ? n.z : std::abs(n.y) > 1e-6 ? n.y : n.x;
  if (lead < 0) n = n * -1.0;
  const Vec3 x = (std::abs(n.x) < 0.9 ? Vec3{1, 0, 0} - n * n.x : Vec3{0, 1, 0} - n * n.y).normalized();
  const double a = std::atan2(d.dot(n.cross(x)), d.dot(x));
  return a < -kPi + 1e-3 ? a + 2 * kPi : a;
}

// Loop normal by Newell's method: not thrown off by one odd corner.
Vec3 loopNormal(const std::vector<Vec3>& p) {
  Vec3 n{0, 0, 0};
  for (std::size_t i = 0; i < p.size(); ++i) {
    const Vec3 &a = p[i], &b = p[(i + 1) % p.size()];
    n = n + Vec3{(a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y)};
  }
  return n.length() < 1e-12 ? Vec3{0, 0, 0} : n.normalized();
}

struct Count {
  int solids = 0, surfaces = 0, curves = 0, meshes = 0, round = 0;
  int brokenFaces = 0, hiddenFaces = 0;
  int joined = 0;  // lines taken out of flat faces
  int components = 0, uses = 0, groups = 0, pictures = 0, views = 0, sections = 0, guides = 0, notes = 0, missing = 0;
};

// ---- one definition's geometry ----------------------------------------------------------------
struct RoundShape {
  enum Kind { Cylinder, Cone, Sphere } kind = Cylinder;
  Vec3 origin, axis{0, 0, 1};
  double radius = 0, angle = 0;  // Cone: radius at the origin, and the half angle
};

struct Part {
  TopoDS_Shape shape;
  std::vector<const openskp::Face*> faces;  // in the order of TopExp's faces; null = a round face
  std::vector<std::vector<const openskp::Face*>> round;  // by face, the facets a round face stands for
  std::string layer;
  bool hidden = false;
  std::shared_ptr<const Mesh> mesh;
  const openskp::Face* meshFace = nullptr;  // for a mesh: whose material it takes
};

class Geometry {
 public:
  // `at` takes the definition's millimetres to where the parts are wanted.
  Geometry(const openskp::Definition& d, const Map& at, Count& count, const SkpOptions& options) : def_(d), at_(at), count_(count), options_(options) {
    for (auto& [id, v] : def_.vertices) points_[id] = blocks::apply(at_, Vec3{v.x, v.y, v.z} * kInch);
    for (auto& [id, f] : def_.faces) {
      (void)id;
      faces_.push_back(&f);
    }
    mapEdges();
    BBox box;
    for (auto& [id, p] : points_) box.add(p);
    size_ = box.valid() ? box.diagonal() : 1;
    tol_ = std::clamp(size_ * 1e-6, 0.002, 0.05);
    // Points joined by an edge too short to be one are the same point.
    for (auto& [id, e] : def_.edges)
      if (points_.count(e.v1_id) && points_.count(e.v2_id) && (points_.at(e.v1_id) - points_.at(e.v2_id)).length() <= tol_) {
        const EntityId a = same(e.v1_id), b = same(e.v2_id);
        if (a != b) same_[b] = a;
      }
  }

  std::vector<Part> parts() {
    findRound();
    mendSlits();
    joinFlat();
    findArcs();
    buildFaces();
    looseEdges();
    return std::move(out_);
  }

 private:
  const openskp::Definition& def_;
  const Map at_;
  Count& count_;
  const SkpOptions& options_;
  std::deque<openskp::Face> joined_;  // faces put together from several of the file's
  std::set<EntityId> gone_;           // edges that lay inside them
  double size_ = 1, tol_ = 0.002;
  std::map<EntityId, Vec3> points_;
  std::map<EntityId, EntityId> same_;
  EntityId same(EntityId id) const {
    for (auto it = same_.find(id); it != same_.end(); it = same_.find(id)) id = it->second;
    return id;
  }
  std::vector<const openskp::Face*> faces_;
  std::map<EntityId, std::vector<int>> edgeFaces_;
  std::map<EntityId, TopoDS_Vertex> vertices_;
  std::map<EntityId, TopoDS_Edge> lines_;
  std::map<EntityId, TopoDS_Edge> arcEdge_;  // segment -> the arc edge that stands for its run
  std::vector<int> roundOf_;                 // face -> index in shapes_, or -1
  struct Group {
    std::vector<int> faces;
    RoundShape shape;
  };
  std::vector<Group> shapes_;
  std::vector<Part> out_;

  const openskp::Edge* edge(EntityId id) const {
    auto it = def_.edges.find(id);
    return it == def_.edges.end() ? nullptr : &it->second;
  }
  bool soft(EntityId id) const {
    const auto* e = edge(id);
    return e && (e->soft || e->smooth);
  }

  void mapEdges() {
    edgeFaces_.clear();
    for (std::size_t i = 0; i < faces_.size(); ++i)
      for (auto& loop : faces_[i]->loops)
        for (auto& c : loop) edgeFaces_[c.edge_id].push_back(int(i));
  }

  // ---- flat faces cut up by lines --------------------------------------------------------------
  // SketchUp files often hold one flat face as many: parts split by hidden or softened edges, which
  // SketchUp does not show, and the triangles of a model that came from a mesh. They become one face.
  // A line that SketchUp does show between two faces that are not both triangles stays.
  struct Flat {
    Vec3 centre, normal;
    bool ok = false;
  };
  Flat flatOf(const openskp::Face& f) const {
    Flat out;
    if (f.loops.empty()) return out;
    const auto p = at(loopPoints(f.loops[0]));
    if (p.size() < 3) return out;
    const Vec3 n = loopNormal(p);
    if (n.length() < 0.5) return out;
    for (const Vec3& q : p) out.centre = out.centre + q;
    out.centre = out.centre * (1.0 / double(p.size()));
    out.normal = n, out.ok = true;
    return out;
  }
  bool onPlane(const openskp::Face& f, const Flat& plane) const {
    const double play = std::max(0.005, tol_);
    for (auto& loop : f.loops)
      for (auto id : loopPoints(loop))
        if (std::abs((points_.at(id) - plane.centre).dot(plane.normal)) > play) return false;
    return true;
  }
  // Three corners, counting points on a straight side as none.
  bool triangle(const openskp::Face& f) const {
    if (f.loops.size() != 1) return false;
    const auto p = at(loopPoints(f.loops[0]));
    int corners = 0;
    for (std::size_t i = 0; i < p.size(); ++i) {
      const Vec3 a = p[i] - p[(i + p.size() - 1) % p.size()], b = p[(i + 1) % p.size()] - p[i];
      if (a.cross(b).length() > 1e-6 * a.length() * b.length()) ++corners;
    }
    return corners == 3;
  }
  static bool sameLook(const openskp::Face& a, const openskp::Face& b) {
    // A placed picture is kept face by face: two placements would not survive being one face.
    return a.layer == b.layer && a.hidden == b.hidden && a.material_id == b.material_id && a.back_material_id == b.back_material_id &&
           a.uv_transform == b.uv_transform && a.uv_transform_back == b.uv_transform_back && a.uv_projected == b.uv_projected &&
           a.uv_projected_back == b.uv_projected_back;
  }

  void joinFlat() {
    if (!options_.joinFlatFaces && !options_.joinTriangles) return;
    const std::size_t n = faces_.size();
    std::vector<int> group(n, -1);
    std::vector<const openskp::Face*> faces;
    std::vector<int> round;
    std::vector<std::vector<int>> moved(shapes_.size());
    for (std::size_t i = 0; i < n; ++i) {
      if (group[i] >= 0) continue;
      group[i] = int(i);
      std::vector<int> members{int(i)};
      const Flat plane = roundOf_[i] < 0 ? flatOf(*faces_[i]) : Flat{};
      for (std::size_t k = 0; plane.ok && k < members.size(); ++k) {
        const auto& f = *faces_[std::size_t(members[k])];
        for (auto& loop : f.loops)
          for (auto& c : loop) {
            const auto* e = edge(c.edge_id);
            const auto& two = edgeFaces_[c.edge_id];
            if (!e || two.size() != 2 || two[0] == two[1]) continue;
            const int o = two[0] == members[k] ? two[1] : two[0];
            if (group[std::size_t(o)] >= 0 || roundOf_[std::size_t(o)] >= 0) continue;
            const auto& g = *faces_[std::size_t(o)];
            if (!sameLook(f, g) || !onPlane(g, plane)) continue;
            const bool unseen = options_.joinFlatFaces && (e->soft || e->hidden);
            if (!unseen && !(options_.joinTriangles && triangle(f) && triangle(g))) continue;
            group[std::size_t(o)] = int(i);
            members.push_back(o);
          }
      }
      if (members.size() > 1) {
        openskp::Face whole;
        std::vector<EntityId> inside;
        std::vector<const openskp::Face*> parts;
        for (int m : members) parts.push_back(faces_[std::size_t(m)]);
        if (outline(parts, plane.normal, whole, inside) && sound(whole)) {
          joined_.push_back(std::move(whole));
          faces.push_back(&joined_.back());
          round.push_back(-1);
          gone_.insert(inside.begin(), inside.end());
          count_.joined += int(inside.size());
          continue;
        }
      }
      for (int m : members) {
        const int g = roundOf_[std::size_t(m)];
        if (g >= 0) moved[std::size_t(g)].push_back(int(faces.size()));
        faces.push_back(faces_[std::size_t(m)]);
        round.push_back(g);
      }
    }
    vertices_.clear(), lines_.clear();  // made while trying faces, before the arcs are known
    for (std::size_t g = 0; g < shapes_.size(); ++g) shapes_[g].faces = std::move(moved[g]);
    faces_ = std::move(faces);
    roundOf_ = std::move(round);
    mapEdges();
  }

  // Only a joined face the kernel accepts replaces its parts: nothing is lost where one does not.
  bool sound(const openskp::Face& f) {
    try {
      const TopoDS_Face face = flatFace(f);
      return !face.IsNull() && BRepCheck_Analyzer(face).IsValid();
    } catch (const Standard_Failure&) {
      return false;
    }
  }

  // A face with a hole is now and then written as one loop that runs in along a line, round the hole
  // and back along the same line. Such a line is taken out, and the hole is a loop of its own.
  void mendSlits() {
    bool mended = false;
    for (std::size_t i = 0; i < faces_.size(); ++i) {
      bool twice = false;
      for (auto& loop : faces_[i]->loops) {
        std::set<EntityId> seen;
        for (auto& c : loop) twice = !seen.insert(c.edge_id).second || twice;
      }
      if (!twice) continue;
      const Flat plane = flatOf(*faces_[i]);
      openskp::Face whole;
      std::vector<EntityId> inside;
      if (!plane.ok || !outline({faces_[i]}, plane.normal, whole, inside)) continue;
      joined_.push_back(std::move(whole));
      faces_[i] = &joined_.back();
      gone_.insert(inside.begin(), inside.end());
      mended = true;
    }
    if (mended) mapEdges();
  }

  // The border of faces that together make one flat face: its outer loop, then its holes. False
  // where they overlap or the border does not close into one face with holes.
  bool outline(const std::vector<const openskp::Face*>& members, const Vec3& normal, openskp::Face& whole, std::vector<EntityId>& inside) const {
    struct Side {
      EntityId edge, from, to;
      int orientation;
    };
    std::map<EntityId, std::vector<Side>> used;
    for (const openskp::Face* m : members) {
      const auto& f = *m;
      for (std::size_t l = 0; l < f.loops.size(); ++l) {
        const auto p = at(loopPoints(f.loops[l]));
        if (p.size() < 3) return false;
        // Outer loops run one way about the normal and holes the other, so the face is on the left.
        double turn = 0;
        for (std::size_t i = 0; i < p.size(); ++i) turn += (p[i] - p[0]).cross(p[(i + 1) % p.size()] - p[0]).dot(normal);
        const bool flip = (turn < 0) == (l == 0);
        for (auto& c : f.loops[l]) {
          const auto* e = edge(c.edge_id);
          if (!e || !points_.count(e->v1_id) || !points_.count(e->v2_id)) return false;
          const bool ahead = (c.orientation == 1) != flip;
          const Side side{c.edge_id, ahead ? e->v1_id : e->v2_id, ahead ? e->v2_id : e->v1_id, ahead ? 1 : -1};
          if (same(side.from) != same(side.to)) used[c.edge_id].push_back(side);
        }
      }
    }
    std::map<EntityId, std::vector<Side>> leaving;
    std::size_t sides = 0;
    for (auto& [id, s] : used) {
      if (s.size() == 1) leaving[same(s[0].from)].push_back(s[0]), ++sides;
      else if (s.size() == 2 && same(s[0].from) == same(s[1].to)) inside.push_back(id);
      else return false;  // two faces on the same side of a line lie over one another
    }
    std::vector<std::vector<Side>> loops;
    while (sides) {
      auto first = leaving.begin();
      while (first->second.empty()) ++first;
      std::vector<Side> loop{first->second.back()};
      first->second.pop_back(), --sides;
      const EntityId start = same(loop[0].from);
      while (same(loop.back().to) != start) {
        auto it = leaving.find(same(loop.back().to));
        if (it == leaving.end() || it->second.empty()) return false;
        // Where loops touch, take the sharpest turn to the left, which keeps to the same one.
        const Vec3 here = points_.at(loop.back().to), back = (points_.at(loop.back().from) - here).normalized();
        const Vec3 across = normal.cross(back);
        std::size_t best = 0;
        double least = 10;
        for (std::size_t i = 0; i < it->second.size(); ++i) {
          const Vec3 d = (points_.at(it->second[i].to) - here).normalized();
          double a = std::atan2(-d.dot(across), d.dot(back));  // clockwise from the way back
          if (a <= 1e-9) a += 2 * kPi;
          if (a < least) least = a, best = i;
        }
        loop.push_back(it->second[best]);
        it->second.erase(it->second.begin() + long(best)), --sides;
      }
      loops.push_back(std::move(loop));
    }
    int outer = -1;
    for (std::size_t l = 0; l < loops.size(); ++l) {
      double turn = 0;
      const Vec3 o = points_.at(loops[l][0].from);
      for (auto& s : loops[l]) turn += (points_.at(s.from) - o).cross(points_.at(s.to) - o).dot(normal);
      if (turn > 0) {
        if (outer >= 0) return false;
        outer = int(l);
      }
    }
    if (outer < 0) return false;
    std::swap(loops[0], loops[std::size_t(outer)]);
    whole = *members[0];
    whole.loops.clear();
    for (auto& loop : loops) {
      std::vector<openskp::CoEdge> co;
      for (auto& s : loop) {
        openskp::CoEdge c;
        c.edge_id = s.edge, c.orientation = s.orientation;
        co.push_back(c);
      }
      whole.loops.push_back(std::move(co));
    }
    return true;
  }

  std::vector<EntityId> loopPoints(const std::vector<openskp::CoEdge>& loop) const {
    std::vector<EntityId> v;
    for (auto& c : loop) {
      const auto* e = edge(c.edge_id);
      if (!e) continue;
      const EntityId id = c.orientation == 1 ? e->v1_id : e->v2_id;
      if (points_.count(id) && (v.empty() || v.back() != id)) v.push_back(id);
    }
    if (v.size() > 1 && v.front() == v.back()) v.pop_back();
    return v;
  }
  std::vector<Vec3> at(const std::vector<EntityId>& ids) const {
    std::vector<Vec3> p;
    for (auto id : ids) p.push_back(points_.at(id));
    return p;
  }

  // ---- smoothed faces that lie on a cylinder, a cone or a sphere -------------------------------
  void findRound() {
    roundOf_.assign(faces_.size(), -1);
    Union u(faces_.size());
    for (auto& [id, fs] : edgeFaces_) {
      if (fs.size() != 2 || !soft(id)) continue;
      // Only across a gentle turn: a rim softened by hand still ends the round face.
      const auto *a = faces_[std::size_t(fs[0])], *b = faces_[std::size_t(fs[1])];
      if (a->loops.empty() || b->loops.empty()) continue;
      const Vec3 na = loopNormal(at(loopPoints(a->loops[0]))), nb = loopNormal(at(loopPoints(b->loops[0])));
      if (std::abs(na.dot(nb)) > std::cos(2 * kRoundStep)) u.join(fs[0], fs[1]);
    }
    std::map<int, std::vector<int>> groups;
    for (std::size_t i = 0; i < faces_.size(); ++i) groups[u.find(int(i))].push_back(int(i));
    for (auto& [root, members] : groups) {
      if (members.size() < 4) continue;
      RoundShape s;
      if (!fit(members, s)) continue;
      for (int f : members) roundOf_[std::size_t(f)] = int(shapes_.size());
      shapes_.push_back({members, s});
    }
  }

  bool fit(const std::vector<int>& members, RoundShape& s) const {
    std::vector<Vec3> normals, centres;
    std::set<EntityId> used;
    for (int i : members) {
      const auto& f = *faces_[std::size_t(i)];
      if (f.loops.size() != 1) return false;
      const auto ids = loopPoints(f.loops[0]);
      if (ids.size() < 3 || ids.size() > 4) return false;  // SketchUp's round shapes are made of triangles and quads
      const auto p = at(ids);
      const Vec3 n = loopNormal(p);
      if (n.length() < 0.5) return false;
      for (const Vec3& q : p)
        if (std::abs((q - p[0]).dot(n)) > tol_ * 4) return false;
      Vec3 c{0, 0, 0};
      for (const Vec3& q : p) c = c + q;
      c = c * (1.0 / double(p.size()));
      normals.push_back(n), centres.push_back(c);
      used.insert(ids.begin(), ids.end());
    }
    std::vector<Vec3> pts;
    for (auto id : used) pts.push_back(points_.at(id));
    const double fitTol = std::max(tol_ * 2, size_ * 2e-6);

    // Cylinder: every facet's normal is square to the axis.
    std::array<double, 6> c{0, 0, 0, 0, 0, 0};
    for (const Vec3& n : normals) c[0] += n.x * n.x, c[1] += n.x * n.y, c[2] += n.x * n.z, c[3] += n.y * n.y, c[4] += n.y * n.z, c[5] += n.z * n.z;
    double least = 0;
    const Vec3 axis = smallestDirection(c, &least);
    if (least < 1e-6 * double(normals.size())) {
      // A circle through the points, seen along the axis.
      const Vec3 x = std::abs(axis.x) < 0.9 ? Vec3{1, 0, 0}.cross(axis).normalized() : Vec3{0, 1, 0}.cross(axis).normalized();
      const Vec3 y = axis.cross(x);
      std::vector<std::pair<Vec3, double>> eq;  // 2 a u + 2 b v + k = u^2 + v^2
      const Vec3 o = pts[0];
      for (const Vec3& p : pts) {
        const double a = (p - o).dot(x), b = (p - o).dot(y);
        eq.push_back({Vec3{2 * a, 2 * b, 1}, a * a + b * b});
      }
      Vec3 sol;
      if (!meetPoint(eq, sol)) return false;
      const double r2 = sol.z + sol.x * sol.x + sol.y * sol.y;
      if (r2 <= 0) return false;
      const double r = std::sqrt(r2);
      const Vec3 centre = o + x * sol.x + y * sol.y;
      for (const Vec3& p : pts) {
        const Vec3 d = p - centre;
        if (std::abs((d - axis * d.dot(axis)).length() - r) > fitTol) return false;
      }
      for (std::size_t i = 0; i < centres.size(); ++i) {  // facets must be narrow steps around it
        const Vec3 d = centres[i] - centre;
        const double mid = (d - axis * d.dot(axis)).length();
        if (mid < r * std::cos(kRoundStep) - fitTol || mid > r + fitTol) return false;
      }
      s = {RoundShape::Cylinder, centre, axis, r, 0};
      return true;
    }

    // Sphere: every point as far from one centre.
    {
      const Vec3 o = pts[0];  // 2 (p - o) . c + k = |p - o|^2
      double a[4][5] = {};
      for (const Vec3& p : pts) {
        const Vec3 q = p - o;
        const double row[4] = {2 * q.x, 2 * q.y, 2 * q.z, 1};
        for (int i = 0; i < 4; ++i) {
          for (int j = 0; j < 4; ++j) a[i][j] += row[i] * row[j];
          a[i][4] += row[i] * q.dot(q);
        }
      }
      bool ok = true;
      for (int i = 0; i < 4 && ok; ++i) {
        int best = i;
        for (int r = i + 1; r < 4; ++r)
          if (std::abs(a[r][i]) > std::abs(a[best][i])) best = r;
        if (std::abs(a[best][i]) < 1e-9) ok = false;
        else {
          for (int k = 0; k < 5; ++k) std::swap(a[i][k], a[best][k]);
          for (int r = 0; r < 4; ++r) {
            if (r == i) continue;
            const double f = a[r][i] / a[i][i];
            for (int k = i; k < 5; ++k) a[r][k] -= f * a[i][k];
          }
        }
      }
      if (ok && pts.size() > 5) {
        const Vec3 cq{a[0][4] / a[0][0], a[1][4] / a[1][1], a[2][4] / a[2][2]};
        const double r2 = a[3][4] / a[3][3] + cq.dot(cq);
        if (r2 > 0) {
          const double r = std::sqrt(r2);
          const Vec3 centre = o + cq;
          bool on = true;
          for (const Vec3& p : pts) on = on && std::abs((p - centre).length() - r) <= fitTol;
          for (const Vec3& p : centres) on = on && (p - centre).length() > r * std::cos(kRoundStep);
          if (on) {
            s = {RoundShape::Sphere, centre, Vec3{0, 0, 1}, r, 0};
            return true;
          }
        }
      }
    }

    // Cone: the facets' planes all pass through one tip, and their normals lean equally.
    std::vector<std::pair<Vec3, double>> planes;
    for (std::size_t i = 0; i < normals.size(); ++i) planes.push_back({normals[i], normals[i].dot(centres[i] - pts[0])});
    Vec3 apex;
    if (!meetPoint(planes, apex)) return false;
    apex = apex + pts[0];
    for (std::size_t i = 0; i < normals.size(); ++i)
      if (std::abs(normals[i].dot(centres[i] - apex)) > fitTol) return false;
    Vec3 mean{0, 0, 0};
    for (const Vec3& n : normals) mean = mean + n;
    mean = mean * (1.0 / double(normals.size()));
    std::array<double, 6> cc{0, 0, 0, 0, 0, 0};
    for (const Vec3& n : normals) {
      const Vec3 d = n - mean;
      cc[0] += d.x * d.x, cc[1] += d.x * d.y, cc[2] += d.x * d.z, cc[3] += d.y * d.y, cc[4] += d.y * d.z, cc[5] += d.z * d.z;
    }
    Vec3 a = smallestDirection(cc);
    Vec3 toward{0, 0, 0};
    for (const Vec3& p : centres) toward = toward + (p - apex);
    if (toward.dot(a) < 0) a = a * -1.0;
    const double lean = normals[0].dot(a);
    for (const Vec3& n : normals)
      if (std::abs(n.dot(a) - lean) > 2e-4) return false;
    double half = -1;
    for (const Vec3& p : pts) {
      const Vec3 d = p - apex;
      if (d.length() <= fitTol) continue;
      const double ang = std::acos(std::clamp(d.normalized().dot(a), -1.0, 1.0));
      if (half < 0) half = ang;
      else if (std::abs(ang - half) * d.length() > fitTol) return false;
    }
    if (half < 0.01 || half > kPi / 2 - 0.01) return false;
    s = {RoundShape::Cone, apex, a, 0, half};
    return true;
  }

  // ---- circles and arcs as true curves ----------------------------------------------------------
  TopoDS_Vertex vertex(EntityId id) {
    id = same(id);
    auto it = vertices_.find(id);
    if (it != vertices_.end()) return it->second;
    TopoDS_Vertex v = BRepBuilderAPI_MakeVertex(pnt(points_.at(id)));
    BRep_Builder().UpdateVertex(v, tol_);
    return vertices_[id] = v;
  }

  // Is an edge gone, because it only divides the facets of one round face?
  bool dissolved(EntityId id) const {
    if (gone_.count(id)) return true;
    auto it = edgeFaces_.find(id);
    if (it == edgeFaces_.end() || it->second.size() != 2) return false;
    const int a = roundOf_[std::size_t(it->second[0])], b = roundOf_[std::size_t(it->second[1])];
    return a >= 0 && a == b && soft(id);
  }

  void findArcs() {
    std::map<EntityId, int> degree;
    for (auto& [id, e] : def_.edges)
      if (!dissolved(id)) ++degree[e.v1_id], ++degree[e.v2_id];
    std::map<EntityId, std::vector<EntityId>> curves;
    for (auto& [id, e] : def_.edges)
      if (e.curve_id && def_.arcs.count(*e.curve_id) && !dissolved(id)) curves[*e.curve_id].push_back(id);
    for (auto& [curve, segments] : curves) {
      try {
        arcRuns(def_.arcs.at(curve), segments, degree);
      } catch (const Standard_Failure&) {
      }
    }
  }

  void arcRuns(const openskp::ArcCurve& arc, const std::vector<EntityId>& segments, const std::map<EntityId, int>& degree) {
    // The chain of its points, in order.
    std::map<EntityId, std::vector<EntityId>> next;
    for (auto s : segments) {
      const auto* e = edge(s);
      if (!points_.count(e->v1_id) || !points_.count(e->v2_id) || e->v1_id == e->v2_id) return;
      next[e->v1_id].push_back(s), next[e->v2_id].push_back(s);
    }
    EntityId start = next.begin()->first;
    int ends = 0;
    for (auto& [v, es] : next) {
      if (es.size() > 2) return;
      if (es.size() == 1) start = v, ++ends;
    }
    const bool closed = ends == 0;
    std::vector<EntityId> chain{start}, along;
    std::set<EntityId> used;
    for (;;) {
      EntityId s = 0;
      bool found = false;
      for (auto x : next[chain.back()])
        if (!used.count(x)) {
          s = x, found = true;
          break;
        }
      if (!found) break;
      used.insert(s), along.push_back(s);
      const auto* e = edge(s);
      chain.push_back(e->v1_id == chain.back() ? e->v2_id : e->v1_id);
    }
    if (along.size() != segments.size()) return;  // in pieces: leave it as drawn

    const Vec3 centre = blocks::apply(at_, vec(arc.center) * kInch);
    const Vec3 x = turned(at_, vec(arc.x_axis) * kInch), y = turned(at_, vec(arc.y_axis) * kInch);
    const double xx = x.dot(x), yy = y.dot(y), xy = x.dot(y), det = xx * yy - xy * xy;
    if (det < 1e-9) return;
    // Where each point is around the curve, counted on from the one before.
    std::vector<double> t;
    for (auto id : chain) {
      const Vec3 d = points_.at(id) - centre;
      const double a = (d.dot(x) * yy - d.dot(y) * xy) / det, b = (d.dot(y) * xx - d.dot(x) * xy) / det;
      if ((x * a + y * b - d).length() > std::max(tol_ * 5, std::sqrt(xx) * 1e-5)) return;
      if (std::abs(std::hypot(a, b) - 1) * std::sqrt(std::max(xx, yy)) > std::max(tol_ * 5, std::sqrt(xx) * 1e-5)) return;
      double ang = std::atan2(b, a);
      if (!t.empty()) {
        while (ang - t.back() > kPi) ang -= 2 * kPi;
        while (ang - t.back() < -kPi) ang += 2 * kPi;
        if (std::abs(ang - t.back()) > kRoundStep) return;  // a polygon: keep its sides
      }
      t.push_back(ang);
    }

    // The principal axes: an ellipse where a use was scaled unevenly.
    const double t0 = 0.5 * std::atan2(2 * xy, xx - yy);
    Vec3 major = x * std::cos(t0) + y * std::sin(t0), minor = x * -std::sin(t0) + y * std::cos(t0);
    double shift = t0;
    if (major.length() < minor.length()) {
      const Vec3 m = major;
      major = minor, minor = m * -1.0, shift = t0 + kPi / 2;
    }
    const double a = major.length(), b = minor.length();
    const Vec3 normal = major.cross(minor).normalized();
    const bool circle = std::abs(a - b) <= std::max(1e-7, a * 1e-7);

    // Cut where something else meets the curve, or where a face on it does not lie in its plane
    // and is not part of a round face: there the sides must stay straight.
    auto straight = [&](EntityId s) {
      auto it = edgeFaces_.find(s);
      if (it == edgeFaces_.end()) return false;
      for (int f : it->second) {
        if (roundOf_[std::size_t(f)] >= 0) continue;
        for (auto& loop : faces_[std::size_t(f)]->loops)
          for (auto id : loopPoints(loop))
            if (std::abs((points_.at(id) - centre).dot(normal)) > tol_ * 5) return true;
      }
      return false;
    };
    std::vector<std::size_t> cuts;
    const std::size_t n = along.size();
    for (std::size_t i = 0; i <= n; ++i) {
      const auto it = degree.find(chain[i]);
      const bool end = !closed && (i == 0 || i == n);
      if (end || (it != degree.end() && it->second > 2)) cuts.push_back(i);
    }
    if (closed && !cuts.empty() && cuts.back() == n && cuts.front() == 0) cuts.pop_back();

    if (closed && cuts.empty()) {
      std::size_t first = 0;
      for (std::size_t i = 1; i < n; ++i)
        if (roundAngle(normal, points_.at(chain[i]) - centre) < roundAngle(normal, points_.at(chain[first]) - centre)) first = i;
      if (first) {
        const double turn = t.back() - t.front();
        chain.pop_back(), t.pop_back();
        std::rotate(chain.begin(), chain.begin() + long(first), chain.end());
        std::rotate(along.begin(), along.begin() + long(first), along.end());
        for (std::size_t i = 0; i < first; ++i) t[i] += turn;
        std::rotate(t.begin(), t.begin() + long(first), t.end());
        chain.push_back(chain.front()), t.push_back(t.front() + turn);
      }
    }
    auto make = [&](std::size_t from, std::size_t count) {  // `count` segments starting at point `from`
      for (std::size_t k = 0; k < count; ++k)
        if (straight(along[(from + k) % n])) return;
      // Angles from `from` on, unwrapped past the seam of a closed chain.
      const double turn = closed ? t.back() - t.front() : 0;
      auto angle = [&](std::size_t i) { return i <= n ? t[i] : t[i - n] + turn; };
      const double a0 = angle(from), a1 = angle(from + count);
      const bool whole = closed && count == n && std::abs(std::abs(a1 - a0) - 2 * kPi) < 1e-3;
      auto at = [&](double s) { return centre + x * std::cos(s) + y * std::sin(s); };
      TopoDS_Edge made;
      const EntityId va = chain[from % n == 0 && closed ? 0 : (closed ? from % n : from)];
      const EntityId vb = chain[closed ? (from + count) % n : from + count];
      if (whole) {
        const Vec3 xd = (at(a0) - centre).normalized(), nn = a1 > a0 ? x.cross(y).normalized() : x.cross(y).normalized() * -1.0;
        if (circle) {
          made = BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(pnt(centre), dirOf(nn), dirOf(xd)), a), vertex(va), vertex(va));
        } else {
          made = BRepBuilderAPI_MakeEdge(gp_Elips(gp_Ax2(pnt(centre), dirOf(nn), dirOf(major.normalized())), a, b));
        }
      } else {
        const Vec3 p = points_.at(va), q = points_.at(vb), mid = at((a0 + a1) / 2);
        if (circle) {
          GC_MakeArcOfCircle arcOf(pnt(p), pnt(mid), pnt(q));
          if (!arcOf.IsDone()) return;
          BRepBuilderAPI_MakeEdge e(arcOf.Value(), vertex(va), vertex(vb));
          if (!e.IsDone()) return;
          made = e.Edge();
        } else {
          const double s = a1 > a0 ? 1 : -1;
          const gp_Elips el(gp_Ax2(pnt(centre), dirOf(normal * s), dirOf(major.normalized())), a, b);
          double u0 = s * (a0 - shift), u1 = s * (a1 - shift);
          while (u1 <= u0) u1 += 2 * kPi;
          GC_MakeArcOfEllipse arcOf(el, u0, u1, Standard_True);
          if (!arcOf.IsDone()) return;
          BRepBuilderAPI_MakeEdge e(arcOf.Value(), vertex(va), vertex(vb));
          if (!e.IsDone()) return;
          made = e.Edge();
        }
      }
      for (std::size_t k = 0; k < count; ++k) arcEdge_[along[(from + k) % n]] = made;
    };
    if (closed && cuts.empty()) {
      make(0, n);
    } else if (closed) {
      for (std::size_t c = 0; c < cuts.size(); ++c) {
        const std::size_t from = cuts[c], to = c + 1 < cuts.size() ? cuts[c + 1] : cuts[0] + n;
        make(from, to - from);
      }
    } else {
      for (std::size_t c = 0; c + 1 < cuts.size(); ++c) make(cuts[c], cuts[c + 1] - cuts[c]);
    }
  }

  TopoDS_Edge edgeShape(EntityId id) {
    if (auto a = arcEdge_.find(id); a != arcEdge_.end()) return a->second;
    if (auto it = lines_.find(id); it != lines_.end()) return it->second;
    const auto* e = edge(id);
    TopoDS_Edge made;
    if (e && points_.count(e->v1_id) && points_.count(e->v2_id) && (points_.at(e->v1_id) - points_.at(e->v2_id)).length() > tol_) {
      BRepBuilderAPI_MakeEdge m(vertex(e->v1_id), vertex(e->v2_id));
      if (m.IsDone()) made = m.Edge();
    }
    return lines_[id] = made;
  }

  // ---- faces --------------------------------------------------------------------------------------
  TopoDS_Wire wire(const std::vector<openskp::CoEdge>& loop) {
    BRepBuilderAPI_MakeWire w;
    std::vector<TopoDS_Edge> es;
    for (auto& c : loop) {
      const TopoDS_Edge e = edgeShape(c.edge_id);
      if (e.IsNull()) continue;
      bool seen = false;
      for (auto& x : es) seen = seen || x.IsSame(e);
      if (!seen || !arcEdge_.count(c.edge_id)) es.push_back(e);
    }
    if (es.empty()) return {};
    TopTools_ListOfShape list;
    for (auto& e : es) list.Append(e);
    w.Add(list);  // takes them in any order
    return w.IsDone() ? w.Wire() : TopoDS_Wire();
  }

  // The flat face, or nothing when its corners are not on one plane (or it has no area).
  TopoDS_Face flatFace(const openskp::Face& f) {
    if (f.loops.empty()) return {};
    const auto outer = at(loopPoints(f.loops[0]));
    if (outer.size() < 3) return {};
    Vec3 n = loopNormal(outer);
    if (n.length() < 0.5) return {};
    if (f.normal) {
      // SketchUp's own front side. Uneven scaling turns normals another way than points, so only the
      // side it is on is taken from the file.
      Vec3 want = turned(at_, vec(*f.normal));
      if (blocks::mirrored(at_)) want = want * -1.0;
      if (want.length() > 1e-9 && n.dot(want.normalized()) < -0.5) n = n * -1.0;
    }
    Vec3 c{0, 0, 0};
    for (const Vec3& p : outer) c = c + p;
    c = c * (1.0 / double(outer.size()));
    // SketchUp keeps faces that are a little uneven: their edges are then given that much play.
    double off = 0;
    for (auto& loop : f.loops)
      for (auto id : loopPoints(loop)) off = std::max(off, std::abs((points_.at(id) - c).dot(n)));
    if (off > std::max(0.3, size_ * 2e-5)) return {};
    const TopoDS_Wire ow = wire(f.loops[0]);
    if (ow.IsNull()) return {};
    BRepBuilderAPI_MakeFace make(gp_Pln(pnt(c), dirOf(n)), ow, Standard_True);
    if (!make.IsDone()) return {};
    for (std::size_t i = 1; i < f.loops.size(); ++i) {
      const TopoDS_Wire hole = wire(f.loops[i]);
      if (!hole.IsNull()) make.Add(hole);
    }
    ShapeFix_Face fix(make.Face());
    fix.FixOrientation();
    const TopoDS_Face face = fix.Face();
    if (off > 5e-8) {  // an edge made from two points allows none of this by itself
      BRep_Builder b;
      for (TopExp_Explorer e(face, TopAbs_EDGE); e.More(); e.Next()) b.UpdateEdge(TopoDS::Edge(e.Current()), off * 2);
      for (TopExp_Explorer v(face, TopAbs_VERTEX); v.More(); v.Next()) b.UpdateVertex(TopoDS::Vertex(v.Current()), off * 2.2);
    }
    return face;
  }

  // The round face that stands for a group of facets; nothing when its outline is more than the
  // two rims and the two straight sides such a face has.
  TopoDS_Face roundFace(const Group& g) {
    const RoundShape& s = g.shape;
    const Vec3 z = s.axis;
    const Vec3 xref = std::abs(z.x) < 0.9 ? Vec3{1, 0, 0} - z * z.x : Vec3{0, 1, 0} - z * z.y;
    Vec3 x = xref.normalized(), y = z.cross(x);
    std::set<EntityId> ids;
    std::vector<EntityId> rim;  // edges that stay
    for (int i : g.faces)
      for (auto& c : faces_[std::size_t(i)]->loops[0]) {
        const auto* e = edge(c.edge_id);
        if (!e) continue;
        ids.insert(e->v1_id), ids.insert(e->v2_id);
        if (!dissolved(c.edge_id)) rim.push_back(c.edge_id);
      }
    if (s.kind == RoundShape::Sphere) {
      if (rim.empty()) return BRepBuilderAPI_MakeFace(gp_Sphere(gp_Ax3(pnt(s.origin), gp::DZ(), gp::DX()), s.radius));
      // A cap or a bowl: its rim is one circle, the axis goes through its middle.
      std::vector<Vec3> p;
      std::set<EntityId> onRim;
      for (auto id : rim) onRim.insert(edge(id)->v1_id), onRim.insert(edge(id)->v2_id);
      for (auto id : onRim) p.push_back(points_.at(id));
      if (p.size() < 6 || rim.size() != onRim.size()) return {};
      Vec3 mid{0, 0, 0};
      for (const Vec3& q : p) mid = mid + q;
      mid = mid * (1.0 / double(p.size()));
      std::array<double, 6> c{0, 0, 0, 0, 0, 0};
      for (const Vec3& q : p) {
        const Vec3 d = q - mid;
        c[0] += d.x * d.x, c[1] += d.x * d.y, c[2] += d.x * d.z, c[3] += d.y * d.y, c[4] += d.y * d.z, c[5] += d.z * d.z;
      }
      Vec3 up = smallestDirection(c);
      for (const Vec3& q : p)
        if (std::abs((q - mid).dot(up)) > tol_ * 4) return {};
      Vec3 inside{0, 0, 0};
      int inner = 0;
      for (auto id : ids)
        if (!onRim.count(id)) inside = inside + (points_.at(id) - mid), ++inner;
      if (!inner) return {};
      if (inside.dot(up) < 0) up = up * -1.0;
      const double h = (mid - s.origin).dot(up);
      const double v0 = std::asin(std::clamp(h / s.radius, -1.0, 1.0));
      const Vec3 first = p[0] - mid;
      const Vec3 xd = (first - up * first.dot(up)).normalized();
      return BRepBuilderAPI_MakeFace(gp_Sphere(gp_Ax3(pnt(s.origin), dirOf(up), dirOf(xd)), s.radius), 0, 2 * kPi, v0, kPi / 2);
    }
    // Cylinder or cone: heights along the axis, angles around it.
    double low = 1e300, high = -1e300;
    for (auto id : ids) {
      const double h = (points_.at(id) - s.origin).dot(z);
      low = std::min(low, h), high = std::max(high, h);
    }
    if (high - low < tol_) return {};
    auto angle = [&](EntityId id) {
      const Vec3 d = points_.at(id) - s.origin;
      return std::atan2(d.dot(y), d.dot(x));
    };
    auto onAxis = [&](EntityId id) {
      const Vec3 d = points_.at(id) - s.origin;
      return (d - z * d.dot(z)).length() < tol_ * 4;
    };
    std::vector<double> sides;  // angles of the straight sides
    for (auto id : rim) {
      const auto* e = edge(id);
      const double ha = (points_.at(e->v1_id) - s.origin).dot(z), hb = (points_.at(e->v2_id) - s.origin).dot(z);
      const bool cap = std::abs(ha - hb) < tol_ * 4 && (std::abs(ha - low) < tol_ * 4 || std::abs(ha - high) < tol_ * 4);
      if (cap) continue;
      const EntityId from = onAxis(e->v1_id) ? e->v2_id : e->v1_id, to = onAxis(e->v2_id) ? e->v1_id : e->v2_id;
      if (std::abs(std::remainder(angle(from) - angle(to), 2 * kPi)) > 1e-4) return {};  // a slanted or holed outline
      bool have = false;
      for (double a : sides) have = have || std::abs(std::remainder(a - angle(from), 2 * kPi)) < 1e-4;
      if (!have) sides.push_back(angle(from));
    }
    double u0 = 0, u1 = 2 * kPi;
    // The first point on a rim: put the seam there, where the flat ends have theirs.
    if (sides.empty()) {
      EntityId first = 0;
      bool have = false;
      for (auto id : ids)
        if (!onAxis(id) && (!have || roundAngle(z, points_.at(id) - s.origin) < roundAngle(z, points_.at(first) - s.origin))) first = id, have = true;
      if (have) {
        const double a = angle(first);
        x = x * std::cos(a) + y * std::sin(a), y = z.cross(x);
      }
    } else {
      if (sides.size() != 2) return {};
      // Which way from one side to the other has facets.
      double first = sides[0], span = std::fmod(sides[1] - sides[0] + 4 * kPi, 2 * kPi);
      const auto ids0 = loopPoints(faces_[std::size_t(g.faces[0])]->loops[0]);
      Vec3 c{0, 0, 0};
      for (const Vec3& p : at(ids0)) c = c + (p - s.origin);
      const double probe = std::atan2(c.dot(y), c.dot(x));
      if (std::fmod(probe - first + 4 * kPi, 2 * kPi) > span) first = sides[1], span = 2 * kPi - span;
      x = x * std::cos(first) + y * std::sin(first), y = z.cross(x);
      u1 = span;
    }
    const gp_Ax3 frame(pnt(s.origin), dirOf(z), dirOf(x));
    if (s.kind == RoundShape::Cylinder) return BRepBuilderAPI_MakeFace(gp_Cylinder(frame, s.radius), u0, u1, low, high);
    // A cone from its tip: v runs along the slope.
    const double c = std::cos(s.angle);
    return BRepBuilderAPI_MakeFace(gp_Cone(frame, s.angle, 0), u0, u1, low / c, high / c);
  }

  void buildFaces() {
    const std::size_t n = faces_.size();
    std::vector<TopoDS_Face> made(n);
    Union u(n);
    for (auto& [id, fs] : edgeFaces_)
      if (fs.size() == 2 && faces_[std::size_t(fs[0])]->hidden == faces_[std::size_t(fs[1])]->hidden) u.join(fs[0], fs[1]);
    // Round faces first: where one cannot be made, its facets are used as they are, and the arcs
    // beside them must be straight sides again.
    std::vector<TopoDS_Face> round(shapes_.size());
    bool failed = false;
    for (std::size_t g = 0; g < shapes_.size(); ++g) {
      try {
        round[g] = roundFace(shapes_[g]);
      } catch (const Standard_Failure&) {
      }
      if (round[g].IsNull()) {
        for (int f : shapes_[g].faces) roundOf_[std::size_t(f)] = -1;
        failed = true;
      }
    }
    if (failed) {
      arcEdge_.clear(), lines_.clear(), vertices_.clear();
      findArcs();
    }
    for (std::size_t i = 0; i < n; ++i) {
      if (roundOf_[i] >= 0) continue;
      try {
        made[i] = flatFace(*faces_[i]);
      } catch (const Standard_Failure&) {
      }
    }

    std::map<int, std::vector<int>> pieces;
    for (std::size_t i = 0; i < n; ++i) pieces[u.find(int(i))].push_back(int(i));
    for (auto& [root, members] : pieces) {
      std::size_t smooth = 0, sides = 0;
      for (int i : members)
        for (auto& loop : faces_[std::size_t(i)]->loops)
          for (auto& c : loop) ++sides, smooth += soft(c.edge_id) && roundOf_[std::size_t(i)] < 0 ? 1 : 0;
      if (members.size() > kMeshFaces && smooth * 3 > sides) {
        meshPart(members);
        continue;
      }
      assemble(members, made, round);
    }
  }

  void meshPart(const std::vector<int>& members) {
    Mesh m;
    std::map<EntityId, int> index;
    auto corner = [&](EntityId id) {
      auto [it, fresh] = index.emplace(id, int(m.v.size()));
      if (fresh) m.v.push_back(points_.at(id));
      return it->second;
    };
    for (int i : members) {
      const auto& f = *faces_[std::size_t(i)];
      if (f.loops.size() == 1) {
        const auto ids = loopPoints(f.loops[0]);
        if (ids.size() == 3 || ids.size() == 4) {
          if (ids.size() == 3) m.f.push_back({corner(ids[0]), corner(ids[1]), corner(ids[2])});
          else m.f.push_back({corner(ids[0]), corner(ids[1]), corner(ids[2]), corner(ids[3])});
          continue;
        }
      }
      try {
        const TopoDS_Face face = flatFace(f);
        if (face.IsNull()) {
          ++count_.brokenFaces;
          continue;
        }
        BRepMesh_IncrementalMesh(face, 1.0);
        TopLoc_Location loc;
        const Handle(Poly_Triangulation) t = BRep_Tool::Triangulation(face, loc);
        if (t.IsNull()) continue;
        const int base = int(m.v.size());
        for (int k = 1; k <= t->NbNodes(); ++k) {
          const gp_Pnt p = t->Node(k).Transformed(loc.Transformation());
          m.v.push_back({p.X(), p.Y(), p.Z()});
        }
        for (int k = 1; k <= t->NbTriangles(); ++k) {
          int a, b, c;
          t->Triangle(k).Get(a, b, c);
          if (face.Orientation() == TopAbs_REVERSED) std::swap(b, c);
          m.f.push_back({base + a - 1, base + b - 1, base + c - 1});
        }
      } catch (const Standard_Failure&) {
        ++count_.brokenFaces;
      }
    }
    if (m.f.empty()) return;
    Part p;
    p.mesh = std::make_shared<const Mesh>(m);
    p.shape = mesh::toShape(m);
    p.meshFace = faces_[std::size_t(members[0])];
    p.layer = p.meshFace->layer, p.hidden = p.meshFace->hidden;
    out_.push_back(std::move(p));
    ++count_.meshes;
  }

  void assemble(const std::vector<int>& members, const std::vector<TopoDS_Face>& made, const std::vector<TopoDS_Face>& round) {
    struct Item {
      TopoDS_Face face;
      const openskp::Face* source;
      std::vector<const openskp::Face*> facets;
    };
    std::vector<Item> items;
    std::set<int> rounds;
    for (int i : members) {
      const int g = roundOf_[std::size_t(i)];
      if (g >= 0) {
        if (!rounds.insert(g).second) continue;
        std::vector<const openskp::Face*> facets;
        for (int f : shapes_[std::size_t(g)].faces) facets.push_back(faces_[std::size_t(f)]);
        items.push_back({round[std::size_t(g)], nullptr, facets});
        ++count_.round;
      } else if (made[std::size_t(i)].IsNull()) {
        ++count_.brokenFaces;
      } else {
        items.push_back({made[std::size_t(i)], faces_[std::size_t(i)], {}});
      }
    }
    if (items.empty()) return;
    std::map<std::string, int> layers;
    for (int i : members) ++layers[faces_[std::size_t(i)]->layer];
    Part part;
    part.layer = std::max_element(layers.begin(), layers.end(), [](auto& a, auto& b) { return a.second < b.second; })->first;
    part.hidden = faces_[std::size_t(members[0])]->hidden;

    TopoDS_Shape shape;
    try {
      if (items.size() == 1) {
        shape = items[0].face;
      } else if (rounds.empty()) {
        TopoDS_Shell shell;
        BRep_Builder b;
        b.MakeShell(shell);
        for (auto& it : items) b.Add(shell, it.face);
        ShapeFix_Shell fix(shell);
        fix.FixFaceOrientation(shell);
        shape = fix.NbShells() == 1 ? TopoDS_Shape(fix.Shell()) : fix.Shape();
      } else {
        BRepBuilderAPI_Sewing sew(std::max(0.01, tol_ * 4));
        for (auto& it : items) sew.Add(it.face);
        sew.Perform();
        shape = sew.SewedShape();
        for (auto& it : items) it.face = TopoDS::Face(sew.IsModified(it.face) ? sew.Modified(it.face) : TopoDS_Shape(it.face));
      }
      if (shape.ShapeType() == TopAbs_SHELL && closed(shape)) {
        TopoDS_Solid solid;
        BRep_Builder b;
        b.MakeSolid(solid);
        b.Add(solid, TopoDS::Shell(shape));
        BRepLib::OrientClosedSolid(solid);
        if (BRepCheck_Analyzer(solid).IsValid()) shape = solid;
      }
    } catch (const Standard_Failure&) {
      count_.brokenFaces += int(items.size());
      return;
    }
    // Where the file's geometry is a little off, mend what the kernel finds wrong.
    try {
      if (!BRepCheck_Analyzer(shape).IsValid()) {
        ShapeFix_Shape fix(shape);
        fix.Perform();
        if (BRepCheck_Analyzer(fix.Shape()).IsValid()) {
          for (auto& it : items) it.face = TopoDS::Face(fix.Context()->Apply(it.face));
          shape = fix.Shape();
        }
      }
    } catch (const Standard_Failure&) {
    }
    // Which source face each face of the result came from, for its material.
    TopTools_IndexedMapOfShape all;
    TopExp::MapShapes(shape, TopAbs_FACE, all);
    part.faces.assign(std::size_t(all.Extent()), nullptr);
    part.round.assign(std::size_t(all.Extent()), {});
    for (auto& it : items) {
      const int k = all.FindIndex(it.face);
      if (k <= 0) continue;
      part.faces[std::size_t(k) - 1] = it.source;
      part.round[std::size_t(k) - 1] = it.facets;
    }
    part.shape = shape;
    if (shape.ShapeType() == TopAbs_SOLID) ++count_.solids;
    else ++count_.surfaces;
    out_.push_back(std::move(part));
  }

  static bool closed(const TopoDS_Shape& s) {
    TopTools_IndexedDataMapOfShapeListOfShape edges;
    TopExp::MapShapesAndUniqueAncestors(s, TopAbs_EDGE, TopAbs_FACE, edges);
    for (int i = 1; i <= edges.Extent(); ++i) {
      const TopoDS_Edge e = TopoDS::Edge(edges.FindKey(i));
      if (BRep_Tool::Degenerated(e)) continue;
      int uses = 0;
      for (TopTools_ListIteratorOfListOfShape f(edges.FindFromIndex(i)); f.More(); f.Next())
        uses += BRep_Tool::IsClosed(e, TopoDS::Face(f.Value())) ? 2 : 1;
      if (uses != 2) return false;
    }
    return edges.Extent() > 0;
  }

  // ---- lines on their own -------------------------------------------------------------------------
  void looseEdges() {
    std::vector<EntityId> loose;
    std::map<EntityId, std::vector<EntityId>> meet;
    for (auto& [id, e] : def_.edges) {
      if (!options_.looseLines || edgeFaces_.count(id) || gone_.count(id) || e.hidden || edgeShape(id).IsNull()) continue;
      loose.push_back(id);
      meet[e.v1_id].push_back(id), meet[e.v2_id].push_back(id);
    }
    Union u(loose.size());
    std::map<EntityId, int> index;
    for (std::size_t i = 0; i < loose.size(); ++i) index[loose[i]] = int(i);
    // Lines that run on end to end are one curve; where three meet, they stay apart.
    for (auto& [v, es] : meet)
      if (es.size() == 2) u.join(index[es[0]], index[es[1]]);
    std::map<int, std::vector<EntityId>> runs;
    for (std::size_t i = 0; i < loose.size(); ++i) runs[u.find(int(i))].push_back(loose[i]);
    for (auto& [root, es] : runs) {
      TopTools_ListOfShape list;
      std::vector<TopoDS_Edge> seen;
      for (auto id : es) {
        const TopoDS_Edge e = edgeShape(id);
        bool have = false;
        for (auto& x : seen) have = have || x.IsSame(e);
        if (!have) seen.push_back(e), list.Append(e);
      }
      BRepBuilderAPI_MakeWire w;
      w.Add(list);
      Part p;
      p.layer = edge(es[0])->layer;
      if (w.IsDone()) p.shape = seen.size() == 1 ? TopoDS_Shape(seen[0]) : TopoDS_Shape(w.Wire());
      else continue;
      out_.push_back(std::move(p));
      ++count_.curves;
    }
  }
};

// ---- the whole file -----------------------------------------------------------------------------
class Import {
 public:
  Import(Document& doc, const openskp::SkpModel& m, ImportReport& rep, const SkpOptions& options) : doc_(doc), model_(m), rep_(rep), options_(options) {
    for (auto& x : model_.materials)
      if (x.id) byId_[*x.id] = &x;
  }

  // How much the file would make with every copy of every part, without making it.
  double weigh(const openskp::Definition& d, std::map<EntityId, double>& known, int depth) const {
    double n = double(d.faces.size() + d.edges.size() / 8) + 1;
    for (auto& i : d.instances) {
      if (!i.ref_idx) continue;
      auto def = model_.definitions.find(*i.ref_idx);
      if (def == model_.definitions.end()) continue;
      auto it = known.find(def->first);
      if (it == known.end()) {
        if (depth > 64) return 1e18;
        known[def->first] = 1e18;  // a part inside itself weighs more than anything
        it = known.find(def->first);
        it->second = weigh(def->second, known, depth + 1);
      }
      n += it->second;
      if (n > 1e18) return 1e18;
    }
    return n;
  }

  void run() {
    std::map<EntityId, double> known;
    if (weigh(model_.root(), known, 0) > 4e6)
      throw std::runtime_error("this SketchUp file places its parts inside one another more times than can be opened");
    for (auto& l : model_.layers) layer(l.name);
    const std::vector<std::string> none;
    place(model_.root(), kIdentity, none, 0, nullptr, false, 0);
    scenes();
    finish();
  }

 private:
  Document& doc_;
  const openskp::SkpModel& model_;
  ImportReport& rep_;
  const SkpOptions options_;
  Count count_;
  BBox all_;
  std::map<std::string, LayerId> layers_;
  std::map<EntityId, const openskp::Material*> byId_;
  std::map<std::string, std::string> materials_;  // the file's material name -> ours
  std::map<std::vector<long long>, int> blocks_;  // definition and stretch -> block, 0 = being made or empty
  int groupNumber_ = 0;

  // ---- layers and materials
  LayerId layer(const std::string& skp) {
    const std::string name = skp.empty() || skp == "Layer0" ? "Untagged" : skp;
    if (auto it = layers_.find(name); it != layers_.end()) return it->second;
    const Layer* have = doc_.layerAt(name);
    LayerId id = have ? have->id : 0;
    if (!have) {
      const openskp::Layer* from = nullptr;
      for (auto& l : model_.layers)
        if (l.name == skp) from = &l;
      // "::" would make a layer inside a layer.
      std::string plain = name;
      for (std::size_t at; (at = plain.find("::")) != std::string::npos;) plain.replace(at, 2, " - ");
      id = doc_.addLayer(plain, from && name != "Untagged" ? Color{from->color[0], from->color[1], from->color[2]} : Color{0, 0, 0});
      if (from && from->hidden) {
        Layer l = *doc_.layer(id);
        l.visible = false;
        doc_.setLayer(l);
      }
      ++rep_.layers;
    }
    return layers_[name] = id;
  }

  const openskp::Material* source(const std::optional<EntityId>& id) const {
    if (!id) return nullptr;
    auto it = byId_.find(*id);
    return it == byId_.end() ? nullptr : it->second;
  }

  std::string material(const openskp::Material& m) {
    if (auto it = materials_.find(m.name); it != materials_.end()) return it->second;
    RenderMaterial r = newMaterial("Custom");
    r.name = m.name.empty() ? "SketchUp material" : m.name;
    r.group = "SketchUp";
    r.base = Color{m.color[0], m.color[1], m.color[2]};
    r.opacity = float(std::clamp(m.transparency, 0.0, 1.0));
    r.roughness = 0.7f;
    if (m.texture && m.texture->data && !m.texture->data->empty()) {
      std::string file = m.texture->filename;
      if (auto at = file.find_last_of("/\\"); at != std::string::npos) file = file.substr(at + 1);
      if (file.empty()) file = r.name + ".png";
      auto bytes = std::make_shared<const std::string>(m.texture->data->begin(), m.texture->data->end());
      std::string stem = file, ext, name = file;
      if (auto dot = file.find_last_of('.'); dot != std::string::npos) stem = file.substr(0, dot), ext = file.substr(dot);
      for (int i = 2;; ++i) {
        auto it = doc_.state().pictures.find(name);
        if (it == doc_.state().pictures.end() || (it->second && *it->second == *bytes)) break;
        name = stem + " (" + std::to_string(i) + ")" + ext;
      }
      if (!doc_.state().pictures.count(name)) {
        doc_.editMaterials("Add picture", [&](Document::State& s) { s.pictures[name] = bytes; });
        ++count_.pictures;
      }
      TextureMap2D& t = r.slot(TexSlot::Color);
      t.pattern = TexturePattern::Image;
      t.image = name;
      t.projection = TexProjection::Channel;
      t.channel = 1;
      t.realSize = false;
      t.useAlpha = true;
      r.base = Color{255, 255, 255};
    }
    return materials_[m.name] = addMaterial(doc_, r);
  }

  // What a face is painted with: its front, or the back where only that was painted.
  struct Paint {
    const openskp::Material* material = nullptr;
    const std::optional<std::array<double, 9>>* uv = nullptr;
  };
  Paint paint(const openskp::Face& f) const {
    if (const auto* m = source(f.material_id)) return {m, &f.uv_transform};
    if (const auto* m = source(f.back_material_id)) return {m, &f.uv_transform_back};
    return {};
  }

  // Lay the pictures on as SketchUp did: its mapping of each flat face, kept as that face's own.
  void placePictures(Object& o, const openskp::Definition& d, const Part& part, const Map& at, const openskp::Material* inherited) {
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(o.shape, TopAbs_FACE, faces);
    auto layout = std::make_shared<UvLayout>();
    layout->faces.resize(std::size_t(faces.Extent()));
    bool any = false;
    const Map back = blocks::inverse(at);
    for (int i = 1; i <= faces.Extent() && std::size_t(i) <= part.faces.size(); ++i) {
      const openskp::Face* f = part.faces[std::size_t(i) - 1];
      if (!f) continue;
      Paint p = paint(*f);
      const openskp::Material* m = p.material ? p.material : inherited;
      if (!m || !m->texture || !f->normal) continue;
      const double tw = m->texture->width > 1e-9 ? m->texture->width : 1, th = m->texture->height > 1e-9 ? m->texture->height : tw;
      // SketchUp's axes on a face: across is level, up is up the slope.
      const Vec3 n = vec(*f->normal).normalized();
      Vec3 xr, yr;
      if (std::hypot(n.x, n.y) < 1e-3) xr = {n.z >= 0 ? 1.0 : -1.0, 0, 0}, yr = {0, 1, 0};
      else xr = Vec3{-n.y, n.x, 0}.normalized(), yr = n.cross(xr);
      std::array<double, 9> inv{1, 0, 0, 0, 1, 0, 0, 0, 1};
      if (p.uv && *p.uv) {
        const auto& q = **p.uv;
        const double a = q[0], b = q[1], c = q[2], dd = q[3], e = q[4], ff = q[5], g = q[6], h = q[7], k = q[8];
        const double det = a * (e * k - ff * h) - b * (dd * k - ff * g) + c * (dd * h - e * g);
        if (std::abs(det) > 1e-12)
          inv = {(e * k - ff * h) / det, (c * h - b * k) / det, (b * ff - c * e) / det, (ff * g - dd * k) / det, (a * k - c * g) / det,
                 (c * dd - a * ff) / det, (dd * h - e * g) / det, (b * g - a * h) / det, (a * e - b * dd) / det};
      }
      const TopoDS_Face face = TopoDS::Face(faces(i));
      BRepAdaptor_Surface surf(face);
      if (surf.GetType() != GeomAbs_Plane) continue;
      const gp_Pln plane = surf.Plane();
      double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
      for (TopExp_Explorer e(face, TopAbs_VERTEX); e.More(); e.Next()) {
        double u, v;
        ElSLib::Parameters(plane, BRep_Tool::Pnt(TopoDS::Vertex(e.Current())), u, v);
        u0 = std::min(u0, u), u1 = std::max(u1, u), v0 = std::min(v0, v), v1 = std::max(v1, v);
      }
      if (u1 < u0) continue;
      const double pad = 0.5 * std::max({u1 - u0, v1 - v0, 1.0});  // arcs reach past their ends
      u0 -= pad, u1 += pad, v0 -= pad, v1 += pad;
      UvFace& out = layout->faces[std::size_t(i) - 1];
      for (auto [u, v] : {std::pair{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}}) {
        const gp_Pnt w = ElSLib::Value(u, v, plane);
        const Vec3 local = blocks::apply(back, {w.X(), w.Y(), w.Z()}) * (1 / kInch);
        const double px = local.dot(xr), py = local.dot(yr);
        const double a = px * inv[0] + py * inv[3] + inv[6], b = px * inv[1] + py * inv[4] + inv[7];
        double q = px * inv[2] + py * inv[5] + inv[8];
        if (std::abs(q) < 1e-12) q = 1;
        out.st.push_back(float(u)), out.st.push_back(float(v));
        out.uv.push_back(float(a / q / tw)), out.uv.push_back(float(b / q / th));
      }
      out.tri = {0, 1, 2, 0, 2, 3};
      any = true;
    }
    if (!any) return;
    auto map = std::make_shared<ObjectMapping>();
    TextureMapping m;
    m.channel = 1;
    m.type = MappingType::Unwrap;
    m.name = "SketchUp";
    m.layout = layout;
    map->channels.push_back(m);
    o.mapping = map;
  }

  // ---- objects
  // The objects of one definition's own geometry, placed by `at`.
  std::vector<Object> objects(const openskp::Definition& d, const Map& at, const openskp::Material* inherited, bool inBlock) {
    std::vector<Object> made;
    Geometry g(d, at, count_, options_);
    for (Part& part : g.parts()) {
      Object o;
      o.shape = part.shape;
      o.layer = layer(part.layer);
      o.hidden = part.hidden ? 1 : 0;
      o.names = nameFresh(o.shape, nextTag("skp"));
      // The material most of its faces have is the object's; the others are set face by face.
      std::vector<const openskp::Material*> per;
      auto of = [&](const openskp::Face* f) { return f ? paint(*f).material : nullptr; };
      if (part.meshFace) per.push_back(of(part.meshFace));
      for (std::size_t i = 0; i < part.faces.size(); ++i)
        per.push_back(part.faces[i] ? of(part.faces[i]) : part.round[i].empty() ? nullptr : of(part.round[i][0]));
      std::map<const openskp::Material*, int> tally;
      for (auto* m : per) ++tally[m];
      const openskp::Material* main = nullptr;
      if (!tally.empty()) main = std::max_element(tally.begin(), tally.end(), [](auto& a, auto& b) { return a.second < b.second; })->first;
      auto ours = [&](const openskp::Material* m) -> std::string {
        if (m) return material(*m);
        if (inherited) return material(*inherited);
        return inBlock ? kMaterialByParent : "";
      };
      if (!per.empty()) o.material = ours(main);
      for (std::size_t i = 0; i < part.faces.size() && i < o.names.faces.size(); ++i)
        if (per.size() > i && per[i] != main) {
          const std::string id = ours(per[i]);
          if (!id.empty()) o.faceMaterials[o.names.faces[i]] = id;
        }
      if (!part.faces.empty()) {
        try {
          placePictures(o, d, part, at, inherited);
        } catch (const Standard_Failure&) {
        }
      }
      made.push_back(std::move(o));
    }
    return made;
  }

  // The block of a component, as it is or stretched.
  int block(const openskp::Definition& d, const Map& stretch, int depth) {
    std::vector<long long> key{(long long)d.id};
    for (double v : stretch) key.push_back(std::llround(v * 1e5));
    if (auto it = blocks_.find(key); it != blocks_.end()) return it->second;
    blocks_[key] = 0;
    std::vector<Object> members;
    const std::vector<std::string> none;
    place(d, stretch, none, 0, &members, true, depth + 1);
    if (members.empty()) return 0;
    std::string name = d.name.empty() ? "Component" : d.name;
    if (stretch != kIdentity) name += " (stretched)";
    name = blocks::freeName(doc_, name);
    const int id = blocks::define(doc_, name, members, Plane{}, d.description);
    ++count_.components;
    return blocks_[key] = id;
  }

  void put(Object o, const std::vector<std::string>& groups, std::vector<Object>* into) {
    if (o.hidden && !options_.hidden) return;
    o.groups = groups;
    if (into) {
      into->push_back(std::move(o));
      return;
    }
    if (!o.shape.IsNull()) {
      Bnd_Box b;
      BRepBndLib::Add(o.shape, b);
      if (!b.IsVoid()) {
        double x0, y0, z0, x1, y1, z1;
        b.Get(x0, y0, z0, x1, y1, z1);
        all_.add({x0, y0, z0}), all_.add({x1, y1, z1});
      }
    }
    doc_.add(std::move(o));
    ++rep_.objects;
  }

  // Everything in a definition: its own geometry, its groups taken apart, its components as blocks.
  // `into` collects the members of a block; otherwise they go into the model.
  void place(const openskp::Definition& d, const Map& at, const std::vector<std::string>& groups, LayerId tag,
             std::vector<Object>* into, bool inBlock, int depth, const openskp::Material* inherited = nullptr) {
    if (depth > 64) return;
    const LayerId untagged = layer("");
    for (Object& o : objects(d, at, inherited, inBlock)) {
      if (tag && o.layer == untagged) o.layer = tag;  // a tag on a group covers what has none of its own
      put(std::move(o), groups, into);
    }
    notes(d, at, groups, into);
    for (const openskp::Instance& i : d.instances) {
      if (!i.ref_idx) continue;
      auto def = model_.definitions.find(*i.ref_idx);
      if (def == model_.definitions.end()) {
        ++count_.missing;
        continue;
      }
      const openskp::Definition& child = def->second;
      const Map to = blocks::then(mapOf(i.matrix), at);
      const openskp::Material* paintOf = source(i.material_id);
      const LayerId own = i.layer.empty() || i.layer == "Layer0" ? tag : layer(i.layer);
      if (i.is_group || child.is_group || child.is_image) {
        std::vector<std::string> inside{"SketchUp group " + std::to_string(++groupNumber_)};
        const std::string name = !i.name.empty() ? i.name : child.name;
        if (!name.empty() && name.rfind("Group#", 0) != 0) inside[0] = name + " (" + std::to_string(groupNumber_) + ")";
        inside.insert(inside.end(), groups.begin(), groups.end());
        const std::size_t before = into ? into->size() : std::size_t(rep_.objects);
        place(child, to, inside, own, into, inBlock, depth + 1, paintOf ? paintOf : inherited);
        if ((into ? into->size() : std::size_t(rep_.objects)) > before) ++count_.groups;
        if (i.hidden) {
          if (into && !options_.hidden) into->resize(before);
          else if (into)
            for (std::size_t k = before; k < into->size(); ++k) (*into)[k].hidden = 1;
          else hideNewest(std::size_t(rep_.objects) - before);
        }
        continue;
      }
      Map stretch = kIdentity, turn = to;
      if (!evenly(to) && !split(to, stretch, turn)) stretch = kIdentity, turn = to;
      const int id = block(child, stretch, depth);
      if (!id) continue;
      Object use = blocks::use(doc_, id, turn);
      use.layer = own ? own : untagged;
      use.name = i.name;
      use.hidden = i.hidden ? 1 : 0;
      if (paintOf) use.material = material(*paintOf);
      else if (inherited) use.material = material(*inherited);
      else if (inBlock) use.material = kMaterialByParent;
      put(std::move(use), groups, into);
      ++count_.uses;
    }
  }

  void hideNewest(std::size_t n) {
    const auto ids = doc_.objectIds();
    for (std::size_t k = 0; k < n && k < ids.size(); ++k)
      if (auto o = doc_.get(ids[ids.size() - 1 - k])) {
        if (!options_.hidden) {
          doc_.remove(ids[ids.size() - 1 - k]);
          --rep_.objects;
          continue;
        }
        Object c = *o;
        c.hidden = 1;
        doc_.replace(ids[ids.size() - 1 - k], c);
      }
  }

  // ---- text, dimensions, guides and section planes
  void note(Annotation a, const std::string& onLayer, const std::vector<std::string>& groups, std::vector<Object>* into) {
    a.style = doc_.state().annotationStyle;
    try {
      annotation::resolve(doc_, a);
      Object o;
      o.shape = drafting::build(a);
      o.annotation = a;
      o.layer = layer(onLayer);
      put(std::move(o), groups, into);
      ++count_.notes;
    } catch (const std::exception&) {
    } catch (const Standard_Failure&) {
    }
  }

  void notes(const openskp::Definition& d, const Map& at, const std::vector<std::string>& groups, std::vector<Object>* into) {
    auto world = [&](const openskp::Vec3& p) { return blocks::apply(at, vec(p) * kInch); };
    BBox own;
    for (auto& [id, v] : d.vertices) own.add(Vec3{v.x, v.y, v.z} * kInch);
    const double letters = std::clamp(own.valid() ? own.diagonal() / 150 : 100.0, 2.5, 250.0);
    for (auto& t : d.texts) {
      if (!options_.notes || t.hidden || t.text.empty()) continue;
      const auto anchor = t.point ? t.point : t.label_point;
      if (!anchor) continue;  // text pinned to the screen has no place in the model
      Annotation a;
      a.text = t.text;
      a.plane = Plane{};
      a.plane.origin = world(*anchor);
      a.overrides["TextHeight"] = std::to_string(letters);
      a.overrides["ModelScale"] = "1";
      if (t.leader && (t.leader->at(0) != 0 || t.leader->at(1) != 0 || t.leader->at(2) != 0)) {
        a.kind = "Leader";
        a.points = {world(*anchor), world(*anchor) + turned(at, vec(*t.leader) * kInch)};
      } else {
        a.kind = "Text";
        a.points = {world(*anchor)};
      }
      note(a, t.layer, groups, into);
    }
    for (auto& m : d.dimensions) {
      if (!options_.notes || m.hidden || !m.a || !m.b) continue;
      const Vec3 p = world(*m.a), q = world(*m.b);
      if ((q - p).length() < 1e-6) continue;
      Vec3 off = m.offset_vector ? turned(at, vec(*m.offset_vector) * kInch) : Vec3{0, 0, 0};
      const Vec3 along = (q - p).normalized();
      off = off - along * off.dot(along);
      if (off.length() < 1e-6) off = std::abs(along.z) < 0.9 ? Vec3{0, 0, 1}.cross(along).normalized() * (letters * 3)
                                                             : Vec3{1, 0, 0} * (letters * 3);
      Annotation a;
      a.kind = "Aligned";
      a.plane.origin = p;
      a.plane.xAxis = along;
      a.plane.yAxis = off.normalized();
      a.points = {p, q, (p + q) * 0.5 + off};
      a.text = m.text.empty() ? "<>" : m.text;
      a.overrides["TextHeight"] = std::to_string(letters);
      a.overrides["ModelScale"] = "1";
      note(a, m.layer, groups, into);
    }
    if (into) return;  // guides and section planes are the model's, not a block's
    if (options_.sectionPlanes)
      for (auto& s : d.section_planes) sections_.push_back({s, at});
    if (!options_.guides) return;
    std::ostringstream guides;
    guides.precision(17);
    for (auto& g : d.construction_lines) {
      if (g.hidden) continue;
      Vec3 p = world(g.point), u = turned(at, vec(g.direction));
      if (g.start && g.end) p = world(*g.start), u = world(*g.end) - p;
      if (u.length() < 1e-9) continue;
      u = u.normalized();
      guides << p.x << ' ' << p.y << ' ' << p.z << ' ' << u.x << ' ' << u.y << ' ' << u.z << '\n';
      ++count_.guides;
    }
    if (!guides.str().empty()) {
      const auto it = doc_.state().notes.find("guides");
      doc_.setNote("guides", (it == doc_.state().notes.end() ? std::string() : it->second) + scaledLines(guides.str()));
    }
    for (auto& g : d.construction_points) {
      if (g.hidden) continue;
      Object o;
      o.shape = BRepBuilderAPI_MakeVertex(pnt(world(g.position))).Shape();
      o.layer = layer(g.layer);
      put(std::move(o), groups, into);
      ++count_.guides;
    }
  }
  std::vector<std::pair<openskp::SectionPlane, Map>> sections_;

  // Numbers kept in notes are in the document's unit; objects are scaled to it afterwards.
  double unit() const { return 1 / unitToMm(doc_.state().units); }
  std::string scaledLines(const std::string& mm) const {
    std::istringstream in(mm);
    std::ostringstream out;
    out.precision(17);
    double p[3], u[3];
    while (in >> p[0] >> p[1] >> p[2] >> u[0] >> u[1] >> u[2])
      out << p[0] * unit() << ' ' << p[1] * unit() << ' ' << p[2] * unit() << ' ' << u[0] << ' ' << u[1] << ' ' << u[2] << '\n';
    return out.str();
  }

  void finish() {
    for (auto& [s, at] : sections_) {
      Vec3 n = turned(at, {s.plane[0], s.plane[1], s.plane[2]});
      const Vec3 ln{s.plane[0], s.plane[1], s.plane[2]};
      if (n.length() < 1e-9 || ln.length() < 1e-9) continue;
      const Vec3 origin = blocks::apply(at, ln * (-s.plane[3] / ln.dot(ln)) * kInch);
      n = n.normalized();
      const Vec3 x = std::abs(n.z) < 0.9 ? Vec3{0, 0, 1}.cross(n).normalized() : Vec3{0, 1, 0}.cross(n).normalized();
      const Vec3 y = n.cross(x);
      const double half = std::max(all_.valid() ? all_.diagonal() * 0.55 : 1000.0, 10.0);
      const Vec3 mid = all_.valid() ? (all_.min + all_.max) * 0.5 : origin;
      const Vec3 c = mid - n * (mid - origin).dot(n);
      const Vec3 p[4] = {c - x * half - y * half, c + x * half - y * half, c + x * half + y * half, c - x * half + y * half};
      BRepBuilderAPI_MakeWire w;
      for (int i = 0; i < 4; ++i) w.Add(BRepBuilderAPI_MakeEdge(pnt(p[i]), pnt(p[(i + 1) % 4])));
      Object o;
      o.shape = w.Wire();
      o.userText[clip::kKey] = "off";  // switched off: it would cut the model as soon as it came in
      o.name = s.name.empty() ? "Section" : s.name;
      // Their own layer, switched off: as lines round the model they would only be in the way.
      o.layer = layer("SketchUp section planes");
      if (Layer l = *doc_.layer(o.layer); l.visible) l.visible = false, doc_.setLayer(l);
      put(std::move(o), {}, nullptr);
      ++count_.sections;
    }
  }

  void scenes() {
    std::vector<std::string> order;
    for (auto& page : model_.pages) {
      if (!page.eye || !page.target) continue;
      const Vec3 eye = vec(*page.eye) * kInch, target = vec(*page.target) * kInch;
      const Vec3 d = eye - target;
      const double dist = d.length();
      if (dist < 1e-6) continue;
      const Vec3 u = d.normalized();
      const double yaw = std::atan2(u.y, u.x) * 180 / kPi, pitch = std::clamp(std::asin(std::clamp(u.z, -1.0, 1.0)) * 180 / kPi, -89.5, 89.5);
      const double fov = page.fov > 1 && page.fov < 170 ? page.fov : 35;
      const double height = page.parallel && page.ortho_height > 0 ? page.ortho_height * kInch : 2 * dist * std::tan(fov * kPi / 360);
      std::ostringstream s;
      s.precision(17);
      const double k = unit();
      s << "Perspective " << yaw << ' ' << pitch << ' ' << dist * k << ' ' << height * k << ' ' << fov << ' ' << target.x * k << ' ' << target.y * k << ' '
        << target.z * k << ' ' << (page.parallel ? 1 : 0) << " 0";
      std::string name = page.name.empty() ? "Scene" : page.name, key = "view:" + name;
      for (int i = 2; doc_.state().notes.count(key); ++i) key = "view:" + name + " (" + std::to_string(i) + ")";
      doc_.setNote(key, s.str());
      order.push_back(key.substr(5));
      ++count_.views;
    }
    for (int i = int(order.size()) - 1; i >= 0; --i) ak::scenes::move(doc_, order[std::size_t(i)], 0);   // as in the file
  }

 public:
  void report() {
    auto many = [](int n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); };
    std::vector<std::string> in;
    if (count_.solids) in.push_back(many(count_.solids, "solid", "solids"));
    if (count_.surfaces) in.push_back(many(count_.surfaces, "surface", "surfaces"));
    if (count_.joined) in.push_back(many(count_.joined, "line taken out of flat faces", "lines taken out of flat faces"));
    if (count_.round) in.push_back(many(count_.round, "round face made exact", "round faces made exact"));
    if (count_.meshes) in.push_back(many(count_.meshes, "mesh", "meshes"));
    if (count_.curves) in.push_back(many(count_.curves, "curve", "curves"));
    if (count_.components) in.push_back(many(count_.components, "component as a block", "components as blocks") + " (" + many(count_.uses, "copy", "copies") + ")");
    if (count_.groups) in.push_back(many(count_.groups, "group", "groups"));
    if (!materials_.empty()) in.push_back(many(int(materials_.size()), "material", "materials") + (count_.pictures ? ", " + many(count_.pictures, "picture", "pictures") : ""));
    if (count_.views) in.push_back(many(count_.views, "scene", "scenes"));
    if (count_.sections) in.push_back(many(count_.sections, "clipping plane (switched off)", "clipping planes (switched off)"));
    if (count_.guides) in.push_back(many(count_.guides, "guide", "guides"));
    if (count_.notes) in.push_back(many(count_.notes, "note or dimension", "notes and dimensions"));
    std::string line = "Brought in:";
    for (std::size_t i = 0; i < in.size(); ++i) line += (i ? ", " : " ") + in[i];
    if (in.empty()) line = "The file has nothing to bring in";
    rep_.warnings.push_back(line);
    if (count_.brokenFaces) rep_.warnings.push_back("Not brought in: " + many(count_.brokenFaces, "face that could not be rebuilt", "faces that could not be rebuilt"));
    if (count_.missing) rep_.warnings.push_back("Not brought in: " + many(count_.missing, "copy of a missing component", "copies of missing components"));
    if (model_.unread_root_entities)
      rep_.warnings.push_back("Not brought in: " + many(int(model_.unread_root_entities), "part of the file that could not be read", "parts of the file that could not be read"));
    rep_.skipped = count_.brokenFaces + count_.missing + int(model_.unread_root_entities);
  }
};

}  // namespace

ImportReport importSkp(Document& doc, const std::string& path, const SkpOptions& options) {
  std::ifstream in(std::filesystem::u8path(path), std::ios::binary | std::ios::ate);
  if (!in) throw std::runtime_error("could not open " + path);
  const std::streamoff size = in.tellg();
  openskp::ByteBuffer bytes(static_cast<std::size_t>(std::max<std::streamoff>(size, 0)));
  in.seekg(0);
  if (!bytes.empty()) in.read(reinterpret_cast<char*>(bytes.data()), size);
  openskp::SkpModel model;
  try {
    model = openskp::parse_skp(std::move(bytes));
  } catch (const std::exception& e) {
    throw std::runtime_error(std::string("this SketchUp file could not be read: ") + e.what());
  }
  ImportReport rep;
  Transaction tx(doc, "Import");
  Import import(doc, model, rep, options);
  import.run();
  import.report();
  return rep;
}

}  // namespace ak::io
