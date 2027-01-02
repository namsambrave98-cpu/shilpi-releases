#include <BRepTools.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <Geom_Surface.hxx>
#include <Precision.hxx>
#include <Standard_Failure.hxx>
#include <cmath>
#include <cstdio>
#include <akriti/flat.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>
#include <akriti/tessellate.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <Geom_BezierSurface.hxx>
#include <OSD_Parallel.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Wire.hxx>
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

// A patch of four sides (what a wrapped scan is made of) is drawn as a grid, rows and columns straight across. The
// general mesher scatters its points, and the light shows every sliver.
namespace grid {

constexpr int kFew = 4, kMany = 32;   // divisions along a side
constexpr double kStep = 5.5 * 3.14159265358979323846 / 180;   // how far the surface turns from one to the next

struct Patch {
  TopoDS_Face face;
  Handle(Geom_Surface) surface;
  gp_Trsf place;   // from the surface to where the face keeps its triangles
  double u0 = 0, u1 = 0, v0 = 0, v1 = 0;
  struct Side {
    int edge = 0;               // in the map of edges, from 1
    Handle(Geom2d_Curve) on;    // of the edge, on this face
    double first = 0, last = 0;
    bool alongU = true;         // v stays as it is
  } side[4];                    // v0, u1, v1, u0
  int nu = 0, nv = 0;           // 0: left to the mesher
  Handle(Poly_Triangulation) made;
  std::vector<int> border[4];   // nodes of each side, as the edge's parameter goes
};

// Is the face the whole rectangle of a free-form surface, with one edge along each side?
bool read(Patch& p, const TopTools_IndexedMapOfShape& edges) {
  TopLoc_Location loc;
  p.surface = BRep_Tool::Surface(p.face, loc);
  if (p.surface.IsNull() || !(p.surface->IsKind(STANDARD_TYPE(Geom_BSplineSurface)) || p.surface->IsKind(STANDARD_TYPE(Geom_BezierSurface)))) return false;
  p.place = p.face.Location().Transformation().Inverted() * loc.Transformation();
  TopoDS_Iterator wire(p.face.Oriented(TopAbs_FORWARD));
  if (!wire.More() || wire.Value().ShapeType() != TopAbs_WIRE) return false;
  const TopoDS_Wire w = TopoDS::Wire(wire.Value());
  wire.Next();
  if (wire.More()) return false;
  BRepTools::UVBounds(p.face, p.u0, p.u1, p.v0, p.v1);
  if (!(p.u1 > p.u0) || !(p.v1 > p.v0)) return false;
  const double eu = (p.u1 - p.u0) * 1e-4, ev = (p.v1 - p.v0) * 1e-4;
  int count = 0;
  for (TopoDS_Iterator it(w); it.More(); it.Next(), ++count) {
    const TopoDS_Edge e = TopoDS::Edge(it.Value());
    if (count == 4 || BRep_Tool::Degenerated(e) || BRep_Tool::IsClosed(e, p.face)) return false;
    double a, b;
    const Handle(Geom2d_Curve) c = BRep_Tool::CurveOnSurface(e, p.face, a, b);
    if (c.IsNull() || !(b > a)) return false;
    gp_Pnt2d at[5];
    for (int i = 0; i < 5; ++i) at[i] = c->Value(a + (b - a) * i / 4);
    auto stays = [&](bool u, double value, double slack) {
      for (auto& q : at)
        if (std::fabs((u ? q.X() : q.Y()) - value) > slack) return false;
      return true;
    };
    const int k = stays(false, p.v0, ev) ? 0 : stays(true, p.u1, eu) ? 1 : stays(false, p.v1, ev) ? 2 : stays(true, p.u0, eu) ? 3 : -1;
    if (k < 0 || p.side[k].edge) return false;
    const bool alongU = k == 0 || k == 2;
    // from one corner to the other, and never back
    const double lo = alongU ? p.u0 : p.v0, hi = alongU ? p.u1 : p.v1, slack = alongU ? eu : ev;
    auto along = [&](int i) { return alongU ? at[i].X() : at[i].Y(); };
    const bool up = along(4) > along(0);
    if (std::fabs(std::min(along(0), along(4)) - lo) > slack || std::fabs(std::max(along(0), along(4)) - hi) > slack) return false;
    for (int i = 1; i < 5; ++i)
      if ((along(i) > along(i - 1)) != up) return false;
    p.side[k] = {edges.FindIndex(e), c, a, b, alongU};
    if (!p.side[k].edge) return false;
  }
  return count == 4;
}

// Between the corners of a triangle the light blends their normals; it may miss the surface's own by this much.
constexpr double kMiss = 3.14159265358979323846 / 180;
constexpr int kLooks = 24;   // steps along a side at which the turn is looked at closely

// The steps each way that keep the blend that close. With N steps it misses by about c kLooks^2 / (8 N^2), where c is
// the largest second difference of the unit normals kLooks steps apart: large where the turn is bunched up.
std::pair<int, int> bunched(const Patch& p) {
  std::vector<gp_Vec> normal(std::size_t(kLooks + 1) * (kLooks + 1));
  for (int j = 0; j <= kLooks; ++j)
    for (int i = 0; i <= kLooks; ++i) {
      gp_Pnt q;
      gp_Vec du, dv;
      // a hair in from the sides, where a patch may have no normal of its own
      p.surface->D1(p.u0 + (p.u1 - p.u0) * std::clamp(double(i) / kLooks, .005, .995), p.v0 + (p.v1 - p.v0) * std::clamp(double(j) / kLooks, .005, .995), q, du, dv);
      gp_Vec n = du.Crossed(dv);
      if (n.Magnitude() > gp::Resolution()) n.Normalize();
      else n = gp_Vec(0, 0, 0);
      normal[std::size_t(j * (kLooks + 1) + i)] = n;
    }
  double cu = 0, cv = 0;
  for (int j = 0; j <= kLooks; ++j)
    for (int i = 1; i < kLooks; ++i) {
      auto look = [&](double& c, const gp_Vec& a, const gp_Vec& b, const gp_Vec& d) {
        if (a.SquareMagnitude() > 0 && b.SquareMagnitude() > 0 && d.SquareMagnitude() > 0) c = std::max(c, (a + d - b * 2).Magnitude());
      };
      auto at = [&](int x, int y) -> const gp_Vec& { return normal[std::size_t(y * (kLooks + 1) + x)]; };
      look(cu, at(i - 1, j), at(i, j), at(i + 1, j));
      look(cv, at(j, i - 1), at(j, i), at(j, i + 1));
    }
  auto steps = [](double c) { return int(std::ceil(kLooks * std::sqrt(c / (8 * kMiss)))); };
  return {steps(cu), steps(cv)};
}

// Divisions that follow how far the surface turns, each way: all of it, and where it is bunched up.
void divide(Patch& p) {
  constexpr int n = 5;
  gp_Vec normal[n][n];
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < n; ++i) {
      gp_Pnt q;
      gp_Vec du, dv;
      p.surface->D1(p.u0 + (p.u1 - p.u0) * (i + (i == 0) * .02 - (i == n - 1) * .02) / (n - 1), p.v0 + (p.v1 - p.v0) * (j + (j == 0) * .02 - (j == n - 1) * .02) / (n - 1), q, du, dv);
      normal[j][i] = du.Crossed(dv);
    }
  auto turn = [](const gp_Vec& a, const gp_Vec& b) { return a.Magnitude() > gp::Resolution() && b.Magnitude() > gp::Resolution() ? a.Angle(b) : 0.0; };
  double u = 0, v = 0;
  for (int j = 0; j < n; ++j) {
    double a = 0, b = 0;
    for (int i = 0; i + 1 < n; ++i) a += turn(normal[j][i], normal[j][i + 1]), b += turn(normal[i][j], normal[i + 1][j]);
    u = std::max(u, a), v = std::max(v, b);
  }
  const auto [bu, bv] = bunched(p);
  p.nu = std::clamp(std::max(int(std::ceil(u / kStep)), bu), kFew, kMany), p.nv = std::clamp(std::max(int(std::ceil(v / kStep)), bv), kFew, kMany);
}

// Where along an edge its pcurve reaches the value.
double reach(const Patch::Side& s, double value) {
  auto at = [&](double t) {
    const gp_Pnt2d q = s.on->Value(t);
    return s.alongU ? q.X() : q.Y();
  };
  double lo = s.first, hi = s.last;
  const bool up = at(hi) > at(lo);
  for (int i = 0; i < 40; ++i) {
    const double mid = (lo + hi) / 2;
    ((at(mid) < value) == up ? lo : hi) = mid;
  }
  return (lo + hi) / 2;
}

// The triangles of one patch, whose sides are divided as `along` says (by the edges' parameters).
void make(Patch& p, const std::vector<std::vector<double>>& along, double deflection) {
  std::vector<gp_Pnt2d> uv;
  auto node = [&](double u, double v) {
    uv.emplace_back(u, v);
    return int(uv.size());   // from 1
  };
  const int corner[4] = {node(p.u0, p.v0), node(p.u1, p.v0), node(p.u1, p.v1), node(p.u0, p.v1)};
  // the chain of each side, from its lower value to its higher
  std::vector<int> chain[4];
  for (int k = 0; k < 4; ++k) {
    const auto& s = p.side[k];
    const auto& t = along[std::size_t(s.edge - 1)];
    const int from = corner[k == 0 ? 0 : k == 1 ? 1 : k == 2 ? 3 : 0], to = corner[k == 0 ? 1 : k == 1 ? 2 : k == 2 ? 2 : 3];
    const gp_Pnt2d a = s.on->Value(s.first), b = s.on->Value(s.last);
    const bool up = s.alongU ? b.X() > a.X() : b.Y() > a.Y();
    std::vector<int> inOrder;
    inOrder.push_back(up ? from : to);
    for (std::size_t i = 1; i + 1 < t.size(); ++i) {
      const gp_Pnt2d q = s.on->Value(t[i]);
      inOrder.push_back(s.alongU ? node(q.X(), k == 0 ? p.v0 : p.v1) : node(k == 1 ? p.u1 : p.u0, q.Y()));
    }
    inOrder.push_back(up ? to : from);
    p.border[k] = inOrder;
    if (!up) std::reverse(inOrder.begin(), inOrder.end());
    chain[k] = std::move(inOrder);
  }
  const int nu = p.nu, nv = p.nv;
  const int first = int(uv.size()) + 1;
  for (int j = 1; j < nv; ++j)
    for (int i = 1; i < nu; ++i) node(p.u0 + (p.u1 - p.u0) * i / nu, p.v0 + (p.v1 - p.v0) * j / nv);
  auto inner = [&](int i, int j) { return first + (j - 1) * (nu - 1) + (i - 1); };
  std::vector<Poly_Triangle> tris;
  auto add = [&](int a, int b, int c) {
    const gp_XY d = uv[std::size_t(b - 1)].XY() - uv[std::size_t(a - 1)].XY(), e = uv[std::size_t(c - 1)].XY() - uv[std::size_t(a - 1)].XY();
    if (d.Crossed(e) < 0) std::swap(b, c);
    tris.emplace_back(a, b, c);
  };
  // Each square is cut along the diagonal whose ends face more alike: that one runs along a ridge crossing the
  // patch aslant, where the other would cut across it and be seen as a sawtooth.
  std::vector<gp_Vec> normal(uv.size());
  std::vector<gp_Pnt> point(uv.size());
  for (std::size_t i = 0; i < uv.size(); ++i) {
    gp_Vec du, dv;
    p.surface->D1(uv[i].X(), uv[i].Y(), point[i], du, dv);
    gp_Vec n = du.Crossed(dv);
    if (n.Magnitude() > gp::Resolution()) n.Normalize();
    normal[i] = n;
  }
  auto alike = [&](int a, int b) { return normal[std::size_t(a - 1)].Dot(normal[std::size_t(b - 1)]); };
  for (int j = 1; j + 1 < nv; ++j)
    for (int i = 1; i + 1 < nu; ++i) {
      const int a = inner(i, j), b = inner(i + 1, j), c = inner(i + 1, j + 1), d = inner(i, j + 1);
      if (alike(a, c) >= alike(b, d)) add(a, b, c), add(a, c, d);
      else add(a, b, d), add(b, c, d);
    }
  // Between each side and the row next to it: whichever is behind takes the next step.
  for (int k = 0; k < 4; ++k) {
    const bool alongU = k == 0 || k == 2;
    std::vector<int> row;
    for (int i = 1; i < (alongU ? nu : nv); ++i) row.push_back(alongU ? inner(i, k == 0 ? 1 : nv - 1) : inner(k == 1 ? nu - 1 : 1, i));
    const auto& out = chain[k];
    auto where = [&](int n) {
      const gp_Pnt2d& q = uv[std::size_t(n - 1)];
      return alongU ? (q.X() - p.u0) / (p.u1 - p.u0) : (q.Y() - p.v0) / (p.v1 - p.v0);
    };
    std::size_t a = 0, b = 0;
    while (a + 1 < out.size() || b + 1 < row.size()) {
      bool side = b + 1 >= row.size();  // take the step along the side, not along the row
      if (!side && a + 1 < out.size()) {
        const double ahead = where(out[a]) + where(out[a + 1]) - where(row[b]) - where(row[b + 1]);
        // where both steps are as good by length, the same choice of diagonal as above
        side = std::fabs(ahead) < .7 / (alongU ? nu : nv) + .7 / double(out.size()) ? alike(out[a + 1], row[b]) >= alike(out[a], row[b + 1]) : ahead <= 0;
      }
      if (side) add(out[a], out[a + 1], row[b]), ++a;
      else add(out[a], row[b + 1], row[b]), ++b;
    }
  }
  p.made = new Poly_Triangulation(int(uv.size()), int(tris.size()), true);
  for (int i = 0; i < int(uv.size()); ++i) {
    p.made->SetUVNode(i + 1, uv[std::size_t(i)]);
    p.made->SetNode(i + 1, point[std::size_t(i)].Transformed(p.place));
  }
  for (int i = 0; i < int(tris.size()); ++i) p.made->SetTriangle(i + 1, tris[std::size_t(i)]);
  p.made->Deflection(deflection);
}

// Gives every such face that has no triangles yet its grid; the mesher then keeps them and matches the faces beside.
// Faces that have triangles are the mesher's to keep or make anew, as ever.
void faces(const TopoDS_Shape& shape, double deflection) {
  TopTools_IndexedMapOfShape all, edges;
  TopExp::MapShapes(shape, TopAbs_FACE, all);
  TopExp::MapShapes(shape, TopAbs_EDGE, edges);
  std::vector<std::vector<double>> along(std::size_t(edges.Extent()));
  std::vector<int> count(std::size_t(edges.Extent()), 0);
  std::vector<Patch> patch;
  for (int i = 1; i <= all.Extent(); ++i) {
    const TopoDS_Face& face = TopoDS::Face(all(i));
    TopLoc_Location loc;
    if (const Handle(Poly_Triangulation) t = BRep_Tool::Triangulation(face, loc); !t.IsNull()) {
      // faces beside it take their points from it
      for (TopExp_Explorer x(face, TopAbs_EDGE); x.More(); x.Next()) {
        const TopoDS_Edge e = TopoDS::Edge(x.Current());
        const Handle(Poly_PolygonOnTriangulation) on = BRep_Tool::PolygonOnTriangulation(e, t, loc);
        const int n = edges.FindIndex(e);
        if (n && !on.IsNull() && on->HasParameters() && on->NbNodes() > 1) {
          auto& to = along[std::size_t(n - 1)];
          to.clear();
          for (int k = 1; k <= on->NbNodes(); ++k) to.push_back(on->Parameter(k));
        }
      }
      continue;
    }
    Patch p;
    p.face = face;
    try {
      if (read(p, edges)) patch.push_back(std::move(p));
    } catch (const Standard_Failure&) {
    }
  }
  if (patch.empty()) return;
  work::check();
  OSD_Parallel::For(0, int(patch.size()), [&](int i) { divide(patch[std::size_t(i)]); });
  for (auto& p : patch)
    for (int k = 0; k < 4; ++k) {
      int& n = count[std::size_t(p.side[k].edge - 1)];
      n = std::max(n, p.side[k].alongU ? p.nu : p.nv);
    }
  for (auto& p : patch)
    for (auto& s : p.side) {
      auto& t = along[std::size_t(s.edge - 1)];
      if (!t.empty()) continue;
      const int n = count[std::size_t(s.edge - 1)];
      const double lo = s.alongU ? p.u0 : p.v0, hi = s.alongU ? p.u1 : p.v1;
      for (int i = 1; i < n; ++i) t.push_back(reach(s, lo + (hi - lo) * i / n));
      std::sort(t.begin(), t.end());
      t.insert(t.begin(), s.first), t.push_back(s.last);
    }
  work::check();
  OSD_Parallel::For(0, int(patch.size()), [&](int i) { make(patch[std::size_t(i)], along, deflection); });
  BRep_Builder build;
  for (auto& p : patch) {
    build.UpdateFace(p.face, p.made);
    for (int k = 0; k < 4; ++k) {
      const auto& t = along[std::size_t(p.side[k].edge - 1)];
      TColStd_Array1OfInteger nodes(1, int(p.border[k].size()));
      TColStd_Array1OfReal at(1, int(t.size()));
      for (int i = 0; i < int(t.size()); ++i) nodes(i + 1) = p.border[k][std::size_t(i)], at(i + 1) = t[std::size_t(i)];
      Handle(Poly_PolygonOnTriangulation) on = new Poly_PolygonOnTriangulation(nodes, at);
      on->Deflection(deflection);
      build.UpdateEdge(TopoDS::Edge(edges(p.side[k].edge)), on, p.made, p.face.Location());
    }
  }
}

}  // namespace grid

void meshFaces(const TopoDS_Shape& shape, double linear, double angular, double inside = 0) {
  if (inside > 0) grid::faces(shape, linear);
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

namespace {
// The other side of every face out.
void turnOver(DisplayMesh& m) {
  for (float& n : m.normals) n = -n;
  for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3) std::swap(m.indices[t + 1], m.indices[t + 2]);
}
}  // namespace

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

// ---- shapes kept as numbers

DisplayMesh tessellate(const Shape& shape, const TessellationOptions& opt) {
  if (const flat::Solid* n = shape.flat(); n && !opt.isocurves && !opt.fine) {
    DisplayMesh m = n->mesh();
    if (!m.indices.empty()) {
      if (shape.Orientation() == TopAbs_REVERSED) turnOver(m);
      return shape.Location().IsIdentity() ? m : moved(m, shape.Location().Transformation());
    }
  }
  return tessellate(shape.fresh(), opt);
}

void addFaces(DisplayMesh& m, const Shape& shape, const TessellationOptions& opt, std::size_t triangles) {
  if (!shape.flat()) return addFaces(m, shape.get(), opt, triangles);
  DisplayMesh all = tessellate(shape, opt);
  m.positions = std::move(all.positions), m.normals = std::move(all.normals);
  m.indices = std::move(all.indices), m.triangleFace = std::move(all.triangleFace);
}

bool isRound(const Shape& shape) { return !shape.flat() && isRound(shape.get()); }

void meshForDisplay(const Shape& shape, const TessellationOptions& opt) {
  if (!shape.flat()) meshForDisplay(shape.get(), opt);
}

}  // namespace ak
