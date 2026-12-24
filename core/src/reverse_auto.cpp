// Surfaces over an organic form: main edges, a network of four-sided patches, and one smooth
// B-spline patch fitted on each.
//
// Neighbouring patches share the control points of their border, so the result has no gaps.
// Across a smooth border the two rows of points beside it are held in line with it, and round a
// corner the points beside the corner are held in one plane, so the patches also meet without a
// kink. The fit is a least-squares problem in all the control points at once, solved afresh as
// the places the surface is drawn towards are looked up again on the mesh.
#include "reverse_layout.hpp"

#include "occt_util.hpp"

#include <akriti/tessellate.hpp>

#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepLib.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Geom2d_Line.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Poly_Triangulation.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>

#include <set>
#include <sstream>
#include <thread>

namespace ak::reverse {
namespace {

template <class F>
void inParallel(std::size_t n, F f) {
  const std::size_t k = n < 500 ? 1 : std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, 16);
  if (k == 1) {
    f(std::size_t(0), n);
    return;
  }
  std::vector<std::thread> t;
  for (std::size_t i = 0; i < k; ++i) t.emplace_back([=, &f] { f(n * i / k, n * (i + 1) / k); });
  for (auto& x : t) x.join();
}

// The nearest point of the mesh, taking only triangles that face about the same way as `like`:
// on a thin ear or between strands of hair the nearest point of all can be on the far side.
struct Surface {
  Soup s;
  std::vector<Vec3> n;
  std::unique_ptr<meshtree::Tree> tree;
  double size = 0;
  explicit Surface(Soup in) : s(std::move(in)) {
    n.resize(s.t.size());
    for (int f = 0; f < int(s.t.size()); ++f) n[size_t(f)] = triNormal(s, f);
    tree = std::make_unique<meshtree::Tree>(s);
    BBox b;
    for (auto& p : s.v) b.add(p);
    size = b.diagonal();
  }
  Vec3 nearest(const Vec3& p, const Vec3& like, int* face = nullptr) const {
    int todo[128];
    int depth = 0;
    todo[depth++] = 0;
    double best = 1e300, any = 1e300;
    Vec3 at = p, anyAt = p;
    int bf = -1, af = -1;
    const bool picky = like.dot(like) > 0;
    while (depth) {
      const auto& x = tree->n[size_t(todo[--depth])];
      const double away = meshtree::Tree::away(x.b, p);
      // a face that looks the wrong way only counts when nothing else is near
      if (away >= best || (!picky && away >= any)) continue;
      if (x.left < 0) {
        for (int i = x.from; i < x.to; ++i) {
          const int f = tree->item[size_t(i)];
          const Tri& t = s.t[size_t(f)];
          const Vec3 q = meshtree::nearestOn(p, s.v[size_t(t[0])], s.v[size_t(t[1])], s.v[size_t(t[2])]);
          const double d = (q - p).length();
          if (d < any) any = d, anyAt = q, af = f;
          if (d < best && (!picky || n[size_t(f)].dot(like) > 0.2)) best = d, at = q, bf = f;
        }
      } else {
        const bool l = meshtree::Tree::away(tree->n[size_t(x.left)].b, p) < meshtree::Tree::away(tree->n[size_t(x.right)].b, p);
        todo[depth++] = l ? x.right : x.left;
        todo[depth++] = l ? x.left : x.right;
      }
    }
    if (bf < 0 || best > 4 * any + size * 0.01) bf = af, at = anyAt;
    if (face) *face = bf;
    return at;
  }
};

// ---- sparse least squares ------------------------------------------------------------------------

struct Rows {
  std::vector<int> start{0}, col;
  std::vector<double> val;
  std::vector<Vec3> rhs;
  void term(int c, double v) {
    if (v != 0) col.push_back(c), val.push_back(v);
  }
  void end(const Vec3& b, double w) {
    for (std::size_t i = size_t(start.back()); i < val.size(); ++i) val[i] *= w;
    rhs.push_back(b * w);
    start.push_back(int(col.size()));
  }
  std::size_t count() const { return rhs.size(); }
};

// Conjugate gradients on the normal equations, the three coordinates side by side.
void solve(const Rows& a, std::vector<Vec3>& x, int most = 300) {
  const std::size_t n = x.size(), m = a.count();
  std::vector<double> diag(n, 0);
  for (std::size_t i = 0; i < a.col.size(); ++i) diag[size_t(a.col[i])] += a.val[i] * a.val[i];
  for (auto& d : diag) d = d > 1e-12 ? 1 / d : 1;
  std::vector<Vec3> r(m), s(n), p(n), q(m);
  // the same numbers by column, so that the second product can also be shared out
  const bool large = m > 60000 && std::thread::hardware_concurrency() > 1;
  std::vector<std::size_t> from;
  std::vector<int> row;
  std::vector<double> by;
  if (large) {
    from.assign(n + 1, 0);
    for (int c : a.col) ++from[size_t(c) + 1];
    for (std::size_t i = 0; i < n; ++i) from[i + 1] += from[i];
    row.resize(a.col.size()), by.resize(a.col.size());
    std::vector<std::size_t> next(from.begin(), from.end() - 1);
    for (std::size_t i = 0; i < m; ++i)
      for (int k = a.start[i]; k < a.start[i + 1]; ++k) {
        const std::size_t at = next[size_t(a.col[size_t(k)])]++;
        row[at] = int(i), by[at] = a.val[size_t(k)];
      }
  }
  auto forward = [&](const std::vector<Vec3>& in, std::vector<Vec3>& out) {
    if (large) {
      inParallel(m, [&](std::size_t lo, std::size_t hi) {
        for (std::size_t i = lo; i < hi; ++i) {
          Vec3 v;
          for (int k = a.start[i]; k < a.start[i + 1]; ++k) v += in[size_t(a.col[size_t(k)])] * a.val[size_t(k)];
          out[i] = v;
        }
      });
      return;
    }
    for (std::size_t i = 0; i < m; ++i) {
      Vec3 v;
      for (int k = a.start[i]; k < a.start[i + 1]; ++k) v += in[size_t(a.col[size_t(k)])] * a.val[size_t(k)];
      out[i] = v;
    }
  };
  auto back = [&](const std::vector<Vec3>& in, std::vector<Vec3>& out) {
    if (large) {
      inParallel(n, [&](std::size_t lo, std::size_t hi) {
        for (std::size_t c = lo; c < hi; ++c) {
          Vec3 v;
          for (std::size_t k = from[c]; k < from[c + 1]; ++k) v += in[size_t(row[k])] * by[k];
          out[c] = v;
        }
      });
      return;
    }
    std::fill(out.begin(), out.end(), Vec3{});
    for (std::size_t i = 0; i < m; ++i)
      for (int k = a.start[i]; k < a.start[i + 1]; ++k) out[size_t(a.col[size_t(k)])] += in[i] * a.val[size_t(k)];
  };
  forward(x, r);
  for (std::size_t i = 0; i < m; ++i) r[i] = a.rhs[i] - r[i];
  back(r, s);
  std::vector<Vec3> z(n);
  for (std::size_t i = 0; i < n; ++i) z[i] = s[i] * diag[i], p[i] = z[i];
  auto sum = [&](const std::vector<Vec3>& u, const std::vector<Vec3>& v) {
    Vec3 t;
    for (std::size_t i = 0; i < u.size(); ++i) t += {u[i].x * v[i].x, u[i].y * v[i].y, u[i].z * v[i].z};
    return t;
  };
  Vec3 gamma = sum(s, z);
  const double first = gamma.x + gamma.y + gamma.z;
  for (int it = 0; it < most; ++it) {
    if (gamma.x + gamma.y + gamma.z <= first * 1e-12 || first <= 0) break;
    forward(p, q);
    const Vec3 qq = sum(q, q);
    const Vec3 al{qq.x > 0 ? gamma.x / qq.x : 0, qq.y > 0 ? gamma.y / qq.y : 0, qq.z > 0 ? gamma.z / qq.z : 0};
    for (std::size_t i = 0; i < n; ++i) x[i] += {p[i].x * al.x, p[i].y * al.y, p[i].z * al.z};
    for (std::size_t i = 0; i < m; ++i) r[i] -= {q[i].x * al.x, q[i].y * al.y, q[i].z * al.z};
    back(r, s);
    for (std::size_t i = 0; i < n; ++i) z[i] = s[i] * diag[i];
    const Vec3 next = sum(s, z);
    const Vec3 be{gamma.x > 0 ? next.x / gamma.x : 0, gamma.y > 0 ? next.y / gamma.y : 0, gamma.z > 0 ? next.z / gamma.z : 0};
    gamma = next;
    for (std::size_t i = 0; i < n; ++i) p[i] = z[i] + Vec3{p[i].x * be.x, p[i].y * be.y, p[i].z * be.z};
  }
}

// ---- cubic B-spline with even knots ---------------------------------------------------------------

struct Basis {
  int first = 0;
  double v[4], d[4];
};
Basis basis(double t, int n) {
  const int spans = n - 3;
  t = std::clamp(t, 0.0, 1.0);
  const int span = std::min(spans - 1, int(t * spans));
  auto knot = [&](int i) { return std::clamp(i - 3, 0, spans) / double(spans); };
  const int i = span + 3;
  double N[4][4] = {};
  double left[4], right[4];
  N[0][0] = 1;
  for (int j = 1; j <= 3; ++j) {
    left[j] = t - knot(i + 1 - j), right[j] = knot(i + j) - t;
    double saved = 0;
    for (int r = 0; r < j; ++r) {
      const double temp = N[j - 1][r] / (right[r + 1] + left[j - r]);
      N[j][r] = saved + right[r + 1] * temp;
      saved = left[j - r] * temp;
    }
    N[j][j] = saved;
  }
  Basis b;
  b.first = span;
  for (int r = 0; r < 4; ++r) {
    b.v[r] = N[3][r];
    // derivative from the quadratic ones
    double d = 0;
    if (r > 0) d += N[2][r - 1] / (knot(i + r) - knot(i + r - 3));
    if (r < 3) d -= N[2][r] / (knot(i + r + 1) - knot(i + r - 2));
    b.d[r] = 3 * d;
  }
  return b;
}

// ---- the patch network ---------------------------------------------------------------------------

struct Net {
  struct Face {
    std::array<int, 4> corner, edge;
    std::array<bool, 4> forward;  // does side k run the way its edge is stored
  };
  struct Edge {
    int a = 0, b = 0;
    std::vector<std::pair<int, int>> use;  // face, side
    bool sharp = false;
  };
  std::vector<Vec3> v;
  std::vector<Face> f;
  std::vector<Edge> e;
};

Net network(const Mesh& quads) {
  Mesh m = quads;
  bool allQuads = !m.f.empty();
  for (auto& f : m.f) allQuads &= f.quad();
  Soup places;
  const mesh::Topology t(m);
  std::vector<Vec3> at;
  for (int i : t.first) at.push_back(m.v[size_t(i)]);
  std::vector<std::vector<int>> faces;
  for (auto& f : m.f) {
    std::vector<int> c;
    for (int k = 0; k < f.size(); ++k) {
      const int q = t.at[size_t(f[k])];
      if (c.empty() || (c.back() != q && c.front() != q)) c.push_back(q);
    }
    if (c.size() >= 3) faces.push_back(c);
  }
  allQuads = true;
  for (auto& f : faces) allQuads &= f.size() == 4;
  if (!allQuads) {  // every face into four-sided ones from its middle
    std::map<std::uint64_t, int> mids;
    std::vector<std::vector<int>> out;
    auto middle = [&](int a, int b) {
      auto [it, fresh] = mids.try_emplace(edgeKey(a, b), int(at.size()));
      if (fresh) at.push_back((at[size_t(a)] + at[size_t(b)]) * 0.5);
      return it->second;
    };
    for (auto& f : faces) {
      Vec3 c;
      for (int q : f) c += at[size_t(q)] / double(f.size());
      const int mid = int(at.size());
      at.push_back(c);
      const std::size_t n = f.size();
      for (std::size_t k = 0; k < n; ++k) out.push_back({f[k], middle(f[k], f[(k + 1) % n]), mid, middle(f[(k + n - 1) % n], f[k])});
    }
    faces = std::move(out);
  }
  Net net;
  net.v = at;
  std::map<std::uint64_t, int> edges;
  for (auto& c : faces) {
    Net::Face f;
    for (int k = 0; k < 4; ++k) f.corner[size_t(k)] = c[size_t(k)];
    for (int k = 0; k < 4; ++k) {
      const int a = c[size_t(k)], b = c[size_t((k + 1) % 4)];
      auto [it, fresh] = edges.try_emplace(edgeKey(a, b), int(net.e.size()));
      if (fresh) net.e.push_back({a, b, {}, false});
      f.edge[size_t(k)] = it->second;
      f.forward[size_t(k)] = net.e[size_t(it->second)].a == a;
      net.e[size_t(it->second)].use.push_back({int(net.f.size()), k});
    }
    net.f.push_back(f);
  }
  for (auto& e : net.e)
    if (e.use.size() > 2) throw GeometryError("the patch network has an edge with three patches; mend the mesh first (MeshDoctor)");
  return net;
}

struct Fitter {
  const Surface& on;
  Net net;
  int n = 6;               // control points along a side
  std::vector<Vec3> x;     // control points, then two frame vectors for each smooth corner
  int points = 0;
  std::vector<int> frame;  // of each network vertex: index of its frame vectors, or -1
  std::vector<std::vector<std::pair<int, int>>> round;  // of each smooth corner: (edge, face) in order

  Fitter(const Surface& s, Net net_, int control) : on(s), net(std::move(net_)), n(control) {}

  int edgePoint(int e, int j) const {  // j = 0 .. n-1 along the stored direction
    const auto& d = net.e[size_t(e)];
    if (j == 0) return d.a;
    if (j == n - 1) return d.b;
    return int(net.v.size()) + e * (n - 2) + j - 1;
  }
  int id(int f, int i, int j) const {
    const auto& face = net.f[size_t(f)];
    auto side = [&](int k, int s) { return edgePoint(face.edge[size_t(k)], face.forward[size_t(k)] ? s : n - 1 - s); };
    if (j == 0) return side(0, i);
    if (i == n - 1) return side(1, j);
    if (j == n - 1) return side(2, n - 1 - i);
    if (i == 0) return side(3, n - 1 - j);
    return int(net.v.size() + net.e.size() * size_t(n - 2)) + f * (n - 2) * (n - 2) + (j - 1) * (n - 2) + (i - 1);
  }
  // the control point one row inside side k, s places along it
  int inner(int f, int k, int s) const {
    switch (k) {
      case 0: return id(f, s, 1);
      case 1: return id(f, n - 2, s);
      case 2: return id(f, n - 1 - s, n - 2);
      default: return id(f, 1, n - 1 - s);
    }
  }
  std::array<double, 2> cornerUv(int k) const {
    return {k == 1 || k == 2 ? 1.0 : 0.0, k >= 2 ? 1.0 : 0.0};
  }

  Vec3 eval(int f, double u, double v, Vec3* du = nullptr, Vec3* dv = nullptr) const {
    const Basis a = basis(u, n), b = basis(v, n);
    Vec3 p, pu, pv;
    for (int j = 0; j < 4; ++j)
      for (int i = 0; i < 4; ++i) {
        const Vec3& c = x[size_t(id(f, a.first + i, b.first + j))];
        p += c * (a.v[i] * b.v[j]);
        if (du) pu += c * (a.d[i] * b.v[j]), pv += c * (a.v[i] * b.d[j]);
      }
    if (du) *du = pu, *dv = pv;
    return p;
  }

  // Borders over a fold of the mesh may kink; all others are kept smooth.
  void findFolds(double angle, bool tangent = true) {
    for (auto& e : net.e) {
      if (e.use.size() != 2) continue;
      if (!tangent) {
        e.sharp = true;
        continue;
      }
      std::vector<double> turn;
      for (double t : {0.2, 0.35, 0.5, 0.65, 0.8}) {
        Vec3 normal[2];
        for (int side = 0; side < 2; ++side) {
          const auto [f, k] = e.use[size_t(side)];
          const auto& c = net.f[size_t(f)].corner;
          const bool fwd = net.f[size_t(f)].forward[size_t(k)];
          const double s = fwd ? t : 1 - t;
          const Vec3 p = net.v[size_t(c[size_t(k)])] * (1 - s) + net.v[size_t(c[size_t((k + 1) % 4)])] * s;
          const Vec3 across = net.v[size_t(c[size_t((k + 3) % 4)])] * (1 - s) + net.v[size_t(c[size_t((k + 2) % 4)])] * s;
          int face = -1;
          on.nearest(p * 0.93 + across * 0.07, {}, &face);
          if (face >= 0) normal[side] = on.n[size_t(face)];
        }
        turn.push_back(angleBetween(normal[0], normal[1]));
      }
      std::sort(turn.begin(), turn.end());
      e.sharp = turn[2] > angle;
    }
  }

  void findCorners() {
    frame.assign(net.v.size(), -1);
    round.assign(net.v.size(), {});
    std::vector<std::vector<std::pair<int, int>>> at(net.v.size());  // face, corner
    std::vector<char> rough(net.v.size(), 0);
    for (int f = 0; f < int(net.f.size()); ++f)
      for (int k = 0; k < 4; ++k) at[size_t(net.f[size_t(f)].corner[size_t(k)])].push_back({f, k});
    for (auto& e : net.e)
      if (e.use.size() != 2 || e.sharp) rough[size_t(e.a)] = rough[size_t(e.b)] = 1;
    int next = points;
    for (int v = 0; v < int(net.v.size()); ++v) {
      if (rough[size_t(v)] || at[size_t(v)].size() < 3) continue;
      // Round the corner: the side that comes in to it in one patch goes out of it in the next.
      std::map<int, std::pair<int, int>> out;  // outgoing edge -> face, corner
      for (auto [f, k] : at[size_t(v)]) out[net.f[size_t(f)].edge[size_t(k)]] = {f, k};
      int e = out.begin()->first;
      std::vector<std::pair<int, int>> ring;
      for (std::size_t i = 0; i < at[size_t(v)].size(); ++i) {
        auto it = out.find(e);
        if (it == out.end()) break;
        const auto [f, k] = it->second;
        ring.push_back({e, f});
        e = net.f[size_t(f)].edge[size_t((k + 3) % 4)];
      }
      std::set<int> distinct;
      for (auto& [edge, f] : ring) distinct.insert(edge);
      if (ring.size() != at[size_t(v)].size() || distinct.size() != ring.size()) continue;
      frame[size_t(v)] = next, next += 2;
      round[size_t(v)] = ring;
    }
    x.resize(size_t(next));
  }

  int beside(int e, int v) const { return edgePoint(e, net.e[size_t(e)].a == v ? 1 : n - 2); }

  void start() {
    points = int(net.v.size() + net.e.size() * size_t(n - 2) + net.f.size() * size_t((n - 2) * (n - 2)));
    x.assign(size_t(points), {});
    for (int f = 0; f < int(net.f.size()); ++f) {
      const auto& c = net.f[size_t(f)].corner;
      for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
          const double u = i / double(n - 1), v = j / double(n - 1);
          x[size_t(id(f, i, j))] = net.v[size_t(c[0])] * ((1 - u) * (1 - v)) + net.v[size_t(c[1])] * (u * (1 - v)) +
                                   net.v[size_t(c[2])] * (u * v) + net.v[size_t(c[3])] * ((1 - u) * v);
        }
    }
    findCorners();
  }

  struct Sample {
    int f;
    double u, v;
    Vec3 to;
  };

  // Places across every patch and where on the mesh each should lie.
  std::vector<Sample> drawn(int per) const {
    std::vector<Sample> s(net.f.size() * size_t(per * per));
    inParallel(net.f.size(), [&](std::size_t from, std::size_t to) {
      for (std::size_t f = from; f < to; ++f)
        for (int j = 0; j < per; ++j)
          for (int i = 0; i < per; ++i) {
            const double u = i / double(per - 1), v = j / double(per - 1);
            Vec3 du, dv;
            // a little inside, so that the normal is defined at corners
            const Vec3 p = eval(int(f), u, v, &du, &dv);
            Vec3 nn = du.cross(dv).normalized();
            s[f * size_t(per * per) + size_t(j * per + i)] = {int(f), u, v, on.nearest(p, nn)};
          }
    });
    return s;
  }

  // For points of the mesh, the place of the surface nearest each: this is what catches detail
  // that the patches would otherwise pass by.
  std::vector<Sample> pulled(const std::vector<int>& which, const std::vector<Vec3>& normals) const {
    const int per = std::max(6, n + 2);
    Soup grid;
    std::vector<std::array<float, 2>> uv;
    std::vector<int> face;
    for (int f = 0; f < int(net.f.size()); ++f) {
      const int base = int(grid.v.size());
      for (int j = 0; j < per; ++j)
        for (int i = 0; i < per; ++i) {
          grid.v.push_back(eval(f, i / double(per - 1), j / double(per - 1)));
          uv.push_back({float(i / double(per - 1)), float(j / double(per - 1))});
        }
      for (int j = 0; j + 1 < per; ++j)
        for (int i = 0; i + 1 < per; ++i) {
          const int a = base + j * per + i;
          grid.t.push_back({a, a + 1, a + per + 1}), grid.t.push_back({a, a + per + 1, a + per});
          face.push_back(f), face.push_back(f);
        }
    }
    const Surface mine(std::move(grid));
    std::vector<Sample> s(which.size());
    inParallel(which.size(), [&](std::size_t from, std::size_t to) {
      for (std::size_t k = from; k < to; ++k) {
        const Vec3 p = on.s.v[size_t(which[k])];
        int t = -1;
        const Vec3 q = mine.nearest(p, normals[size_t(which[k])], &t);
        s[k] = {-1, 0, 0, p};
        if (t < 0) continue;
        // where in that little triangle, then a few Newton steps on the patch itself
        const Tri& tri = mine.s.t[size_t(t)];
        const Vec3 a = mine.s.v[size_t(tri[0])], e1 = mine.s.v[size_t(tri[1])] - a, e2 = mine.s.v[size_t(tri[2])] - a, d = q - a;
        const double g11 = e1.dot(e1), g12 = e1.dot(e2), g22 = e2.dot(e2), det = g11 * g22 - g12 * g12;
        double b = det > 0 ? (g22 * d.dot(e1) - g12 * d.dot(e2)) / det : 0, c = det > 0 ? (g11 * d.dot(e2) - g12 * d.dot(e1)) / det : 0;
        double u = uv[size_t(tri[0])][0] * (1 - b - c) + uv[size_t(tri[1])][0] * b + uv[size_t(tri[2])][0] * c;
        double v = uv[size_t(tri[0])][1] * (1 - b - c) + uv[size_t(tri[1])][1] * b + uv[size_t(tri[2])][1] * c;
        const int f = face[size_t(t)];
        for (int it = 0; it < 3; ++it) {
          Vec3 du, dv;
          const Vec3 at = eval(f, u, v, &du, &dv), r = p - at;
          const double h11 = du.dot(du), h12 = du.dot(dv), h22 = dv.dot(dv), h = h11 * h22 - h12 * h12;
          if (h <= 1e-20) break;
          u = std::clamp(u + std::clamp((h22 * r.dot(du) - h12 * r.dot(dv)) / h, -0.2, 0.2), 0.0, 1.0);
          v = std::clamp(v + std::clamp((h11 * r.dot(dv) - h12 * r.dot(du)) / h, -0.2, 0.2), 0.0, 1.0);
        }
        s[k] = {f, u, v, p};
      }
    });
    return s;
  }

  void data(Rows& a, const std::vector<Sample>& s, double w) const {
    for (auto& q : s) {
      if (q.f < 0) continue;
      const Basis bu = basis(q.u, n), bv = basis(q.v, n);
      for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) a.term(id(q.f, bu.first + i, bv.first + j), bu.v[i] * bv.v[j]);
      a.end(q.to, w);
    }
  }

  void shape(Rows& a, double fairness, double smooth) const {
    for (int f = 0; f < int(net.f.size()); ++f)
      for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
          const double fair = fairness;
          if (i > 0 && i < n - 1) a.term(id(f, i - 1, j), 1), a.term(id(f, i, j), -2), a.term(id(f, i + 1, j), 1), a.end({}, fair);
          if (j > 0 && j < n - 1) a.term(id(f, i, j - 1), 1), a.term(id(f, i, j), -2), a.term(id(f, i, j + 1), 1), a.end({}, fair);
          if (i < n - 1 && j < n - 1)
            a.term(id(f, i, j), 1), a.term(id(f, i + 1, j), -1), a.term(id(f, i, j + 1), -1), a.term(id(f, i + 1, j + 1), 1), a.end({}, fair);
        }
    for (int e = 0; e < int(net.e.size()); ++e) {
      const auto& d = net.e[size_t(e)];
      if (d.use.size() != 2 || d.sharp) continue;
      for (int j = 1; j <= n - 2; ++j) {
        for (auto [f, k] : d.use) a.term(inner(f, k, net.f[size_t(f)].forward[size_t(k)] ? j : n - 1 - j), 1);
        a.term(edgePoint(e, j), -2);
        a.end({}, smooth);
      }
    }
    for (int v = 0; v < int(net.v.size()); ++v) {
      if (frame[size_t(v)] < 0) continue;
      const auto& ring = round[size_t(v)];
      for (std::size_t i = 0; i < ring.size(); ++i) {
        const double t = 2 * kPi * double(i) / double(ring.size());
        a.term(beside(ring[i].first, v), 1), a.term(v, -1), a.term(frame[size_t(v)], -std::cos(t)), a.term(frame[size_t(v)] + 1, -std::sin(t));
        a.end({}, smooth);
      }
    }
  }

  // The last little step: the smoothness conditions are met exactly, not only nearly.
  void makeSmooth() {
    const double done = on.size * 1e-10;
    for (int pass = 0; pass < 500; ++pass) {
      double worst = 0;
      for (int v = 0; v < int(net.v.size()); ++v) {
        if (frame[size_t(v)] < 0) continue;
        const auto& ring = round[size_t(v)];
        const double m = double(ring.size());
        Vec3 sum = x[size_t(v)], ca, sa;
        for (std::size_t i = 0; i < ring.size(); ++i) {
          const double t = 2 * kPi * double(i) / m;
          const Vec3 p = x[size_t(beside(ring[i].first, v))];
          sum += p, ca += p * (2 / m * std::cos(t)), sa += p * (2 / m * std::sin(t));
        }
        const Vec3 centre = sum / (m + 1);
        worst = std::max(worst, (x[size_t(v)] - centre).length());
        x[size_t(v)] = centre;
        for (std::size_t i = 0; i < ring.size(); ++i) {
          const double t = 2 * kPi * double(i) / m;
          Vec3& p = x[size_t(beside(ring[i].first, v))];
          const Vec3 want = centre + ca * std::cos(t) + sa * std::sin(t);
          worst = std::max(worst, (p - want).length());
          p = want;
        }
      }
      for (int e = 0; e < int(net.e.size()); ++e) {
        const auto& d = net.e[size_t(e)];
        if (d.use.size() != 2 || d.sharp) continue;
        for (int j = 1; j <= n - 2; ++j) {
          const auto [f, k] = d.use[0];
          const auto [g, l] = d.use[1];
          const int a = inner(f, k, net.f[size_t(f)].forward[size_t(k)] ? j : n - 1 - j);
          const int b = inner(g, l, net.f[size_t(g)].forward[size_t(l)] ? j : n - 1 - j);
          const int c = edgePoint(e, j);
          const Vec3 r = x[size_t(a)] + x[size_t(b)] - x[size_t(c)] * 2;
          worst = std::max(worst, r.length());
          // the point on the border is shared with a corner frame at the ends, so it moves least there
          const bool end = j == 1 || j == n - 2;
          if (end) {
            x[size_t(a)] -= r * 0.5, x[size_t(b)] -= r * 0.5;
          } else {
            x[size_t(a)] -= r / 6, x[size_t(b)] -= r / 6, x[size_t(c)] += r / 3;
          }
        }
      }
      if (worst <= done) break;
    }
  }

  // With every point of the mesh already placed on a patch: fit, move each point's place to the
  // one nearest it on its own patch, and fit again. Places the surface still misses pull harder.
  // Stray points, the few (a share `stray` of all) that lie far off the rest, are not pulled after.
  void runPlaced(double fairness, double tolerance, const Layout& placed, const Progress& progress, int resolution, double stray) {
    start();
    std::vector<Sample> s;
    std::vector<int> count(net.f.size(), 0);
    // with a grid resolution, one point of the mesh for each cell of each patch's grid
    std::vector<bool> taken(resolution > 0 ? net.f.size() * size_t(resolution * resolution) : 0);
    s.reserve(resolution > 0 ? std::min(placed.data.size(), taken.size()) : placed.data.size());
    for (std::size_t i = 0; i < placed.data.size(); ++i) {
      const auto& d = placed.data[i];
      if (resolution > 0) {
        const int u = std::min(resolution - 1, int(d.u * resolution)), v = std::min(resolution - 1, int(d.v * resolution));
        const std::size_t cell = size_t(d.face) * size_t(resolution * resolution) + size_t(v * resolution + u);
        if (taken[cell]) continue;
        taken[cell] = true;
      }
      s.push_back({d.face, d.u, d.v, placed.points[size_t(d.point)]});
      ++count[size_t(d.face)];
    }
    std::vector<double> weight(s.size(), 1);
    for (std::size_t i = 0; i < s.size(); ++i) weight[i] = std::sqrt(std::min(3.0, 36.0 / std::max(count[size_t(s[i].f)], 1)));
    const std::vector<double> plain = weight;
    // the network's own points are followed too, so that a corner moved by hand is honoured
    std::vector<Sample> corners;
    std::vector<char> done(net.v.size(), 0);
    for (int f = 0; f < int(net.f.size()); ++f)
      for (int k = 0; k < 4; ++k) {
        const int v = net.f[size_t(f)].corner[size_t(k)];
        if (done[size_t(v)]) continue;
        done[size_t(v)] = 1;
        const auto uv = cornerUv(k);
        corners.push_back({f, uv[0], uv[1], net.v[size_t(v)]});
      }
    const double fair[] = {0.3, 0.15, 0.08, 0.04, 0.025, 0.02, 0.015, 0.01};
    const double smooth[] = {0.3, 0.6, 1, 2, 3, 4, 6, 8};
    for (int it = 0; it < 8; ++it) {
      if (progress) progress("fitting " + std::to_string(net.f.size()) + " patches, pass " + std::to_string(it + 1) + " of 8");
      if (it > 0) {
        inParallel(s.size(), [&](std::size_t from, std::size_t to) {
          for (std::size_t i = from; i < to; ++i) closer(s[i]);
        });
        if (it >= 4) {
          std::vector<double> off(s.size());
          inParallel(s.size(), [&](std::size_t from, std::size_t to) {
            for (std::size_t i = from; i < to; ++i) off[i] = (eval(s[i].f, s[i].u, s[i].v) - s[i].to).length();
          });
          double beyond = 1e300;  // farther than this a point is a stray one
          if (stray > 0 && !off.empty()) {
            std::vector<double> sorted = off;
            const std::size_t at = std::min(sorted.size() - 1, std::size_t(double(sorted.size()) * (1 - stray)));
            std::nth_element(sorted.begin(), sorted.begin() + std::ptrdiff_t(at), sorted.end());
            beyond = std::max(sorted[at], 3 * tolerance);
          }
          for (std::size_t i = 0; i < s.size(); ++i)
            if (off[i] > beyond)
              weight[i] = plain[i] * 0.25;
            else if (off[i] > 0.7 * tolerance)
              weight[i] = std::min(weight[i] * 2, 12.0);
        }
      }
      Rows a;
      for (std::size_t i = 0; i < s.size(); ++i) row(a, s[i], weight[i]);
      for (auto& c : corners) row(a, c, 2);
      shape(a, fair[it] * fairness, smooth[it]);
      solve(a, x, it < 3 ? 100 : 200);
    }
    makeSmooth();
  }

  // Newton steps from a place on a patch to the one nearest a point, on that patch.
  void closer(Sample& q) const {
    double u = q.u, v = q.v;
    double was = (eval(q.f, u, v) - q.to).length();
    for (int it = 0; it < 3; ++it) {
      Vec3 du, dv;
      const Vec3 at = eval(q.f, u, v, &du, &dv), r = q.to - at;
      const double h11 = du.dot(du), h12 = du.dot(dv), h22 = dv.dot(dv), h = h11 * h22 - h12 * h12;
      if (h <= 1e-20) break;
      const double nu = std::clamp(u + std::clamp((h22 * r.dot(du) - h12 * r.dot(dv)) / h, -0.15, 0.15), 0.0, 1.0);
      const double nv = std::clamp(v + std::clamp((h11 * r.dot(dv) - h12 * r.dot(du)) / h, -0.15, 0.15), 0.0, 1.0);
      const double now = (eval(q.f, nu, nv) - q.to).length();
      if (now >= was) break;
      u = nu, v = nv, was = now;
    }
    q.u = u, q.v = v;
  }

  void row(Rows& a, const Sample& q, double w) const {
    const Basis bu = basis(q.u, n), bv = basis(q.v, n);
    for (int j = 0; j < 4; ++j)
      for (int i = 0; i < 4; ++i) a.term(id(q.f, bu.first + i, bv.first + j), bu.v[i] * bv.v[j]);
    a.end(q.to, w);
  }

  void run(double fairness, const Progress& progress) {
    start();
    const int per = std::max(5, n + 1);
    // points of the mesh that pull the surface to them: a fair share of each patch's
    std::vector<int> which;
    const std::size_t want = std::min(on.s.v.size(), std::max<std::size_t>(net.f.size() * size_t(per * per) * 2, 20000));
    for (std::size_t i = 0; i < want; ++i) which.push_back(int(i * on.s.v.size() / want));
    const auto normals = vertexNormals(on.s);
    const double share = std::sqrt(double(net.f.size()) * per * per / double(std::max<std::size_t>(which.size(), 1)));
    const double fair[] = {0.6, 0.25, 0.1, 0.05, 0.03, 0.02}, smooth[] = {0.3, 0.6, 1, 2, 4, 8};
    for (int it = 0; it < 6; ++it) {
      if (progress) progress("fitting " + std::to_string(net.f.size()) + " patches, pass " + std::to_string(it + 1) + " of 6");
      Rows a;
      data(a, drawn(per), it < 2 ? 1.0 : 0.5);
      if (it >= 1) data(a, pulled(which, normals), (it < 2 ? 0.5 : 1.0) * share);
      shape(a, fair[it] * fairness, smooth[it]);
      solve(a, x);
    }
    makeSmooth();
  }

  // ---- the polysurface --------------------------------------------------------------------------

  // How far the mesh lies from the surface, measured on a fine grid over every patch.
  Deviation measure(const Mesh& m, double tolerance, double* overshoot) const {
    const int per = std::clamp(int(std::sqrt(4e6 / double(std::max<std::size_t>(net.f.size(), 1)))), std::max(5, n), std::max(9, 2 * n));
    Soup grid;
    grid.v.resize(net.f.size() * size_t(per * per));
    for (std::size_t f = 0; f < net.f.size(); ++f)
      for (int j = 0; j + 1 < per; ++j)
        for (int i = 0; i + 1 < per; ++i) {
          const int a = int(f) * per * per + j * per + i;
          grid.t.push_back({a, a + 1, a + per + 1}), grid.t.push_back({a, a + per + 1, a + per});
        }
    inParallel(net.f.size(), [&](std::size_t from, std::size_t to) {
      for (std::size_t f = from; f < to; ++f)
        for (int j = 0; j < per; ++j)
          for (int i = 0; i < per; ++i) grid.v[f * size_t(per * per) + size_t(j * per + i)] = eval(int(f), i / double(per - 1), j / double(per - 1));
    });
    const meshtree::Tree tree(grid);
    Deviation d;
    std::vector<double> dist(m.v.size());
    inParallel(m.v.size(), [&](std::size_t from, std::size_t to) {
      for (std::size_t i = from; i < to; ++i) {
        Vec3 q;
        dist[i] = tree.nearest(m.v[i], 1e300, q);
      }
    });
    std::size_t in = 0;
    for (double v : dist) d.max = std::max(d.max, v), d.mean += v, d.rms += v * v, in += v <= tolerance;
    d.points = dist.size();
    if (d.points) d.mean /= double(d.points), d.rms = std::sqrt(d.rms / double(d.points)), d.within = double(in) / double(d.points);
    if (overshoot) {
      std::vector<double> far(grid.v.size());
      inParallel(grid.v.size(), [&](std::size_t from, std::size_t to) {
        for (std::size_t i = from; i < to; ++i) {
          Vec3 q;
          far[i] = on.tree->nearest(grid.v[i], 1e300, q);
        }
      });
      *overshoot = far.empty() ? 0 : *std::max_element(far.begin(), far.end());
    }
    return d;
  }

  TopoDS_Shape build() const {
    const int spans = n - 3;
    TColStd_Array1OfReal knots(1, spans + 1);
    TColStd_Array1OfInteger mults(1, spans + 1);
    for (int i = 0; i <= spans; ++i) knots.SetValue(i + 1, i / double(spans)), mults.SetValue(i + 1, i == 0 || i == spans ? 4 : 1);
    BRep_Builder b;
    const double tol = 1e-6;
    std::vector<TopoDS_Vertex> vertex(net.v.size());
    for (auto& d : net.e)
      for (int v : {d.a, d.b})
        if (vertex[size_t(v)].IsNull()) b.MakeVertex(vertex[size_t(v)], occ::P(x[size_t(v)]), tol);
    std::vector<TopoDS_Edge> edge(net.e.size());
    for (int e = 0; e < int(net.e.size()); ++e) {
      TColgp_Array1OfPnt poles(1, n);
      for (int j = 0; j < n; ++j) poles.SetValue(j + 1, occ::P(x[size_t(edgePoint(e, j))]));
      Handle(Geom_BSplineCurve) c = new Geom_BSplineCurve(poles, knots, mults, 3);
      b.MakeEdge(edge[size_t(e)], c, tol);
      b.Add(edge[size_t(e)], vertex[size_t(net.e[size_t(e)].a)].Oriented(TopAbs_FORWARD));
      b.Add(edge[size_t(e)], vertex[size_t(net.e[size_t(e)].b)].Oriented(TopAbs_REVERSED));
      b.Range(edge[size_t(e)], 0, 1);
    }
    TopoDS_Shell shell;
    b.MakeShell(shell);
    for (int f = 0; f < int(net.f.size()); ++f) {
      TColgp_Array2OfPnt poles(1, n, 1, n);
      for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) poles.SetValue(i + 1, j + 1, occ::P(x[size_t(id(f, i, j))]));
      Handle(Geom_BSplineSurface) s = new Geom_BSplineSurface(poles, knots, knots, mults, mults, 3, 3);
      TopoDS_Face face;
      b.MakeFace(face, s, tol);
      TopoDS_Wire wire;
      b.MakeWire(wire);
      for (int k = 0; k < 4; ++k) {
        const auto& nf = net.f[size_t(f)];
        const int e = nf.edge[size_t(k)];
        const bool fwd = nf.forward[size_t(k)];
        const auto from = cornerUv(fwd ? k : (k + 1) % 4), to = cornerUv(fwd ? (k + 1) % 4 : k);
        Handle(Geom2d_Line) line = new Geom2d_Line(gp_Pnt2d(from[0], from[1]), gp_Dir2d(to[0] - from[0], to[1] - from[1]));
        b.UpdateEdge(edge[size_t(e)], line, face, tol);
        b.Range(edge[size_t(e)], face, 0, 1);
        b.Add(wire, edge[size_t(e)].Oriented(fwd ? TopAbs_FORWARD : TopAbs_REVERSED));
      }
      wire.Closed(true);
      b.Add(face, wire);
      b.Add(shell, face);
    }
    bool closed = true;
    for (auto& d : net.e) closed &= d.use.size() == 2;
    // each edge and its line on the face run over the same numbers by construction
    for (auto& e : edge) b.SameRange(e, true), b.SameParameter(e, true);
    if (!closed) return shell;
    shell.Closed(true);
    TopoDS_Solid solid;
    b.MakeSolid(solid);
    b.Add(solid, shell);
    return solid;
  }

  // patches that turn back on themselves somewhere
  int folded() const {
    int out = 0;
    constexpr int per = 8;
    for (int f = 0; f < int(net.f.size()); ++f) {
      Vec3 at[per][per];
      for (int j = 0; j < per; ++j)
        for (int i = 0; i < per; ++i) {
          Vec3 du, dv;
          eval(f, (i + 0.5) / per, (j + 0.5) / per, &du, &dv);
          at[i][j] = du.cross(dv).normalized();
        }
      bool bad = false;
      for (int j = 0; j < per; ++j)
        for (int i = 0; i < per; ++i) bad |= (i + 1 < per && at[i][j].dot(at[i + 1][j]) < -0.3) || (j + 1 < per && at[i][j].dot(at[i][j + 1]) < -0.3);
      out += bad;
    }
    return out;
  }

  // the largest angle between two patches along borders meant to be smooth
  double worstKink() const {
    double worst = 0;
    for (auto& d : net.e) {
      if (d.use.size() != 2 || d.sharp) continue;
      for (double t : {0.02, 0.25, 0.5, 0.75, 0.98}) {
        Vec3 normal[2];
        for (int side = 0; side < 2; ++side) {
          const auto [f, k] = d.use[size_t(side)];
          const double s = net.f[size_t(f)].forward[size_t(k)] ? t : 1 - t;
          const auto a = cornerUv(k), b = cornerUv((k + 1) % 4);
          Vec3 du, dv;
          eval(f, a[0] + (b[0] - a[0]) * s, a[1] + (b[1] - a[1]) * s, &du, &dv);
          normal[side] = du.cross(dv);
        }
        worst = std::max(worst, angleBetween(normal[0], normal[1]));
      }
    }
    return worst;
  }
};

bool closedShell(const TopoDS_Shape& s) { return s.ShapeType() == TopAbs_SOLID; }

std::string shortNumber(double v) {
  std::ostringstream o;
  o.precision(v >= 100 ? 4 : 3);
  o << v;
  return o.str();
}


}  // namespace

Grid grid(const Mesh& m, const Mesh& network_, int resolution, const Progress& progress) {
  if (network_.f.empty()) throw GeometryError("there is no patch network to lay a grid on");
  for (auto& f : network_.f)
    if (!f.quad()) throw GeometryError("every patch of the network must have four sides");
  const Surface on(welded(m));
  if (on.s.t.size() < 4) throw GeometryError("the mesh has too few faces");
  Grid out;
  const int asked = resolution > 0 ? std::clamp(resolution, 2, 64) : estimate(m).resolution;
  // no more cells than can be shown and turned about
  const int r = std::max(2, std::min(asked, int(std::sqrt(600000.0 / double(network_.f.size())))));
  out.resolution = r;
  if (progress) progress("laying a grid of " + std::to_string(r) + " x " + std::to_string(r) + " on " + std::to_string(network_.f.size()) + " patches");
  const std::size_t each = size_t((r + 1) * (r + 1)), faces = network_.f.size();
  out.mesh.v.resize(faces * each);
  out.mesh.f.resize(faces * size_t(r * r));
  out.mesh.faceColor.assign(out.mesh.f.size(), Color{120, 170, 215});
  std::vector<char> bad(out.mesh.f.size(), 0);
  inParallel(faces, [&](std::size_t from, std::size_t to) {
    for (std::size_t f = from; f < to; ++f) {
      const auto& q = network_.f[f];
      const Vec3 c[4] = {network_.v[size_t(q.a)], network_.v[size_t(q.b)], network_.v[size_t(q.c)], network_.v[size_t(q.d)]};
      const Vec3 like = (c[2] - c[0]).cross(c[3] - c[1]).normalized();
      std::vector<int> face(each, -1);
      for (int j = 0; j <= r; ++j)
        for (int i = 0; i <= r; ++i) {
          const double u = i / double(r), v = j / double(r);
          const Vec3 p = c[0] * ((1 - u) * (1 - v)) + c[1] * (u * (1 - v)) + c[2] * (u * v) + c[3] * ((1 - u) * v);
          const std::size_t at = size_t(j * (r + 1) + i);
          out.mesh.v[f * each + at] = on.nearest(p, like, &face[at]);
        }
      for (int j = 0; j < r; ++j)
        for (int i = 0; i < r; ++i) {
          const int a = int(f * each) + j * (r + 1) + i;
          const std::size_t cell = f * size_t(r * r) + size_t(j * r + i);
          out.mesh.f[cell] = {a, a + 1, a + r + 2, a + r + 1};
          const Vec3 n = (out.mesh.v[size_t(a + r + 2)] - out.mesh.v[size_t(a)]).cross(out.mesh.v[size_t(a + r + 1)] - out.mesh.v[size_t(a + 1)]);
          const int tri = face[size_t(j * (r + 1) + i)];
          bad[cell] = tri >= 0 && n.dot(on.n[size_t(tri)]) <= 0;
        }
    }
  });
  for (std::size_t i = 0; i < bad.size(); ++i)
    if (bad[i]) ++out.tangled, out.mesh.faceColor[i] = Color{220, 50, 40};
  return out;
}

std::string Deviation::describe(double tolerance) const {
  std::ostringstream o;
  o.setf(std::ios::fixed);
  o.precision(3);
  o << "largest " << max << " mm, average " << mean << " mm, " ;
  o.precision(1);
  o << within * 100 << "% of " << points << " points within " << tolerance << " mm";
  return o.str();
}

std::string Result::summary(double tolerance) const {
  std::ostringstream o;
  o << (solid ? "solid" : "open surface") << " of " << faces << " faces" << (valid ? "" : " (the checker finds faults)");
  if (planes + cylinders + cones + spheres + tori + freeform > 0)
    o << ": " << planes << " planes, " << cylinders << " cylinders, " << cones << " cones, " << spheres << " spheres, " << tori << " tori, " << freeform << " freeform";
  o << "\n  from the mesh: " << deviation.describe(tolerance);
  o.setf(std::ios::fixed);
  o.precision(3);
  o << "\n  farthest the surface stands off the mesh: " << overshoot << " mm";
  if (freeform == 0 && planes + cylinders + cones + spheres + tori == 0) {
    o.precision(2);
    o << "\n  largest kink between smooth patches: " << worstKink << " degrees";
  }
  for (auto& n : notes) o << "\n  note: " << n;
  return o.str();
}

std::vector<Band> deviationBands(const Mesh& m, const std::vector<double>& at, double tolerance) {
  const Color colors[6] = {{60, 90, 200}, {60, 170, 200}, {90, 185, 90}, {235, 205, 60}, {235, 130, 40}, {215, 40, 40}};
  const char* names[6] = {"Within a quarter", "Within half", "Within three quarters", "Near the limit", "Over", "Over twice"};
  std::vector<int> of[6];
  for (int f = 0; f < int(m.f.size()); ++f) {
    double worst = 0;
    for (int i = 0; i < m.f[size_t(f)].size(); ++i)
      if (const std::size_t v = size_t(m.f[size_t(f)][i]); v < at.size()) worst = std::max(worst, at[v] / tolerance);
    of[worst <= 0.25 ? 0 : worst <= 0.5 ? 1 : worst <= 0.75 ? 2 : worst <= 1 ? 3 : worst <= 2 ? 4 : 5].push_back(f);
  }
  std::vector<Band> out;
  for (int k = 0; k < 6; ++k)
    if (!of[k].empty()) out.push_back({mesh::compact(mesh::withFaces(m, of[k])), colors[k], names[k]});
  return out;
}

Deviation deviation(const Mesh& m, const TopoDS_Shape& shape, double tolerance, std::vector<double>* at, double* overshoot) {
  Deviation d;
  if (shape.IsNull()) return d;
  BRepMesh_IncrementalMesh(shape, std::max(tolerance / 20, 1e-4), Standard_False, 0.15, Standard_True);
  Soup s;
  for (TopExp_Explorer x(shape, TopAbs_FACE); x.More(); x.Next()) {
    TopLoc_Location loc;
    const auto tri = BRep_Tool::Triangulation(TopoDS::Face(x.Current()), loc);
    if (tri.IsNull()) continue;
    const int base = int(s.v.size());
    for (int i = 1; i <= tri->NbNodes(); ++i) s.v.push_back(occ::toVec(tri->Node(i).Transformed(loc.Transformation())));
    for (int i = 1; i <= tri->NbTriangles(); ++i) {
      int a, b, c;
      tri->Triangle(i).Get(a, b, c);
      s.t.push_back({base + a - 1, base + b - 1, base + c - 1});
    }
  }
  if (s.t.empty()) return d;
  const meshtree::Tree tree(s);
  std::vector<double> dist(m.v.size(), 0);
  inParallel(m.v.size(), [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
      Vec3 q;
      dist[i] = tree.nearest(m.v[i], 1e300, q);
    }
  });
  std::size_t in = 0;
  for (double v : dist) d.max = std::max(d.max, v), d.mean += v, d.rms += v * v, in += v <= tolerance;
  d.points = dist.size();
  if (d.points) d.mean /= double(d.points), d.rms = std::sqrt(d.rms / double(d.points)), d.within = double(in) / double(d.points);
  if (at) *at = dist;
  if (overshoot) {
    Soup o = welded(m);
    const meshtree::Tree back(o);
    std::vector<double> far(s.v.size(), 0);
    inParallel(s.v.size(), [&](std::size_t from, std::size_t to) {
      for (std::size_t i = from; i < to; ++i) {
        Vec3 q;
        far[i] = back.nearest(s.v[i], 1e300, q);
      }
    });
    *overshoot = far.empty() ? 0 : *std::max_element(far.begin(), far.end());
  }
  return d;
}

namespace {

Result fitOn(const Mesh& m, const Mesh& network_, const Layout* placed, const FitOptions& how, const Progress& progress) {
  if (how.tolerance < 0) throw GeometryError("the tolerance must be more than zero");
  const Surface on(welded(m));
  if (on.s.t.size() < 4) throw GeometryError("the mesh has too few faces");
  const Mesh measured = asMesh(on.s);
  const double tolerance = how.tolerance > 0 ? how.tolerance : niceTolerance(on.size);
  const int first = how.control > 0 ? std::clamp(how.control, 4, 18) : 6;
  int most = how.adaptive ? std::max(first, std::clamp(how.maxControl, 4, 18)) : first;
  // a very large network with very many control points would not fit in memory
  if (most > 10) most = std::max({first, 10, std::min(most, int(std::sqrt(6e6 / double(std::max<std::size_t>(network_.f.size(), 1)))) + 1)});
  const double stray = std::clamp(how.outliers, 0.0, 10.0) / 100;
  Result best;
  bool have = false;
  double last = 1e300;
  for (int n = first;; n = std::min(n + (n < 10 ? 2 : 4), most)) {
    Fitter f(on, network(network_), n);
    f.findFolds(how.foldAngle, how.tangent);
    if (placed) f.runPlaced(how.fairness, tolerance, *placed, progress, how.resolution, stray);
    else f.run(how.fairness, progress);
    Result r;
    r.shape = f.build();
    r.solid = closedShell(r.shape);
    r.faces = int(f.net.f.size());
    r.worstKink = f.worstKink();
    if (const int bad = f.folded()) r.notes.push_back(std::to_string(bad) + " of " + std::to_string(r.faces) + " patches fold over in tight spots (deep creases, thin edges); look there before machining from it");
    if (progress) progress("checking the fit");
    r.deviation = f.measure(measured, tolerance, &r.overshoot);
    r.control = n;
    const bool met = r.deviation.max <= tolerance || r.deviation.within >= 1 - stray;
    const bool better = !have || r.deviation.max < best.deviation.max || r.deviation.within > best.deviation.within + 0.002;
    const bool enough = met || n >= most || (r.faces > 10000 && r.deviation.within >= 0.999) || (have && r.deviation.within > 0.995 && r.deviation.max > last * 0.9);
    last = r.deviation.max;
    if (better) best = std::move(r), have = true;
    if (enough) break;
  }
  if (best.faces <= 30000) {
    best.valid = BRepCheck_Analyzer(best.shape).IsValid();
  } else {
    best.valid = true;
    best.notes.push_back("too many faces for the full solid check: it was not run");
  }
  if (best.deviation.max > tolerance) {
    if (best.deviation.within >= 1 - stray)
      best.notes.push_back(shortNumber((1 - best.deviation.within) * 100) + "% of the points are farther than the tolerance and were taken as stray points (set stray points to 0 to chase them)");
    else
      best.notes.push_back("some places are farther than the tolerance from the surface; more patches would bring them closer");
  }
  return best;
}

}  // namespace

Result fit(const Mesh& m, const Mesh& network_, const FitOptions& how, const Progress& progress) {
  // A network as ConstructPatches laid it (perhaps with points moved since) is laid again, which
  // tells where every point of the mesh belongs on it. Any other is fitted by looking for the
  // nearest places.
  bool allQuads = !network_.f.empty();
  for (auto& f : network_.f) allQuads &= f.quad();
  if (allQuads) {
    LayoutOptions lay;
    lay.patches = int(network_.f.size());
    lay.foldAngle = how.foldAngle;
    for (int tries = 0; tries < 3; ++tries) {
      const Layout again = makeLayout(m, lay);
      bool same = again.network.f.size() == network_.f.size() && again.network.v.size() == network_.v.size();
      for (std::size_t i = 0; same && i < again.network.f.size(); ++i) same = again.network.f[i] == network_.f[i];
      if (same) return fitOn(m, network_, &again, how, progress);
      // the number of patches asked for was not quite the number laid
      lay.patches += int(network_.f.size()) - int(again.network.f.size());
      if (lay.patches < 6) break;
    }
  }
  return fitOn(m, network_, nullptr, how, progress);
}

Result autoSurface(const Mesh& m, const AutoOptions& how, const Progress& progress) {
  LayoutOptions lay = how.layout;
  FitOptions fo = how.fit;
  const Estimate e = estimate(m, fo.tolerance, lay.foldAngle);
  fo.tolerance = e.tolerance;
  const int most = how.maxPatches > 0 ? std::min(how.maxPatches, e.mostPatches) : e.mostPatches;
  if (lay.patches <= 0) lay.patches = std::min(e.patches, most);
  if (progress) progress("tolerance " + shortNumber(e.tolerance) + " mm, starting with about " + std::to_string(lay.patches) + " patches");
  Result best;
  bool have = false;
  double lastWithin = -1, lastMax = 1e300;
  for (;;) {
    const Layout placed = makeLayout(m, lay, progress);
    // while the network can still be made finer, one density of points is enough to judge it
    FitOptions now = fo;
    const bool last = lay.patches * 1.5 > most;
    if (!last) now.adaptive = false;
    Result r = fitOn(m, placed.network, &placed, now, progress);
    const double within = r.deviation.within, far = r.deviation.max;
    const bool met = far <= fo.tolerance || within >= 1 - std::clamp(fo.outliers, 0.0, 10.0) / 100;
    const bool better = !have || within > best.deviation.within || (within == best.deviation.within && far < best.deviation.max);
    if (better) best = std::move(r), have = true;
    // more patches that bring nothing closer: a spike or a defect no surface will follow
    const bool stuck = within > 0.99 && within < lastWithin + 0.001 && far > lastMax * 0.95;
    lastWithin = within, lastMax = far;
    if (met || last || stuck) {
      if (!met && last)
        best.notes.push_back(how.maxPatches > 0 && most == how.maxPatches ? "stopped at the most patches allowed; raise it (0 = no limit) to go closer"
                                                                          : "this is as fine as the mesh's own triangles allow; a denser mesh would let it go closer");
      break;
    }
    // the farther from the target, the bigger the step
    const double step = within < 0.9 ? 3.0 : within < 0.99 ? 2.2 : 1.6;
    lay.patches = int(std::min<double>(lay.patches * step, most));
    if (progress) progress(shortNumber(within * 100) + "% within tolerance: trying about " + std::to_string(lay.patches) + " patches");
  }
  return best;
}

}  // namespace ak::reverse
