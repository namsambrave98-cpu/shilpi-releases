// Unwrapping: cut a part along seams and lay its faces flat at real size.
//
// The display mesh of each face is welded across the edges that are not cut, giving
// islands. An island of flat faces unfolds exactly; a curved one is flattened by least
// squares conformal maps (Levy et al. 2002: angles kept) and, for the default method,
// relaxed as rigidly as possible (Liu et al. 2008: sizes kept too).
#include <akriti/mesh.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mapping.hpp>

#include "occt_util.hpp"
#include <akriti/work.hpp>

#include <BRepAdaptor_Surface.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Poly_PolygonOnTriangulation.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <tuple>

namespace ak::unwrap {

namespace {

struct Uv {
  double x = 0, y = 0;
  Uv operator-(const Uv& o) const { return {x - o.x, y - o.y}; }
  Uv operator+(const Uv& o) const { return {x + o.x, y + o.y}; }
  Uv operator*(double s) const { return {x * s, y * s}; }
};
double cross(const Uv& a, const Uv& b) { return a.x * b.y - a.y * b.x; }

struct DisjointSet {
  std::vector<int> p;
  explicit DisjointSet(int n) : p(std::size_t(n)) { std::iota(p.begin(), p.end(), 0); }
  int find(int a) {
    while (p[std::size_t(a)] != a) a = p[std::size_t(a)] = p[std::size_t(p[std::size_t(a)])];
    return a;
  }
  void join(int a, int b) { p[std::size_t(find(a))] = find(b); }
};

// The part as one mesh: corners per face, numbered on, plus the face each belongs to.
struct Mesh {
  std::vector<Vec3> p;
  std::vector<std::array<int, 3>> tri;
  std::vector<int> triFace;                    // 0-based
  std::vector<int> faceStart;                  // first corner of each face; one more at the end
  std::vector<float> st;
};

Mesh meshOf(const TopoDS_Shape& s, const TopTools_IndexedMapOfShape& faces) {
  Mesh m;
  tessellate(s);  // the same mesh the views use
  for (int fi = 1; fi <= faces.Extent(); ++fi) {
    m.faceStart.push_back(int(m.p.size()));
    const TopoDS_Face& f = TopoDS::Face(faces(fi));
    TopLoc_Location loc;
    Handle(Poly_Triangulation) t = BRep_Tool::Triangulation(f, loc);
    if (t.IsNull()) continue;
    const int base = int(m.p.size());
    const bool rev = f.Orientation() == TopAbs_REVERSED;
    for (int i = 1; i <= t->NbNodes(); ++i) {
      m.p.push_back(occ::toVec(t->Node(i).Transformed(loc.Transformation())));
      gp_Pnt2d q = t->HasUVNodes() ? t->UVNode(i) : gp_Pnt2d(0, 0);
      m.st.push_back(float(q.X())), m.st.push_back(float(q.Y()));
    }
    for (int i = 1; i <= t->NbTriangles(); ++i) {
      int a, b, c;
      t->Triangle(i).Get(a, b, c);
      if (rev) std::swap(b, c);
      m.tri.push_back({base + a - 1, base + b - 1, base + c - 1});
      m.triFace.push_back(fi - 1);
    }
  }
  m.faceStart.push_back(int(m.p.size()));
  return m;
}

// ---- flattening one island -----------------------------------------------------------------------

struct Island {
  std::vector<Vec3> p;                    // welded corners
  std::vector<std::array<int, 3>> tri;
  std::vector<Uv> uv;
};

// A triangle laid flat: corner 0 at the origin, corner 1 on +x. False if it has no area.
bool flat(const Island& m, std::size_t t, Uv q[3]) {
  const auto& k = m.tri[t];
  Vec3 a = m.p[std::size_t(k[1])] - m.p[std::size_t(k[0])], b = m.p[std::size_t(k[2])] - m.p[std::size_t(k[0])];
  double l = a.length();
  if (l < 1e-9) return false;
  Vec3 x = a / l, n = a.cross(b);
  double nl = n.length();
  if (nl < 1e-12) return false;
  Vec3 y = (n / nl).cross(x);
  q[0] = {}, q[1] = {l, 0}, q[2] = {b.dot(x), b.dot(y)};
  return q[2].y > 1e-9;
}

// Unfold triangle by triangle from a first one: exact for flat and folded-flat islands,
// and a fair start for the others.
void unfold(Island& m) {
  std::map<std::pair<int, int>, std::vector<int>> edgeTris;
  auto key = [](int a, int b) { return a < b ? std::pair{a, b} : std::pair{b, a}; };
  for (std::size_t t = 0; t < m.tri.size(); ++t)
    for (int e = 0; e < 3; ++e) edgeTris[key(m.tri[t][std::size_t(e)], m.tri[t][std::size_t((e + 1) % 3)])].push_back(int(t));
  m.uv.assign(m.p.size(), {});
  std::vector<char> placed(m.p.size(), 0), done(m.tri.size(), 0);
  std::vector<int> queue;
  for (std::size_t s = 0; s < m.tri.size() && queue.empty(); ++s) {
    Uv q[3];
    if (!flat(m, s, q)) continue;
    for (int i = 0; i < 3; ++i) m.uv[std::size_t(m.tri[s][std::size_t(i)])] = q[i], placed[std::size_t(m.tri[s][std::size_t(i)])] = 1;
    done[s] = 1;
    queue.push_back(int(s));
  }
  for (std::size_t h = 0; h < queue.size(); ++h) {
    const auto t = m.tri[std::size_t(queue[h])];
    for (int e = 0; e < 3; ++e)
      for (int o : edgeTris[key(t[std::size_t(e)], t[std::size_t((e + 1) % 3)])]) {
        if (done[std::size_t(o)]) continue;
        done[std::size_t(o)] = 1;
        const auto& k = m.tri[std::size_t(o)];
        // Turn it so its edge ab is the shared one, c the new corner.
        for (int r = 0; r < 3; ++r) {
          int a = k[std::size_t(r)], b = k[std::size_t((r + 1) % 3)], c = k[std::size_t((r + 2) % 3)];
          if (key(a, b) != key(t[std::size_t(e)], t[std::size_t((e + 1) % 3)])) continue;
          if (!placed[std::size_t(c)]) {
            Vec3 ab = m.p[std::size_t(b)] - m.p[std::size_t(a)], ac = m.p[std::size_t(c)] - m.p[std::size_t(a)];
            double l = ab.length();
            Uv A = m.uv[std::size_t(a)], d = m.uv[std::size_t(b)] - A;
            double dl = std::hypot(d.x, d.y);
            if (l > 1e-12 && dl > 1e-12) {
              Uv x = d * (1 / dl), y{-x.y, x.x};
              double cx = ac.dot(ab) / l, cy = ab.cross(ac).length() / l;
              m.uv[std::size_t(c)] = A + x * cx + y * cy;
            } else {
              m.uv[std::size_t(c)] = A;
            }
            placed[std::size_t(c)] = 1;
          }
          break;
        }
        queue.push_back(o);
      }
  }
}

double worstStretch(const Island& m) {
  double worst = 1;
  for (std::size_t t = 0; t < m.tri.size(); ++t) {
    Uv q[3];
    if (!flat(m, t, q)) continue;
    const auto& k = m.tri[t];
    double area = 0.5 * q[1].x * q[2].y;
    if (area < 1e-6) continue;
    for (int e = 0; e < 3; ++e) {
      double l3 = std::hypot(q[(e + 1) % 3].x - q[e].x, q[(e + 1) % 3].y - q[e].y);
      Uv d = m.uv[std::size_t(k[std::size_t((e + 1) % 3)])] - m.uv[std::size_t(k[std::size_t(e)])];
      double l2 = std::hypot(d.x, d.y);
      if (l3 < 1e-6) continue;
      worst = std::max(worst, l2 < 1e-12 ? 1e6 : std::max(l2 / l3, l3 / l2));
    }
    Uv a = m.uv[std::size_t(k[1])] - m.uv[std::size_t(k[0])], b = m.uv[std::size_t(k[2])] - m.uv[std::size_t(k[0])];
    if (cross(a, b) <= 0) worst = std::max(worst, 1e6);  // turned over
  }
  return worst;
}

// Conjugate gradients for a symmetric system given as rows of (column, value).
using Rows = std::vector<std::vector<std::pair<int, double>>>;
void solveCg(const Rows& A, const std::vector<double>& b, std::vector<double>& x, int maxIt, double tol) {
  const std::size_t n = b.size();
  std::vector<double> r(n), z(n), p(n), q(n), inv(n, 1);
  for (std::size_t i = 0; i < n; ++i)
    for (auto& [j, v] : A[i])
      if (std::size_t(j) == i && v > 1e-300) inv[i] = 1 / v;
  auto mul = [&](const std::vector<double>& v, std::vector<double>& o) {
    for (std::size_t i = 0; i < n; ++i) {
      double s = 0;
      for (auto& [j, a] : A[i]) s += a * v[std::size_t(j)];
      o[i] = s;
    }
  };
  mul(x, q);
  double rz = 0, bn = 0;
  for (std::size_t i = 0; i < n; ++i) r[i] = b[i] - q[i], z[i] = inv[i] * r[i], p[i] = z[i], rz += r[i] * z[i], bn += b[i] * b[i] * inv[i];
  for (int it = 0; it < maxIt && rz > tol * tol * std::max(bn, 1e-30); ++it) {
    mul(p, q);
    double pq = 0;
    for (std::size_t i = 0; i < n; ++i) pq += p[i] * q[i];
    if (!(pq > 0)) break;
    double al = rz / pq, rz2 = 0;
    for (std::size_t i = 0; i < n; ++i) x[i] += al * p[i], r[i] -= al * q[i], z[i] = inv[i] * r[i], rz2 += r[i] * z[i];
    double be = rz2 / rz;
    rz = rz2;
    for (std::size_t i = 0; i < n; ++i) p[i] = z[i] + be * p[i];
  }
}

// Least squares conformal map, two corners held where the start has them.
void conformal(Island& m) {
  const std::size_t n = m.p.size();
  // The two corners farthest apart along the island.
  std::size_t f0 = 0, f1 = 0;
  for (int pass = 0; pass < 2; ++pass) {
    double best = -1;
    std::size_t from = pass ? f1 : 0;
    if (pass) f0 = f1;
    for (std::size_t i = 0; i < n; ++i)
      if (double d = (m.p[i] - m.p[from]).length(); d > best) best = d, f1 = i;
  }
  if (f0 == f1) return;
  // Each triangle asks that the map be a turn and a scale: two equations per triangle.
  // Unknowns are (u0, v0, u1, v1, ...); the normal equations are assembled directly.
  std::vector<std::map<int, double>> A(2 * n);
  for (std::size_t t = 0; t < m.tri.size(); ++t) {
    Uv q[3];
    if (!flat(m, t, q)) continue;
    double area2 = q[1].x * q[2].y, w = 1 / std::sqrt(area2);
    double re[3], im[3];
    for (int i = 0; i < 3; ++i) {
      Uv e = q[(i + 2) % 3] - q[(i + 1) % 3];  // opposite edge
      re[i] = e.x * w, im[i] = e.y * w;
    }
    // Row 1: sum re*u - im*v = 0; row 2: sum im*u + re*v = 0.
    int idx[6];
    double r1[6], r2[6];
    for (int i = 0; i < 3; ++i) {
      idx[i * 2] = m.tri[t][std::size_t(i)] * 2, idx[i * 2 + 1] = idx[i * 2] + 1;
      r1[i * 2] = re[i], r1[i * 2 + 1] = -im[i];
      r2[i * 2] = im[i], r2[i * 2 + 1] = re[i];
    }
    for (int a = 0; a < 6; ++a)
      for (int b = 0; b < 6; ++b) A[std::size_t(idx[a])][idx[b]] += r1[a] * r1[b] + r2[a] * r2[b];
  }
  const double d = (m.p[f1] - m.p[f0]).length();
  std::vector<double> x(2 * n), b(2 * n, 0);
  for (std::size_t i = 0; i < n; ++i) x[2 * i] = m.uv[i].x, x[2 * i + 1] = m.uv[i].y;
  Uv s0 = m.uv[f0], dir = m.uv[f1] - s0;
  double dl = std::hypot(dir.x, dir.y);
  dir = dl > 1e-9 ? dir * (1 / dl) : Uv{1, 0};
  std::map<int, double> held = {{int(2 * f0), s0.x}, {int(2 * f0 + 1), s0.y}, {int(2 * f1), s0.x + dir.x * d}, {int(2 * f1 + 1), s0.y + dir.y * d}};
  Rows R(2 * n);
  for (std::size_t i = 0; i < 2 * n; ++i) {
    if (auto h = held.find(int(i)); h != held.end()) {
      R[i] = {{int(i), 1.0}};
      b[i] = x[i] = h->second;
      continue;
    }
    for (auto& [j, v] : A[i]) {
      if (auto h = held.find(j); h != held.end()) b[i] -= v * h->second;
      else R[i].push_back({j, v});
    }
    if (R[i].empty()) R[i] = {{int(i), 1.0}}, b[i] = x[i];
  }
  solveCg(R, b, x, 4000, 1e-9);
  for (std::size_t i = 0; i < n; ++i) m.uv[i] = {x[2 * i], x[2 * i + 1]};
  // Back to real size overall.
  double a3 = 0, a2 = 0;
  for (std::size_t t = 0; t < m.tri.size(); ++t) {
    Uv q[3];
    if (!flat(m, t, q)) continue;
    const auto& k = m.tri[t];
    a3 += q[1].x * q[2].y;
    a2 += std::abs(cross(m.uv[std::size_t(k[1])] - m.uv[std::size_t(k[0])], m.uv[std::size_t(k[2])] - m.uv[std::size_t(k[0])]));
  }
  if (a2 > 1e-12) {
    double k = std::sqrt(a3 / a2);
    for (auto& q : m.uv) q = q * k;
  }
}

// As rigid as possible: turn each triangle to fit the layout, then fit the layout to them.
void rigid(Island& m, int rounds, const std::vector<char>& held = {}) {
  const std::size_t n = m.p.size();
  Rows L(n);
  std::vector<std::map<int, double>> W(n);
  struct T {
    Uv q[3];
    double cot[3];  // of the angle opposite edge i -> i + 1
    bool ok = false;
  };
  std::vector<T> ts(m.tri.size());
  for (std::size_t t = 0; t < m.tri.size(); ++t) {
    T& x = ts[t];
    if (!(x.ok = flat(m, t, x.q))) continue;
    for (int i = 0; i < 3; ++i) {
      Uv a = x.q[i] - x.q[(i + 2) % 3], b = x.q[(i + 1) % 3] - x.q[(i + 2) % 3];
      x.cot[i] = std::clamp((a.x * b.x + a.y * b.y) / std::max(std::abs(cross(a, b)), 1e-12), 0.02, 50.0);
      int p = m.tri[t][std::size_t(i)], q = m.tri[t][std::size_t((i + 1) % 3)];
      W[std::size_t(p)][q] -= x.cot[i], W[std::size_t(q)][p] -= x.cot[i];
      W[std::size_t(p)][p] += x.cot[i], W[std::size_t(q)][q] += x.cot[i];
    }
  }
  auto fixed = [&](std::size_t i) { return held.empty() ? i == 0 : held[i] != 0; };
  for (std::size_t i = 0; i < n; ++i) {
    for (auto& [j, v] : W[i])
      if (!fixed(i) && !fixed(std::size_t(j))) L[i].push_back({j, v});
    if (L[i].empty()) L[i] = {{int(i), 1.0}};
  }
  std::vector<double> x(n), y(n), bx(n), by(n);
  const Uv o = m.uv[0];
  for (std::size_t i = 0; i < n; ++i) x[i] = m.uv[i].x - o.x, y[i] = m.uv[i].y - o.y;
  for (int r = 0; r < rounds; ++r) {
    std::fill(bx.begin(), bx.end(), 0);
    std::fill(by.begin(), by.end(), 0);
    for (std::size_t t = 0; t < ts.size(); ++t) {
      if (!ts[t].ok) continue;
      double c = 0, s = 0;
      const auto& k = m.tri[t];
      for (int i = 0; i < 3; ++i) {
        std::size_t p = std::size_t(k[std::size_t(i)]), q = std::size_t(k[std::size_t((i + 1) % 3)]);
        Uv e = ts[t].q[(i + 1) % 3] - ts[t].q[i];
        double dx = x[q] - x[p], dy = y[q] - y[p];
        c += ts[t].cot[i] * (e.x * dx + e.y * dy);
        s += ts[t].cot[i] * (e.x * dy - e.y * dx);
      }
      double l = std::hypot(c, s);
      c = l > 1e-300 ? c / l : 1, s = l > 1e-300 ? s / l : 0;
      for (int i = 0; i < 3; ++i) {
        std::size_t p = std::size_t(k[std::size_t(i)]), q = std::size_t(k[std::size_t((i + 1) % 3)]);
        Uv e = ts[t].q[(i + 1) % 3] - ts[t].q[i];
        double ex = ts[t].cot[i] * (c * e.x - s * e.y), ey = ts[t].cot[i] * (s * e.x + c * e.y);
        bx[p] -= ex, by[p] -= ey, bx[q] += ex, by[q] += ey;
      }
    }
    for (std::size_t i = 0; i < n; ++i) {
      if (fixed(i) || W[i].empty()) bx[i] = x[i], by[i] = y[i];
      else if (!held.empty())
        for (auto& [j, v] : W[i])
          if (fixed(std::size_t(j))) bx[i] -= v * x[std::size_t(j)], by[i] -= v * y[std::size_t(j)];
    }
    std::vector<double> before = x;
    solveCg(L, bx, x, 400, 1e-8);
    solveCg(L, by, y, 400, 1e-8);
    double move = 0, size = 0;
    for (std::size_t i = 0; i < n; ++i) move = std::max(move, std::abs(x[i] - before[i])), size = std::max(size, std::abs(x[i]));
    if (move < 1e-6 * std::max(size, 1e-9)) break;
  }
  for (std::size_t i = 0; i < n; ++i) m.uv[i] = {x[i] + o.x, y[i] + o.y};
}

void flatten(Island& m, Method method) {
  unfold(m);
  if (worstStretch(m) < 1.0005) return;  // lies flat as it is
  conformal(m);
  if (method == Method::AsRigidAsPossible) {
    Island before = m;
    rigid(m, 60);
    // Only kept when it helped (it can turn small triangles over).
    if (worstStretch(m) > worstStretch(before) && worstStretch(m) > 1e5) m = before;
  }
}

// Turn an island so its box is smallest, longest side along u.
void straighten(std::vector<Uv>& uv) {
  double best = 1e300, ang = 0;
  auto boxAt = [&](double a, double& w, double& h) {
    double c = std::cos(a), s = std::sin(a), x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (auto& q : uv) {
      double x = c * q.x - s * q.y, y = s * q.x + c * q.y;
      x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
    }
    w = x1 - x0, h = y1 - y0;
  };
  const double step = 3.14159265358979 / 180;
  double w, h;
  for (int i = 0; i < 90; ++i)
    if (boxAt(i * step, w, h); w * h < best * (1 - 1e-6)) best = w * h, ang = i * step;
  for (double d = step / 2; d > 1e-7; d /= 2)
    for (double a : {ang - d, ang + d})
      if (boxAt(a, w, h); w * h < best) best = w * h, ang = a;
  boxAt(ang, w, h);
  if (h > w) ang += 3.14159265358979 / 2;
  double c = std::cos(ang), s = std::sin(ang);
  for (auto& q : uv) q = {c * q.x - s * q.y, s * q.x + c * q.y};
}

// All islands inside the unit square, at one scale.
void finish(UvLayout& out, double gapMm) {
  out.mmPerUnit = 1;
  double total = 0;
  for (auto& f : out.faces)
    for (std::size_t t = 0; t + 2 < f.tri.size(); t += 3) {
      const float *a = &f.uv[f.tri[t] * 2], *b = &f.uv[f.tri[t + 1] * 2], *c = &f.uv[f.tri[t + 2] * 2];
      total += 0.5 * std::abs((double(b[0]) - a[0]) * (double(c[1]) - a[1]) - (double(c[0]) - a[0]) * (double(b[1]) - a[1]));
    }
  pack(out, std::clamp(gapMm / std::max(std::sqrt(total) * 1.2, 1e-6), 0.0005, 0.02));
}

// A polygon mesh: its faces are gathered into pieces that look about one way (or lie between the
// seams that were picked), and each piece is laid flat. A piece is one UvFace: see UvFace::st.
UvLayout runMesh(const ak::Mesh& m, const mesh::Topology& t, const Options& opt) {
  const int nf = int(m.f.size());
  std::vector<Vec3> normal(static_cast<std::size_t>(nf));
  for (int f = 0; f < nf; ++f) normal[std::size_t(f)] = mesh::faceNormal(m, f);
  std::vector<char> cut(t.edges.size(), 0);
  const double limit = std::cos(opt.sharpAngle * 3.14159265358979 / 180);
  for (std::size_t e = 0; e < t.edges.size(); ++e) {
    const auto& u = t.edges[e].uses;
    cut[e] = u.size() != 2 || (opt.automatic && normal[std::size_t(u[0][0])].dot(normal[std::size_t(u[1][0])]) < limit);
  }
  if (!opt.automatic)
    for (int e : opt.seams)
      if (e >= 1 && std::size_t(e) <= cut.size()) cut[std::size_t(e) - 1] = 1;
  std::vector<int> piece(std::size_t(nf), -1);
  int pieces = 0;
  for (int f0 = 0; f0 < nf; ++f0) {
    if (piece[std::size_t(f0)] >= 0) continue;
    std::vector<int> todo{f0};
    Vec3 sum = normal[std::size_t(f0)];
    piece[std::size_t(f0)] = pieces;
    for (std::size_t h = 0; h < todo.size(); ++h)
      for (int k = 0; k < m.f[std::size_t(todo[h])].size(); ++k) {
        const int e = t.sides[std::size_t(todo[h])][std::size_t(k)];
        if (e < 0 || cut[std::size_t(e)]) continue;
        for (auto& u : t.edges[std::size_t(e)].uses) {
          if (piece[std::size_t(u[0])] >= 0) continue;
          // Left to itself, a piece stays within what lies flat without much stretch.
          const Vec3& n = normal[std::size_t(u[0])];
          if (opt.automatic && n.length() > 0.5 && n.dot(sum.normalized()) < 0.55) continue;
          piece[std::size_t(u[0])] = pieces, sum += n, todo.push_back(u[0]);
        }
      }
    ++pieces;
  }
  std::vector<int> start(std::size_t(nf) + 1, 0);
  for (int f = 0; f < nf; ++f) start[std::size_t(f) + 1] = start[std::size_t(f)] + m.f[std::size_t(f)].size();
  DisjointSet weld(start.back());
  UvLayout out;
  for (std::size_t e = 0; e < t.edges.size(); ++e) {
    const auto& u = t.edges[e].uses;
    if (u.size() != 2) continue;
    const int a = u[0][0], b = u[1][0];
    if (cut[e] || piece[std::size_t(a)] != piece[std::size_t(b)]) {
      out.seams.push_back(int(e) + 1);
      continue;
    }
    auto corner = [&](int f, int k) { return start[std::size_t(f)] + k % m.f[std::size_t(f)].size(); };
    auto place = [&](int f, int k) { return t.at[std::size_t(m.f[std::size_t(f)][k % m.f[std::size_t(f)].size()])]; };
    const bool same = place(a, u[0][1]) == place(b, u[1][1]);
    weld.join(corner(a, u[0][1]), corner(b, u[1][1] + (same ? 0 : 1)));
    weld.join(corner(a, u[0][1] + 1), corner(b, u[1][1] + (same ? 1 : 0)));
  }
  std::vector<std::vector<int>> of(static_cast<std::size_t>(pieces));
  for (int f = 0; f < nf; ++f) of[std::size_t(piece[std::size_t(f)])].push_back(f);
  for (int g = 0; g < pieces; ++g) {
    work::check();
    Island is;
    std::map<int, int> local;
    UvFace u;
    u.island = g;
    std::vector<int> at;
    for (int f : of[std::size_t(g)]) {
      const auto& q = m.f[std::size_t(f)];
      const std::uint32_t first = std::uint32_t(at.size());
      int k[4] = {};
      for (int i = 0; i < q.size(); ++i) {
        auto [it, fresh] = local.try_emplace(weld.find(start[std::size_t(f)] + i), int(is.p.size()));
        if (fresh) is.p.push_back(m.v[std::size_t(q[i])]);
        k[i] = it->second, at.push_back(it->second);
        u.st.push_back(float(f)), u.st.push_back(float(i));
      }
      for (int i = 1; i + 1 < q.size(); ++i) {
        if (k[0] != k[i] && k[i] != k[i + 1] && k[0] != k[i + 1]) is.tri.push_back({k[0], k[i], k[i + 1]});
        for (std::uint32_t c : {0u, std::uint32_t(i), std::uint32_t(i + 1)}) u.tri.push_back(first + c);
      }
    }
    if (is.tri.empty()) is.uv.assign(is.p.size(), {});
    else flatten(is, opt.method), straighten(is.uv);
    for (int c : at) u.uv.push_back(float(is.uv[std::size_t(c)].x)), u.uv.push_back(float(is.uv[std::size_t(c)].y));
    out.faces.push_back(std::move(u));
  }
  finish(out, opt.gapMm);
  return out;
}

}  // namespace

UvLayout run(const TopoDS_Shape& s, const Options& opt) {
  if (auto poly = mesh::of(s)) {
    if (poly->f.empty()) throw GeometryError("there are no faces to unwrap");
    return runMesh(*poly, *mesh::topologyOf(s), opt);
  }
  TopTools_IndexedMapOfShape faces, edges;
  TopExp::MapShapes(s, TopAbs_FACE, faces);
  TopExp::MapShapes(s, TopAbs_EDGE, edges);
  if (faces.Extent() == 0) throw GeometryError("there are no faces to unwrap");
  Mesh m = meshOf(s, faces);
  if (m.tri.empty()) throw GeometryError("the part could not be meshed");
  const int nf = faces.Extent();

  // Corner pairs along each edge, face by face.
  TopTools_IndexedDataMapOfShapeListOfShape edgeFaces;
  TopExp::MapShapesAndAncestors(s, TopAbs_EDGE, TopAbs_FACE, edgeFaces);
  struct Side {
    int face;
    std::vector<int> corners;  // global numbers
  };
  std::vector<std::vector<Side>> sides(std::size_t(edges.Extent()) + 1);
  for (int ei = 1; ei <= edges.Extent(); ++ei) {
    const TopoDS_Edge& e = TopoDS::Edge(edges(ei));
    if (BRep_Tool::Degenerated(e)) {
      // A pole: one point in space, many corners in the mesh, on the same face.
      for (int fi = 1; fi <= nf; ++fi) {
        TopLoc_Location loc;
        auto t = BRep_Tool::Triangulation(TopoDS::Face(faces(fi)), loc);
        if (t.IsNull()) continue;
        auto pl = BRep_Tool::PolygonOnTriangulation(e, t, loc);
        if (pl.IsNull()) continue;
        Side sd{fi - 1, {}};
        for (int i = 1; i <= pl->NbNodes(); ++i) sd.corners.push_back(m.faceStart[std::size_t(fi) - 1] + pl->Node(i) - 1);
        (void)sd;  // the corners stay apart: the pole opens out
      }
      continue;
    }
    if (!edgeFaces.Contains(e)) continue;
    std::set<int> seen;
    for (TopTools_ListOfShape::Iterator it(edgeFaces.FindFromKey(e)); it.More(); it.Next()) {
      int fi = faces.FindIndex(it.Value());
      if (!fi || !seen.insert(fi).second) continue;
      const TopoDS_Face& f = TopoDS::Face(faces(fi));
      TopLoc_Location loc;
      auto t = BRep_Tool::Triangulation(f, loc);
      if (t.IsNull()) continue;
      auto add = [&](const Handle(Poly_PolygonOnTriangulation) & pl) {
        if (pl.IsNull()) return;
        Side sd{fi - 1, {}};
        for (int i = 1; i <= pl->NbNodes(); ++i) sd.corners.push_back(m.faceStart[std::size_t(fi) - 1] + pl->Node(i) - 1);
        sides[std::size_t(ei)].push_back(std::move(sd));
      };
      add(BRep_Tool::PolygonOnTriangulation(TopoDS::Edge(e.Oriented(TopAbs_FORWARD)), t, loc));
      if (BRep_Tool::IsClosed(e, f)) add(BRep_Tool::PolygonOnTriangulation(TopoDS::Edge(e.Oriented(TopAbs_REVERSED)), t, loc));
    }
  }

  // Which edges stay joined.
  std::set<int> seams(opt.seams.begin(), opt.seams.end());
  std::vector<char> open(std::size_t(edges.Extent()) + 1, 0);
  if (opt.automatic) {
    seams.clear();
    // Mean normal per face corner strip tells how sharp an edge is.
    auto normalNear = [&](const Side& sd) {
      std::set<int> c(sd.corners.begin(), sd.corners.end());
      Vec3 n;
      for (std::size_t t = 0; t < m.tri.size(); ++t) {
        if (m.triFace[t] != sd.face) continue;
        int hit = 0;
        for (int k : m.tri[t]) hit += c.count(k) ? 1 : 0;
        if (hit < 2) continue;
        const auto& k = m.tri[t];
        n += (m.p[std::size_t(k[1])] - m.p[std::size_t(k[0])]).cross(m.p[std::size_t(k[2])] - m.p[std::size_t(k[0])]);
      }
      return n.normalized();
    };
    const double limit = std::cos(opt.sharpAngle * 3.14159265358979 / 180);
    for (int ei = 1; ei <= edges.Extent(); ++ei) {
      const auto& sd = sides[std::size_t(ei)];
      if (sd.size() != 2) continue;
      if (sd[0].face == sd[1].face) seams.insert(ei);  // where a round face closes on itself
      else if (normalNear(sd[0]).dot(normalNear(sd[1])) < limit) seams.insert(ei);
    }
  }
  DisjointSet weld(int(m.p.size())), group(nf);
  auto length = [&](int ei) {
    const auto& c = sides[std::size_t(ei)][0].corners;
    double l = 0;
    for (std::size_t i = 1; i < c.size(); ++i) l += (m.p[std::size_t(c[i])] - m.p[std::size_t(c[i - 1])]).length();
    return l;
  };
  // Longest edges join first. An edge that would close a ring of faces is cut instead, unless the
  // person chose the seams: then their choice stands.
  std::vector<int> order;
  for (int ei = 1; ei <= edges.Extent(); ++ei)
    if (sides[std::size_t(ei)].size() == 2 && !seams.count(ei)) order.push_back(ei);
  std::vector<double> len(std::size_t(edges.Extent()) + 1, 0);
  for (int ei : order) len[std::size_t(ei)] = length(ei);
  std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return len[std::size_t(a)] > len[std::size_t(b)]; });
  for (int ei : order) {
    const auto &a = sides[std::size_t(ei)][0], &b = sides[std::size_t(ei)][1];
    if (a.corners.size() != b.corners.size() || a.corners.empty()) continue;
    if (opt.automatic && group.find(a.face) == group.find(b.face)) continue;
    // Both follow the edge, so corners match one to one (the second may run the other way).
    bool same = (m.p[std::size_t(a.corners[0])] - m.p[std::size_t(b.corners[0])]).length() <= (m.p[std::size_t(a.corners[0])] - m.p[std::size_t(b.corners.back())]).length();
    for (std::size_t i = 0; i < a.corners.size(); ++i) weld.join(a.corners[i], b.corners[same ? i : b.corners.size() - 1 - i]);
    group.join(a.face, b.face);
    open[std::size_t(ei)] = 1;
  }

  UvLayout out;
  out.faces.resize(std::size_t(nf));
  std::map<int, int> number;
  for (int f = 0; f < nf; ++f) {
    int g = group.find(f);
    auto it = number.try_emplace(g, int(number.size())).first;
    out.faces[std::size_t(f)].island = it->second;
  }
  for (int ei = 1; ei <= edges.Extent(); ++ei)
    if (sides[std::size_t(ei)].size() == 2 && !open[std::size_t(ei)]) out.seams.push_back(ei);

  std::vector<Uv> uv(m.p.size());
  for (int g = 0; g < int(number.size()); ++g) {
    Island is;
    std::map<int, int> local;
    for (std::size_t t = 0; t < m.tri.size(); ++t) {
      if (out.faces[std::size_t(m.triFace[t])].island != g) continue;
      std::array<int, 3> k{};
      for (int i = 0; i < 3; ++i) {
        int c = weld.find(m.tri[t][std::size_t(i)]);
        auto [it, fresh] = local.try_emplace(c, int(is.p.size()));
        if (fresh) is.p.push_back(m.p[std::size_t(c)]);
        k[std::size_t(i)] = it->second;
      }
      if (k[0] != k[1] && k[1] != k[2] && k[0] != k[2]) is.tri.push_back(k);
    }
    if (is.tri.empty()) continue;
    flatten(is, opt.method);
    straighten(is.uv);
    for (int f = 0; f < nf; ++f)
      if (out.faces[std::size_t(f)].island == g)
        for (int c = m.faceStart[std::size_t(f)]; c < m.faceStart[std::size_t(f) + 1]; ++c)
          if (auto it = local.find(weld.find(c)); it != local.end()) uv[std::size_t(c)] = is.uv[std::size_t(it->second)];
  }
  for (int f = 0; f < nf; ++f) {
    UvFace& u = out.faces[std::size_t(f)];
    const int a = m.faceStart[std::size_t(f)], b = m.faceStart[std::size_t(f) + 1];
    u.st.assign(m.st.begin() + a * 2, m.st.begin() + b * 2);
    for (int c = a; c < b; ++c) u.uv.push_back(float(uv[std::size_t(c)].x)), u.uv.push_back(float(uv[std::size_t(c)].y));
  }
  for (std::size_t t = 0; t < m.tri.size(); ++t) {
    UvFace& u = out.faces[std::size_t(m.triFace[t])];
    for (int k : m.tri[t]) u.tri.push_back(std::uint32_t(k - m.faceStart[std::size_t(m.triFace[t])]));
  }
  finish(out, opt.gapMm);
  return out;
}

void pack(UvLayout& l, double gap) {
  struct Box {
    int id;
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300, x = 0, y = 0;
    bool turned = false;
    double w() const { return turned ? y1 - y0 : x1 - x0; }
    double h() const { return turned ? x1 - x0 : y1 - y0; }
  };
  std::map<int, Box> boxes;
  for (auto& f : l.faces)
    for (std::size_t i = 0; i + 1 < f.uv.size(); i += 2) {
      Box& b = boxes.try_emplace(f.island, Box{f.island}).first->second;
      b.x0 = std::min(b.x0, double(f.uv[i])), b.x1 = std::max(b.x1, double(f.uv[i]));
      b.y0 = std::min(b.y0, double(f.uv[i + 1])), b.y1 = std::max(b.y1, double(f.uv[i + 1]));
    }
  if (boxes.empty()) return;
  std::vector<Box*> order;
  double area = 0, widest = 0;
  for (auto& [id, b] : boxes) {
    b.turned = b.x1 - b.x0 < b.y1 - b.y0;  // long side along u, as grain runs
    order.push_back(&b);
    area += b.w() * b.h();
    widest = std::max(widest, b.w());
  }
  std::sort(order.begin(), order.end(), [](auto* a, auto* b) { return a->h() != b->h() ? a->h() > b->h() : a->id < b->id; });
  // Shelves: rows of islands by height, tried in several widths; the squarest result wins.
  auto place = [&](double W, double g) {
    double x = g, y = g, row = 0, maxX = 0;
    for (auto* b : order) {
      if (x > g && x + b->w() + g > W) x = g, y += row + g, row = 0;
      b->x = x, b->y = y;
      x += b->w() + g;
      row = std::max(row, b->h());
      maxX = std::max(maxX, x);
    }
    return std::max(maxX, y + row + g);
  };
  double root = std::sqrt(std::max(area, 1e-30)), bestS = 1e300, bestW = 0;
  for (double k = 0.9; k < 2.4; k += 0.05) {
    double W = std::max(widest * 1.0001, root * k);
    double s = place(W + 2 * gap * W, gap * W);
    if (s < bestS) bestS = s, bestW = W;
  }
  bestS = place(bestW + 2 * gap * bestW, gap * bestW);
  const double k = 1 / bestS;
  for (auto& f : l.faces) {
    if (f.uv.empty()) continue;
    const Box& b = boxes.at(f.island);
    for (std::size_t i = 0; i + 1 < f.uv.size(); i += 2) {
      double x = f.uv[i], y = f.uv[i + 1], u, v;
      if (b.turned) u = b.y1 - y, v = x - b.x0;  // a quarter turn
      else u = x - b.x0, v = y - b.y0;
      f.uv[i] = float((b.x + u) * k), f.uv[i + 1] = float((b.y + v) * k);
    }
  }
  l.mmPerUnit *= bestS;
}

Points points(const UvLayout& l) {
  Points p;
  std::map<std::tuple<int, float, float>, int> at;
  for (auto& f : l.faces) {
    std::vector<int> n;
    for (std::size_t i = 0; i + 1 < f.uv.size(); i += 2) {
      auto [it, fresh] = at.try_emplace({f.island, f.uv[i], f.uv[i + 1]}, int(p.at.size()));
      if (fresh) p.at.push_back({f.uv[i], f.uv[i + 1]}), p.island.push_back(f.island);
      n.push_back(it->second);
    }
    p.of.push_back(std::move(n));
  }
  return p;
}

void movePoints(UvLayout& l, const Points& p, const std::vector<int>& which, const std::function<void(float&, float&)>& f) {
  auto at = p.at;
  std::vector<char> hit(at.size(), 0);
  for (int k : which)
    if (k >= 0 && std::size_t(k) < at.size()) f(at[std::size_t(k)][0], at[std::size_t(k)][1]), hit[std::size_t(k)] = 1;
  for (std::size_t i = 0; i < l.faces.size() && i < p.of.size(); ++i)
    for (std::size_t c = 0; c < p.of[i].size(); ++c)
      if (const std::size_t k = std::size_t(p.of[i][c]); hit[k]) l.faces[i].uv[c * 2] = at[k][0], l.faces[i].uv[c * 2 + 1] = at[k][1];
}

void relax(const TopoDS_Shape& s, UvLayout& l, const std::set<int>& pinned, const std::set<int>& islands) {
  const Points p = points(l);
  const auto poly = mesh::of(s);
  TopTools_IndexedMapOfShape faces;
  if (!poly) TopExp::MapShapes(s, TopAbs_FACE, faces);
  std::vector<Vec3> place(p.at.size());
  for (std::size_t i = 0; i < l.faces.size(); ++i) {
    const auto& f = l.faces[i];
    if (!poly && int(i) >= faces.Extent()) break;
    std::optional<BRepAdaptor_Surface> a;
    if (!poly && !f.st.empty()) a.emplace(TopoDS::Face(faces(int(i) + 1)), false);
    for (std::size_t c = 0; c < p.of[i].size() && c * 2 + 1 < f.st.size(); ++c) {
      Vec3& q = place[std::size_t(p.of[i][c])];
      if (a) q = occ::toVec(a->Value(f.st[c * 2], f.st[c * 2 + 1]));
      else if (std::size_t(f.st[c * 2]) < poly->f.size()) q = poly->v[std::size_t(poly->f[std::size_t(f.st[c * 2])][int(f.st[c * 2 + 1])])];
    }
  }
  std::vector<std::array<float, 2>> at = p.at;
  std::set<int> all(p.island.begin(), p.island.end());
  for (int g : all) {
    if (!islands.empty() && !islands.count(g)) continue;
    work::check();
    Island is;
    std::vector<int> local(p.at.size(), -1), back;
    std::vector<char> held;
    for (std::size_t i = 0; i < l.faces.size(); ++i) {
      const auto& f = l.faces[i];
      if (f.island != g) continue;
      for (std::size_t t = 0; t + 2 < f.tri.size(); t += 3) {
        std::array<int, 3> k{};
        for (std::size_t c = 0; c < 3; ++c) {
          const std::size_t q = std::size_t(p.of[i][f.tri[t + c]]);
          if (local[q] < 0) {
            local[q] = int(is.p.size()), back.push_back(int(q));
            is.p.push_back(place[q]), is.uv.push_back({p.at[q][0] * l.mmPerUnit, p.at[q][1] * l.mmPerUnit}), held.push_back(pinned.count(int(q)) ? 1 : 0);
          }
          k[c] = local[q];
        }
        if (k[0] != k[1] && k[1] != k[2] && k[0] != k[2]) is.tri.push_back(k);
      }
    }
    if (is.tri.empty()) continue;
    // A piece laid the other way up is turned over first: rigid turns can't do that.
    double way = 0;
    for (auto& t : is.tri) way += cross(is.uv[std::size_t(t[1])] - is.uv[std::size_t(t[0])], is.uv[std::size_t(t[2])] - is.uv[std::size_t(t[0])]);
    if (way < 0)
      for (auto& q : is.uv) q.x = -q.x;
    rigid(is, 100, std::count(held.begin(), held.end(), char(1)) ? held : std::vector<char>{});
    for (std::size_t i = 0; i < back.size(); ++i)
      at[std::size_t(back[i])] = {float((way < 0 ? -is.uv[i].x : is.uv[i].x) / l.mmPerUnit), float(is.uv[i].y / l.mmPerUnit)};
  }
  for (std::size_t i = 0; i < l.faces.size(); ++i)
    for (std::size_t c = 0; c < p.of[i].size(); ++c) l.faces[i].uv[c * 2] = at[std::size_t(p.of[i][c])][0], l.faces[i].uv[c * 2 + 1] = at[std::size_t(p.of[i][c])][1];
}

void packTogether(const std::vector<UvLayout*>& all, double gap) {
  UvLayout one;
  one.mmPerUnit = 1;
  int islands = 0;
  std::vector<int> from;
  for (auto* l : all) {
    from.push_back(islands);
    int most = -1;
    for (auto f : l->faces) {   // at real size, so that they share one scale
      for (float& x : f.uv) x = float(x * l->mmPerUnit);
      most = std::max(most, f.island), f.island += islands;
      one.faces.push_back(std::move(f));
    }
    islands += most + 1;
  }
  if (one.faces.empty()) return;
  pack(one, gap);
  std::size_t at = 0;
  for (std::size_t k = 0; k < all.size(); ++k) {
    for (auto& f : all[k]->faces) f = std::move(one.faces[at++]), f.island -= from[k];
    all[k]->mmPerUnit = one.mmPerUnit;
  }
}

Quality quality(const TopoDS_Shape& s, const UvLayout& l) {
  Quality q;
  if (auto poly = mesh::of(s)) {
    const double small = mesh::box(*poly).diagonal() * 1e-5;
    for (auto& f : l.faces)
      for (std::size_t t = 0; t + 2 < f.tri.size(); t += 3) {
        Vec3 p[3];
        Uv u[3];
        bool good = true;
        for (std::size_t k = 0; k < 3 && good; ++k) {
          const std::size_t c = f.tri[t + k] * 2, face = std::size_t(f.st[c]);
          good = face < poly->f.size();
          if (good) p[k] = poly->v[std::size_t(poly->f[face][int(f.st[c + 1])])], u[k] = {f.uv[c] * l.mmPerUnit, f.uv[c + 1] * l.mmPerUnit};
        }
        if (!good) continue;
        q.coverage += std::abs(0.5 * cross(u[1] - u[0], u[2] - u[0]));
        if ((p[1] - p[0]).cross(p[2] - p[0]).length() < small * small) continue;
        for (int k = 0; k < 3; ++k) {
          const double l3 = (p[(k + 1) % 3] - p[k]).length();
          const Uv d = u[(k + 1) % 3] - u[k];
          const double l2 = std::hypot(d.x, d.y);
          if (l3 > small && l2 > 0) q.stretch = std::max({q.stretch, l3 / l2, l2 / l3});
        }
      }
    q.coverage /= l.mmPerUnit * l.mmPerUnit;
    return q;
  }
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(s, TopAbs_FACE, faces);
  for (int fi = 1; fi <= faces.Extent() && std::size_t(fi) <= l.faces.size(); ++fi) {
    const auto& f = l.faces[std::size_t(fi) - 1];
    BRepAdaptor_Surface a(TopoDS::Face(faces(fi)), false);
    for (std::size_t t = 0; t + 2 < f.tri.size(); t += 3) {
      Vec3 p[3];
      Uv u[3];
      for (int k = 0; k < 3; ++k) {
        std::size_t c = f.tri[t + std::size_t(k)] * 2;
        p[k] = occ::toVec(a.Value(f.st[c], f.st[c + 1]));
        u[k] = {f.uv[c] * l.mmPerUnit, f.uv[c + 1] * l.mmPerUnit};
      }
      double a3 = 0.5 * (p[1] - p[0]).cross(p[2] - p[0]).length(), a2 = 0.5 * cross(u[1] - u[0], u[2] - u[0]);
      q.coverage += std::abs(a2);
      if (a3 < 1e-3) continue;
      for (int k = 0; k < 3; ++k) {
        double l3 = (p[(k + 1) % 3] - p[k]).length();
        Uv d = u[(k + 1) % 3] - u[k];
        double l2 = std::hypot(d.x, d.y);
        if (l3 > 0.5 && l2 > 0) q.stretch = std::max({q.stretch, l3 / l2, l2 / l3});
      }
    }
  }
  q.coverage /= l.mmPerUnit * l.mmPerUnit;
  return q;
}

}  // namespace ak::unwrap
