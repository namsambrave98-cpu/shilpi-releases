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
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>

#include <algorithm>
#include <cmath>

namespace ak {

namespace {

void pushRel(std::vector<float>& v, const gp_Pnt& p, const Vec3& o) {
  v.push_back(float(p.X() - o.x));
  v.push_back(float(p.Y() - o.y));
  v.push_back(float(p.Z() - o.z));
}

// A polygon mesh as it is: every face with corners of its own (picking tells faces apart by them).
DisplayMesh showMesh(const Mesh& s, const mesh::Topology& t) {
  DisplayMesh m;
  m.box = mesh::box(s);
  m.origin = m.box.valid() ? m.box.center() : Vec3{};
  const auto n = mesh::normals(s);
  std::vector<int> from;
  const auto tris = mesh::triangles(s, &from);
  m.positions.reserve(s.f.size() * 12), m.normals.reserve(s.f.size() * 12), m.indices.reserve(tris.size() * 3);
  std::size_t k = 0;
  for (std::size_t fi = 0; fi < s.f.size(); ++fi) {
    const auto& f = s.f[fi];
    const std::uint32_t base = std::uint32_t(m.positions.size() / 3);
    for (int i = 0; i < f.size(); ++i) {
      const Vec3 &p = s.v[f[i]], &q = n[f[i]];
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
  for (std::size_t e = 0; wired && e < t.edges.size(); ++e) {
    const auto& E = t.edges[e];
    if (E.uses.size() == 2 && group[E.uses[0][0]] >= 0 && group[E.uses[0][0]] == group[E.uses[1][0]]) continue;
    const Vec3 &a = s.v[t.first[E.a]], &b = s.v[t.first[E.b]];
    pushRel(m.edgePoints, gp_Pnt(a.x, a.y, a.z), m.origin), pushRel(m.edgePoints, gp_Pnt(b.x, b.y, b.z), m.origin);
    m.segmentEdge.push_back(std::uint32_t(e + 1));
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
    faces = f, edges = e;
    auto all = [](auto& to, auto& from) { to.insert(to.end(), from.begin(), from.end()); };
    all(m.edgePolylines, p.edgePolylines), all(m.vertices, p.vertices), all(m.edgeMidpoints, p.edgeMidpoints);
    all(m.meshVertices, p.meshVertices), all(m.arcCenters, p.arcCenters);
  }
  return m;
}

namespace {
void meshFaces(const TopoDS_Shape& shape, double linear, double angular) {
  IMeshTools_Parameters p;
  p.Deflection = linear, p.Angle = angular, p.Relative = false, p.InParallel = true;
  BRepMesh_IncrementalMesh mesher(shape, p, work::Progress().range());
  work::check();  // a stopped mesher leaves faces out
}
double deflectionFor(const BBox& box, const TessellationOptions& opt) {
  return opt.linearDeflection > 0 ? opt.linearDeflection : std::clamp(std::max(box.diagonal(), 1e-6) * opt.relativeQuality, 1e-5, 50.0);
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

void meshForDisplay(const TopoDS_Shape& shape, const TessellationOptions& opt) {
  if (shape.IsNull() || mesh::of(shape)) return;
  if (auto parts = mesh::mixed(shape); !parts.empty()) {
    for (auto& p : parts) meshForDisplay(p, opt);
    return;
  }
  if (!TopExp_Explorer(shape, TopAbs_FACE).More()) return;
  meshFaces(shape, deflectionFor(geom::boundingBox(shape), opt), opt.angularDeflectionDeg * 3.14159265358979323846 / 180.0);
}

DisplayMesh tessellate(const TopoDS_Shape& shape, const TessellationOptions& opt) {
  DisplayMesh m;
  if (shape.IsNull()) return m;
  if (auto poly = mesh::of(shape)) return showMesh(*poly, *mesh::topologyOf(shape));
  if (auto parts = mesh::mixed(shape); !parts.empty()) {
    std::vector<DisplayMesh> all;
    for (auto& p : parts) all.push_back(tessellate(p, opt));
    return together(all);
  }
  m.box = geom::boundingBox(shape);
  m.origin = m.box.valid() ? m.box.center() : Vec3{};
  double lin = deflectionFor(m.box, opt);
  double ang = opt.angularDeflectionDeg * 3.14159265358979323846 / 180.0;

  TopTools_IndexedMapOfShape faces, edges, verts;
  TopExp::MapShapes(shape, TopAbs_FACE, faces);
  TopExp::MapShapes(shape, TopAbs_EDGE, edges);
  TopExp::MapShapes(shape, TopAbs_VERTEX, verts);

  if (faces.Extent() > 0) meshFaces(shape, lin, ang);
  // Edges are what is picked and snapped to: never coarser than usual, however rough the faces are.
  const TessellationOptions usual;
  const double edgeLin = std::min(lin, deflectionFor(m.box, usual));
  const double edgeAng = std::min(ang, usual.angularDeflectionDeg * 3.14159265358979323846 / 180.0);

  // ---- faces
  for (int fi = 1; fi <= faces.Extent(); ++fi) {
    const TopoDS_Face& face = TopoDS::Face(faces(fi));
    TopLoc_Location loc;
    Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(face, loc);
    if (tri.IsNull()) continue;
    gp_Trsf tr = loc.Transformation();
    bool reversed = face.Orientation() == TopAbs_REVERSED;
    if (!tri->HasNormals()) tri->ComputeNormals();
    std::uint32_t base = std::uint32_t(m.positions.size() / 3);
    for (int i = 1; i <= tri->NbNodes(); ++i) {
      gp_Pnt p = tri->Node(i).Transformed(tr);
      pushRel(m.positions, p, m.origin);
      gp_Dir n = tri->Normal(i);
      n.Transform(tr);
      if (reversed) n.Reverse();
      m.normals.push_back(float(n.X()));
      m.normals.push_back(float(n.Y()));
      m.normals.push_back(float(n.Z()));
    }
    for (int i = 1; i <= tri->NbTriangles(); ++i) {
      int a, b, c;
      tri->Triangle(i).Get(a, b, c);
      if (reversed) std::swap(b, c);
      m.indices.push_back(base + a - 1);
      m.indices.push_back(base + b - 1);
      m.indices.push_back(base + c - 1);
      m.triangleFace.push_back(std::uint32_t(fi));
    }
  }

  // ---- edges, sampled by deflection so curves look smooth at any zoom
  for (int ei = 1; ei <= edges.Extent(); ++ei) {
    const TopoDS_Edge& e = TopoDS::Edge(edges(ei));
    if (BRep_Tool::Degenerated(e)) continue;
    std::vector<Vec3> poly;
    try {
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
