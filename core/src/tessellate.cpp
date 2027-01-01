#include <BRepTools.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <Geom_Surface.hxx>
#include <Precision.hxx>
#include <Standard_Failure.hxx>
#include <cmath>
#include <cstdio>
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>
#include <akriti/tessellate.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <IMeshTools_Parameters.hxx>
#include <TopExp_Explorer.hxx>
#include <akriti/work.hpp>
#include <BRep_Tool.hxx>
#include <GCPnts_TangentialDeflection.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp.hxx>
#include <TopLoc_Location.hxx>
#include <gp.hxx>
#include <gp_Mat.hxx>
#include <gp_Trsf.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>

#include <BRepAdaptor_Surface.hxx>
#include <Geom2d_Curve.hxx>
#include <GeomLib.hxx>
#include <Poly_PolygonOnTriangulation.hxx>
#include <TColStd_Array1OfInteger.hxx>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>

namespace ak {

namespace {

void pushRel(std::vector<float>& v, const gp_Pnt& p, const Vec3& o) {
  v.push_back(float(p.X() - o.x));
  v.push_back(float(p.Y() - o.y));
  v.push_back(float(p.Z() - o.z));
}

// Joined into groups, each known by one of its members.
class Groups {
 public:
  explicit Groups(std::size_t n) : of_(n) { std::iota(of_.begin(), of_.end(), 0); }
  int find(int i) {
    while (of_[std::size_t(i)] != i) i = of_[std::size_t(i)] = of_[std::size_t(of_[std::size_t(i)])];
    return i;
  }
  void join(int a, int b) { of_[std::size_t(find(a))] = find(b); }

 private:
  std::vector<int> of_;
};

// A normal for every corner of every face, in order: shared by the faces round a point as far as they meet in edges
// blunter than the crease. It goes by places, so faces that only lie side by side (as in STL files) are smooth too.
std::vector<Vec3> smoothCorners(const Mesh& s, const mesh::Topology& t, const std::vector<Vec3>& flat, double crease) {
  std::vector<int> first(s.f.size() + 1, 0);
  for (std::size_t f = 0; f < s.f.size(); ++f) first[f + 1] = first[f] + s.f[f].size();
  Groups g(std::size_t(first.back()));
  auto corner = [&](int face, int vertex) {
    const auto& f = s.f[std::size_t(face)];
    for (int i = 0; i < f.size(); ++i)
      if (t.at[std::size_t(f[i])] == vertex) return first[std::size_t(face)] + i;
    return -1;
  };
  for (auto& e : t.edges) {
    if (e.uses.size() != 2) continue;
    const int a = e.uses[0][0], b = e.uses[1][0];
    if (flat[std::size_t(a)].dot(flat[std::size_t(b)]) < crease) continue;
    for (int v : {e.a, e.b})
      if (const int p = corner(a, v), q = corner(b, v); p >= 0 && q >= 0) g.join(p, q);
  }
  std::vector<Vec3> sum(std::size_t(first.back()));
  for (std::size_t f = 0; f < s.f.size(); ++f) {
    const auto& c = s.f[f];
    const int k = c.size();
    for (int i = 0; i < k; ++i) {
      const Vec3 p = (s.v[c[(i + 1) % k]] - s.v[c[i]]).normalized(), q = (s.v[c[(i + k - 1) % k]] - s.v[c[i]]).normalized();
      sum[std::size_t(g.find(first[f] + i))] += flat[f] * std::acos(std::clamp(p.dot(q), -1.0, 1.0));
    }
  }
  std::vector<Vec3> out(sum.size());
  for (std::size_t f = 0; f < s.f.size(); ++f)
    for (int i = first[f]; i < first[f + 1]; ++i) {
      const Vec3 n = sum[std::size_t(g.find(i))].normalized();
      out[std::size_t(i)] = n.length() > 0.5 ? n : flat[f].length() > 0.5 ? flat[f] : Vec3{0, 0, 1};
    }
  return out;
}

// The way a face looks at a place of its surface; nothing where the surface itself does not say (a pole).
std::optional<gp_Dir> normalAt(const Handle(Geom_Surface)& s, const gp_Trsf& at, bool reversed, const gp_Pnt2d& uv) {
  gp_Dir n;
  if (s.IsNull() || GeomLib::NormEstim(s, uv, Precision::Confusion(), n) > 1) return std::nullopt;
  n.Transform(at);
  if (reversed) n.Reverse();
  return n;
}

// What each edge is to its faces, and the first two of those. Edges are numbered as in `edges`.
struct EdgeFaces {
  int uses = 0, a = 0, b = 0;
};
std::vector<EdgeFaces> facesRound(const TopTools_IndexedMapOfShape& faces, const TopTools_IndexedMapOfShape& edges) {
  std::vector<EdgeFaces> of(std::size_t(edges.Extent()));
  for (int fi = 1; fi <= faces.Extent(); ++fi)
    for (TopExp_Explorer x(faces(fi), TopAbs_EDGE); x.More(); x.Next())
      if (const int i = edges.FindIndex(x.Current()); i > 0) {
        auto& e = of[std::size_t(i - 1)];
        (e.uses == 0 ? e.a : e.b) = fi;
        ++e.uses;
      }
  return of;
}

std::vector<LineKind> kindsOf(const TopTools_IndexedMapOfShape& faces, const TopTools_IndexedMapOfShape& edges, std::vector<EdgeFaces>& of) {
  of = facesRound(faces, edges);
  std::vector<LineKind> kind(of.size(), LineKind::Sharp);
  for (int i = 1; i <= edges.Extent(); ++i) {
    const auto& u = of[std::size_t(i - 1)];
    auto& k = kind[std::size_t(i - 1)];
    if (u.uses != 2) {
      k = u.uses == 0 ? LineKind::Curve : u.uses == 1 ? LineKind::Naked : LineKind::NonManifold;
      continue;
    }
    const TopoDS_Edge e = TopoDS::Edge(edges(i).Oriented(TopAbs_FORWARD));
    if (BRep_Tool::Degenerated(e)) continue;
    // Smooth where the two sides look the same way along the whole of it.
    bool smooth = true;
    try {
      const bool seam = u.a == u.b;
      const TopoDS_Face fa = TopoDS::Face(faces(u.a)), fb = TopoDS::Face(faces(u.b));
      double a0, a1, b0, b1;
      const Handle(Geom2d_Curve) ca = BRep_Tool::CurveOnSurface(e, fa, a0, a1);
      const Handle(Geom2d_Curve) cb = BRep_Tool::CurveOnSurface(seam ? TopoDS::Edge(e.Reversed()) : e, fb, b0, b1);
      TopLoc_Location la, lb;
      const Handle(Geom_Surface) sa = BRep_Tool::Surface(fa, la), sb = BRep_Tool::Surface(fb, lb);
      static const double kSmooth = std::cos(2 * 3.14159265358979323846 / 180);
      int seen = 0;
      if (!ca.IsNull() && !cb.IsNull())
        for (double q : {0.08, 0.3, 0.5, 0.7, 0.92}) {
          const auto na = normalAt(sa, la.Transformation(), fa.Orientation() == TopAbs_REVERSED, ca->Value(a0 + (a1 - a0) * q));
          const auto nb = normalAt(sb, lb.Transformation(), fb.Orientation() == TopAbs_REVERSED, cb->Value(b0 + (b1 - b0) * q));
          if (!na || !nb) continue;
          ++seen;
          if (na->Dot(*nb) < kSmooth) {
            smooth = false;
            break;
          }
        }
      smooth = smooth && seen > 0;
      if (smooth) k = seam ? LineKind::Seam : LineKind::Smooth;
    } catch (const Standard_Failure&) {
    }
  }
  return kind;
}

// A polygon mesh as it is: every face with corners of its own (picking tells faces apart by them).
DisplayMesh showMesh(const Mesh& s, const mesh::Topology& t, const TessellationOptions& opt) {
  DisplayMesh m;
  m.box = mesh::box(s);
  m.origin = m.box.valid() ? m.box.center() : Vec3{};
  std::vector<Vec3> flat(s.f.size());
  for (std::size_t f = 0; f < s.f.size(); ++f) flat[f] = mesh::faceNormal(s, int(f)).normalized();
  const double crease = std::cos(opt.creaseDeg * 3.14159265358979323846 / 180);
  auto bent = [&](const mesh::Topology::Edge& e) { return flat[std::size_t(e.uses[0][0])].dot(flat[std::size_t(e.uses[1][0])]) < crease; };
  const auto n = opt.fine ? std::vector<Vec3>{} : mesh::normals(s);
  const std::vector<Vec3> own = opt.fine ? smoothCorners(s, t, flat, crease) : std::vector<Vec3>{};
  std::vector<int> from;
  const auto tris = mesh::triangles(s, &from);
  m.positions.reserve(s.f.size() * 12), m.normals.reserve(s.f.size() * 12), m.indices.reserve(tris.size() * 3);
  std::size_t k = 0;
  for (std::size_t fi = 0; fi < s.f.size(); ++fi) {
    const auto& f = s.f[fi];
    const std::uint32_t base = std::uint32_t(m.positions.size() / 3);
    for (int i = 0; i < f.size(); ++i) {
      const Vec3 &p = s.v[f[i]], &q = opt.fine ? own[m.positions.size() / 3] : n[f[i]];
      pushRel(m.positions, gp_Pnt(p.x, p.y, p.z), m.origin);
      m.normals.insert(m.normals.end(), {float(q.x), float(q.y), float(q.z)});
    }
    for (; k < tris.size() && from[k] == int(fi); ++k) {
      for (int v : tris[k])
        for (int i = 0; i < f.size(); ++i)
          if (f[i] == v) {
            m.indices.push_back(base + std::uint32_t(i));
            break;
          }
      m.triangleFace.push_back(std::uint32_t(fi + 1));
    }
  }
  // Inside an ngon the edges between its faces don't show.
  std::vector<int> group(s.f.size(), -1);
  for (std::size_t g = 0; g < s.ngons.size(); ++g)
    for (int f : s.ngons[g]) group[f] = int(g);
  const bool lines = t.edges.size() <= 20000;
  // Sculptures have millions of edges: drawn over the faces they would only make them dark and slow.
  const bool wired = t.edges.size() <= 600000;
  if (wired || opt.fine) m.edgeKind.reserve(t.edges.size());
  for (std::size_t e = 0; (wired || opt.fine) && e < t.edges.size(); ++e) {
    const std::size_t uses = t.edges[e].uses.size();
    m.edgeKind.push_back(uses == 1 ? LineKind::Naked : uses > 2 ? LineKind::NonManifold : uses == 2 && !bent(t.edges[e]) ? LineKind::Wire : LineKind::Sharp);
  }
  auto inside = [&](const mesh::Topology::Edge& E) { return E.uses.size() == 2 && group[E.uses[0][0]] >= 0 && group[E.uses[0][0]] == group[E.uses[1][0]]; };
  auto segment = [&](std::size_t e) {
    const Vec3 &a = s.v[t.first[t.edges[e].a]], &b = s.v[t.first[t.edges[e].b]];
    pushRel(m.edgePoints, gp_Pnt(a.x, a.y, a.z), m.origin), pushRel(m.edgePoints, gp_Pnt(b.x, b.y, b.z), m.origin);
    m.segmentEdge.push_back(std::uint32_t(e + 1));
  };
  if (opt.fine) {   // the wires last, so that a view without them can stop before
    for (std::size_t e = 0; e < t.edges.size(); ++e)
      if (m.edgeKind[e] != LineKind::Wire && !inside(t.edges[e])) segment(e);
    m.wiresFrom = m.segmentEdge.size();
    for (std::size_t e = 0; wired && e < t.edges.size(); ++e)
      if (m.edgeKind[e] == LineKind::Wire && !inside(t.edges[e])) segment(e);
    return m;   // what is snapped to is in the other mesh
  }
  for (std::size_t e = 0; wired && e < t.edges.size(); ++e) {
    const auto& E = t.edges[e];
    if (inside(E)) continue;
    const Vec3 &a = s.v[t.first[E.a]], &b = s.v[t.first[E.b]];
    segment(e);
    if (lines) m.edgePolylines.push_back({a, b});
    m.edgeMidpoints.push_back((a + b) * 0.5);
  }
  for (int i : t.first) m.meshVertices.push_back(s.v[i]);
  return m;
}

// Lines of constant u and v over each face, only where the face is. As in Rhino, density 1 shows the knot
// lines, or one line in the middle where there are none; n shows n - 1 lines inside each span.
void isocurveLines(const TopTools_IndexedMapOfShape& faces, int density, DisplayMesh& m) {
  constexpr int kSteps = 48;
  for (int fi = 1; fi <= faces.Extent(); ++fi) {
    const TopoDS_Face& face = TopoDS::Face(faces(fi));
    try {
      TopLoc_Location loc;
      Handle(Geom_Surface) surf = BRep_Tool::Surface(face, loc);
      if (surf.IsNull()) continue;
      while (surf->IsKind(STANDARD_TYPE(Geom_RectangularTrimmedSurface)))
        surf = Handle(Geom_RectangularTrimmedSurface)::DownCast(surf)->BasisSurface();
      double u0, u1, v0, v1;
      BRepTools::UVBounds(face, u0, u1, v0, v1);
      if (!(u1 > u0) || !(v1 > v0) || u1 - u0 > 1e9 || v1 - v0 > 1e9) continue;
      const gp_Trsf tr = loc.Transformation();
      BRepTopAdaptor_FClass2d inside(face, Precision::PConfusion());
      auto in = [&](double u, double v) {
        const TopAbs_State s = inside.Perform(gp_Pnt2d(u, v));
        return s == TopAbs_IN || s == TopAbs_ON;
      };
      auto at = [&](double u, double v) { return surf->Value(u, v).Transformed(tr); };
      // Where the spans begin and end: the knots, or quarter turns round a cylinder, cone, ball or ring.
      auto breaks = [&](bool alongU) {
        const double lo = alongU ? u0 : v0, hi = alongU ? u1 : v1;
        std::vector<double> b{lo};
        const double slack = (hi - lo) * 1e-6;
        auto add = [&](double x) {
          if (x > lo + slack && x < hi - slack) b.push_back(x);
        };
        if (auto bs = Handle(Geom_BSplineSurface)::DownCast(surf); !bs.IsNull()) {
          const int n = alongU ? bs->NbUKnots() : bs->NbVKnots();
          for (int i = 1; i <= n && i <= 64; ++i) add(alongU ? bs->UKnot(i) : bs->VKnot(i));
        } else if (alongU ? surf->IsUPeriodic() : surf->IsVPeriodic()) {
          const double quarter = (alongU ? surf->UPeriod() : surf->VPeriod()) / 4;
          if (quarter > 0)
            for (double x = std::ceil(lo / quarter) * quarter; x < hi; x += quarter) add(x);
        }
        b.push_back(hi);
        return b;
      };
      auto line = [&](bool alongV, double fixed) {  // alongV: u stays at `fixed`
        const double lo = alongV ? v0 : u0, hi = alongV ? v1 : u1;
        auto uv = [&](double x) { return alongV ? std::pair{fixed, x} : std::pair{x, fixed}; };
        auto is = [&](double x) { return in(uv(x).first, uv(x).second); };
        auto point = [&](double x) { return at(uv(x).first, uv(x).second); };
        double was = lo;
        bool wasIn = is(lo);
        for (int i = 1; i <= kSteps; ++i) {
          const double x = lo + (hi - lo) * i / kSteps;
          const bool nowIn = is(x);
          if (wasIn || nowIn) {
            double a = was, b = x;
            if (wasIn != nowIn) {  // find where the face ends
              double good = wasIn ? was : x, bad = wasIn ? x : was;
              for (int k = 0; k < 14; ++k) {
                const double mid = (good + bad) / 2;
                (is(mid) ? good : bad) = mid;
              }
              (wasIn ? b : a) = good;
            }
            pushRel(m.edgePoints, point(a), m.origin), pushRel(m.edgePoints, point(b), m.origin);
            m.segmentEdge.push_back(0);
          }
          was = x, wasIn = nowIn;
        }
      };
      for (const bool alongU : {true, false}) {
        const auto b = breaks(alongU);
        for (std::size_t i = 1; i + 1 < b.size(); ++i) line(alongU, b[i]);
        int extra = std::min(density, 50) - 1;
        const bool closedRound = alongU ? surf->IsUPeriodic() : surf->IsVPeriodic();
        if (density == 1 && b.size() == 2 && !closedRound) extra = 1;
        for (std::size_t s = 0; s + 1 < b.size(); ++s)
          for (int k = 1; k <= extra; ++k) line(alongU, b[s] + (b[s + 1] - b[s]) * k / (extra + 1));
      }
    } catch (const Standard_Failure&) {
    }
  }
}

}  // namespace

DisplayMesh together(const std::vector<DisplayMesh>& parts) {
  DisplayMesh m;
  for (auto& p : parts) m.box.add(p.box);
  m.origin = m.box.valid() ? m.box.center() : Vec3{};
  std::uint32_t faces = 0, edges = 0;
  for (auto& p : parts) {
    const Vec3 d = p.origin - m.origin;
    const std::uint32_t base = std::uint32_t(m.positions.size() / 3);
    auto shift = [&](const std::vector<float>& from, std::vector<float>& to) {
      for (std::size_t i = 0; i + 2 < from.size(); i += 3)
        to.insert(to.end(), {float(from[i] + d.x), float(from[i + 1] + d.y), float(from[i + 2] + d.z)});
    };
    shift(p.positions, m.positions), shift(p.edgePoints, m.edgePoints);
    m.normals.insert(m.normals.end(), p.normals.begin(), p.normals.end());
    std::uint32_t f = faces, e = edges;
    for (auto i : p.indices) m.indices.push_back(base + i);
    for (auto i : p.triangleFace) m.triangleFace.push_back(faces + i), f = std::max(f, faces + i);
    for (auto i : p.segmentEdge) m.segmentEdge.push_back(i ? edges + i : 0), e = std::max(e, i ? edges + i : e);
    e = std::max(e, edges + std::uint32_t(p.edgeKind.size()));
    m.edgeKind.resize(edges, LineKind::Sharp), m.edgeKind.insert(m.edgeKind.end(), p.edgeKind.begin(), p.edgeKind.end());
    faces = f, edges = e;
    auto all = [](auto& to, auto& from) { to.insert(to.end(), from.begin(), from.end()); };
    all(m.edgePolylines, p.edgePolylines), all(m.vertices, p.vertices), all(m.edgeMidpoints, p.edgeMidpoints);
    all(m.meshVertices, p.meshVertices), all(m.arcCenters, p.arcCenters);
  }
  return m;
}

namespace {
void meshFaces(const TopoDS_Shape& shape, double linear, double angular, double inside = 0) {
  IMeshTools_Parameters p;
  p.Deflection = linear, p.Angle = angular, p.Relative = false, p.InParallel = true;
  if (inside > 0) p.AngleInterior = inside;
  BRepMesh_IncrementalMesh mesher(shape, p, work::Progress().range());
  work::check();  // a stopped mesher leaves faces out
}
// The corners of a face's triangles along one of its edges, by number; empty when there are none.
std::vector<int> borderNodes(const TopoDS_Edge& e, const TopoDS_Face& f) {
  std::vector<int> out;
  TopLoc_Location loc;
  const Handle(Poly_Triangulation) t = BRep_Tool::Triangulation(f, loc);
  if (t.IsNull()) return out;
  const Handle(Poly_PolygonOnTriangulation) p = BRep_Tool::PolygonOnTriangulation(e, t, loc);
  if (p.IsNull()) return out;
  for (int i = 1; i <= p->NbNodes(); ++i) out.push_back(p->Node(i));
  return out;
}

// Faces that run on into each other get the same normals along the edge between them, so reflections cross it
// without a break even where the surfaces are a fraction of a degree apart.
void shareNormals(DisplayMesh& m, const TopTools_IndexedMapOfShape& faces, const TopTools_IndexedMapOfShape& edges, const std::vector<EdgeFaces>& around,
                  const std::vector<std::uint32_t>& faceBase) {
  auto normal = [&](int i) { return Vec3{m.normals[std::size_t(i) * 3], m.normals[std::size_t(i) * 3 + 1], m.normals[std::size_t(i) * 3 + 2]}; };
  Groups g(m.positions.size() / 3);
  std::vector<int> on;
  for (int i = 1; i <= edges.Extent(); ++i) {
    const auto kind = m.edgeKind[std::size_t(i - 1)];
    if (kind != LineKind::Smooth && kind != LineKind::Seam) continue;
    const auto& u = around[std::size_t(i - 1)];
    const TopoDS_Edge e = TopoDS::Edge(edges(i).Oriented(TopAbs_FORWARD));
    const auto a = borderNodes(e, TopoDS::Face(faces(u.a))), b = borderNodes(u.a == u.b ? TopoDS::Edge(e.Reversed()) : e, TopoDS::Face(faces(u.b)));
    if (a.size() != b.size()) continue;
    for (std::size_t k = 0; k < a.size(); ++k) {
      const int p = int(faceBase[std::size_t(u.a)]) + a[k] - 1, q = int(faceBase[std::size_t(u.b)]) + b[k] - 1;
      if (normal(p).dot(normal(q)) < 0.985) continue;   // ten degrees: a corner, or a fault
      g.join(p, q), on.push_back(p), on.push_back(q);
    }
  }
  std::sort(on.begin(), on.end()), on.erase(std::unique(on.begin(), on.end()), on.end());
  std::vector<Vec3> sum(on.size());
  auto place = [&](int root) { return std::size_t(std::lower_bound(on.begin(), on.end(), root) - on.begin()); };
  for (int i : on) sum[place(g.find(i))] += normal(i);
  for (int i : on) {
    const Vec3 n = sum[place(g.find(i))].normalized();
    m.normals[std::size_t(i) * 3] = float(n.x), m.normals[std::size_t(i) * 3 + 1] = float(n.y), m.normals[std::size_t(i) * 3 + 2] = float(n.z);
  }
}

// The triangles that the faces hold, with a normal at each corner, round m.origin.
void takeFaces(DisplayMesh& m, const TopTools_IndexedMapOfShape& faces, bool fine, std::vector<std::uint32_t>* starts) {
  std::size_t corners = 0, triangles = 0;
  for (int fi = 1; fi <= faces.Extent(); ++fi) {
    TopLoc_Location loc;
    if (const Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(TopoDS::Face(faces(fi)), loc); !tri.IsNull())
      corners += std::size_t(tri->NbNodes()), triangles += std::size_t(tri->NbTriangles());
  }
  m.positions.reserve(corners * 3), m.normals.reserve(corners * 3), m.indices.reserve(triangles * 3), m.triangleFace.reserve(triangles);
  if (starts) starts->assign(std::size_t(faces.Extent()) + 1, 0);
  std::vector<gp_XYZ> own;
  std::vector<double> longest;   // the longest side, squared, of the triangles at each corner
  for (int fi = 1; fi <= faces.Extent(); ++fi) {
    const TopoDS_Face& face = TopoDS::Face(faces(fi));
    TopLoc_Location loc;
    const Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(face, loc);
    if (tri.IsNull()) continue;
    const gp_Trsf tr = loc.Transformation();
    const bool reversed = face.Orientation() == TopAbs_REVERSED;
    const bool given = tri->HasNormals();
    // Left in the shape they would take as much memory again as these do: they are made here each time.
    if (!given) {
      own.assign(std::size_t(tri->NbNodes()), gp_XYZ(0, 0, 0));
      longest.assign(std::size_t(tri->NbNodes()), 0.0);
      for (int i = 1; i <= tri->NbTriangles(); ++i) {
        int c[3];
        tri->Triangle(i).Get(c[0], c[1], c[2]);
        const gp_XYZ p = tri->Node(c[0]).XYZ(), n = (tri->Node(c[1]).XYZ() - p).Crossed(tri->Node(c[2]).XYZ() - p);
        const double side = std::max({tri->Node(c[0]).SquareDistance(tri->Node(c[1])), tri->Node(c[1]).SquareDistance(tri->Node(c[2])), tri->Node(c[2]).SquareDistance(tri->Node(c[0]))});
        for (int k : c) own[std::size_t(k - 1)] += n, longest[std::size_t(k - 1)] = std::max(longest[std::size_t(k - 1)], side);
      }
    }
    // A curved face is lit by how its surface lies, not by its triangles: with their normals every triangle shows.
    TopLoc_Location place;
    Handle(Geom_Surface) surface = tri->HasUVNodes() ? BRep_Tool::Surface(face, place) : Handle(Geom_Surface)();
    if (!fine && !surface.IsNull() && BRepAdaptor_Surface(face, false).GetType() == GeomAbs_Plane) surface.Nullify();
    const std::uint32_t base = std::uint32_t(m.positions.size() / 3);
    if (starts) (*starts)[std::size_t(fi)] = base;
    for (int i = 1; i <= tri->NbNodes(); ++i) {
      pushRel(m.positions, tri->Node(i).Transformed(tr), m.origin);
      gp_Dir n(0, 0, 1);
      if (given) n = tri->Normal(i);
      else if (const gp_XYZ& q = own[std::size_t(i - 1)]; q.Modulus() > gp::Resolution()) n = gp_Dir(q);
      n.Transform(tr);
      if (reversed) n.Reverse();
      // The surface's own, unless it is far from the triangles': there the surface is folded or pinched. But where
      // there are only slivers (a point right beside an edge) the triangles say nothing.
      if (!surface.IsNull())
        if (const auto of = normalAt(surface, place.Transformation(), reversed, tri->UVNode(i));
            of && (of->Dot(n) > 0.5 || (!given && own[std::size_t(i - 1)].Modulus() < 0.05 * longest[std::size_t(i - 1)])))
          n = *of;
      m.normals.push_back(float(n.X()));
      m.normals.push_back(float(n.Y()));
      m.normals.push_back(float(n.Z()));
    }
    for (int i = 1; i <= tri->NbTriangles(); ++i) {
      int a, b, c;
      tri->Triangle(i).Get(a, b, c);
      if (reversed) std::swap(b, c);
      m.indices.push_back(base + std::uint32_t(a) - 1);
      m.indices.push_back(base + std::uint32_t(b) - 1);
      m.indices.push_back(base + std::uint32_t(c) - 1);
      m.triangleFace.push_back(std::uint32_t(fi));
    }
  }
}

// How many faces are free-form surfaces, counted up to just past `enough`.
int freeFormFaces(const TopTools_IndexedMapOfShape& faces, int enough) {
  int n = 0;
  for (int i = 1; i <= faces.Extent() && n <= enough; ++i) {
    const GeomAbs_SurfaceType t = BRepAdaptor_Surface(TopoDS::Face(faces(i)), false).GetType();
    n += t == GeomAbs_BSplineSurface || t == GeomAbs_BezierSurface;
  }
  return n;
}

// How far the triangles may lie from the surface, and how much they may turn from one to the next: along the edges,
// and inside the faces (0: the mesher's own, twice that along the edges).
struct Closeness {
  double linear, angular, inside;  // mm, radians
};
Closeness closenessFor(const TopTools_IndexedMapOfShape& faces, const BBox& box, const TessellationOptions& opt) {
  constexpr double kDegree = 3.14159265358979323846 / 180.0;
  Closeness c{opt.linearDeflection > 0 ? opt.linearDeflection : std::clamp(std::max(box.diagonal(), 1e-6) * opt.relativeQuality, 1e-5, 50.0),
              opt.angularDeflectionDeg * kDegree, 0};
  // A big free-form shape (a wrapped scan) is looked at for its form: 20 degrees from one triangle to the next inside
  // a face shows in the light. Of thousands of small patches even 8 degrees costs little beside opening them; of
  // hundreds of large faces it would double the wait, so they get less. Not where a quality was chosen.
  const TessellationOptions usual;
  const bool chosen = !opt.fine && (opt.linearDeflection > 0 || opt.relativeQuality != usual.relativeQuality || opt.angularDeflectionDeg != usual.angularDeflectionDeg);
  if (chosen) return c;
  constexpr int kMany = 200, kVeryMany = 3000;
  if (const int n = freeFormFaces(faces, kVeryMany); n > kVeryMany)
    c.angular = std::min(c.angular, 12 * kDegree), c.inside = std::min(c.angular, 10 * kDegree);
  else if (n > kMany)
    c.inside = std::min(c.angular, 14 * kDegree);
  return c;
}
}  // namespace

TessellationOptions displayQuality(const std::string& setting, TessellationOptions base) {
  if (setting.empty()) return base;
  if (setting == "Jagged") base.angularDeflectionDeg = 35, base.relativeQuality = 0.012;
  else if (setting == "Smooth") base.angularDeflectionDeg = 4, base.relativeQuality = 0.0002;
  else if (setting.rfind("Custom", 0) == 0) {
    double angle = 15, distance = 0;
    std::sscanf(setting.c_str(), "Custom %lf %lf", &angle, &distance);
    base.angularDeflectionDeg = std::clamp(angle, 1.0, 90.0);
    if (distance > 0) base.linearDeflection = distance;
  }
  return base;
}

bool isRound(const TopoDS_Shape& shape) {
  if (shape.IsNull()) return false;
  if (mesh::of(shape) || !mesh::mixed(shape).empty()) return true;
  for (TopExp_Explorer x(shape, TopAbs_FACE); x.More(); x.Next())
    if (BRepAdaptor_Surface(TopoDS::Face(x.Current()), false).GetType() != GeomAbs_Plane) return true;
  for (TopExp_Explorer x(shape, TopAbs_EDGE); x.More(); x.Next())
    if (const TopoDS_Edge e = TopoDS::Edge(x.Current()); !BRep_Tool::Degenerated(e) && BRepAdaptor_Curve(e).GetType() != GeomAbs_Line) return true;
  return false;
}

bool shadedFinerThanUsual(const TopoDS_Shape& shape) {
  if (shape.IsNull() || mesh::of(shape) || !mesh::mixed(shape).empty()) return false;
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(shape, TopAbs_FACE, faces);
  return closenessFor(faces, BBox{}, TessellationOptions{}).inside > 0;
}

void meshForDisplay(const TopoDS_Shape& shape, const TessellationOptions& opt) {
  if (shape.IsNull() || mesh::of(shape)) return;
  if (auto parts = mesh::mixed(shape); !parts.empty()) {
    for (auto& p : parts) meshForDisplay(p, opt);
    return;
  }
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(shape, TopAbs_FACE, faces);
  if (!faces.Extent()) return;
  const Closeness close = closenessFor(faces, geom::boundingBox(shape), opt);
  meshFaces(shape, close.linear, close.angular, close.inside);
}

void DisplayMesh::dropFaces() {
  auto none = [](auto&... v) { (v.clear(), ...); };
  auto fit = [](auto&... v) { (v.shrink_to_fit(), ...); };
  none(positions, normals, indices, triangleFace);
  fit(positions, normals, indices, triangleFace, edgePoints, segmentEdge, edgeKind, edgePolylines, vertices, edgeMidpoints, arcCenters);
  for (auto& l : edgePolylines) l.shrink_to_fit();
}

std::size_t DisplayMesh::bytes() const {
  std::size_t n = sizeof *this + 4 * (positions.capacity() + normals.capacity() + indices.capacity() + triangleFace.capacity() + edgePoints.capacity() + segmentEdge.capacity()) + edgeKind.capacity();
  n += sizeof(Vec3) * (vertices.capacity() + edgeMidpoints.capacity() + meshVertices.capacity() + arcCenters.capacity());
  for (auto& l : edgePolylines) n += sizeof l + sizeof(Vec3) * l.capacity();
  return n;
}

void addFaces(DisplayMesh& m, const TopoDS_Shape& shape, const TessellationOptions& opt, std::size_t triangles) {
  m.positions.clear(), m.normals.clear(), m.indices.clear(), m.triangleFace.clear();
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(shape, TopAbs_FACE, faces);
  if (!faces.Extent()) return;
  // As many as there should be: the very ones. To let the mesher look whether they will do takes much longer.
  std::size_t there = 0;
  for (int i = 1; i <= faces.Extent(); ++i) {
    TopLoc_Location loc;
    if (const Handle(Poly_Triangulation) t = BRep_Tool::Triangulation(TopoDS::Face(faces(i)), loc); !t.IsNull()) there += std::size_t(t->NbTriangles());
  }
  if (!there || there != triangles) {
    const Closeness close = closenessFor(faces, m.box, opt);
    meshFaces(shape, close.linear, close.angular, close.inside);
  }
  std::vector<std::uint32_t> faceBase;
  takeFaces(m, faces, false, &faceBase);
  // The mesh still says which edges are smooth.
  TopTools_IndexedMapOfShape edges;
  TopExp::MapShapes(shape, TopAbs_EDGE, edges);
  if (m.edgeKind.size() == std::size_t(edges.Extent())) shareNormals(m, faces, edges, facesRound(faces, edges), faceBase);
}

DisplayMesh moved(const DisplayMesh& of, const gp_Trsf& at) {
  DisplayMesh m = of;
  const gp_Mat turn = at.VectorialPart();
  auto place = [&](const Vec3& p) {
    gp_XYZ q(p.x, p.y, p.z);
    at.Transforms(q);
    return Vec3{q.X(), q.Y(), q.Z()};
  };
  m.origin = place(of.origin);
  if (at.Form() != gp_Translation && at.Form() != gp_Identity)
    for (auto* all : {&m.positions, &m.normals, &m.edgePoints})
      for (std::size_t i = 0; i + 2 < all->size(); i += 3) {
        float* p = all->data() + i;
        const gp_XYZ q = gp_XYZ(p[0], p[1], p[2]).Multiplied(turn);
        p[0] = float(q.X()), p[1] = float(q.Y()), p[2] = float(q.Z());
      }
  m.box = {};
  for (auto& l : m.edgePolylines)
    for (auto& p : l) p = place(p), m.box.add(p);
  for (auto* all : {&m.vertices, &m.meshVertices})
    for (auto& p : *all) p = place(p), m.box.add(p);
  for (auto* all : {&m.edgeMidpoints, &m.arcCenters})
    for (auto& p : *all) p = place(p);
  for (std::size_t i = 0; i + 2 < m.positions.size(); i += 3) m.box.add(m.origin + Vec3{m.positions[i], m.positions[i + 1], m.positions[i + 2]});
  return m;
}

DisplayMesh tessellate(const TopoDS_Shape& shape, const TessellationOptions& opt) {
  DisplayMesh m;
  if (shape.IsNull()) return m;
  if (auto poly = mesh::of(shape)) return showMesh(*poly, *mesh::topologyOf(shape), opt);
  if (auto parts = mesh::mixed(shape); !parts.empty()) {
    std::vector<DisplayMesh> all;
    for (auto& p : parts) all.push_back(tessellate(p, opt));
    return together(all);
  }
  m.box = geom::boundingBox(shape);
  m.origin = m.box.valid() ? m.box.center() : Vec3{};

  TopTools_IndexedMapOfShape faces, edges, verts;
  TopExp::MapShapes(shape, TopAbs_FACE, faces);
  TopExp::MapShapes(shape, TopAbs_EDGE, edges);
  TopExp::MapShapes(shape, TopAbs_VERTEX, verts);
  const auto [lin, ang, inside] = closenessFor(faces, m.box, opt);

  if (faces.Extent() > 0) meshFaces(shape, lin, ang, inside);
  // Edges are what is picked and snapped to: never coarser than usual, however rough the faces are.
  const TessellationOptions usual;
  const double edgeLin = std::min(lin, std::clamp(std::max(m.box.diagonal(), 1e-6) * usual.relativeQuality, 1e-5, 50.0));
  const double edgeAng = std::min(ang, usual.angularDeflectionDeg * 3.14159265358979323846 / 180.0);

  std::vector<EdgeFaces> around;
  m.edgeKind = kindsOf(faces, edges, around);

  // ---- faces
  std::vector<std::uint32_t> faceBase;
  takeFaces(m, faces, opt.fine, &faceBase);

  shareNormals(m, faces, edges, around, faceBase);

  // ---- edges, sampled by deflection so curves look smooth at any zoom
  for (int ei = 1; ei <= edges.Extent(); ++ei) {
    const TopoDS_Edge& e = TopoDS::Edge(edges(ei));
    if (BRep_Tool::Degenerated(e)) continue;
    std::vector<Vec3> poly;
    if (const int f = around[std::size_t(ei - 1)].a; opt.fine && f) {   // right on the triangles, or parts of it would lie under them
      const std::uint32_t base = faceBase[std::size_t(f)];
      for (int i : borderNodes(e, TopoDS::Face(faces(f)))) {
        const float* p = &m.positions[(std::size_t(base) + std::size_t(i - 1)) * 3];
        poly.push_back(m.origin + Vec3{p[0], p[1], p[2]});
      }
    }
    try {
      if (poly.size() < 2) {
      BRepAdaptor_Curve c(e);
      GCPnts_TangentialDeflection d(c, edgeAng * 0.5, edgeLin * 0.5, 2);
      for (int i = 1; i <= d.NbPoints(); ++i) {
        gp_Pnt p = d.Value(i);
        poly.push_back({p.X(), p.Y(), p.Z()});
      }
      if (c.GetType() == GeomAbs_Circle) {
        gp_Pnt cc = c.Circle().Location();
        m.arcCenters.push_back({cc.X(), cc.Y(), cc.Z()});
      }
      gp_Pnt mid = c.Value(0.5 * (c.FirstParameter() + c.LastParameter()));
      m.edgeMidpoints.push_back({mid.X(), mid.Y(), mid.Z()});
      }
    } catch (...) {
      continue;
    }
    for (std::size_t i = 1; i < poly.size(); ++i) {
      for (const Vec3* p : {&poly[i - 1], &poly[i]}) {
        m.edgePoints.push_back(float(p->x - m.origin.x));
        m.edgePoints.push_back(float(p->y - m.origin.y));
        m.edgePoints.push_back(float(p->z - m.origin.z));
      }
      m.segmentEdge.push_back(std::uint32_t(ei));
    }
    m.edgePolylines.push_back(std::move(poly));
  }

  if (opt.isocurves > 0 && faces.Extent() <= 2000) isocurveLines(faces, opt.isocurves, m);

  for (int vi = 1; vi <= verts.Extent(); ++vi) {
    gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(verts(vi)));
    m.vertices.push_back({p.X(), p.Y(), p.Z()});
  }
  return m;
}

}  // namespace ak
