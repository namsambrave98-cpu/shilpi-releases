// Remeshing to triangles of one size (Botsch and Kobbelt), and pairing them into quads.
#include "topo.hpp"

#include <algorithm>
#include <cmath>

namespace ak::sculpt {

std::size_t pairQuads(TriMesh& m, float maxFold) {
  m.mate.assign(m.t.size(), -1);
  const Adjacency a(m);
  struct Cand {
    float score;
    int f, g;
  };
  std::vector<Cand> cands;
  const float fold = std::cos(maxFold * 3.14159265f / 180);
  for (std::size_t f = 0; f < m.t.size(); ++f)
    for (int s = 0; s < 3; ++s) {
      const int p = m.t[f][s], q = m.t[f][(s + 1) % 3];
      for (const int* j = a.begin(p); j != a.end(p); ++j) {
        const std::size_t g = std::size_t(*j);
        if (g <= f || !runs(m.t[g], q, p)) continue;
        if (m.groupAt(f) != m.groupAt(g) || m.creased(f, s)) continue;
        if (faceVector(m, int(f)).normalized().dot(faceVector(m, int(g)).normalized()) < fold) continue;
        const int c = third(m.t[f], p, q), d = third(m.t[g], p, q);
        const V3 quad[4] = {m.v[std::size_t(p)], m.v[std::size_t(d)], m.v[std::size_t(q)], m.v[std::size_t(c)]};
        float worst = 0;
        for (int k = 0; k < 4; ++k) {
          const V3 e0 = (quad[(k + 1) % 4] - quad[k]).normalized(), e1 = (quad[(k + 3) % 4] - quad[k]).normalized();
          worst = std::max(worst, std::abs(std::acos(std::clamp(e0.dot(e1), -1.0f, 1.0f)) - 1.5707963f));
        }
        if (worst < 1.2f) cands.push_back({worst, int(f), int(g)});
      }
    }
  std::sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.score < y.score; });
  std::size_t quads = 0;
  for (auto& c : cands)
    if (m.mate[std::size_t(c.f)] < 0 && m.mate[std::size_t(c.g)] < 0) m.mate[std::size_t(c.f)] = c.g, m.mate[std::size_t(c.g)] = c.f, ++quads;
  return quads;
}

TriMesh remesh(const TriMesh& src, const RemeshOptions& opt, const Progress& progress) {
  TriMesh m = src;
  m.mate.clear();
  cleanUp(m);
  if (m.t.empty()) return src;
  float L = opt.edge;
  if (L <= 0) L = float(std::sqrt(4 * area(m) / (std::sqrt(3.0) * double(std::max<std::size_t>(opt.target, 4)))));
  if (!(L > 0)) return src;
  // A very fine mesh is thinned first: splitting and collapsing millions of edges gets nowhere faster.
  const double wanted = 4 * area(m) / (std::sqrt(3.0) * double(L) * double(L));
  TriMesh start = m;
  if (double(m.t.size()) > wanted * 6) {
    DecimateOptions d;
    d.target = std::size_t(wanted * 3);
    start = decimate(m, d);
  }
  const Surface form(m);
  Topo tp;
  tp.load(start);
  const float sharp = std::cos(opt.sharpAngle * 3.14159265f / 180);
  auto feature = [&](int a, int b) {
    int on[2];
    const int n = tp.facesOn(a, b, on);
    if (n != 2 || tp.group[std::size_t(on[0])] != tp.group[std::size_t(on[1])] || tp.creasedEdge(a, b)) return true;
    return tp.normal(on[0]).normalized().dot(tp.normal(on[1]).normalized()) < sharp;
  };
  std::vector<char> onLine(tp.v.size(), 0);
  std::vector<int> ring;
  for (int p = 0; p < int(tp.v.size()); ++p) {
    tp.ring(p, ring);
    for (int q : ring)
      if (q > p && feature(p, q)) onLine[std::size_t(p)] = onLine[std::size_t(q)] = 1;
  }
  auto flag = [&](int p) -> char& {
    if (std::size_t(p) >= onLine.size()) onLine.resize(std::size_t(p) + 1, 0);
    return onLine[std::size_t(p)];
  };
  // Where lines end, meet or bend sharply, the point stays.
  std::vector<int> about;
  auto corner = [&](int p) {
    if (!flag(p)) return false;
    tp.ring(p, about);
    V3 way[2];
    int n = 0;
    for (int q : about)
      if (flag(q) && feature(p, q)) {
        if (n < 2) way[n] = (tp.v[std::size_t(q)] - tp.v[std::size_t(p)]).normalized();
        ++n;
      }
    return n != 2 || way[0].dot(way[1]) > -0.76f;
  };
  const float longest2 = L * L * 1.7778f, shortest2 = L * L * 0.64f;
  std::vector<std::pair<int, int>> edges;
  auto collect = [&] {
    edges.clear();
    for (std::size_t f = 0; f < tp.t.size(); ++f) {
      if (!tp.alive(int(f))) continue;
      for (int s = 0; s < 3; ++s) {
        const int a = tp.t[f][s], b = tp.t[f][(s + 1) % 3];
        int on[2];
        if (a < b || tp.facesOn(a, b, on) == 1) edges.push_back({a, b});
      }
    }
  };
  for (int round = 0; round < opt.rounds; ++round) {
    // Long edges are halved.
    for (int pass = 0; pass < 6; ++pass) {
      collect();
      std::size_t did = 0;
      for (auto [a, b] : edges) {
        if ((tp.v[std::size_t(a)] - tp.v[std::size_t(b)]).length2() <= longest2) continue;
        const bool line = flag(a) && flag(b) && feature(a, b);
        const int p = tp.split(a, b, (tp.v[std::size_t(a)] + tp.v[std::size_t(b)]) * 0.5f);
        if (p >= 0) flag(p) = line, ++did;
      }
      if (!did) break;
    }
    // Short ones are taken out.
    collect();
    for (auto [a, b] : edges) {
      if (tp.fan(a).size() == 0 || tp.fan(b).size() == 0) continue;
      int on[2];
      if (!tp.facesOn(a, b, on)) continue;
      if ((tp.v[std::size_t(a)] - tp.v[std::size_t(b)]).length2() >= shortest2) continue;
      int x = a, y = b;
      if (flag(y) && !flag(x)) std::swap(x, y);
      V3 to = (tp.v[std::size_t(x)] + tp.v[std::size_t(y)]) * 0.5f;
      if (flag(x) && !flag(y)) to = tp.v[std::size_t(x)];
      else if (flag(x) && flag(y)) {
        if (!feature(x, y)) continue;
        const bool cx = corner(x), cy = corner(y);
        if (cx && cy) continue;
        if (cy) std::swap(x, y);
        if (cx || cy) to = tp.v[std::size_t(x)];
      }
      if (tp.mayCollapse(x, y, to, longest2)) tp.collapse(x, y, to);
    }
    // Edges turned until most points have six neighbours.
    collect();
    for (auto [a, b] : edges) {
      int on[2];
      if (tp.fan(a).size() == 0 || tp.fan(b).size() == 0 || tp.facesOn(a, b, on) != 2) continue;
      if (flag(a) && flag(b) && feature(a, b)) continue;
      const int c = third(tp.t[std::size_t(on[0])], a, b), d = third(tp.t[std::size_t(on[1])], a, b);
      // Valence, counted by faces; border points want three faces, others six.
      auto off = [&](int p, int change) { return std::abs(tp.fan(p).size() + change - (tp.onBorder(p) ? 3 : 6)); };
      const int va = tp.fan(a).size(), vb = tp.fan(b).size(), vc = tp.fan(c).size(), vd = tp.fan(d).size();
      if (va + vb - vc - vd < 2) continue;  // cannot improve; spares the border test
      if (off(a, -1) + off(b, -1) + off(c, 1) + off(d, 1) < off(a, 0) + off(b, 0) + off(c, 0) + off(d, 0)) tp.flip(a, b);
    }
    // Points slide to the middle of their neighbours and back onto the form.
    for (int it = 0; it < 2; ++it) {
      std::vector<V3> to = tp.v;
      std::vector<char> held(tp.v.size(), 0);
      for (int p = 0; p < int(tp.v.size()); ++p) held[std::size_t(p)] = tp.fan(p).size() && corner(p);
      parallelFor(tp.v.size(), 2000, [&](std::size_t from, std::size_t until) {
        std::vector<int> nb;
        for (std::size_t i = from; i < until; ++i) {
          const int p = int(i);
          if (!tp.fan(p).size()) continue;
          tp.ring(p, nb);
          V3 s;
          int n = 0;
          if (i < onLine.size() && onLine[i]) {
            // Along its own line only, when it has one.
            for (int q : nb)
              if (std::size_t(q) < onLine.size() && onLine[std::size_t(q)] && feature(p, q)) s += tp.v[std::size_t(q)], ++n;
            if (n != 2 || held[i]) continue;
            to[i] = tp.v[i] * 0.5f + s * 0.25f;
          } else {
            for (int q : nb) s += tp.v[std::size_t(q)], ++n;
            if (!n) continue;
            V3 d = s / float(n) - tp.v[i];
            const V3 nn = tp.pointNormal(p);
            d -= nn * d.dot(nn);
            to[i] = tp.v[i] + d * 0.7f;
          }
          const auto near = form.nearest(to[i], L * L * 4);
          if (near.tri >= 0) to[i] = near.point;
        }
      });
      tp.v = std::move(to);
    }
    if (progress && !progress(float(round + 1) / float(opt.rounds + 1))) return src;
  }
  TriMesh out = tp.store();
  if (!src.mask.empty()) {
    const Surface held(src);
    out.mask.assign(out.v.size(), 0);
    for (std::size_t i = 0; i < out.v.size(); ++i) {
      const auto near = held.nearest(out.v[i]);
      if (near.tri < 0) continue;
      const Tri& f = src.t[std::size_t(near.tri)];
      out.mask[i] = near.u * src.maskAt(std::size_t(f[0])) + near.v * src.maskAt(std::size_t(f[1])) + near.w * src.maskAt(std::size_t(f[2]));
    }
  }
  if (opt.quads) pairQuads(out, 35);
  if (progress) progress(1);
  return out;
}

}  // namespace ak::sculpt
