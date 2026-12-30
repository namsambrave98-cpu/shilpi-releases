// SubD surfaces: see subd.hpp. The surface is worked out by subdividing the cage a few times,
// moving the points to where they end up in the limit, and fitting cubic patches to them. Where
// the cage is regular the limit surface is a cubic patch, so there the fit is exact.
#include <akriti/subd.hpp>

#include "command_helpers.hpp"

#include <akriti/document.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>
#include <akriti/naming.hpp>

#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom2d_Line.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_Plane.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_Array1OfPnt2d.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace ak::subd {

namespace {
using std::size_t;
size_t S(int i) { return size_t(i); }
}  // namespace

Net::Net(const SubD& s) : faceEdges(s.f.size()), vertexEdges(s.v.size()), vertexFaces(s.v.size()) {
  for (size_t i = 0; i < s.f.size(); ++i) {
    const auto& f = s.f[i];
    for (size_t k = 0; k < f.size(); ++k) {
      const Key e = key(f[k], f[(k + 1) % f.size()]);
      auto [it, fresh] = byEnds.try_emplace(e, int(edges.size()));
      if (fresh) {
        edges.push_back({e.first, e.second}), edgeFaces.emplace_back();
        vertexEdges[S(e.first)].push_back(it->second);
        if (e.second != e.first) vertexEdges[S(e.second)].push_back(it->second);
      }
      edgeFaces[S(it->second)].push_back(int(i));
      faceEdges[i].push_back(it->second);
      vertexFaces[S(f[k])].push_back(int(i));
    }
  }
}
int Net::edge(int a, int b) const {
  const auto it = byEnds.find(key(a, b));
  return it == byEnds.end() ? -1 : it->second;
}

// ---- subdividing -----------------------------------------------------------------------------------

namespace {
struct Sharp {
  std::vector<double> edge;                 // how sharp: kSharp for open and fully creased, 0 smooth
  std::vector<int> count;                   // sharp edges at each point
  std::vector<std::array<int, 2>> ends;     // the points at the far ends of the first two
  std::vector<char> fixed;                  // corners
};
Sharp sharpOf(const SubD& s, const Net& n) {
  Sharp q;
  q.edge.assign(n.edges.size(), 0), q.count.assign(s.v.size(), 0), q.ends.assign(s.v.size(), {-1, -1}), q.fixed.assign(s.v.size(), 0);
  for (size_t e = 0; e < n.edges.size(); ++e) {
    const auto [a, b] = n.edges[e];
    const double h = n.edgeFaces[e].size() != 2 ? kSharp : sharpness(s.crease, {a, b});
    if (h <= 0) continue;
    q.edge[e] = h;
    for (auto [p, o] : {std::pair{a, b}, {b, a}}) {
      if (q.count[S(p)] < 2) q.ends[S(p)][S(q.count[S(p)])] = o;
      ++q.count[S(p)];
    }
  }
  for (size_t i = 0; i < s.v.size(); ++i) q.fixed[i] = q.count[i] > 2 || s.corner.count(int(i));
  return q;
}

// One step. The new points: the old ones, one for each edge, one for each face. Child k of a
// face has the corners: corner k, middle of side k, middle of the face, middle of the side before.
SubD step(const SubD& s, const Net& n, const Sharp& q) {
  SubD r;
  const size_t nv = s.v.size(), ne = n.edges.size(), nf = s.f.size();
  r.v.resize(nv + ne + nf);
  for (size_t i = 0; i < nf; ++i) {
    Vec3 c;
    for (int k : s.f[i]) c += s.v[S(k)];
    r.v[nv + ne + i] = c / double(s.f[i].size());
  }
  for (size_t e = 0; e < ne; ++e) {
    const Vec3 a = s.v[S(n.edges[e][0])], b = s.v[S(n.edges[e][1])];
    const double h = std::min(q.edge[e], 1.0);   // a soft edge under 1 lies part of the way
    const Vec3 mid = (a + b) * 0.5;
    r.v[nv + e] = h >= 1 ? mid : (a + b + r.v[nv + ne + S(n.edgeFaces[e][0])] + r.v[nv + ne + S(n.edgeFaces[e][1])]) * (0.25 * (1 - h)) + mid * h;
  }
  for (size_t i = 0; i < nv; ++i) {
    const auto& es = n.vertexEdges[i];
    const Vec3 p = s.v[i];
    if (es.empty() || s.corner.count(int(i))) {
      r.v[i] = p;
      continue;
    }
    // Where the point goes with this many sharp edges at it, the far ends of the first two being `ends`.
    auto rule = [&](int count, const std::array<int, 2>& ends) -> Vec3 {
      if (count > 2) return p;
      if (count == 2) return (p * 6 + s.v[S(ends[0])] + s.v[S(ends[1])]) / 8;
      Vec3 f, m;
      for (int k : n.vertexFaces[i]) f += r.v[nv + ne + S(k)];
      for (int k : es) m += (s.v[S(n.edges[S(k)][0])] + s.v[S(n.edges[S(k)][1])]) * 0.5;
      const double c = double(es.size());
      return (f / double(n.vertexFaces[i].size()) + m * (2 / c) + p * (c - 3)) / c;
    };
    // Soft edges that run out in this step: the point goes part of the way between before and after.
    int later = 0, ending = 0;
    std::array<int, 2> laterEnds{-1, -1};
    double share = 0;
    for (int k : es) {
      const double h = q.edge[S(k)];
      if (h <= 0) continue;
      if (h < kSharp && h <= 1) {
        ++ending, share += h;
        continue;
      }
      if (later < 2) laterEnds[S(later)] = n.edges[S(k)][0] == int(i) ? n.edges[S(k)][1] : n.edges[S(k)][0];
      ++later;
    }
    r.v[i] = rule(q.count[i], q.ends[i]);
    if (ending) {
      const double w = share / ending;
      r.v[i] = r.v[i] * w + rule(later, laterEnds) * (1 - w);
    }
  }
  r.f.reserve(nf * 4);
  for (size_t i = 0; i < nf; ++i) {
    const auto& f = s.f[i];
    const size_t m = f.size();
    for (size_t k = 0; k < m; ++k)
      r.f.push_back({f[k], int(nv) + n.faceEdges[i][k], int(nv + ne + i), int(nv) + n.faceEdges[i][(k + m - 1) % m]});
  }
  for (size_t e = 0; e < ne; ++e) {
    if (n.edgeFaces[e].size() != 2 || q.edge[e] <= 0) continue;
    const double h = q.edge[e] >= kSharp ? kSharp : q.edge[e] - 1;   // a soft edge loses one with each step
    if (h > 0)
      for (int v : n.edges[e]) r.crease[key(v, int(nv + e))] = h;
  }
  r.corner = s.corner;
  return r;
}

// The number of times a cage was asked to be subdivided with a grid over each first patch.
struct Limit {
  std::vector<Vec3> at, normal;
};
Limit limitOf(const SubD& s, const Net& n, const Sharp& q, bool normals) {
  Limit r;
  r.at.resize(s.v.size());
  if (normals) r.normal.resize(s.v.size());
  auto across = [&](const std::vector<int>& f, int v) {   // the corner opposite in a four-sided face
    for (size_t k = 0; k < 4; ++k)
      if (f[k] == v) return f[(k + 2) % 4];
    return v;
  };
  for (size_t i = 0; i < s.v.size(); ++i) {
    const auto& es = n.vertexEdges[i];
    const Vec3 p = s.v[i];
    if (q.fixed[i] || es.empty()) {
      r.at[i] = p;
    } else if (q.count[i] == 2) {
      r.at[i] = (p * 4 + s.v[S(q.ends[i][0])] + s.v[S(q.ends[i][1])]) / 6;
    } else {
      Vec3 e, f;
      for (int k : es) e += s.v[S(n.edges[S(k)][0] == int(i) ? n.edges[S(k)][1] : n.edges[S(k)][0])];
      for (int k : n.vertexFaces[i]) f += s.v[S(across(s.f[S(k)], int(i)))];
      const double c = double(es.size());
      r.at[i] = (p * (c * c) + e * 4 + f) / (c * (c + 5));
    }
  }
  if (normals)
    for (size_t i = 0; i < s.f.size(); ++i) {
      const auto& f = s.f[i];
      const Vec3 d = (r.at[S(f[2])] - r.at[S(f[0])]).cross(r.at[S(f[3])] - r.at[S(f[1])]);
      for (int k : f) r.normal[S(k)] += d;
    }
  for (auto& d : r.normal)
    if (d.length() > 1e-300) d = d.normalized();
  return r;
}
}  // namespace

SubD refined(const SubD& s, int times) {
  SubD r = s;
  for (int i = 0; i < times; ++i) {
    const Net n(r);
    SubD q = step(r, n, sharpOf(r, n));
    q.mirror = s.mirror, q.around = s.around, q.turns = s.turns, q.flat = s.flat;
    r = std::move(q);
  }
  return r;
}

std::vector<Vec3> onSurface(const SubD& s, std::vector<Vec3>* normals) {
  // Any cage has four-sided faces after one step, and its own points come first. Soft creases
  // have to run out before the places on the surface can be read off.
  int times = normals ? 2 : 1;
  for (auto& [k, h] : s.crease)
    if (h < kSharp) times = std::max(times, int(std::ceil(h)));
  const SubD r = refined(s, times);
  const Net n(r);
  auto l = limitOf(r, n, sharpOf(r, n), normals != nullptr);
  l.at.resize(s.v.size());
  if (normals) l.normal.resize(s.v.size()), *normals = std::move(l.normal);
  return l.at;
}

SubD through(SubD s, const std::vector<Vec3>& points) {
  if (points.size() != s.v.size()) throw GeometryError("as many points as the cage has are needed");
  double size = 0;
  for (auto& p : points) size = std::max(size, (p - points[0]).length());
  std::vector<Vec3> before = s.v;
  double last = 1e300;
  for (int i = 0; i < 400; ++i) {
    const auto at = onSurface(s);
    double worst = 0;
    std::vector<Vec3> next = s.v;
    // A little of the last move is kept: it gets there in far fewer steps.
    for (size_t k = 0; k < next.size(); ++k) {
      const Vec3 d = points[k] - at[k];
      worst = std::max(worst, d.length());
      next[k] = s.v[k] + d * 1.5 + (s.v[k] - before[k]) * (worst < last ? 0.45 : 0);
    }
    if (worst < size * 1e-10 + 1e-12) break;
    if (i > 40 && worst > last * 4) break;
    before = std::move(s.v), s.v = std::move(next), last = worst;
  }
  return s;
}

// ---- cubic patches --------------------------------------------------------------------------------------

namespace {
constexpr int kLevel = 4, kN = 1 << kLevel;       // each four-sided face is sampled 17 x 17

// A uniform cubic spline over [0, 1] with `spans` pieces, clamped at the ends.
struct Spline {
  int spans, poles, samples;
  std::vector<double> basis;                       // samples x poles
  std::vector<double> solve;                       // (poles - 2) x samples: inner poles from samples less the ends' part
  double at(int s, int p) const { return basis[S(s * poles + p)]; }
};
std::vector<double> basisAt(int spans, double t) {
  const int poles = spans + 3;
  auto knot = [&](int i) { return std::clamp(double(i - 3) / spans, 0.0, 1.0); };
  std::vector<double> b(S(poles + 3), 0);
  int k = std::min(int(t * spans), spans - 1) + 3;
  b[S(k)] = 1;
  for (int d = 1; d <= 3; ++d)
    for (int i = k - d; i <= k; ++i) {
      const double l = knot(i + d) - knot(i), r = knot(i + d + 1) - knot(i + 1);
      b[S(i)] = (l > 0 ? (t - knot(i)) / l * b[S(i)] : 0) + (r > 0 ? (knot(i + d + 1) - t) / r * b[S(i + 1)] : 0);
    }
  b.resize(S(poles));
  return b;
}
const Spline& spline(int spans, int samples) {
  static const std::vector<Spline> all = [] {
    std::vector<Spline> out;
    for (auto [sp, n] : {std::pair{1, kN + 1}, {4, kN + 1}, {1, kN / 2 + 1}, {2, kN / 2 + 1}}) {
      Spline q;
      q.spans = sp, q.poles = sp + 3, q.samples = n;
      for (int i = 0; i < n; ++i) {
        const auto b = basisAt(sp, double(i) / (n - 1));
        q.basis.insert(q.basis.end(), b.begin(), b.end());
      }
      // Least squares for the poles between the ends.
      const int m = q.poles - 2;
      std::vector<double> a(S(m * (m + n)), 0);    // [N | B^T]
      auto A = [&](int i, int j) -> double& { return a[S(i * (m + n) + j)]; };
      for (int i = 0; i < m; ++i) {
        for (int j = 0; j < m; ++j)
          for (int s = 0; s < n; ++s) A(i, j) += q.at(s, i + 1) * q.at(s, j + 1);
        for (int s = 0; s < n; ++s) A(i, m + s) = q.at(s, i + 1);
      }
      for (int c = 0; c < m; ++c) {
        int p = c;
        for (int i = c; i < m; ++i)
          if (std::abs(A(i, c)) > std::abs(A(p, c))) p = i;
        for (int j = 0; j < m + n; ++j) std::swap(A(c, j), A(p, j));
        for (int i = 0; i < m; ++i) {
          if (i == c) continue;
          const double k = A(i, c) / A(c, c);
          for (int j = c; j < m + n; ++j) A(i, j) -= k * A(c, j);
        }
      }
      for (int i = 0; i < m; ++i)
        for (int s = 0; s < n; ++s) q.solve.push_back(A(i, m + s) / A(i, i));
      out.push_back(std::move(q));
    }
    return out;
  }();
  for (auto& q : all)
    if (q.spans == spans && q.samples == samples) return q;
  throw GeometryError("no such patch");
}
// Poles of a curve through its first and last sample and near the others. `error`: the furthest it stays off.
std::vector<Vec3> fit(const Spline& q, const std::vector<Vec3>& p, double* error = nullptr) {
  std::vector<Vec3> r(S(q.poles));
  r.front() = p.front(), r.back() = p.back();
  std::vector<Vec3> d(p);
  for (int s = 0; s < q.samples; ++s) d[S(s)] = p[S(s)] - r.front() * q.at(s, 0) - r.back() * q.at(s, q.poles - 1);
  for (int i = 1; i + 1 < q.poles; ++i)
    for (int s = 0; s < q.samples; ++s) r[S(i)] += d[S(s)] * q.solve[S((i - 1) * q.samples + s)];
  if (error)
    for (int s = 0; s < q.samples; ++s) {
      Vec3 a;
      for (int i = 0; i < q.poles; ++i) a += r[S(i)] * q.at(s, i);
      *error = std::max(*error, (a - p[S(s)]).length());
    }
  return r;
}
Vec3 value(const Spline& q, const std::vector<Vec3>& poles, int s) {
  Vec3 a;
  for (int i = 0; i < q.poles; ++i) a += poles[S(i)] * q.at(s, i);
  return a;
}

void knots(int spans, std::optional<TColStd_Array1OfReal>& k, std::optional<TColStd_Array1OfInteger>& m, double from = 0, double to = 1) {
  k.emplace(1, spans + 1), m.emplace(1, spans + 1);
  for (int i = 0; i <= spans; ++i) k->SetValue(i + 1, from + (to - from) * i / spans), m->SetValue(i + 1, i == 0 || i == spans ? 4 : 1);
}

using Grid = std::vector<int>;                     // (n + 1) x (n + 1) points of the finest cage, row by row

struct Side {                                      // an edge of the shape
  TopoDS_Edge edge;
  std::vector<Vec3> poles;                         // from its lower end
  int spans = 0;
  bool same(const std::vector<Vec3>& p) const { return p == poles; }
};

struct Maker {
  const SubD& cage;
  Net net;
  Sharp sharp;
  std::vector<Vec3> at;                            // limit places of the finest cage
  std::vector<Grid> grids;                         // of each first patch: a four-sided face, or a corner of another
  BRep_Builder b;
  std::vector<TopoDS_Vertex> verts, mids, centres; // of points, split edges, many-sided faces
  std::vector<char> split;                         // edges that touch a many-sided face
  std::vector<std::array<Side, 2>> sides;          // of each edge; the second when split
  std::vector<std::vector<Side>> spokes;           // of each many-sided face: from its middle to the middle of side k
  std::vector<std::pair<TopoDS_Face, int>> faces;
  std::vector<std::vector<Vec3>> curve;            // samples of each edge from its lower end
  double size = 1;

  explicit Maker(const SubD& s) : cage(s), net(s), sharp(sharpOf(s, net)) {}

  TopoDS_Vertex vertex(const Vec3& p) {
    TopoDS_Vertex q;
    b.MakeVertex(q, gp_Pnt(p.x, p.y, p.z), 1e-6);
    return q;
  }
  Side edge(const std::vector<Vec3>& poles, int spans, const TopoDS_Vertex& from, const TopoDS_Vertex& to) {
    Side s;
    s.poles = poles, s.spans = spans;
    TColgp_Array1OfPnt p(1, int(poles.size()));
    for (size_t i = 0; i < poles.size(); ++i) p.SetValue(int(i) + 1, gp_Pnt(poles[i].x, poles[i].y, poles[i].z));
    std::optional<TColStd_Array1OfReal> k;
    std::optional<TColStd_Array1OfInteger> m;
    knots(spans, k, m);
    Handle(Geom_BSplineCurve) c = new Geom_BSplineCurve(p, *k, *m, 3);
    b.MakeEdge(s.edge, c, 1e-6);
    b.Add(s.edge, from.Oriented(TopAbs_FORWARD)), b.Add(s.edge, to.Oriented(TopAbs_REVERSED));
    b.Range(s.edge, 0, 1);
    return s;
  }

  // One patch. `ring`: its edges in order round it with their direction; two for one side when split.
  struct Leg {
    Side* side;
    bool back;
    int along;                                     // 0..3
    double from, to;                               // part of that side, as it is gone along
  };
  void patch(const Grid& g, int n, int spans, const std::vector<Leg>& ring, int face) {
    const Spline& q = spline(spans, n + 1);
    const int np = q.poles;
    auto P = [&](int i, int j) { return at[S(g[S(j * (n + 1) + i)])]; };
    std::vector<Vec3> pole(S(np * np));
    auto Q = [&](int i, int j) -> Vec3& { return pole[S(j * np + i)]; };
    // The four sides, as the edges have them.
    std::array<std::vector<Vec3>, 4> rim;
    std::array<const Leg*, 4> whole{};
    for (auto& l : ring)
      if (l.to - l.from > 0.99) whole[S(l.along)] = &l;
    for (int s = 0; s < 4; ++s) {
      std::vector<Vec3> p;
      for (int k = 0; k <= n; ++k) p.push_back(s == 0 ? P(k, 0) : s == 1 ? P(n, k) : s == 2 ? P(k, n) : P(0, k));
      if (const Leg* l = whole[S(s)]) {
        const Spline& own = spline(l->side->spans, n + 1);
        const bool turn = l->back != (s > 1);   // the third and fourth side are gone along backwards
        for (int k = 0; k <= n; ++k) p[S(k)] = value(own, l->side->poles, turn ? n - k : k);
      }
      rim[S(s)] = fit(q, p);
    }
    for (int k = 0; k < np; ++k) Q(k, 0) = rim[0][S(k)], Q(np - 1, k) = rim[1][S(k)], Q(k, np - 1) = rim[2][S(k)], Q(0, k) = rim[3][S(k)];
    // Rows of samples to poles, then those along the other way, keeping the sides.
    std::vector<std::vector<Vec3>> rows(S(n + 1));
    for (int j = 0; j <= n; ++j) {
      std::vector<Vec3> p;
      for (int i = 0; i <= n; ++i) p.push_back(P(i, j));
      p.front() = value(q, rim[3], j), p.back() = value(q, rim[1], j);
      rows[S(j)] = fit(q, p);
    }
    for (int i = 1; i + 1 < np; ++i) {
      std::vector<Vec3> p;
      for (int j = 0; j <= n; ++j) p.push_back(rows[S(j)][S(i)]);
      p.front() = Q(i, 0), p.back() = Q(i, np - 1);
      // The ends are poles of the sides, not samples: the same thing, as the ends of a clamped spline.
      const auto c = fit(q, p);
      for (int j = 1; j + 1 < np; ++j) Q(i, j) = c[S(j)];
    }
    TColgp_Array2OfPnt a(1, np, 1, np);
    for (int i = 0; i < np; ++i)
      for (int j = 0; j < np; ++j) a.SetValue(i + 1, j + 1, gp_Pnt(Q(i, j).x, Q(i, j).y, Q(i, j).z));
    std::optional<TColStd_Array1OfReal> k;
    std::optional<TColStd_Array1OfInteger> m;
    knots(spans, k, m);
    Handle(Geom_BSplineSurface) surf = new Geom_BSplineSurface(a, *k, *k, *m, *m, 3, 3);
    TopoDS_Face f;
    b.MakeFace(f, surf, 1e-6);
    TopoDS_Wire w;
    b.MakeWire(w);
    static const gp_Pnt2d start[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    static const gp_Dir2d dir[4] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    for (auto& l : ring) {
      // The line in the patch that the edge follows from its own start.
      const gp_Pnt2d p0 = start[l.along].Translated(gp_Vec2d(dir[l.along]) * (l.back ? l.to : l.from));
      const gp_Dir2d d = l.back ? dir[l.along].Reversed() : dir[l.along];
      const double len = l.to - l.from;
      Handle(Geom2d_Curve) c;
      if (std::abs(len - 1) < 1e-12) {
        c = new Geom2d_Line(p0, d);
      } else {
        // Half a side: a line gone along at half the pace.
        TColgp_Array1OfPnt2d q2(1, 2);
        q2.SetValue(1, p0), q2.SetValue(2, p0.Translated(gp_Vec2d(d) * len));
        TColStd_Array1OfReal kk(1, 2);
        TColStd_Array1OfInteger mm(1, 2);
        kk.SetValue(1, 0), kk.SetValue(2, 1), mm.SetValue(1, 2), mm.SetValue(2, 2);
        c = new Geom2d_BSplineCurve(q2, kk, mm, 1);
      }
      b.UpdateEdge(l.side->edge, c, f, 1e-6);
      b.Range(l.side->edge, f, 0, 1);
      b.Add(w, l.side->edge.Oriented(l.back ? TopAbs_REVERSED : TopAbs_FORWARD));
    }
    w.Closed(true);
    b.Add(f, w);
    faces.push_back({f, face});
  }

  // The parts of an edge as gone along from `from`, for side `along` of a patch.
  void legs(std::vector<Leg>& ring, int e, int from, int along) {
    auto& s = sides[S(e)];
    const bool back = net.edges[S(e)][0] != from;
    if (!split[S(e)]) return void(ring.push_back({&s[0], back, along, 0, 1}));
    ring.push_back({&s[back ? 1 : 0], back, along, 0, 0.5}), ring.push_back({&s[back ? 0 : 1], back, along, 0.5, 1});
  }
  void run();
  TopoDS_Shape shape() const;
};

void Maker::run() {
  // The finest cage, and which of its points lie over each first patch.
  struct Quad {
    int patch;
    std::array<std::array<int, 2>, 4> c;           // where its corners lie in the patch's grid
  };
  SubD fine = step(cage, net, sharp);
  std::vector<Quad> quads;
  std::vector<int> patchOf;                        // first patch of each face
  {
    int patches = 0;
    for (auto& f : cage.f) {
      patchOf.push_back(patches);
      if (f.size() == 4) {
        static const int cx[4] = {0, kN, kN, 0}, cy[4] = {0, 0, kN, kN};
        const int h = kN / 2;
        for (int k = 0; k < 4; ++k) {
          const int a = (k + 1) % 4, z = (k + 3) % 4;
          quads.push_back({patches, {{{cx[k], cy[k]}, {(cx[k] + cx[a]) / 2, (cy[k] + cy[a]) / 2}, {h, h}, {(cx[k] + cx[z]) / 2, (cy[k] + cy[z]) / 2}}}});
        }
        ++patches;
      } else {
        const int n = kN / 2;
        for (size_t k = 0; k < f.size(); ++k) quads.push_back({patches++, {{{0, 0}, {n, 0}, {n, n}, {0, n}}}});
      }
    }
    grids.resize(S(patches));
    for (size_t i = 0; i < cage.f.size(); ++i) {
      const int n = cage.f[i].size() == 4 ? kN : kN / 2, many = cage.f[i].size() == 4 ? 1 : int(cage.f[i].size());
      for (int k = 0; k < many; ++k) grids[S(patchOf[i] + k)].assign(S((n + 1) * (n + 1)), -1);
    }
  }
  for (int l = 1; l < kLevel; ++l) {
    const Net n(fine);
    fine = step(fine, n, sharpOf(fine, n));
    std::vector<Quad> next;
    next.reserve(quads.size() * 4);
    for (auto& q : quads)
      for (size_t k = 0; k < 4; ++k) {
        auto mid = [&](size_t a, size_t c) { return std::array<int, 2>{(q.c[a][0] + q.c[c][0]) / 2, (q.c[a][1] + q.c[c][1]) / 2}; };
        next.push_back({q.patch, {{q.c[k], mid(k, (k + 1) % 4), mid(0, 2), mid(k, (k + 3) % 4)}}});
      }
    quads = std::move(next);
  }
  {
    const Net n(fine);
    at = limitOf(fine, n, sharpOf(fine, n), false).at;
  }
  std::vector<int> width(grids.size());
  for (size_t i = 0; i < grids.size(); ++i) width[i] = int(std::lround(std::sqrt(double(grids[i].size()))));
  for (size_t i = 0; i < quads.size(); ++i)
    for (size_t k = 0; k < 4; ++k) {
      const auto& q = quads[i];
      grids[S(q.patch)][S(q.c[k][1] * width[S(q.patch)] + q.c[k][0])] = fine.f[i][k];
    }
  BBox box;
  for (size_t i = 0; i < cage.v.size(); ++i)
    if (!net.vertexFaces[i].empty()) box.add(at[i]);
  size = std::max(box.diagonal(), 1e-9);

  for (size_t i = 0; i < cage.v.size(); ++i) verts.push_back(net.vertexFaces[i].empty() ? TopoDS_Vertex() : vertex(at[i]));
  split.assign(net.edges.size(), 0);
  for (size_t i = 0; i < cage.f.size(); ++i)
    if (cage.f[i].size() != 4)
      for (int e : net.faceEdges[i]) split[S(e)] = 1;
  // Samples of the edges, read off a face beside each.
  curve.resize(net.edges.size());
  mids.resize(net.edges.size());
  for (size_t i = 0; i < cage.f.size(); ++i) {
    const auto& f = cage.f[i];
    for (size_t k = 0; k < f.size(); ++k) {
      const int e = net.faceEdges[i][k];
      auto& c = curve[S(e)];
      if (!c.empty()) continue;
      if (f.size() == 4) {
        const auto& g = grids[S(patchOf[i])];
        for (int t = 0; t <= kN; ++t) c.push_back(at[S(g[S(k == 0 ? t : k == 1 ? t * (kN + 1) + kN : k == 2 ? kN * (kN + 1) + kN - t : (kN - t) * (kN + 1))])]);
      } else {
        const int h = kN / 2, w = h + 1;
        const auto &g = grids[S(patchOf[i]) + k], &g2 = grids[S(patchOf[i]) + (k + 1) % f.size()];
        for (int t = 0; t <= h; ++t) c.push_back(at[S(g[S(t)])]);
        for (int t = h - 1; t >= 0; --t) c.push_back(at[S(g2[S(t * w)])]);
      }
      if (net.edges[S(e)][0] != f[k]) std::reverse(c.begin(), c.end());
    }
  }
  sides.resize(net.edges.size());
  for (size_t e = 0; e < net.edges.size(); ++e) {
    const TopoDS_Vertex &a = verts[S(net.edges[e][0])], &z = verts[S(net.edges[e][1])];
    const auto poles = fit(spline(4, kN + 1), curve[e]);
    if (!split[e]) {
      double off = 0;
      const auto plain = fit(spline(1, kN + 1), curve[e], &off);
      sides[e][0] = off < size * 1e-10 ? edge(plain, 1, a, z) : edge(poles, 4, a, z);
      continue;
    }
    mids[e] = vertex(value(spline(4, kN + 1), poles, kN / 2));
    // Each half has its own samples on that same spline, which two pieces hold exactly.
    for (int h = 0; h < 2; ++h) {
      std::vector<Vec3> p;
      for (int t = 0; t <= kN / 2; ++t) p.push_back(value(spline(4, kN + 1), poles, h * kN / 2 + t));
      double off = 0;
      auto one = fit(spline(1, kN / 2 + 1), p, &off);
      const bool plain = off < size * 1e-10;
      sides[e][S(h)] = edge(plain ? one : fit(spline(2, kN / 2 + 1), p), plain ? 1 : 2, h ? mids[e] : a, h ? z : mids[e]);
    }
  }
  spokes.resize(cage.f.size()), centres.resize(cage.f.size());
  for (size_t i = 0; i < cage.f.size(); ++i) {
    const auto& f = cage.f[i];
    if (f.size() == 4) {
      const auto& g = grids[S(patchOf[i])];
      // One piece where that is exact.
      double off = 0;
      for (int j = 0; j <= kN; j += 2)
        for (int way = 0; way < 2; ++way) {
          std::vector<Vec3> p;
          for (int t = 0; t <= kN; ++t) p.push_back(at[S(g[S(way ? t * (kN + 1) + j : j * (kN + 1) + t)])]);
          fit(spline(1, kN + 1), p, &off);
        }
      std::vector<Leg> ring;
      bool plain = off < size * 1e-10;
      for (int k = 0; k < 4; ++k) legs(ring, net.faceEdges[i][S(k)], f[S(k)], k);
      patch(g, kN, plain ? 1 : 4, ring, int(i));
      continue;
    }
    const int h = kN / 2, w = h + 1;
    const size_t m = f.size();
    centres[i] = vertex(at[S(grids[S(patchOf[i])][S(h * w + h)])]);
    for (size_t k = 0; k < m; ++k) {
      const auto& g = grids[S(patchOf[i]) + k];
      std::vector<Vec3> p;
      for (int t = h; t >= 0; --t) p.push_back(at[S(g[S(t * w + h)])]);
      p.back() = occ::toVec(BRep_Tool::Pnt(mids[S(net.faceEdges[i][k])]));   // the side's curve passes close by the place, not through it
      spokes[i].push_back(edge(fit(spline(2, h + 1), p), 2, centres[i], mids[S(net.faceEdges[i][k])]));
    }
    for (size_t k = 0; k < m; ++k) {
      const int e = net.faceEdges[i][k], z = net.faceEdges[i][(k + m - 1) % m];
      const bool back = net.edges[S(e)][0] != f[k], zback = net.edges[S(z)][0] != f[(k + m - 1) % m];
      // From the corner along side k, in to the middle, out to the side before, and back.
      const std::vector<Leg> ring = {{&sides[S(e)][back ? 1 : 0], back, 0, 0, 1}, {&spokes[i][k], true, 1, 0, 1}, {&spokes[i][(k + m - 1) % m], false, 2, 0, 1}, {&sides[S(z)][zback ? 0 : 1], zback, 3, 0, 1}};
      patch(grids[S(patchOf[i]) + k], h, 2, ring, int(i));
    }
  }
}

TopoDS_Shape Maker::shape() const {
  // Faces that hang together through edges make one shell.
  std::vector<int> root(cage.f.size());
  std::iota(root.begin(), root.end(), 0);
  std::function<int(int)> top = [&](int i) { return root[S(i)] == i ? i : root[S(i)] = top(root[S(i)]); };
  for (auto& u : net.edgeFaces)
    for (size_t k = 1; k < u.size(); ++k) root[S(top(u[k]))] = top(u[0]);
  std::map<int, std::vector<TopoDS_Face>> parts;
  std::map<int, bool> shut;
  for (auto& [f, i] : faces) parts[top(i)].push_back(f);
  for (auto& [r, l] : parts) shut[r] = true;
  for (size_t e = 0; e < net.edges.size(); ++e)
    if (net.edgeFaces[e].size() != 2) shut[top(net.edgeFaces[e][0])] = false;
  BRep_Builder b2;
  std::vector<TopoDS_Shape> out;
  for (auto& [r, l] : parts) {
    if (l.size() == 1) {
      out.push_back(l[0]);
      continue;
    }
    TopoDS_Shell sh;
    b2.MakeShell(sh);
    for (auto& f : l) b2.Add(sh, f);
    sh.Closed(shut[r]);
    if (!shut[r]) {
      out.push_back(sh);
      continue;
    }
    TopoDS_Solid so;
    b2.MakeSolid(so);
    b2.Add(so, sh);
    out.push_back(so);
  }
  if (out.size() == 1) return out[0];
  TopoDS_Compound c;
  b2.MakeCompound(c);
  for (auto& s : out) b2.Add(c, s);
  return c;
}
}  // namespace

// ---- a cage shown as it is ----------------------------------------------------------------------------------

namespace {
// Straight edges, and flat or evenly twisted faces; faces with more sides fan out from their middle.
struct FlatMaker {
  BRep_Builder b;
  const SubD& s;
  Net net;
  std::vector<TopoDS_Vertex> verts;
  std::vector<TopoDS_Edge> edges;
  std::vector<std::pair<TopoDS_Face, int>> faces;
  explicit FlatMaker(const SubD& c) : s(c), net(c) {}
  TopoDS_Vertex vertex(const Vec3& p) {
    TopoDS_Vertex q;
    b.MakeVertex(q, gp_Pnt(p.x, p.y, p.z), 1e-6);
    return q;
  }
  TopoDS_Edge edge(const Vec3& p, const Vec3& q, const TopoDS_Vertex& a, const TopoDS_Vertex& z) {
    TColgp_Array1OfPnt pl(1, 2);
    pl.SetValue(1, gp_Pnt(p.x, p.y, p.z)), pl.SetValue(2, gp_Pnt(q.x, q.y, q.z));
    TColStd_Array1OfReal k(1, 2);
    TColStd_Array1OfInteger m(1, 2);
    k.SetValue(1, 0), k.SetValue(2, 1), m.SetValue(1, 2), m.SetValue(2, 2);
    TopoDS_Edge e;
    b.MakeEdge(e, new Geom_BSplineCurve(pl, k, m, 1), 1e-6);
    b.Add(e, a.Oriented(TopAbs_FORWARD)), b.Add(e, z.Oriented(TopAbs_REVERSED));
    b.Range(e, 0, 1);
    return e;
  }
  void quad(const std::array<Vec3, 4>& p, const std::vector<std::tuple<TopoDS_Edge, bool, int>>& ring, int face) {
    TColgp_Array2OfPnt a(1, 2, 1, 2);
    auto P = [](const Vec3& v) { return gp_Pnt(v.x, v.y, v.z); };
    a.SetValue(1, 1, P(p[0])), a.SetValue(2, 1, P(p[1])), a.SetValue(2, 2, P(p[2])), a.SetValue(1, 2, P(p[3]));
    TColStd_Array1OfReal k(1, 2);
    TColStd_Array1OfInteger m(1, 2);
    k.SetValue(1, 0), k.SetValue(2, 1), m.SetValue(1, 2), m.SetValue(2, 2);
    TopoDS_Face f;
    b.MakeFace(f, new Geom_BSplineSurface(a, k, k, m, m, 1, 1), 1e-6);
    TopoDS_Wire w;
    b.MakeWire(w);
    static const gp_Pnt2d start[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    for (auto& [e, back, side] : ring) {
      const gp_Pnt2d p0 = start[back ? (side + 1) % 4 : side], p1 = start[back ? side : (side + 1) % 4];
      b.UpdateEdge(e, new Geom2d_Line(p0, gp_Dir2d(gp_Vec2d(p0, p1))), f, 1e-6);
      b.Range(e, f, 0, 1);
      b.Add(w, e.Oriented(back ? TopAbs_REVERSED : TopAbs_FORWARD));
    }
    w.Closed(true);
    b.Add(f, w);
    faces.push_back({f, face});
  }
};
}  // namespace

std::string trouble(const SubD& s) {
  const int n = int(s.v.size());
  if (s.f.empty()) return "it has no faces";
  for (auto& p : s.v)
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return "a point of the cage is nowhere";
  for (auto& f : s.f) {
    if (f.size() < 3) return "a face has fewer than three corners";
    for (int k : f)
      if (k < 0 || k >= n) return "a face names a point that is not there";
    if (std::set<int>(f.begin(), f.end()).size() != f.size()) return "a face goes through one point twice";
  }
  const Net q(s);
  for (size_t e = 0; e < q.edges.size(); ++e) {
    if (q.edgeFaces[e].size() > 2) return "more than two faces meet at an edge";
    if (q.edgeFaces[e].size() == 2 && q.edgeFaces[e][0] == q.edgeFaces[e][1]) return "a face touches itself along an edge";
  }
  return "";
}

SubDFormPtr form(SubD s) {
  if (const auto t = trouble(s); !t.empty()) throw GeometryError("this SubD cannot be made: " + t);
  auto r = std::make_shared<SubDForm>();
  std::map<const void*, int> faceAt, edgeAt, vertexAt;
  auto k = [](const TopoDS_Shape& q) { return static_cast<const void*>(q.TShape().get()); };
  if (s.flat) {
    FlatMaker m(s);
    for (auto& p : s.v) m.verts.push_back(m.vertex(p));
    for (auto& e : m.net.edges) m.edges.push_back(m.edge(s.v[S(e[0])], s.v[S(e[1])], m.verts[S(e[0])], m.verts[S(e[1])]));
    // Four corners as one patch, any other face as triangles about its middle.
    for (size_t i = 0; i < s.f.size(); ++i) {
      const auto& f = s.f[i];
      std::vector<std::tuple<TopoDS_Edge, bool, int>> ring;
      auto side = [&](size_t q, int where) {
        const int e = m.net.faceEdges[i][q];
        ring.push_back({m.edges[S(e)], m.net.edges[S(e)][0] != f[q], where});
      };
      if (f.size() == 4) {
        for (int q = 0; q < 4; ++q) side(size_t(q), q);
        m.quad({s.v[S(f[0])], s.v[S(f[1])], s.v[S(f[2])], s.v[S(f[3])]}, ring, int(i));
        continue;
      }
      Vec3 c;
      for (int q : f) c += s.v[S(q)];
      c = c / double(f.size());
      const TopoDS_Vertex cv = m.vertex(c);
      std::vector<TopoDS_Edge> spoke;
      for (size_t q = 0; q < f.size(); ++q) spoke.push_back(m.edge(c, s.v[S(f[q])], cv, m.verts[S(f[q])]));
      for (size_t q = 0; q < f.size(); ++q) {
        const size_t z = (q + 1) % f.size();
        const Vec3 a = s.v[S(f[q])], d = s.v[S(f[z])];
        const Vec3 nrm = (a - c).cross(d - c);
        if (nrm.length() < 1e-12) continue;
        TopoDS_Wire w;
        m.b.MakeWire(w);
        const int e = m.net.faceEdges[i][q];
        m.b.Add(w, spoke[q].Oriented(TopAbs_FORWARD));
        m.b.Add(w, m.edges[S(e)].Oriented(m.net.edges[S(e)][0] != f[q] ? TopAbs_REVERSED : TopAbs_FORWARD));
        m.b.Add(w, spoke[z].Oriented(TopAbs_REVERSED));
        w.Closed(true);
        TopoDS_Face t;
        m.b.MakeFace(t, new Geom_Plane(gp_Pnt(c.x, c.y, c.z), gp_Dir(nrm.x, nrm.y, nrm.z)), 1e-6);
        m.b.Add(t, w);
        m.faces.push_back({t, int(i)});
      }
    }
    Maker borrowed(s);
    borrowed.faces = m.faces;
    r->shape = borrowed.shape();
    for (auto& [f, i] : m.faces) faceAt[k(f)] = i;
    for (size_t i = 0; i < m.edges.size(); ++i) edgeAt[k(m.edges[i])] = int(i);
    for (size_t i = 0; i < m.verts.size(); ++i) vertexAt[k(m.verts[i])] = int(i);
  } else {
    Maker m(s);
    m.run();
    r->shape = m.shape();
    for (auto& [f, i] : m.faces) faceAt[k(f)] = i;
    for (size_t i = 0; i < m.sides.size(); ++i)
      for (int h = 0; h < (m.split[i] ? 2 : 1); ++h) edgeAt[k(m.sides[i][S(h)].edge)] = int(i);
    for (size_t i = 0; i < m.verts.size(); ++i)
      if (!m.verts[i].IsNull()) vertexAt[k(m.verts[i])] = int(i);
  }
  auto numbers = [&](TopAbs_ShapeEnum what, const std::map<const void*, int>& where, std::vector<int>& out) {
    TopTools_IndexedMapOfShape all;
    TopExp::MapShapes(r->shape, what, all);
    for (int i = 1; i <= all.Extent(); ++i) {
      const auto it = where.find(k(all(i)));
      out.push_back(it == where.end() ? -1 : it->second);
    }
  };
  numbers(TopAbs_FACE, faceAt, r->faceOf), numbers(TopAbs_EDGE, edgeAt, r->edgeOf), numbers(TopAbs_VERTEX, vertexAt, r->vertexOf);
  // A closed one is a solid with its outside out.
  if (r->shape.ShapeType() == TopAbs_SOLID && geom::volume(r->shape) < 0 && oriented(s)) {
    for (auto& f : s.f) std::reverse(f.begin(), f.end());
    return form(std::move(s));
  }
  r->cage = std::move(s);
  return r;
}

Object object(SubD s, const std::string& tag) {
  Object o;
  o.subd = form(std::move(s));
  o.shape = o.subd->shape;
  o.names = nameFresh(o.shape, nextTag(tag));
  return o;
}

void reshape(Object& o, SubD s) {
  o.subd = form(std::move(s));
  o.shape = o.subd->shape;
  o.names = nameFresh(o.shape, nextTag("subd"));
}

TopoDS_Shape smoothShape(const Object& o) {
  if (!o.subd || !o.subd->cage.flat) return o.shape;
  SubD s = o.subd->cage;
  s.flat = false;
  return form(std::move(s))->shape;
}

// ---- after a change of the shape ---------------------------------------------------------------------------

namespace {
std::vector<Vec3> cornersOf(const TopoDS_Shape& s) {
  TopTools_IndexedMapOfShape all;
  TopExp::MapShapes(s, TopAbs_VERTEX, all);
  std::vector<Vec3> r;
  for (int i = 1; i <= all.Extent(); ++i) r.push_back(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(all(i)))));
  return r;
}
int howMany(const TopoDS_Shape& s, TopAbs_ShapeEnum what) {
  TopTools_IndexedMapOfShape all;
  TopExp::MapShapes(s, what, all);
  return all.Extent();
}
}  // namespace

void follow(Object& o) {
  if (!o.subd || o.shape.IsNull()) return;
  const SubDForm& was = *o.subd;
  if (o.shape.IsEqual(was.shape)) return;
  if (o.shape.IsSame(was.shape)) {   // turned inside out
    auto f = std::make_shared<SubDForm>(was);
    for (auto& q : f->cage.f) std::reverse(q.begin(), q.end());
    f->shape = o.shape;
    o.subd = f;
    return;
  }
  const auto a = cornersOf(was.shape), b = cornersOf(o.shape);
  if (a.size() != b.size() || a.empty() || howMany(o.shape, TopAbs_FACE) != int(was.faceOf.size()) || howMany(o.shape, TopAbs_EDGE) != int(was.edgeOf.size())) return void(o.subd.reset());
  // The affine map that carries the old corners onto the new ones: normal equations about the middle.
  const size_t n = a.size();
  Vec3 ca, cb;
  for (size_t i = 0; i < n; ++i) ca += a[i] / double(n), cb += b[i] / double(n);
  double m[3][3] = {}, r[3][3] = {}, size = 0, now = 0;
  auto V = [](const Vec3& v, int k) { return k == 0 ? v.x : k == 1 ? v.y : v.z; };
  for (size_t i = 0; i < n; ++i) {
    const Vec3 p = a[i] - ca, q = b[i] - cb;
    size = std::max(size, std::max(p.length(), q.length())), now = std::max(now, q.length());
    for (int x = 0; x < 3; ++x)
      for (int y = 0; y < 3; ++y) m[x][y] += V(p, x) * V(p, y), r[x][y] += V(q, x) * V(p, y);
  }
  // A flat cage says nothing about the way out of its plane: carry that along square to it.
  auto det = [](const double q[3][3]) { return q[0][0] * (q[1][1] * q[2][2] - q[1][2] * q[2][1]) - q[0][1] * (q[1][0] * q[2][2] - q[1][2] * q[2][0]) + q[0][2] * (q[1][0] * q[2][1] - q[1][1] * q[2][0]); };
  const double tr = m[0][0] + m[1][1] + m[2][2];
  if (det(m) < 1e-12 * tr * tr * tr) {
    Vec3 u, w;
    size_t ui = 0, wi = 0;
    double best = 0;
    for (size_t i = 0; i < n; ++i)
      if ((a[i] - ca).length() > (a[ui] - ca).length()) ui = i;
    u = a[ui] - ca;
    for (size_t i = 0; i < n; ++i)
      if (const double c = u.cross(a[i] - ca).length(); c > best) best = c, wi = i;
    w = a[wi] - ca;
    const Vec3 nn = u.cross(w), nq = (b[ui] - cb).cross(b[wi] - cb);
    if (nn.length() < 1e-12 || nq.length() < 1e-12) return void(o.subd.reset());
    const double k = std::sqrt(tr);
    const double grow = std::sqrt(nq.length() / nn.length());
    const Vec3 p = nn.normalized() * k, q = nq.normalized() * (k * grow);
    for (int x = 0; x < 3; ++x)
      for (int y = 0; y < 3; ++y) m[x][y] += V(p, x) * V(p, y), r[x][y] += V(q, x) * V(p, y);
  }
  const double d = det(m);
  double inv[3][3], t[3][3] = {};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) {
      const int i1 = (j + 1) % 3, i2 = (j + 2) % 3, j1 = (i + 1) % 3, j2 = (i + 2) % 3;
      inv[i][j] = (m[i1][j1] * m[i2][j2] - m[i1][j2] * m[i2][j1]) / d;
    }
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j)
      for (int k = 0; k < 3; ++k) t[i][j] += r[i][k] * inv[k][j];
  auto map = [&](const Vec3& v) {
    const Vec3 p = v - ca;
    return Vec3{t[0][0] * p.x + t[0][1] * p.y + t[0][2] * p.z, t[1][0] * p.x + t[1][1] * p.y + t[1][2] * p.z, t[2][0] * p.x + t[2][1] * p.y + t[2][2] * p.z} + cb;
  };
  double off = 0;
  for (size_t i = 0; i < n; ++i) off = std::max(off, (map(a[i]) - b[i]).length());
  auto f = std::make_shared<SubDForm>(was);
  // Places inside the faces tell a moved surface from another one with the same corners.
  auto middles = [](const TopoDS_Shape& q) {
    TopTools_IndexedMapOfShape all;
    TopExp::MapShapes(q, TopAbs_FACE, all);
    std::vector<Vec3> r;
    for (int i = 1; i <= all.Extent(); ++i) {
      const TopoDS_Face& f = TopoDS::Face(all(i));
      double u0, u1, v0, v1;
      BRepTools::UVBounds(f, u0, u1, v0, v1);
      TopLoc_Location l;
      const auto g = BRep_Tool::Surface(f, l);
      r.push_back(g.IsNull() ? Vec3{} : occ::toVec(g->Value((u0 + u1) / 2, (v0 + v1) / 2).Transformed(l.Transformation())));
    }
    return r;
  };
  const auto wasMid = middles(was.shape), nowMid = middles(o.shape);
  double offMid = 0;
  for (size_t i = 0; i < wasMid.size(); ++i) offMid = std::max(offMid, (map(wasMid[i]) - nowMid[i]).length());
  if (off < size * 1e-6 + 1e-9 && offMid < now * 1e-5 + 1e-9) {
    for (auto& p : f->cage.v) p = map(p);
    if (det(t) < 0)
      for (auto& q : f->cage.f) std::reverse(q.begin(), q.end());
    for (auto* m : {&f->cage.mirror, &f->cage.around}) {
      if (!*m) continue;
      auto& p = **m;
      const Vec3 at = map(p.origin), x = map(p.origin + p.xAxis) - at, y = map(p.origin + p.yAxis) - at;
      p.origin = at, p.xAxis = x.normalized(), p.yAxis = (y - p.xAxis * y.dot(p.xAxis)).normalized();
    }
    f->shape = o.shape;
    o.subd = f;
    return;
  }
  // Bent, twisted or pulled: a cage whose surface goes through the new corners.
  std::vector<Vec3> want = onSurface(was.cage);
  if (was.cage.flat) want = was.cage.v;
  for (size_t i = 0; i < n; ++i)
    if (const int k = was.vertexOf[i]; k >= 0) want[S(k)] = b[i];
  SubD c = was.cage;
  c.mirror.reset(), c.around.reset(), c.turns = 0;
  if (c.flat) c.v = want;
  else c = through(std::move(c), want);
  try {
    const auto f2 = form(std::move(c));
    const auto got = middles(f2->shape);
    double worst = got.size() == nowMid.size() ? 0 : 1e300;
    for (size_t i = 0; worst < 1e299 && i < got.size(); ++i) worst = std::max(worst, (got[i] - nowMid[i]).length());
    if (worst > now * 0.05) return void(o.subd.reset());
    o.subd = f2, o.shape = f2->shape, o.names = nameFresh(o.shape, nextTag("subd"));
  } catch (const std::exception&) {
    o.subd.reset();
  }
}

bool closed(const SubD& s) {
  const Net n(s);
  return !s.f.empty() && std::all_of(n.edgeFaces.begin(), n.edgeFaces.end(), [](auto& u) { return u.size() == 2; });
}

bool oriented(const SubD& s) {
  std::set<std::pair<int, int>> way;
  for (auto& f : s.f)
    for (size_t k = 0; k < f.size(); ++k)
      if (!way.insert({f[k], f[(k + 1) % f.size()]}).second) return false;
  return true;
}

std::string describe(const SubD& s) {
  const Net n(s);
  std::string r = std::string(closed(s) ? "closed" : "open") + " SubD, " + std::to_string(s.f.size()) + " faces, " + std::to_string(n.edges.size()) + " edges, " + std::to_string(s.v.size()) + " points";
  std::size_t soft = 0;
  for (auto& [k, h] : s.crease) soft += h < kSharp;
  auto count = [&](std::size_t n, const char* what) {
    if (n) r += ", " + std::to_string(n) + " " + what + (n == 1 ? "" : "s");
  };
  count(s.crease.size() - soft, "crease"), count(soft, "soft crease");
  if (s.mirror) r += ", the same on both sides of a plane";
  if (s.around) r += ", the same " + std::to_string(s.turns) + " times round a line";
  return r;
}

}  // namespace ak::subd
