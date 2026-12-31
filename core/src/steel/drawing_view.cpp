#include "drawing_view.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace ak::steel::view {
namespace {

struct P3 {
  Flat at;
  double depth;
};
struct Tri {
  P3 a, b, c;
  double minX, minY, maxX, maxY;
};
struct Edge {
  P3 a, b;
  int piece;
};

// Buckets over the view, so that each line only looks at what is near it.
struct Grid {
  double x0 = 0, y0 = 0, step = 1;
  int nx = 1, ny = 1;
  std::vector<std::vector<int>> cells;
  void set(double lx, double ly, double hx, double hy, std::size_t items) {
    x0 = lx, y0 = ly;
    const int n = std::clamp(int(std::sqrt(double(items))), 8, 256);
    step = std::max({(hx - lx) / n, (hy - ly) / n, 1e-3});
    nx = std::max(1, int((hx - lx) / step) + 1), ny = std::max(1, int((hy - ly) / step) + 1);
    cells.assign(std::size_t(nx) * std::size_t(ny), {});
  }
  int cx(double x) const { return std::clamp(int((x - x0) / step), 0, nx - 1); }
  int cy(double y) const { return std::clamp(int((y - y0) / step), 0, ny - 1); }
  void add(int id, double lx, double ly, double hx, double hy) {
    for (int j = cy(ly); j <= cy(hy); ++j)
      for (int i = cx(lx); i <= cx(hx); ++i) cells[std::size_t(j) * std::size_t(nx) + std::size_t(i)].push_back(id);
  }
  void near(double lx, double ly, double hx, double hy, std::vector<int>& out) const {
    out.clear();
    for (int j = cy(ly); j <= cy(hy); ++j)
      for (int i = cx(lx); i <= cx(hx); ++i) {
        const auto& c = cells[std::size_t(j) * std::size_t(nx) + std::size_t(i)];
        out.insert(out.end(), c.begin(), c.end());
      }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
  }
};

bool covered(const Tri& t, const Flat& p, double depth) {
  if (p.x < t.minX - 1e-7 || p.x > t.maxX + 1e-7 || p.y < t.minY - 1e-7 || p.y > t.maxY + 1e-7) return false;
  const double d = (t.b.at.x - t.a.at.x) * (t.c.at.y - t.a.at.y) - (t.c.at.x - t.a.at.x) * (t.b.at.y - t.a.at.y);
  if (std::fabs(d) < 1e-6) return false;  // edge on
  const double u = ((p.x - t.a.at.x) * (t.c.at.y - t.a.at.y) - (t.c.at.x - t.a.at.x) * (p.y - t.a.at.y)) / d;
  const double v = ((t.b.at.x - t.a.at.x) * (p.y - t.a.at.y) - (p.x - t.a.at.x) * (t.b.at.y - t.a.at.y)) / d;
  if (u < -1e-7 || v < -1e-7 || u + v > 1 + 1e-7) return false;
  return t.a.depth + u * (t.b.depth - t.a.depth) + v * (t.c.depth - t.a.depth) > depth + 0.6;
}

// Keeps the part of a segment inside the zone. `sliced` collects the points where the box cut it.
bool clip(Vec3& a, Vec3& b, const Zone& z, std::vector<std::pair<int, Vec3>>& sliced) {
  const Vec3 la = z.frame.localPoint(a), lb = z.frame.localPoint(b), d = lb - la;
  double t0 = 0, t1 = 1;
  int f0 = -1, f1 = -1;
  for (int axis = 0; axis < 3; ++axis) {
    const double p = axis == 0 ? la.x : axis == 1 ? la.y : la.z;
    const double v = axis == 0 ? d.x : axis == 1 ? d.y : d.z;
    const double lo = axis == 0 ? z.lo.x : axis == 1 ? z.lo.y : z.lo.z;
    const double hi = axis == 0 ? z.hi.x : axis == 1 ? z.hi.y : z.hi.z;
    if (std::fabs(v) < 1e-12) {
      if (p < lo || p > hi) return false;
      continue;
    }
    double u = (lo - p) / v, w = (hi - p) / v;
    int fu = axis * 2, fw = axis * 2 + 1;
    if (u > w) std::swap(u, w), std::swap(fu, fw);
    if (u > t0) t0 = u, f0 = fu;
    if (w < t1) t1 = w, f1 = fw;
    if (t0 >= t1) return false;
  }
  const Vec3 from = a, dir = b - a;
  a = from + dir * t0, b = from + dir * t1;
  if (f0 >= 0) sliced.push_back({f0, a});
  if (f1 >= 0) sliced.push_back({f1, b});
  return true;
}

// Hidden pieces that lie under a seen line are not drawn again.
void dropCovered(std::vector<Line>& hidden, const std::vector<Line>& seen) {
  std::vector<Line> out;
  for (const Line& h : hidden) {
    const double dx = h.b.x - h.a.x, dy = h.b.y - h.a.y, len = std::hypot(dx, dy);
    if (len < 0.05) continue;
    const double ux = dx / len, uy = dy / len;
    std::vector<std::pair<double, double>> over;
    for (const Line& s : seen) {
      const double off1 = std::fabs((s.a.x - h.a.x) * uy - (s.a.y - h.a.y) * ux);
      const double off2 = std::fabs((s.b.x - h.a.x) * uy - (s.b.y - h.a.y) * ux);
      if (off1 > 0.3 || off2 > 0.3) continue;
      double t0 = (s.a.x - h.a.x) * ux + (s.a.y - h.a.y) * uy, t1 = (s.b.x - h.a.x) * ux + (s.b.y - h.a.y) * uy;
      if (t0 > t1) std::swap(t0, t1);
      if (t1 > 0 && t0 < len) over.push_back({t0, t1});
    }
    std::sort(over.begin(), over.end());
    double at = 0;
    auto piece = [&](double from, double to) {
      if (to - from > 0.3) out.push_back({{h.a.x + ux * from, h.a.y + uy * from}, {h.a.x + ux * to, h.a.y + uy * to}, h.piece});
    };
    for (auto [t0, t1] : over) {
      if (t0 > at) piece(at, std::min(t0, len));
      at = std::max(at, t1);
    }
    if (at < len) piece(at, len);
  }
  hidden = std::move(out);
}

}  // namespace

Drawn draw(const std::vector<Solid>& solids, const Camera& camera, bool wantHidden, const std::optional<Zone>& zone) {
  Drawn out;
  const Vec3 n = camera.towards();
  auto project = [&](const Vec3& p) { return P3{camera.flat(p), p.dot(n)}; };

  // The edges worth drawing: where faces meet at an angle, open rims, and outlines of round surfaces.
  using Key = std::array<long long, 3>;
  auto key = [](const Vec3& p) { return Key{std::llround(p.x * 50), std::llround(p.y * 50), std::llround(p.z * 50)}; };
  struct Sides {
    Vec3 a, b;
    std::vector<Vec3> normals;
  };
  std::vector<Tri> tris;
  std::vector<Edge> edges;
  std::map<int, std::vector<std::pair<int, Vec3>>> slicedBy;  // piece -> where the box cut it
  for (const Solid& s : solids) {
    std::map<std::pair<Key, Key>, Sides> found;
    for (const auto& t : s.tris) {
      const Vec3 normal = (t[1] - t[0]).cross(t[2] - t[0]);
      const double l = normal.length();
      if (l < 1e-6) continue;
      for (int i = 0; i < 3; ++i) {
        const Vec3 a = t[std::size_t(i)], b = t[std::size_t((i + 1) % 3)];
        Key ka = key(a), kb = key(b);
        if (ka == kb) continue;
        if (kb < ka) std::swap(ka, kb);
        Sides& e = found[{ka, kb}];
        e.a = a, e.b = b;
        e.normals.push_back(normal * (1 / l));
      }
      Tri tri{project(t[0]), project(t[1]), project(t[2]), 0, 0, 0, 0};
      tri.minX = std::min({tri.a.at.x, tri.b.at.x, tri.c.at.x}), tri.maxX = std::max({tri.a.at.x, tri.b.at.x, tri.c.at.x});
      tri.minY = std::min({tri.a.at.y, tri.b.at.y, tri.c.at.y}), tri.maxY = std::max({tri.a.at.y, tri.b.at.y, tri.c.at.y});
      tris.push_back(tri);
    }
    for (auto& [k, e] : found) {
      bool feature = e.normals.size() < 2;
      bool front = false, back = false;
      for (std::size_t i = 0; i < e.normals.size(); ++i) {
        const double facing = e.normals[i].dot(n);
        front = front || facing > 1e-6;
        back = back || facing <= 1e-6;
        for (std::size_t j = i + 1; j < e.normals.size() && !feature; ++j) feature = e.normals[i].dot(e.normals[j]) < 0.9;
      }
      if (!feature && !(front && back)) continue;
      Vec3 a = e.a, b = e.b;
      if (zone && !clip(a, b, *zone, slicedBy[s.piece])) continue;
      edges.push_back({project(a), project(b), s.piece});
    }
  }
  if (edges.empty()) return out;

  double lx = 1e300, ly = 1e300, hx = -1e300, hy = -1e300;
  for (const Edge& e : edges) {
    lx = std::min({lx, e.a.at.x, e.b.at.x}), hx = std::max({hx, e.a.at.x, e.b.at.x});
    ly = std::min({ly, e.a.at.y, e.b.at.y}), hy = std::max({hy, e.a.at.y, e.b.at.y});
  }
  out.lo = {lx, ly}, out.hi = {hx, hy};
  Grid triGrid, edgeGrid;
  triGrid.set(lx, ly, hx, hy, tris.size());
  edgeGrid.set(lx, ly, hx, hy, edges.size());
  for (std::size_t i = 0; i < tris.size(); ++i) triGrid.add(int(i), tris[i].minX, tris[i].minY, tris[i].maxX, tris[i].maxY);
  for (std::size_t i = 0; i < edges.size(); ++i) {
    const Edge& e = edges[i];
    edgeGrid.add(int(i), std::min(e.a.at.x, e.b.at.x), std::min(e.a.at.y, e.b.at.y), std::max(e.a.at.x, e.b.at.x), std::max(e.a.at.y, e.b.at.y));
  }

  std::vector<int> near;
  std::vector<double> cuts;
  for (std::size_t i = 0; i < edges.size(); ++i) {
    const Edge& e = edges[i];
    const double dx = e.b.at.x - e.a.at.x, dy = e.b.at.y - e.a.at.y, len = std::hypot(dx, dy);
    if (len < 0.05) continue;  // seen end on
    // Split where other lines cross it: seen and hidden change only there.
    cuts = {0, 1};
    const double ex0 = std::min(e.a.at.x, e.b.at.x), ex1 = std::max(e.a.at.x, e.b.at.x);
    const double ey0 = std::min(e.a.at.y, e.b.at.y), ey1 = std::max(e.a.at.y, e.b.at.y);
    edgeGrid.near(ex0, ey0, ex1, ey1, near);
    for (int k : near) {
      if (std::size_t(k) == i) continue;
      const Edge& o = edges[std::size_t(k)];
      const double ox = o.b.at.x - o.a.at.x, oy = o.b.at.y - o.a.at.y;
      const double det = dx * oy - dy * ox;
      if (std::fabs(det) < 1e-9) continue;
      const double t = ((o.a.at.x - e.a.at.x) * oy - (o.a.at.y - e.a.at.y) * ox) / det;
      const double u = ((o.a.at.x - e.a.at.x) * dy - (o.a.at.y - e.a.at.y) * dx) / det;
      if (t > 1e-6 && t < 1 - 1e-6 && u > -1e-6 && u < 1 + 1e-6) cuts.push_back(t);
    }
    std::sort(cuts.begin(), cuts.end());
    int state = -1;
    double from = 0;
    auto flush = [&](double to) {
      if (state < 0 || (to - from) * len < 0.05) return;
      const Line l{{e.a.at.x + dx * from, e.a.at.y + dy * from}, {e.a.at.x + dx * to, e.a.at.y + dy * to}, e.piece};
      (state == 0 ? out.seen : out.hidden).push_back(l);
    };
    for (std::size_t c = 0; c + 1 < cuts.size(); ++c) {
      if (cuts[c + 1] - cuts[c] < 1e-6) continue;
      const double m = (cuts[c] + cuts[c + 1]) / 2;
      const Flat p{e.a.at.x + dx * m, e.a.at.y + dy * m};
      const double depth = e.a.depth + (e.b.depth - e.a.depth) * m;
      triGrid.near(p.x, p.y, p.x, p.y, near);
      int now = 0;
      for (int k : near)
        if (covered(tris[std::size_t(k)], p, depth)) {
          now = 1;
          break;
        }
      if (now != state) {
        flush(cuts[c]);
        state = now;
        from = cuts[c];
      }
    }
    flush(1);
  }

  // The same line twice (two faces' edges on top of each other) is drawn once.
  auto same = [](std::vector<Line>& v) {
    auto k = [](const Line& l) {
      std::array<long long, 2> a{std::llround(l.a.x * 10), std::llround(l.a.y * 10)}, b{std::llround(l.b.x * 10), std::llround(l.b.y * 10)};
      if (b < a) std::swap(a, b);
      return std::make_pair(a, b);
    };
    std::sort(v.begin(), v.end(), [&](const Line& x, const Line& y) { return k(x) < k(y); });
    v.erase(std::unique(v.begin(), v.end(), [&](const Line& x, const Line& y) { return k(x) == k(y); }), v.end());
  };
  same(out.seen);
  same(out.hidden);
  if (wantHidden) dropCovered(out.hidden, out.seen);
  else out.hidden.clear();

  // Where the box sliced a member: a line across the slice.
  for (auto& [piece, points] : slicedBy) {
    std::map<int, std::vector<Flat>> byFace;
    for (auto& [face, p] : points) byFace[face].push_back(camera.flat(p));
    for (auto& [face, pts] : byFace) {
      // A slice looked at face on has no line of its own.
      const Vec3 normal = face / 2 == 0 ? zone->frame.x : face / 2 == 1 ? zone->frame.y : zone->frame.z;
      if (std::fabs(normal.dot(n)) > 0.3 || pts.size() < 2) continue;
      // The two points furthest apart span the slice.
      std::size_t a = 0, b = 0;
      double best = 0;
      for (std::size_t i = 0; i < pts.size(); ++i)
        for (std::size_t j = i + 1; j < pts.size(); ++j) {
          const double d = std::hypot(pts[i].x - pts[j].x, pts[i].y - pts[j].y);
          if (d > best) best = d, a = i, b = j;
        }
      if (best > 1) out.cut.push_back({pts[a], pts[b], piece});
    }
  }
  return out;
}

}  // namespace ak::steel::view
