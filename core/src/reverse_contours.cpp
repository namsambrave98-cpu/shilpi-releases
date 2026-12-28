// Contour lines: the folds of a mesh, and the crests where it bends most (its rounded edges).
#include "reverse_quads.hpp"

#include <set>

namespace ak::reverse {
namespace {

// Edges picked out, joined into lines that run on through points where only two meet.
std::vector<std::vector<Vec3>> chains(const Soup& s, const std::vector<std::pair<int, int>>& edges, double shortest) {
  std::map<int, std::vector<int>> at;
  for (int i = 0; i < int(edges.size()); ++i) at[edges[size_t(i)].first].push_back(i), at[edges[size_t(i)].second].push_back(i);
  std::vector<char> used(edges.size(), 0);
  std::vector<std::vector<Vec3>> out;
  auto walk = [&](int from, int e) {
    std::vector<int> line{from};
    int v = from;
    while (e >= 0 && !used[size_t(e)]) {
      used[size_t(e)] = 1;
      v = edges[size_t(e)].first == v ? edges[size_t(e)].second : edges[size_t(e)].first;
      line.push_back(v);
      e = -1;
      if (at[v].size() == 2)
        for (int k : at[v])
          if (!used[size_t(k)]) e = k;
    }
    double length = 0;
    std::vector<Vec3> p;
    for (std::size_t i = 0; i < line.size(); ++i) {
      p.push_back(s.v[size_t(line[i])]);
      if (i) length += (p[i] - p[i - 1]).length();
    }
    if (length >= shortest) out.push_back(std::move(p));
  };
  for (auto& [v, list] : at)
    if (list.size() != 2)
      for (int e : list)
        if (!used[size_t(e)]) walk(v, e);
  for (int e = 0; e < int(edges.size()); ++e)
    if (!used[size_t(e)]) walk(edges[size_t(e)].first, e);
  return out;
}

}  // namespace

Contours contours(const Mesh& m, double foldAngle, double sensitivity) {
  Contours out;
  const Soup s = welded(m);
  if (s.t.empty()) return out;
  const Edges e(s);
  BBox box;
  for (auto& p : s.v) box.add(p);
  // the same lines that the patches will end on
  double all = 0;
  for (int f = 0; f < int(s.t.size()); ++f) all += triArea(s, f);
  const Folds folds = findFolds(s, foldAngle, 2 * std::sqrt(all / 400));
  for (std::size_t i = 0; i < folds.piece.size(); ++i) {
    if (i == 0 || folds.piece[i].line != folds.piece[i - 1].line) out.edges.push_back({s.v[size_t(folds.piece[i].a)]});
    out.edges.back().push_back(s.v[size_t(folds.piece[i].b)]);
  }
  std::vector<Sym3> bend(s.v.size());
  std::vector<double> area(s.v.size(), 0), turn(s.v.size(), 0);
  std::vector<char> onFold(s.v.size(), 0);
  std::vector<std::vector<int>> ring(s.v.size());
  double mean = 0;
  for (auto& [key, use] : e.at) {
    const int a = int(key >> 32), b = int(key & 0xffffffffu);
    ring[size_t(a)].push_back(b), ring[size_t(b)].push_back(a);
    const Vec3 along = s.v[size_t(b)] - s.v[size_t(a)];
    const double len = along.length();
    mean += len / double(e.at.size());
    if (use.size() != 2) {
      onFold[size_t(a)] = onFold[size_t(b)] = 1;
      continue;
    }
    const Vec3 n0 = triNormal(s, use[0]), n1 = triNormal(s, use[1]);
    const double angle = angleBetween(n0, n1);
    if (angle > foldAngle) onFold[size_t(a)] = onFold[size_t(b)] = 1;
    // convex edges count positive
    const double sign = n0.dot(triCentre(s, use[1]) - triCentre(s, use[0])) < 0 ? 1 : -1;
    for (int v : {a, b}) {
      bend[size_t(v)].add(along.normalized(), sign * angle * kPi / 180 * len / 2);
      turn[size_t(v)] += sign * angle * kPi / 180 * len / 2;
    }
  }
  for (int f = 0; f < int(s.t.size()); ++f)
    for (int k : s.t[size_t(f)]) area[size_t(k)] += triArea(s, f) / 3;
  // Crests: spread the bending a little, then keep the points that bend more than their neighbours
  // across the bend.
  std::vector<Sym3> t = bend;
  std::vector<double> a = area;
  for (int pass = 0; pass < 3; ++pass) {
    std::vector<Sym3> tn = t;
    std::vector<double> an = a;
    for (std::size_t v = 0; v < s.v.size(); ++v)
      for (int w : ring[v]) {
        for (int i = 0; i < 3; ++i)
          for (int j = 0; j < 3; ++j) tn[v].m[i][j] += t[size_t(w)].m[i][j];
        an[v] += a[size_t(w)];
      }
    t = std::move(tn), a = std::move(an);
  }
  std::vector<double> k(s.v.size(), 0);
  std::vector<Vec3> across(s.v.size());
  const auto normals = vertexNormals(s);
  for (std::size_t v = 0; v < s.v.size(); ++v) {
    if (a[v] <= 0) continue;
    const Eigen3 g = t[v].eigen();
    // the direction with the most bending weight runs along the crest
    const int big = std::abs(g.value[0]) > std::abs(g.value[2]) ? 0 : 2;
    k[v] = g.value[big] / a[v];
    across[v] = normals[v].cross(g.vector[big]).normalized();
  }
  std::vector<double> mags;
  for (double x : k) mags.push_back(std::abs(x));
  std::sort(mags.begin(), mags.end());
  const double q = std::clamp(1.0 - 0.35 * std::clamp(sensitivity, 0.0, 1.0), 0.5, 0.999);
  const double threshold = std::max(mags[std::size_t(q * double(mags.size() - 1))], 6.0 / std::max(box.diagonal(), 1e-9));
  std::vector<char> crest(s.v.size(), 0);
  for (std::size_t v = 0; v < s.v.size(); ++v) {
    if (onFold[v] || std::abs(k[v]) < threshold) continue;
    bool top = true;
    for (double way : {1.0, -1.0}) {
      int best = -1;
      double most = 0.5;
      for (int w : ring[v]) {
        const double c = (s.v[size_t(w)] - s.v[v]).normalized().dot(across[v]) * way;
        if (c > most) most = c, best = w;
      }
      if (best >= 0 && std::abs(k[size_t(best)]) > std::abs(k[v]) * 1.0001) top = false;
    }
    crest[v] = top;
  }
  // join each crest point to the best neighbour ahead and behind
  std::set<std::pair<int, int>> pick;
  for (std::size_t v = 0; v < s.v.size(); ++v) {
    if (!crest[v]) continue;
    const Vec3 run = normals[v].cross(across[v]).normalized();
    for (double way : {1.0, -1.0}) {
      int best = -1;
      double most = 0.6;
      for (int w : ring[v]) {
        if (!crest[size_t(w)] || (k[size_t(w)] > 0) != (k[v] > 0)) continue;
        const double c = (s.v[size_t(w)] - s.v[v]).normalized().dot(run) * way;
        if (c > most) most = c, best = w;
      }
      if (best >= 0) pick.insert(std::minmax(int(v), best));
    }
  }
  out.ridges = chains(s, {pick.begin(), pick.end()}, std::max(mean * 6, box.diagonal() * 0.02));
  return out;
}

}  // namespace ak::reverse
