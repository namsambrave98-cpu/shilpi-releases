// Meshes: the data, how it rides in a shape, looking at it and making simple ones.
#include <akriti/work.hpp>
#include <akriti/mesh.hpp>

#include <akriti/geometry.hpp>
#include <akriti/tessellate.hpp>

#include <BRepBuilderAPI_Copy.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Geom_Surface.hxx>
#include <Poly_Triangulation.hxx>
#include <Standard_DefineHandle.hxx>
#include <Standard_Type.hxx>
#include <TopExp.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <numeric>
#include <set>
#include <sstream>
#include <unordered_map>

namespace ak {

// The triangulation OpenCASCADE sees, with the mesh it was made from.
class MeshCarrier : public Poly_Triangulation {
 public:
  MeshCarrier(int nodes, int tris) : Poly_Triangulation(nodes, tris, false) {}
  MeshPtr mesh;
  std::once_flag once;
  std::shared_ptr<const mesh::Topology> topology;
  DEFINE_STANDARD_RTTIEXT(MeshCarrier, Poly_Triangulation)
};
IMPLEMENT_STANDARD_RTTIEXT(MeshCarrier, Poly_Triangulation)

namespace mesh {

namespace {

constexpr double kPi = 3.14159265358979323846;

struct PosHash {
  std::size_t operator()(const std::array<std::int64_t, 3>& k) const {
    std::size_t h = 1469598103934665603ull;
    for (auto x : k) h = (h ^ std::size_t(x)) * 1099511628211ull;
    return h;
  }
};

const TopoDS_Face* bareFace(const TopoDS_Shape& s, TopoDS_Face& keep) {
  if (s.IsNull() || s.ShapeType() != TopAbs_FACE) return nullptr;
  keep = TopoDS::Face(s);
  TopLoc_Location l;
  if (!BRep_Tool::Surface(keep, l).IsNull()) return nullptr;
  if (BRep_Tool::Triangulation(keep, l).IsNull()) return nullptr;
  return &keep;
}

}  // namespace

TopoDS_Shape toShape(Mesh m) {
  work::check();
  if (m.f.empty() || m.v.empty()) throw GeometryError("the mesh would be empty");
  const int nv = int(m.v.size());
  for (auto& f : m.f)
    for (int i = 0; i < 4; ++i)
      if (f[i] < 0 || f[i] >= nv) throw GeometryError("a mesh face points at a vertex that is not there");
  if (m.n.size() != m.v.size()) m.n.clear();
  if (m.color.size() != m.v.size()) m.color.clear();
  if (m.uv.size() != m.v.size()) m.uv.clear();
  if (m.faceColor.size() != m.f.size()) m.faceColor.clear();
  auto keep = std::make_shared<const Mesh>(std::move(m));
  const auto tris = triangles(*keep);
  Handle(MeshCarrier) t = new MeshCarrier(nv, int(tris.size()));
  for (int i = 0; i < nv; ++i) t->SetNode(i + 1, gp_Pnt(keep->v[i].x, keep->v[i].y, keep->v[i].z));
  for (std::size_t i = 0; i < tris.size(); ++i) t->SetTriangle(int(i) + 1, Poly_Triangle(tris[i][0] + 1, tris[i][1] + 1, tris[i][2] + 1));
  t->mesh = keep;
  TopoDS_Face f;
  BRep_Builder().MakeFace(f, t);
  return f;
}

bool isMesh(const TopoDS_Shape& s) {
  TopoDS_Face f;
  return bareFace(s, f) != nullptr;
}

MeshPtr of(const TopoDS_Shape& s) {
  TopoDS_Face f;
  if (!bareFace(s, f)) return nullptr;
  TopLoc_Location loc;
  Handle(Poly_Triangulation) t = BRep_Tool::Triangulation(f, loc);
  Handle(MeshCarrier) c = Handle(MeshCarrier)::DownCast(t);
  MeshPtr base = c.IsNull() ? nullptr : c->mesh;
  if (!base) {
    auto m = std::make_shared<Mesh>();
    for (int i = 1; i <= t->NbNodes(); ++i) {
      gp_Pnt p = t->Node(i);
      m->v.push_back({p.X(), p.Y(), p.Z()});
    }
    for (int i = 1; i <= t->NbTriangles(); ++i) {
      int x, y, z;
      t->Triangle(i).Get(x, y, z);
      m->f.push_back({x - 1, y - 1, z - 1});
    }
    base = m;
  }
  const bool back = f.Orientation() == TopAbs_REVERSED;
  if (loc.IsIdentity() && !back) return base;
  const gp_Trsf tr = loc.Transformation();
  auto map = [&](const Vec3& p) {
    gp_Pnt q(p.x, p.y, p.z);
    q.Transform(tr);
    return Vec3{q.X(), q.Y(), q.Z()};
  };
  return std::make_shared<const Mesh>(mapped(*base, map, tr.IsNegative() != back));
}

std::vector<TopoDS_Shape> mixed(const TopoDS_Shape& s) {
  std::vector<TopoDS_Shape> out;
  if (s.IsNull() || s.ShapeType() != TopAbs_COMPOUND || isMesh(s)) return out;
  bool any = false;
  for (TopoDS_Iterator it(s); it.More(); it.Next()) {
    any |= isMesh(it.Value());
    if (auto in = mixed(it.Value()); !in.empty()) {
      any = true;
      out.insert(out.end(), in.begin(), in.end());
    } else {
      out.push_back(it.Value());
    }
  }
  if (!any) out.clear();
  return out;
}

std::shared_ptr<const Topology> topologyOf(const TopoDS_Shape& s) {
  TopoDS_Face f;
  if (!bareFace(s, f)) return nullptr;
  TopLoc_Location loc;
  Handle(MeshCarrier) c = Handle(MeshCarrier)::DownCast(BRep_Tool::Triangulation(f, loc));
  if (c.IsNull() || !loc.IsIdentity() || f.Orientation() == TopAbs_REVERSED) return std::make_shared<const Topology>(*of(s));
  std::call_once(c->once, [&] { c->topology = std::make_shared<const Topology>(*c->mesh); });
  return c->topology;
}

TopoDS_Shape faceShape(const Mesh& m, int face) { return toShape(withFaces(m, {face})); }

TopoDS_Shape edgeShape(const Mesh& m, const Topology& t, int edge) {
  const Vec3 &a = m.v[t.first[t.edges[edge].a]], &b = m.v[t.first[t.edges[edge].b]];
  return geom::line(a, b).shape;
}

// ---- topology -------------------------------------------------------------------------------

Topology::Topology(const Mesh& m) {
  work::check();
  // The same place means the same coordinates, to a millionth of a millimetre or of the size.
  const BBox b = mesh::box(m);
  const double step = std::max(1e-6, b.diagonal() * 1e-12);
  std::unordered_map<std::array<std::int64_t, 3>, int, PosHash> seen;
  seen.reserve(m.v.size());
  at.resize(m.v.size());
  for (std::size_t i = 0; i < m.v.size(); ++i) {
    const Vec3& p = m.v[i];
    std::array<std::int64_t, 3> k{std::llround(p.x / step), std::llround(p.y / step), std::llround(p.z / step)};
    auto [it, fresh] = seen.emplace(k, int(first.size()));
    if (fresh) first.push_back(int(i));
    at[i] = it->second;
  }
  std::unordered_map<std::uint64_t, int> edge;
  edge.reserve(m.f.size() * 2);
  edges.reserve(m.f.size() * 3 / 2 + 8);
  sides.assign(m.f.size(), {-1, -1, -1, -1});
  for (std::size_t fi = 0; fi < m.f.size(); ++fi) {
    const auto& f = m.f[fi];
    const int n = f.size();
    for (int s = 0; s < n; ++s) {
      int a = at[f[s]], c = at[f[(s + 1) % n]];
      if (a == c) continue;
      if (a > c) std::swap(a, c);
      auto [it, fresh] = edge.emplace((std::uint64_t(a) << 32) | std::uint32_t(c), int(edges.size()));
      // room for the two faces an edge usually has, in one allocation
      if (fresh) edges.push_back({a, c, {}}), edges.back().uses.reserve(2);
      edges[it->second].uses.push_back({int(fi), s});
      sides[fi][s] = it->second;
    }
  }
}

std::vector<std::vector<int>> Topology::facesAt() const {
  std::vector<std::set<int>> s(first.size());
  for (auto& e : edges)
    for (auto& u : e.uses) s[e.a].insert(u[0]), s[e.b].insert(u[0]);
  std::vector<std::vector<int>> out;
  for (auto& x : s) out.emplace_back(x.begin(), x.end());
  return out;
}

// ---- looking ----------------------------------------------------------------------------------

namespace {
Vec3 areaVector(const Mesh& m, const Mesh::Face& f) {
  if (f.quad()) return (m.v[f.c] - m.v[f.a]).cross(m.v[f.d] - m.v[f.b]) * 0.5;
  return (m.v[f.b] - m.v[f.a]).cross(m.v[f.c] - m.v[f.a]) * 0.5;
}
}  // namespace

Vec3 faceNormal(const Mesh& m, int i) { return areaVector(m, m.f[i]).normalized(); }
double faceArea(const Mesh& m, int i) {
  const auto& f = m.f[i];
  double a = (m.v[f.b] - m.v[f.a]).cross(m.v[f.c] - m.v[f.a]).length();
  if (f.quad()) a += (m.v[f.c] - m.v[f.a]).cross(m.v[f.d] - m.v[f.a]).length();
  return a / 2;
}
Vec3 faceCentre(const Mesh& m, int i) {
  const auto& f = m.f[i];
  Vec3 c = m.v[f.a] + m.v[f.b] + m.v[f.c];
  return f.quad() ? (c + m.v[f.d]) / 4 : c / 3;
}

std::vector<Vec3> normals(const Mesh& m) {
  if (m.n.size() == m.v.size()) return m.n;
  std::vector<Vec3> n(m.v.size());
  for (auto& f : m.f) {
    const int k = f.size();
    const Vec3 a = areaVector(m, f).normalized();
    // Weighted by the angle at each corner, so long thin faces don't pull the shading over.
    for (int i = 0; i < k; ++i) {
      Vec3 p = (m.v[f[(i + 1) % k]] - m.v[f[i]]).normalized(), q = (m.v[f[(i + k - 1) % k]] - m.v[f[i]]).normalized();
      n[f[i]] += a * std::acos(std::clamp(p.dot(q), -1.0, 1.0));
    }
  }
  for (auto& x : n) {
    x = x.normalized();
    if (x.length() < 0.5) x = {0, 0, 1};
  }
  return n;
}

BBox box(const Mesh& m) {
  BBox b;
  for (auto& f : m.f)
    for (int i = 0; i < 4; ++i) b.add(m.v[f[i]]);
  return b;
}
Vec3 centroid(const Mesh& m) {
  const Vec3 o = box(m).center();
  Vec3 cv{}, ca{};
  double v = 0, a = 0;
  for (auto& t : triangles(m)) {
    const Vec3 p = m.v[t[0]] - o, q = m.v[t[1]] - o, r = m.v[t[2]] - o;
    const double w = p.dot(q.cross(r)), s = (q - p).cross(r - p).length();
    cv += (p + q + r) * w, v += w;
    ca += (p + q + r) * s, a += s;
  }
  if (closed(m) && std::abs(v) > 1e-12 * box(m).diagonal() * a) return o + cv / (4 * v);
  return a > 0 ? o + ca / (3 * a) : o;
}
Vec3 closestPoint(const Mesh& m, const Vec3& p, int* face) {
  std::vector<int> from;
  double best = 1e300;
  Vec3 at = p;
  const auto tris = triangles(m, &from);
  for (std::size_t i = 0; i < tris.size(); ++i) {
    // Ericson's regions: a corner, a side or the inside.
    const Vec3 &a = m.v[tris[i][0]], &b = m.v[tris[i][1]], &c = m.v[tris[i][2]];
    const Vec3 ab = b - a, ac = c - a, ap = p - a, bp = p - b, cp = p - c;
    const double d1 = ab.dot(ap), d2 = ac.dot(ap), d3 = ab.dot(bp), d4 = ac.dot(bp), d5 = ab.dot(cp), d6 = ac.dot(cp);
    const double va = d3 * d6 - d5 * d4, vb = d5 * d2 - d1 * d6, vc = d1 * d4 - d3 * d2;
    Vec3 q;
    if (d1 <= 0 && d2 <= 0) q = a;
    else if (d3 >= 0 && d4 <= d3) q = b;
    else if (d6 >= 0 && d5 <= d6) q = c;
    else if (vc <= 0 && d1 >= 0 && d3 <= 0) q = a + ab * (d1 / (d1 - d3));
    else if (vb <= 0 && d2 >= 0 && d6 <= 0) q = a + ac * (d2 / (d2 - d6));
    else if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) q = b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    else q = a + ab * (vb / (va + vb + vc)) + ac * (vc / (va + vb + vc));
    if (double d = (q - p).length(); d < best) best = d, at = q, face ? void(*face = from[i]) : void();
  }
  return at;
}
double area(const Mesh& m) {
  double a = 0;
  for (std::size_t i = 0; i < m.f.size(); ++i) a += faceArea(m, int(i));
  return a;
}
double volume(const Mesh& m) {
  const Vec3 o = box(m).center();
  double v = 0;
  for (auto& t : triangles(m)) v += (m.v[t[0]] - o).dot((m.v[t[1]] - o).cross(m.v[t[2]] - o));
  return v / 6;
}
bool closed(const Mesh& m) {
  Topology t(m);
  return !t.edges.empty() && std::all_of(t.edges.begin(), t.edges.end(), [](auto& e) { return e.uses.size() == 2; });
}
bool manifold(const Mesh& m) {
  Topology t(m);
  return std::all_of(t.edges.begin(), t.edges.end(), [](auto& e) { return e.uses.size() <= 2; });
}

namespace {
// Do the two faces at an edge run along it in opposite ways, as they should?
bool agree(const Mesh& m, const Topology& t, const Topology::Edge& e, int i, int j) {
  auto starts = [&](const std::array<int, 2>& u) { return t.at[m.f[u[0]][u[1]]]; };
  return starts(e.uses[i]) != starts(e.uses[j]);
}
}  // namespace

bool oriented(const Mesh& m) {
  Topology t(m);
  return std::all_of(t.edges.begin(), t.edges.end(), [&](auto& e) { return e.uses.size() != 2 || agree(m, t, e, 0, 1); });
}

std::string describe(const Mesh& m) {
  int quads = int(std::count_if(m.f.begin(), m.f.end(), [](auto& f) { return f.quad(); })), tris = int(m.f.size()) - quads;
  Topology t(m);
  int naked = 0, many = 0;
  for (auto& e : t.edges) naked += e.uses.size() == 1, many += e.uses.size() > 2;
  std::ostringstream o;
  o << (naked == 0 && many == 0 ? "closed mesh" : "open mesh") << ": " << m.v.size() << " vertices, " << m.f.size() << " face"
    << (m.f.size() == 1 ? "" : "s");
  if (quads && tris) o << " (" << quads << " quads, " << tris << " triangles)";
  else o << (quads ? " (quads)" : " (triangles)");
  if (naked) o << ", " << naked << " naked edges";
  if (many) o << ", " << many << " non-manifold edges";
  if (!m.ngons.empty()) o << ", " << m.ngons.size() << " ngons";
  return o.str();
}

std::vector<std::array<int, 3>> triangles(const Mesh& m, std::vector<int>* face) {
  std::vector<std::array<int, 3>> t;
  t.reserve(m.f.size() * 2);
  if (face) face->clear();
  auto put = [&](int a, int b, int c, std::size_t f) {
    t.push_back({a, b, c});
    if (face) face->push_back(int(f));
  };
  for (std::size_t i = 0; i < m.f.size(); ++i) {
    const auto& f = m.f[i];
    if (!f.quad()) {
      put(f.a, f.b, f.c, i);
      continue;
    }
    // The shorter diagonal, unless the other one is needed to stay inside a bent-in quad.
    const Vec3 n = areaVector(m, f);
    auto good = [&](int a, int b, int c) { return (m.v[b] - m.v[a]).cross(m.v[c] - m.v[a]).dot(n) > 0; };
    bool ac = (m.v[f.a] - m.v[f.c]).length() <= (m.v[f.b] - m.v[f.d]).length() * (1 + 1e-9);
    const bool acOk = good(f.a, f.b, f.c) && good(f.a, f.c, f.d), bdOk = good(f.b, f.c, f.d) && good(f.b, f.d, f.a);
    if (acOk != bdOk) ac = acOk;
    if (ac) put(f.a, f.b, f.c, i), put(f.a, f.c, f.d, i);
    else put(f.a, f.b, f.d, i), put(f.b, f.c, f.d, i);
  }
  return t;
}

std::vector<std::vector<int>> nakedLoops(const Mesh& m, const Topology& t) {
  // Along the border the way the hole runs round, opposite to the faces beside it.
  std::multimap<int, int> next;
  for (auto& e : t.edges)
    if (e.uses.size() == 1) {
      const auto& u = e.uses[0];
      const auto& f = m.f[u[0]];
      next.emplace(t.at[f[(u[1] + 1) % f.size()]], t.at[f[u[1]]]);
    }
  std::vector<std::vector<int>> out;
  while (!next.empty()) {
    std::vector<int> loop{next.begin()->first};
    for (;;) {
      auto it = next.find(loop.back());
      if (it == next.end()) break;
      int to = it->second;
      next.erase(it);
      // A border that touches itself falls into the simple loops it is made of.
      auto was = std::find(loop.begin(), loop.end(), to);
      if (was != loop.end()) {
        std::vector<int> ring(was, loop.end());
        if (ring.size() > 2) out.push_back(ring);
        loop.erase(was + 1, loop.end());
        if (loop.size() == 1 && next.find(loop[0]) == next.end()) break;
      } else {
        loop.push_back(to);
      }
    }
  }
  return out;
}

// ---- making -------------------------------------------------------------------------------------

Mesh fromShape(const TopoDS_Shape& s, double deflection, double angleDeg, double maxEdge, bool quads) {
  work::check();
  if (auto m = of(s)) return *m;
  Mesh out;
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(s, TopAbs_FACE, faces);
  if (faces.IsEmpty()) throw GeometryError("only surfaces, polysurfaces and solids can be meshed");
  // A copy without the display's triangles, so the settings asked for are the ones used.
  TopoDS_Shape c = BRepBuilderAPI_Copy(s, true, false).Shape();
  BRepMesh_IncrementalMesh mk(c, deflection, false, angleDeg * kPi / 180, true);
  faces.Clear();
  TopExp::MapShapes(c, TopAbs_FACE, faces);
  for (int i = 1; i <= faces.Extent(); ++i) {
    const TopoDS_Face& f = TopoDS::Face(faces(i));
    TopLoc_Location loc;
    Handle(Poly_Triangulation) t = BRep_Tool::Triangulation(f, loc);
    if (t.IsNull()) continue;
    if (!t->HasNormals()) t->ComputeNormals();
    const gp_Trsf tr = loc.Transformation();
    const bool back = f.Orientation() == TopAbs_REVERSED;
    const int base = int(out.v.size());
    for (int k = 1; k <= t->NbNodes(); ++k) {
      gp_Pnt p = t->Node(k).Transformed(tr);
      out.v.push_back({p.X(), p.Y(), p.Z()});
      if (t->HasUVNodes()) out.uv.push_back({t->UVNode(k).X(), t->UVNode(k).Y()});
      else out.uv.push_back({0, 0});
    }
    for (int k = 1; k <= t->NbTriangles(); ++k) {
      int x, y, z;
      t->Triangle(k).Get(x, y, z);
      if (back) std::swap(y, z);
      out.f.push_back({base + x - 1, base + y - 1, base + z - 1});
    }
  }
  if (out.f.empty()) throw GeometryError("the surface could not be meshed");
  out = withoutDegenerate(out, 1e-9);
  if (maxEdge > 0) {
    // Longest sides first, halved until none is too long.
    for (int round = 0; round < 12 && out.f.size() < 2000000; ++round) {
      Topology t(out);
      std::vector<int> mid(t.edges.size(), 0);
      bool any = false;
      for (std::size_t e = 0; e < t.edges.size(); ++e)
        if ((out.v[t.first[t.edges[e].a]] - out.v[t.first[t.edges[e].b]]).length() > maxEdge) mid[e] = 1, any = true;
      if (!any) break;
      Mesh n = out;
      n.f.clear();
      std::map<std::array<int, 2>, int> made;
      auto half = [&](int a, int b) {
        auto k = std::minmax(a, b);
        auto [it, fresh] = made.emplace(std::array<int, 2>{k.first, k.second}, int(n.v.size()));
        if (fresh) {
          n.v.push_back((out.v[a] + out.v[b]) * 0.5);
          n.uv.push_back({(out.uv[a][0] + out.uv[b][0]) / 2, (out.uv[a][1] + out.uv[b][1]) / 2});
        }
        return it->second;
      };
      for (std::size_t fi = 0; fi < out.f.size(); ++fi) {
        const auto& f = out.f[fi];
        std::vector<int> ring;
        for (int k = 0; k < 3; ++k) {
          ring.push_back(f[k]);
          if (int e = t.sides[fi][k]; e >= 0 && mid[e]) ring.push_back(half(f[k], f[(k + 1) % 3]));
        }
        while (ring.size() > 3) {
          // Cut the corner with the shortest closing side.
          std::size_t best = 0;
          double len = 1e300;
          for (std::size_t k = 0; k < ring.size(); ++k) {
            const Vec3 &p = n.v[ring[(k + ring.size() - 1) % ring.size()]], &q = n.v[ring[k]], &r = n.v[ring[(k + 1) % ring.size()]];
            if ((q - p).cross(r - q).length() < 1e-12) continue;
            if (double l = (r - p).length(); l < len) len = l, best = k;
          }
          n.f.push_back({ring[(best + ring.size() - 1) % ring.size()], ring[best], ring[(best + 1) % ring.size()]});
          ring.erase(ring.begin() + std::ptrdiff_t(best));
        }
        n.f.push_back({ring[0], ring[1], ring[2]});
      }
      out = std::move(n);
    }
  }
  return quads ? quadrangulated(out, 1.0) : out;
}

namespace {
// A grid of (nu+1) x (nv+1) points; `wrap` joins the last column to the first.
void grid(Mesh& m, int nu, int nv, bool wrap, const std::function<Vec3(int, int)>& at) {
  const int base = int(m.v.size()), w = wrap ? nu : nu + 1;
  for (int j = 0; j <= nv; ++j)
    for (int i = 0; i < w; ++i) m.v.push_back(at(i, j));
  auto id = [&](int i, int j) { return base + j * w + i % w; };
  for (int j = 0; j < nv; ++j)
    for (int i = 0; i < nu; ++i) m.f.push_back({id(i, j), id(i + 1, j), id(i + 1, j + 1), id(i, j + 1)});
}
int many(int n, int least) { return std::clamp(n, least, 2000); }
}  // namespace

Mesh plane(const Plane& p, double x, double y, int nx, int ny) {
  Mesh m;
  nx = many(nx, 1), ny = many(ny, 1);
  // Face up whichever way it was drawn.
  if (x * y < 0) grid(m, nx, ny, false, [&](int i, int j) { return p.toWorld(x - x * i / nx, y * j / ny); });
  else grid(m, nx, ny, false, [&](int i, int j) { return p.toWorld(x * i / nx, y * j / ny); });
  return m;
}

Mesh box(const Plane& p, double x, double y, double z, int nx, int ny, int nz) {
  if (x == 0 || y == 0 || z == 0) throw GeometryError("the box needs a length, a width and a height");
  Vec3 o{std::min(0.0, x), std::min(0.0, y), std::min(0.0, z)};
  x = std::abs(x), y = std::abs(y), z = std::abs(z);
  nx = many(nx, 1), ny = many(ny, 1), nz = many(nz, 1);
  auto at = [&](double u, double v, double w) { return p.toWorld(o.x + x * u, o.y + y * v, o.z + z * w); };
  Mesh m;
  auto r = [](int i, int n) { return double(i) / n; };
  grid(m, ny, nx, false, [&](int i, int j) { return at(r(j, nx), r(i, ny), 0); });
  grid(m, nx, ny, false, [&](int i, int j) { return at(r(i, nx), r(j, ny), 1); });
  grid(m, nx, nz, false, [&](int i, int j) { return at(r(i, nx), 0, r(j, nz)); });
  grid(m, ny, nz, false, [&](int i, int j) { return at(1, r(i, ny), r(j, nz)); });
  grid(m, nx, nz, false, [&](int i, int j) { return at(1 - r(i, nx), 1, r(j, nz)); });
  grid(m, ny, nz, false, [&](int i, int j) { return at(0, 1 - r(i, ny), r(j, nz)); });
  return m;
}

Mesh revolved(const Plane& p, const std::vector<std::array<double, 2>>& prof, int around, bool capStart, bool capEnd, bool smooth) {
  around = many(around, 3);
  Mesh m;
  auto at = [&](double r, double h, int i) {
    const double a = 2 * kPi * i / around;
    return p.toWorld(r * std::cos(a), r * std::sin(a), h);
  };
  std::vector<std::vector<int>> rings;
  auto ring = [&](double r, double h) {
    std::vector<int> ids;
    if (r < 1e-12) {
      ids.assign(std::size_t(around), int(m.v.size()));
      m.v.push_back(p.toWorld(0, 0, h));
    } else {
      for (int i = 0; i < around; ++i) ids.push_back(int(m.v.size())), m.v.push_back(at(r, h, i));
    }
    return ids;
  };
  auto band = [&](const std::vector<int>& lo, const std::vector<int>& hi) {
    const bool pl = lo[0] == lo[1], ph = hi[0] == hi[1];
    if (pl && ph) return;
    for (int i = 0; i < around; ++i) {
      const int j = (i + 1) % around;
      if (pl) m.f.push_back({lo[0], hi[j], hi[i]});
      else if (ph) m.f.push_back({lo[i], lo[j], hi[0]});
      else m.f.push_back({lo[i], lo[j], hi[j], hi[i]});
    }
  };
  std::vector<int> last;
  for (std::size_t k = 0; k < prof.size(); ++k) {
    auto now = ring(prof[k][0], prof[k][1]);
    if (k) band(last, now);
    // Hard steps get rings of their own on both sides.
    last = smooth || k + 1 >= prof.size() || k == 0 ? now : ring(prof[k][0], prof[k][1]);
  }
  if (capStart && prof.front()[0] > 1e-12) band(ring(0, prof.front()[1]), [&] {
      auto r = ring(prof.front()[0], prof.front()[1]);
      return r;
    }());
  if (capEnd && prof.back()[0] > 1e-12) {
    auto r = ring(prof.back()[0], prof.back()[1]);
    band(r, ring(0, prof.back()[1]));
  }
  return m;
}

Mesh ellipsoid(const Plane& p, const Vec3& r, int around, int along) {
  along = many(along, 2);
  std::vector<std::array<double, 2>> prof;
  for (int j = 0; j <= along; ++j) {
    const double a = -kPi / 2 + kPi * j / along;
    prof.push_back({j == 0 || j == along ? 0.0 : std::cos(a), std::sin(a)});
  }
  Mesh m = revolved(Plane::worldXY(), prof, around, false, false, true);
  for (auto& v : m.v) v = p.toWorld(v.x * r.x, v.y * r.y, v.z * r.z);
  return m;
}

Mesh quadBall(const Plane& p, const Vec3& r, int n) {
  Mesh m = box({{-1, -1, -1}, {1, 0, 0}, {0, 1, 0}}, 2, 2, 2, many(n, 1), many(n, 1), many(n, 1));
  for (auto& v : m.v) {
    // Even squares on the cube come out as even patches on the ball.
    auto e = [](double t) { return std::tan(t * kPi / 4); };
    Vec3 q = Vec3{std::abs(v.x) > 1 - 1e-9 ? v.x : e(v.x), std::abs(v.y) > 1 - 1e-9 ? v.y : e(v.y), std::abs(v.z) > 1 - 1e-9 ? v.z : e(v.z)}.normalized();
    v = p.toWorld(q.x * r.x, q.y * r.y, q.z * r.z);
  }
  return welded(m, 180);
}

Mesh torus(const Plane& p, double R, double r, int around, int tube) {
  around = many(around, 3), tube = many(tube, 3);
  Mesh m;
  for (int j = 0; j < tube; ++j)
    for (int i = 0; i < around; ++i) {
      const double a = 2 * kPi * i / around, b = 2 * kPi * j / tube, q = R + r * std::cos(b);
      m.v.push_back(p.toWorld(q * std::cos(a), q * std::sin(a), r * std::sin(b)));
    }
  auto id = [&](int i, int j) { return (j % tube) * around + i % around; };
  for (int j = 0; j < tube; ++j)
    for (int i = 0; i < around; ++i) m.f.push_back({id(i, j), id(i + 1, j), id(i + 1, j + 1), id(i, j + 1)});
  return m;
}

}  // namespace mesh
}  // namespace ak
