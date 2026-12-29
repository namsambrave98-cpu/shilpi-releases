// From the skin to a polysurface of as few surfaces as the form allows.
//
// Where four patches meet all round, the skin is one spline surface that was only looked at in
// pieces. So whole blocks of patches, rows by columns, can be said as one surface without changing
// a single point of the form. A block ends at folds, at open borders, and at the corners where
// other than four patches meet. Its sides may run past several neighbours: a side is then made of
// several edges, which every CAD program reads.
#include "reverse_skin.hpp"
#include "reverse_spline.hpp"

#include "occt_util.hpp"

#include <BRep_Builder.hxx>
#include <Geom2d_Line.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>

#include <queue>

namespace ak::reverse {
namespace {

// A spline line (or a row of a surface) made of runs of equal cells, one run for each patch.
struct Run {
  std::vector<double> knot;
  std::vector<int> times;
  int points = 0;
  std::vector<int> cells;     // of each patch
  std::vector<int> join;      // of each place between patches: 1 = curvature runs on, 2 = slope, 3 = no more than the place
};

// Points of patch after patch, each with its end points, into one row. `join` says how each seam is said.
void joinRow(const std::vector<int>& cells, const std::vector<int>& join, const Vec3* in, std::size_t stride, std::vector<Vec3>& out) {
  out.clear();
  std::size_t at = 0;  // first point of the patch in `in`
  for (std::size_t p = 0; p < cells.size(); ++p) {
    const int n = cells[p] + 3;
    auto c = [&](int i) { return in[(at + std::size_t(i)) * stride]; };
    if (p == 0) {
      for (int i = 0; i < n; ++i) out.push_back(c(i));
    } else {
      const double hl = 1.0 / cells[p - 1], hr = 1.0 / cells[p];
      const std::size_t m = out.size();
      if (join[p - 1] == 1) {
        const Vec3 l = out[m - 2] + (out[m - 2] - out[m - 3]) * (hr / (2 * hl));
        const Vec3 r = c(1) + (c(1) - c(2)) * (hl / (2 * hr));
        out.pop_back();
        out.back() = (l + r) * 0.5;
        for (int i = 2; i < n; ++i) out.push_back(c(i));
      } else if (join[p - 1] == 2) {
        out.pop_back();
        for (int i = 1; i < n; ++i) out.push_back(c(i));
      } else {
        for (int i = 1; i < n; ++i) out.push_back(c(i));
      }
    }
    at += std::size_t(n);
  }
}

// How well one patch's row runs on into the next: 1, 2 or 3 as above.
int seam(const Vec3& a3, const Vec3& a2, const Vec3& a1, const Vec3& b1, const Vec3& b2, int ka, int kb, double tol) {
  const double hl = 1.0 / ka, hr = 1.0 / kb;
  const Vec3 mid = (a2 * hr + b1 * hl) / (hl + hr);
  if ((mid - a1).length() > tol) return 3;
  const Vec3 l = a2 + (a2 - a3) * (hr / (2 * hl)), r = b1 + (b1 - b2) * (hl / (2 * hr));
  return (l - r).length() > 2 * tol ? 2 : 1;
}

Run runOf(const std::vector<int>& cells, const std::vector<int>& join) {
  Run r;
  r.cells = cells, r.join = join;
  for (std::size_t p = 0; p < cells.size(); ++p) {
    if (p == 0) r.knot.push_back(0), r.times.push_back(4);
    for (int i = 1; i <= cells[p]; ++i) {
      r.knot.push_back(double(p) + i / double(cells[p]));
      r.times.push_back(i < cells[p] ? 1 : p + 1 < cells.size() ? join[p] : 4);
    }
  }
  for (int t : r.times) r.points += t;
  r.points -= 4;
  return r;
}

}  // namespace

// Patches in rows and columns that make one surface.
struct SplineSkin::Block {
  int cols = 1, rows = 1;
  std::vector<int> face;      // rows x cols
  std::vector<char> turn;     // of each: the corner of the patch that lies at the block's own first corner
  int at(int c, int r) const { return face[std::size_t(r * cols + c)]; }
  int turned(int c, int r) const { return turn[std::size_t(r * cols + c)]; }
};

std::vector<SplineSkin::Block> SplineSkin::blocks(double grow) const {
  std::vector<Block> out;
  std::vector<int> of(f.size(), -1);
  auto regular = [&](int c) { return !odd_[size_t(c)]; };
  auto passes = [&](int x) {  // the skin runs on across this side as one spline
    const Edge& q = e[size_t(x)];
    return !q.sharp && regular(q.a) && regular(q.b);
  };
  // across side k of a patch that is turned by t: the neighbour and how it is turned
  auto across = [&](int face, int t, int k) -> std::pair<int, int> {
    const int side = (k + t) % 4;
    const int x = f[size_t(face)].edge[size_t(side)];
    if (!passes(x)) return {-1, 0};
    const Edge& q = e[size_t(x)];
    const int s = q.face[0] == face && q.side[0] == side ? 1 : 0;
    // the neighbour's own side there must be the opposite one, (k + 2)
    return {q.face[s], (q.side[s] + 4 - (k + 2) % 4) % 4};
  };
  std::vector<int> mine(f.size(), -1);
  int stamp = 0;
  auto best = [&](int seed) {
    Block b;
    b.face = {seed}, b.turn = {0};
    ++stamp;
    mine[size_t(seed)] = stamp;
    std::vector<int> ku{f[size_t(seed)].k}, kv{f[size_t(seed)].k};
    double alone = double(f[size_t(seed)].k + 1) * (f[size_t(seed)].k + 1);
    bool open[4] = {grow > 0, grow > 0, grow > 0, grow > 0};
    auto total = [](const std::vector<int>& k) { return double(std::accumulate(k.begin(), k.end(), 0)); };
    while (open[0] || open[1] || open[2] || open[3]) {
      // the longest side first, so that blocks fill out
      int k = -1;
      double most = -1;
      for (int i = 0; i < 4; ++i)
        if (open[i])
          if (const double l = i % 2 ? b.rows : b.cols; l > most) most = l, k = i;
      const int n = k % 2 ? b.rows : b.cols;
      std::vector<int> face(size_t(n), -1), turn(size_t(n), 0);
      bool fine = true;
      double more = 0;
      int fine_ = 0;
      std::vector<int> along = k % 2 ? kv : ku;
      for (int i = 0; i < n && fine; ++i) {
        const int c = k == 1 ? b.cols - 1 : k == 3 ? 0 : i, r = k == 0 ? 0 : k == 2 ? b.rows - 1 : i;
        const auto [g, t] = across(b.at(c, r), b.turned(c, r), k);
        fine = g >= 0 && of[size_t(g)] < 0 && mine[size_t(g)] != stamp;
        if (!fine) break;
        face[size_t(i)] = g, turn[size_t(i)] = t;
        for (int j = 0; j < i; ++j) fine &= face[size_t(j)] != g;
        const int q = f[size_t(g)].k;
        more += double(q + 1) * (q + 1), fine_ = std::max(fine_, q), along[size_t(i)] = std::max(along[size_t(i)], q);
      }
      // beside each other the new ones must hang together too
      for (int i = 0; i + 1 < n && fine; ++i) {
        const auto [g, t] = across(face[size_t(i)], turn[size_t(i)], k % 2 ? 2 : 1);
        fine = g == face[size_t(i) + 1] && t == turn[size_t(i) + 1];
      }
      // a block must not close on itself
      const int far = (k + 2) % 4;
      for (int i = 0; i < n && fine; ++i) {
        const Face& p = f[size_t(face[size_t(i)])];
        for (int side : {k, k % 2 ? 0 : 1, k % 2 ? 2 : 3}) {
          const int x = p.edge[size_t((side + turn[size_t(i)]) % 4)];
          const Edge& q = e[size_t(x)];
          for (int s = 0; s < 2; ++s) {
            const int g = q.face[s];
            if (g < 0 || g == face[size_t(i)]) continue;
            if (mine[size_t(g)] == stamp) fine = false;
            if ((side == k || i == (side == 0 || side == 3 ? 0 : n - 1)) && std::find(face.begin(), face.end(), g) != face.end() && side == k) fine = false;
          }
        }
        (void)far;
      }
      if (fine && n > 1) {  // the two ends of the new row must not touch
        const Face &p = f[size_t(face.front())], &q = f[size_t(face.back())];
        const int x = p.edge[size_t(((k % 2 ? 0 : 3) + turn.front()) % 4)], y = q.edge[size_t(((k % 2 ? 2 : 1) + turn.back()) % 4)];
        fine = x != y;
      }
      if (fine) {  // nor may it come back to itself at a corner: such a surface can't be cut there
        std::vector<int> outer;
        for (int i = 0; i < n; ++i)
          for (int j : {k, k + 1}) outer.push_back(f[size_t(face[size_t(i)])].corner[size_t((j + turn[size_t(i)]) % 4)]);
        std::sort(outer.begin(), outer.end());
        outer.erase(std::unique(outer.begin(), outer.end()), outer.end());
        fine = int(outer.size()) == n + 1;
        for (int g : b.face)
          for (int c : f[size_t(g)].corner) fine = fine && !std::binary_search(outer.begin(), outer.end(), c);
      }
      if (fine && b.cols * b.rows + n > 1) {
        const double u = k % 2 ? total(ku) + fine_ : total(along), w = k % 2 ? total(along) : total(kv) + fine_;
        fine = (u + 3) * (w + 3) <= grow * (alone + more) + 40;
      }
      if (!fine) {
        open[k] = false;
        continue;
      }
      for (int g : face) mine[size_t(g)] = stamp;
      alone += more;
      Block now;
      now.cols = b.cols + (k % 2 ? 1 : 0), now.rows = b.rows + (k % 2 ? 0 : 1);
      now.face.resize(size_t(now.cols * now.rows)), now.turn.resize(now.face.size());
      for (int r = 0; r < now.rows; ++r)
        for (int c = 0; c < now.cols; ++c) {
          const int oc = c - (k == 3), or_ = r - (k == 0);
          const size_t i = size_t(r * now.cols + c);
          if (oc >= 0 && oc < b.cols && or_ >= 0 && or_ < b.rows) now.face[i] = b.at(oc, or_), now.turn[i] = char(b.turned(oc, or_));
          else now.face[i] = face[size_t(k % 2 ? r : c)], now.turn[i] = char(turn[size_t(k % 2 ? r : c)]);
        }
      b = std::move(now);
      if (k % 2) {
        kv = along;
        ku.insert(k == 3 ? ku.begin() : ku.end(), fine_);
      } else {
        ku = along;
        kv.insert(k == 0 ? kv.begin() : kv.end(), fine_);
      }
      // a side that was shut may be open again once the block has grown, not the other way round
    }
    return b;
  };
  // the largest block first; those that lost a patch to another are looked at again
  using Item = std::pair<int, int>;
  std::priority_queue<Item> todo;
  std::vector<int> size(f.size(), 1);
  for (int i = 0; i < int(f.size()); ++i) todo.push({int(f.size()) + 1, i});
  while (!todo.empty()) {
    const auto [claimed, seed] = todo.top();
    todo.pop();
    if (of[size_t(seed)] >= 0) continue;
    Block b = best(seed);
    const int now = int(b.face.size());
    if (now < claimed && !todo.empty() && todo.top().first > now) {
      todo.push({now, seed});
      continue;
    }
    for (int g : b.face) of[size_t(g)] = int(out.size());
    out.push_back(std::move(b));
  }
  return out;
}

TopoDS_Shape SplineSkin::build(double grow, Joined* made) const {
  const std::vector<Block> bs = blocks(grow);
  std::vector<int> of(f.size(), -1), col(f.size(), 0), row(f.size(), 0), turn(f.size(), 0);
  for (int i = 0; i < int(bs.size()); ++i)
    for (int r = 0; r < bs[size_t(i)].rows; ++r)
      for (int c = 0; c < bs[size_t(i)].cols; ++c) {
        const size_t g = size_t(bs[size_t(i)].at(c, r));
        of[g] = i, col[g] = c, row[g] = r, turn[g] = bs[size_t(i)].turned(c, r);
      }
  BBox box;
  for (auto& p : v) box.add(p);
  const double same = box.diagonal() * 1e-9;  // closer than this is the same place
  const double tol = 1e-6;
  BRep_Builder b;

  // ---- the lines between blocks: patch sides, joined where nothing else ends on them
  auto wall = [&](int x) {
    const Edge& q = e[size_t(x)];
    return q.face[1] < 0 || of[size_t(q.face[0])] != of[size_t(q.face[1])];
  };
  // control points of a side, along its own direction, from the patch that says it shortest
  auto line = [&](int x, bool forward) {
    const Edge& q = e[size_t(x)];
    const int s = q.face[1] >= 0 && f[size_t(q.face[1])].k < f[size_t(q.face[0])].k ? 1 : 0;
    const Face& p = f[size_t(q.face[s])];
    const int side = q.side[s], n = p.k + 3;
    std::vector<Vec3> c(static_cast<size_t>(n));
    for (int t = 0; t < n; ++t) {
      const int w = p.forward[size_t(side)] == forward ? t : n - 1 - t;
      c[size_t(t)] = side == 0 ? p.at(w, 0) : side == 1 ? p.at(n - 1, w) : side == 2 ? p.at(n - 1 - w, n - 1) : p.at(0, n - 1 - w);
    }
    return c;
  };
  std::vector<char> stop(v.size(), 0);
  std::vector<std::vector<int>> walls(v.size());
  for (int x = 0; x < int(e.size()); ++x)
    if (wall(x)) walls[size_t(e[size_t(x)].a)].push_back(x), walls[size_t(e[size_t(x)].b)].push_back(x);
  auto pair = [&](int x) {  // the two blocks beside a side
    const Edge& q = e[size_t(x)];
    int g = of[size_t(q.face[0])], h = q.face[1] < 0 ? -1 : of[size_t(q.face[1])];
    if (g > h) std::swap(g, h);
    return std::pair{g, h};
  };
  for (size_t c = 0; c < v.size(); ++c) {
    const auto& w = walls[c];
    if (w.empty()) continue;
    stop[c] = w.size() != 2 || pair(w[0]) != pair(w[1]);
    if (stop[c]) continue;
    // on each block both must lie on the same side of it, and the line must run on
    for (int q : facesAt_[c]) {
      const Block& k = bs[size_t(of[size_t(q)])];
      for (int i = 0; i < 4; ++i) {
        if (f[size_t(q)].corner[size_t(i)] != int(c)) continue;
        const int own = (i + 4 - turn[size_t(q)]) % 4;  // which corner of the block's grid cell
        const int cc = col[size_t(q)], rr = row[size_t(q)];
        const bool left = cc == 0 && (own == 0 || own == 3), right = cc == k.cols - 1 && (own == 1 || own == 2);
        const bool low = rr == 0 && own < 2, high = rr == k.rows - 1 && own > 1;
        if ((left || right) && (low || high)) stop[c] = 1;
      }
    }
    if (stop[c]) continue;
    const auto p = line(w[0], e[size_t(w[0])].b == int(c)), q = line(w[1], e[size_t(w[1])].a == int(c));
    const size_t n = p.size();
    if (seam(p[n - 3], p[n - 2], p[n - 1], q[1], q[2], int(n) - 3, int(q.size()) - 3, std::max(same, tol * 0.1)) == 3) stop[c] = 1;
  }
  struct Line {
    TopoDS_Edge edge;
    int length = 0;
  };
  std::vector<Line> lines;
  std::vector<int> lineOf(e.size(), -1), placeOf(e.size(), 0);
  std::vector<char> along(e.size(), 0);  // does the side run the way its line does
  std::vector<TopoDS_Vertex> vertex(v.size());
  auto vert = [&](int c, const Vec3& p) -> TopoDS_Vertex& {
    if (vertex[size_t(c)].IsNull()) b.MakeVertex(vertex[size_t(c)], occ::P(p), tol);
    return vertex[size_t(c)];
  };
  auto draw = [&](int x0, int from) {
    std::vector<int> run;
    int x = x0, c = from;
    while (true) {
      lineOf[size_t(x)] = int(lines.size()), placeOf[size_t(x)] = int(run.size());
      along[size_t(x)] = e[size_t(x)].a == c;
      run.push_back(x);
      c = e[size_t(x)].a == c ? e[size_t(x)].b : e[size_t(x)].a;
      if (stop[size_t(c)] || c == from) break;
      const auto& w = walls[size_t(c)];
      const int next = w[0] == x ? w[1] : w[0];
      if (lineOf[size_t(next)] >= 0) break;
      x = next;
    }
    std::vector<int> cells, join;
    std::vector<Vec3> all;
    for (size_t i = 0; i < run.size(); ++i) {
      const auto p = line(run[i], along[size_t(run[i])]);
      const size_t n = p.size();
      if (i) {
        const size_t m = all.size();
        join.push_back(seam(all[m - 3], all[m - 2], all[m - 1], p[1], p[2], cells.back(), int(n) - 3, std::max(same, tol * 0.1)));
      }
      cells.push_back(int(n) - 3);
      all.insert(all.end(), p.begin(), p.end());
    }
    std::vector<Vec3> c3;
    joinRow(cells, join, all.data(), 1, c3);
    const Run r = runOf(cells, join);
    TColgp_Array1OfPnt poles(1, r.points);
    for (int i = 0; i < r.points; ++i) poles.SetValue(i + 1, occ::P(c3[size_t(i)]));
    TColStd_Array1OfReal knots(1, int(r.knot.size()));
    TColStd_Array1OfInteger times(1, int(r.knot.size()));
    for (size_t i = 0; i < r.knot.size(); ++i) knots.SetValue(int(i) + 1, r.knot[i]), times.SetValue(int(i) + 1, r.times[i]);
    Handle(Geom_BSplineCurve) g = new Geom_BSplineCurve(poles, knots, times, 3);
    Line l;
    l.length = int(run.size());
    b.MakeEdge(l.edge, g, tol);
    b.Add(l.edge, vert(from, c3.front()).Oriented(TopAbs_FORWARD));
    b.Add(l.edge, vert(c, c3.back()).Oriented(TopAbs_REVERSED));
    b.Range(l.edge, 0, l.length);
    lines.push_back(l);
  };
  for (int x = 0; x < int(e.size()); ++x)
    if (wall(x) && lineOf[size_t(x)] < 0) {
      if (stop[size_t(e[size_t(x)].a)]) draw(x, e[size_t(x)].a);
      else if (stop[size_t(e[size_t(x)].b)]) draw(x, e[size_t(x)].b);
    }
  for (int x = 0; x < int(e.size()); ++x)
    if (wall(x) && lineOf[size_t(x)] < 0) draw(x, e[size_t(x)].a);  // rings that nothing ends on

  // ---- the surfaces
  std::map<int, Refine> finer;
  auto refined = [&](int k) -> const Refine& {
    auto it = finer.find(k);
    return it != finer.end() ? it->second : finer.emplace(k, refine(k)).first->second;
  };
  for (auto& p : f)
    for (int k = p.k; k < (1 << 24) && k <= p.k; k *= 2) refined(k);
  TopoDS_Shell shell;
  b.MakeShell(shell);
  if (made) *made = {int(bs.size()), int(lines.size()), 0};
  for (auto& k : bs) {
    std::vector<int> ku(size_t(k.cols), 0), kv(size_t(k.rows), 0);
    for (int r = 0; r < k.rows; ++r)
      for (int c = 0; c < k.cols; ++c) ku[size_t(c)] = std::max(ku[size_t(c)], f[size_t(k.at(c, r))].k), kv[size_t(r)] = std::max(kv[size_t(r)], f[size_t(k.at(c, r))].k);
    std::vector<int> u0{0}, v0{0};
    for (int q : ku) u0.push_back(u0.back() + q + 3);
    for (int q : kv) v0.push_back(v0.back() + q + 3);
    const int nu = u0.back(), nv = v0.back();
    std::vector<Vec3> all(size_t(nu) * size_t(nv));
    for (int r = 0; r < k.rows; ++r)
      for (int c = 0; c < k.cols; ++c) {
        const Face& p = f[size_t(k.at(c, r))];
        const int n = p.k + 3, t = k.turned(c, r);
        // the patch turned the way the block lies
        std::vector<Vec3> q(size_t(n * n));
        for (int j = 0; j < n; ++j)
          for (int i = 0; i < n; ++i) q[size_t(j * n + i)] = t == 0 ? p.at(i, j) : t == 1 ? p.at(n - 1 - j, i) : t == 2 ? p.at(n - 1 - i, n - 1 - j) : p.at(j, n - 1 - i);
        int a = n, d = n;  // points along u and v
        for (int s = p.k; s < ku[size_t(c)]; s *= 2) {
          const Refine& rf = refined(s);
          const int to = 2 * s + 3;
          std::vector<Vec3> z(size_t(to * d));
          for (int j = 0; j < d; ++j)
            for (int i = 0; i < to; ++i)
              for (int x = 0; x < 4; ++x) z[size_t(j * to + i)] += q[size_t(j * a + rf.first[size_t(i)] + x)] * rf.w[size_t(i)][size_t(x)];
          q.swap(z), a = to;
        }
        for (int s = p.k; s < kv[size_t(r)]; s *= 2) {
          const Refine& rf = refined(s);
          const int to = 2 * s + 3;
          std::vector<Vec3> z(size_t(to * a));
          for (int j = 0; j < to; ++j)
            for (int i = 0; i < a; ++i)
              for (int x = 0; x < 4; ++x) z[size_t(j * a + i)] += q[size_t((rf.first[size_t(j)] + x) * a + i)] * rf.w[size_t(j)][size_t(x)];
          q.swap(z), d = to;
        }
        for (int j = 0; j < d; ++j)
          for (int i = 0; i < a; ++i) all[size_t(v0[size_t(r)] + j) * size_t(nu) + size_t(u0[size_t(c)] + i)] = q[size_t(j * a + i)];
      }
    // how the seams are said: as smooth as the worst row allows
    std::vector<int> ju, jv;
    const double close = std::max(same, tol * 0.1);
    for (int c = 0; c + 1 < k.cols; ++c) {
      int worst = 1;
      const size_t l = size_t(u0[size_t(c) + 1]);
      for (int j = 0; j < nv && worst < 3; ++j) {
        const Vec3* p = &all[size_t(j) * size_t(nu)];
        worst = std::max(worst, seam(p[l - 3], p[l - 2], p[l - 1], p[l + 1], p[l + 2], ku[size_t(c)], ku[size_t(c) + 1], close));
      }
      ju.push_back(worst);
    }
    for (int r = 0; r + 1 < k.rows; ++r) {
      int worst = 1;
      const size_t l = size_t(v0[size_t(r) + 1]), w = size_t(nu);
      for (int i = 0; i < nu && worst < 3; ++i) {
        const Vec3* p = &all[size_t(i)];
        worst = std::max(worst, seam(p[(l - 3) * w], p[(l - 2) * w], p[(l - 1) * w], p[(l + 1) * w], p[(l + 2) * w], kv[size_t(r)], kv[size_t(r) + 1], close));
      }
      jv.push_back(worst);
    }
    const Run ru = runOf(ku, ju), rv = runOf(kv, jv);
    std::vector<Vec3> half(size_t(ru.points) * size_t(nv)), out;
    for (int j = 0; j < nv; ++j) {
      joinRow(ku, ju, &all[size_t(j) * size_t(nu)], 1, out);
      std::copy(out.begin(), out.end(), half.begin() + std::ptrdiff_t(size_t(j) * size_t(ru.points)));
    }
    std::vector<Vec3>().swap(all);
    TColgp_Array2OfPnt poles(1, ru.points, 1, rv.points);
    for (int i = 0; i < ru.points; ++i) {
      joinRow(kv, jv, &half[size_t(i)], size_t(ru.points), out);
      for (int j = 0; j < rv.points; ++j) poles.SetValue(i + 1, j + 1, occ::P(out[size_t(j)]));
    }
    if (made) made->control += size_t(ru.points) * size_t(rv.points);
    auto arrays = [](const Run& r, TColStd_Array1OfReal& a, TColStd_Array1OfInteger& m) {
      for (size_t i = 0; i < r.knot.size(); ++i) a.SetValue(int(i) + 1, r.knot[i]), m.SetValue(int(i) + 1, r.times[i]);
    };
    TColStd_Array1OfReal au(1, int(ru.knot.size())), av(1, int(rv.knot.size()));
    TColStd_Array1OfInteger mu(1, int(ru.knot.size())), mv(1, int(rv.knot.size()));
    arrays(ru, au, mu), arrays(rv, av, mv);
    Handle(Geom_BSplineSurface) s = new Geom_BSplineSurface(poles, au, av, mu, mv, 3, 3);
    TopoDS_Face face;
    b.MakeFace(face, s, tol);
    TopoDS_Wire wire;
    b.MakeWire(wire);
    // round the block, side after side
    int last = -1;
    std::vector<int> used;
    for (int side = 0; side < 4; ++side) {
      const int n = side % 2 ? k.rows : k.cols;
      for (int i = 0; i < n; ++i) {
        const int c = side == 0 ? i : side == 1 ? k.cols - 1 : side == 2 ? n - 1 - i : 0, r = side == 0 ? 0 : side == 1 ? i : side == 2 ? k.rows - 1 : n - 1 - i;
        const int g = k.at(c, r), own = (side + k.turned(c, r)) % 4;
        const int x = f[size_t(g)].edge[size_t(own)];
        const int l = lineOf[size_t(x)];
        if (l == last || std::find(used.begin(), used.end(), l) != used.end()) continue;
        last = l, used.push_back(l);
        Line& w = lines[size_t(l)];
        // does the line run the way the border of the block does here?
        const bool fwd = f[size_t(g)].forward[size_t(own)] == bool(along[size_t(x)]);
        // the place of the patch side's first corner in the block, and on the line
        const double s0 = i, l0 = fwd ? placeOf[size_t(x)] : placeOf[size_t(x)] + 1;
        auto place = [&](double t) {  // t along this side of the block
          return side == 0 ? gp_Pnt2d(t, 0) : side == 1 ? gp_Pnt2d(k.cols, t) : side == 2 ? gp_Pnt2d(k.cols - t, k.rows) : gp_Pnt2d(0, k.rows - t);
        };
        const double dir = fwd ? 1 : -1;
        const gp_Pnt2d start = place(s0 - dir * l0), next = place(s0 - dir * l0 + dir);
        Handle(Geom2d_Line) flat = new Geom2d_Line(start, gp_Dir2d(next.X() - start.X(), next.Y() - start.Y()));
        b.UpdateEdge(w.edge, flat, face, tol);
        b.Range(w.edge, face, 0, w.length);
        b.Add(wire, w.edge.Oriented(fwd ? TopAbs_FORWARD : TopAbs_REVERSED));
      }
    }
    wire.Closed(true);
    b.Add(face, wire);
    b.Add(shell, face);
  }
  bool closed = true;
  for (auto& x : e) closed &= x.face[1] >= 0;
  for (auto& x : lines) b.SameRange(x.edge, true), b.SameParameter(x.edge, true);
  if (!closed) return shell;
  shell.Closed(true);
  TopoDS_Solid solid;
  b.MakeSolid(solid);
  b.Add(solid, shell);
  return solid;
}

}  // namespace ak::reverse
