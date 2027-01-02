// Every point's place on the patches, settled all together and across patch borders: each goes to the weighted middle of
// its neighbours (mean value weights, which hold a flat map the right way round), round corners in the corner's chart.
#include "wrap.hpp"

namespace ak::reverse::wrap {

double turnOf(const Layout& L, const Spot& a, const Spot& b, const Spot& c, bool& ok) {
  ok = true;
  if (a.f == b.f && b.f == c.f) return (b.u - a.u) * (c.v - a.v) - (b.v - a.v) * (c.u - a.u);
  const Spot* s[3] = {&a, &b, &c};
  for (int k = 0; k < 3; ++k) {
    const int first = nearCorner(*s[k]);
    for (int d = 0; d < 4; ++d) {
      const Chart h(L, L.p[std::size_t(s[k]->f)].v[std::size_t((first + d) % 4)]);
      double ax, ay, bx, by, cx, cy;
      if (h.to(a, ax, ay) && h.to(b, bx, by) && h.to(c, cx, cy)) return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    }
  }
  ok = false;
  return 0;
}

namespace {

class Relaxing {
 public:
  Relaxing(const Even& e, Layout& L) : e_(e), L_(L) {
    const std::size_t N = e.p.size();
    from_.assign(N + 1, 0);
    for (auto& t : e.t)
      for (int v : t) from_[std::size_t(v) + 1] += 2;
    for (std::size_t i = 0; i < N; ++i) from_[i + 1] += from_[i];
    to_.resize(from_[N]), w_.resize(from_[N]);
    std::vector<std::size_t> at(from_.begin(), from_.end() - 1);
    for (auto& t : e.t)
      for (int k = 0; k < 3; ++k) {
        const std::size_t a = std::size_t(t[std::size_t(k)]);
        const int b = t[std::size_t((k + 1) % 3)], c = t[std::size_t((k + 2) % 3)];
        const Vec3 x = e.p[std::size_t(b)] - e.p[a], y = e.p[std::size_t(c)] - e.p[a];
        const double least = std::max(.02 * e.size[a], 1e-300);
        const double lx = std::max(x.length(), least), ly = std::max(y.length(), least);
        const double co = std::clamp(x.dot(y) / (lx * ly), -1.0, 1.0);
        const double half = std::clamp(std::sqrt((1 - co) / std::max(1 + co, 1e-6)), .05, 10.0);  // tan of half the angle
        to_[at[a]] = b, w_[at[a]++] = float(half / lx);
        to_[at[a]] = c, w_[at[a]++] = float(half / ly);
      }
    along_.assign(N, {-1, -1});
    std::vector<std::uint64_t> keys;
    for (auto& [k, kind] : e.line) keys.push_back(k);
    std::sort(keys.begin(), keys.end());
    for (auto k : keys) {
      const int a = int(k >> 32), b = int(k & 0xffffffffu);
      for (auto [p, q] : {std::pair{a, b}, std::pair{b, a}}) {
        auto& l = along_[std::size_t(p)];
        (l[0] < 0 ? l[0] : l[1]) = q;
      }
    }
  }

  void run(const Progress& progress) {
    const std::size_t N = e_.p.size();
    holdThrees();
    std::vector<Spot> next = L_.at;
    std::vector<char> on(N, 1);
    constexpr int kSweeps = 250, kRepair = 60, kRepairs = 4;
    int sweeps = kSweeps, repairs = 0;
    for (int s = 0; s < sweeps; ++s) {
      // afterwards only round the places still turned over, further out each time
      if (s >= kSweeps && (s - kSweeps) % kRepair == 0 && !flag(on, 4 + 2 * repairs)) break;
      pieces(N, 4096, [&](std::size_t lo, std::size_t hi) {
        for (std::size_t i = lo; i < hi; ++i) next[i] = on[i] ? moved(i, s < kSweeps - 25) : L_.at[i];
      });
      L_.at.swap(next);
      if (s % 10 == 0 && progress) progress("");
      if (s == sweeps - 1 && repairs < kRepairs) ++repairs, sweeps += kRepair;
    }
    for (auto& p : L_.pin)
      if (p == 3) p = 0;
  }

 private:
  const Even& e_;
  Layout& L_;
  std::vector<std::size_t> from_;
  std::vector<int> to_;
  std::vector<float> w_;
  std::vector<std::array<int, 2>> along_;  // the neighbours along a line

  // Round a corner of three patches the form would slip off over the tip: one point holds on to it until near the end.
  void holdThrees() {
    std::vector<double> best(std::size_t(L_.corners), 1e300);
    std::vector<int> point(std::size_t(L_.corners), -1);
    for (std::size_t i = 0; i < e_.p.size(); ++i) {
      if (L_.pin[i]) continue;
      const Spot& s = L_.at[i];
      const int c = nearCorner(s);
      const std::size_t v = std::size_t(L_.p[std::size_t(s.f)].v[std::size_t(c)]);
      if (L_.open[v] || L_.fan[v].size() >= 4) continue;
      double x, y;
      toLocal(c, s.u, s.v, x, y);
      if (x * x + y * y < best[v]) best[v] = x * x + y * y, point[v] = int(i);
    }
    for (std::size_t v = 0; v < best.size(); ++v) {
      if (point[v] < 0) continue;
      const auto [f, c] = L_.fan[v][0];
      Spot s;
      s.f = f;
      fromLocal(c, 0, 0, s.u, s.v);
      if (best[v] < .02) L_.at[std::size_t(point[v])] = s;
      L_.pin[std::size_t(point[v])] = 3;
    }
  }
  bool flag(std::vector<char>& on, int rings) const {
    std::fill(on.begin(), on.end(), char(0));
    bool any = false;
    for (auto& t : e_.t) {
      bool ok;
      const double a = turnOf(L_, L_.at[std::size_t(t[0])], L_.at[std::size_t(t[1])], L_.at[std::size_t(t[2])], ok);
      if (ok && a > -1e-12) continue;
      any = true;
      for (int v : t) on[std::size_t(v)] = 1;
    }
    std::vector<char> was;
    for (int q = 0; q < rings && any; ++q) {
      was = on;
      for (auto& t : e_.t)
        if (was[std::size_t(t[0])] || was[std::size_t(t[1])] || was[std::size_t(t[2])])
          for (int v : t) on[std::size_t(v)] = 1;
    }
    return any;
  }

  Spot moved(std::size_t i, bool held) const {
    const Spot& a = L_.at[i];
    if (L_.pin[i] == 2 || (L_.pin[i] == 3 && held)) return a;
    if (L_.pin[i] == 1) return alongLine(i);
    bool same = true;
    for (std::size_t q = from_[i]; q < from_[i + 1] && same; ++q) same = L_.at[std::size_t(to_[q])].f == a.f;
    if (same) {
      double su = 0, sv = 0, sw = 0;
      for (std::size_t q = from_[i]; q < from_[i + 1]; ++q) {
        const Spot& o = L_.at[std::size_t(to_[q])];
        su += w_[q] * o.u, sv += w_[q] * o.v, sw += w_[q];
      }
      Spot b = a;
      b.u = su / sw, b.v = sv / sw;
      return std::abs(b.u) < 9 && std::abs(b.v) < 9 ? b : a;
    }
    // neighbours on several patches: averaged in the chart of a corner that holds them all
    const int first = nearCorner(a);
    for (int d : {0, 1, 3, 2}) {
      const Chart h(L_, L_.p[std::size_t(a.f)].v[std::size_t((first + d) % 4)]);
      double su = 0, sv = 0, sw = 0;
      bool all = true;
      for (std::size_t q = from_[i]; q < from_[i + 1] && all; ++q) {
        double x, y;
        all = h.to(L_.at[std::size_t(to_[q])], x, y);
        if (all) su += w_[q] * x, sv += w_[q] * y, sw += w_[q];
      }
      if (!all) continue;
      su /= sw, sv /= sw;
      return std::isfinite(su) && std::isfinite(sv) ? h.back(su, sv) : a;
    }
    // no corner holds them all: to the average of those that the best one does hold (left stuck, it makes a spike)
    double most = 0, mx = 0, my = 0;
    int corner = -1;
    for (std::size_t c = 0; c < 4; ++c) {
      const Chart h(L_, L_.p[std::size_t(a.f)].v[c]);
      double x = 0, y = 0, held_ = 0;
      for (std::size_t q = from_[i]; q < from_[i + 1]; ++q) {
        double ox, oy;
        if (h.to(L_.at[std::size_t(to_[q])], ox, oy)) x += w_[q] * ox, y += w_[q] * oy, held_ += w_[q];
      }
      if (held_ > most) most = held_, corner = int(c), mx = x / held_, my = y / held_;
    }
    if (corner < 0 || !std::isfinite(mx) || !std::isfinite(my)) return a;
    return Chart(L_, L_.p[std::size_t(a.f)].v[std::size_t(corner)]).back(mx, my);
  }

  // A point of a line moves along it only, between its two neighbours there.
  Spot alongLine(std::size_t i) const {
    const Spot& a = L_.at[i];
    const auto [p, q] = along_[i];
    if (q < 0) return a;
    const Patch& patch = L_.p[std::size_t(a.f)];
    if (L_.at[std::size_t(p)].f != a.f || L_.at[std::size_t(q)].f != a.f) {
      // across a corner where two patches meet on the line
      const int first = nearCorner(a);
      for (int d = 0; d < 4; ++d) {
        const std::size_t v = std::size_t(patch.v[std::size_t((first + d) % 4)]);
        if (!L_.open[v] || L_.fan[v].size() != 2) continue;
        const Chart h(L_, int(v));
        double px, py, qx, qy, x, y;
        if (!h.to(L_.at[std::size_t(p)], px, py) || !h.to(L_.at[std::size_t(q)], qx, qy) || !h.to(a, x, y)) continue;
        if (std::abs(py) > 1e-6 || std::abs(qy) > 1e-6 || std::abs(y) > 1e-6) continue;
        const double wp = 1 / std::max((e_.p[std::size_t(p)] - e_.p[i]).length(), 1e-9), wq = 1 / std::max((e_.p[std::size_t(q)] - e_.p[i]).length(), 1e-9);
        return h.back((px * wp + qx * wq) / (wp + wq), 0);
      }
    }
    double su = 0, sv = 0, sw = 0;
    for (int j : {p, q}) {
      const Spot& o = L_.at[std::size_t(j)];
      double u = 0, v = 0;
      if (o.f == a.f) {
        u = o.u, v = o.v;
      } else if (!onThisPatch(a.f, o, u, v)) {
        return a;
      }
      const double w = 1 / std::max((e_.p[std::size_t(j)] - e_.p[i]).length(), 1e-9);
      su += w * u, sv += w * v, sw += w;
    }
    if (!(sw > 0)) return a;
    su /= sw, sv /= sw;
    Spot b = a;
    if (std::abs(a.v) < 1e-9 && patch.line[0] && std::abs(sv) < 1e-6) b.u = su;
    else if (std::abs(a.v - 1) < 1e-9 && patch.line[2] && std::abs(sv - 1) < 1e-6) b.u = su;
    else if (std::abs(a.u) < 1e-9 && patch.line[3] && std::abs(su) < 1e-6) b.v = sv;
    else if (std::abs(a.u - 1) < 1e-9 && patch.line[1] && std::abs(su - 1) < 1e-6) b.v = sv;
    return b;
  }
  // A spot of another patch that lies on a corner or on the border it shares with patch f, in f's coordinates.
  bool onThisPatch(int f, const Spot& o, double& u, double& v) const {
    const int first = nearCorner(o);
    for (int d = 0; d < 4; ++d) {
      const int c = (first + d) % 4;
      const int vertex = L_.p[std::size_t(o.f)].v[std::size_t(c)];
      for (std::size_t z = 0; z < 4; ++z) {
        if (L_.p[std::size_t(f)].v[z] != vertex) continue;
        double x, y;
        toLocal(c, o.u, o.v, x, y);
        if (x * x + y * y < 1e-12) {
          fromLocal(int(z), 0, 0, u, v);
          return true;
        }
      }
    }
    for (std::size_t z = 0; z < 4; ++z) {
      if (L_.p[std::size_t(f)].nb[z] != o.f) continue;
      double x, y;
      toLocal(L_.p[std::size_t(f)].ns[z], o.u, o.v, x, y);
      if (std::abs(y) < 1e-6) {
        fromLocal(int(z), 1 - x, 0, u, v);
        return true;
      }
    }
    return false;
  }
};

}  // namespace

void relax(const Even& e, Layout& L, const Progress& progress) { Relaxing(e, L).run(progress); }

}  // namespace ak::reverse::wrap
