// Putting the detail of one mesh onto another.
#include "levels.hpp"
#include "lines.hpp"

#include <cmath>

namespace ak::sculpt {

namespace {
float meanEdge(const TriMesh& m) { return float(std::sqrt(area(m) / double(std::max<std::size_t>(m.t.size(), 1)) * 2.3094)); }
}  // namespace

std::size_t creaseByAngle(TriMesh& m, float angle) {
  const Adjacency a(m);
  m.crease.resize(m.t.size(), 0);
  const float least = std::cos(angle * 3.14159265f / 180);
  std::size_t n = 0;
  for (std::size_t i = 0; i < m.t.size(); ++i)
    for (int k = 0; k < 3; ++k) {
      const int p = m.t[i][k], q = m.t[i][(k + 1) % 3];
      for (const int* f = a.begin(p); f != a.end(p); ++f) {
        if (std::size_t(*f) == i || !holds(m.t[std::size_t(*f)], q)) continue;
        const V3 x = faceVector(m, int(i)), y = faceVector(m, *f);
        const float l = x.length() * y.length();
        if (l <= 0 || x.dot(y) >= least * l) continue;
        m.crease[i] |= std::uint8_t(1 << k);
        n += std::size_t(*f) > i;
      }
    }
  if (!n && std::all_of(m.crease.begin(), m.crease.end(), [](std::uint8_t c) { return c == 0; })) m.crease.clear();
  return n;
}

std::size_t projectDetail(TriMesh& m, const TriMesh& source, float distance) {
  if (m.v.empty() || source.t.empty() || !(distance > 0)) return 0;
  const Surface surface(source);
  const auto n = vertexNormals(m);
  // Points on creased sides belong on the sharp lines of the source.
  std::vector<std::uint8_t> line;
  if (!m.crease.empty()) {
    line.assign(m.v.size(), 0);
    for (std::size_t i = 0; i < m.t.size(); ++i)
      for (int k = 0; k < 3; ++k)
        if (m.creased(i, k)) line[std::size_t(m.t[i][k])] = line[std::size_t(m.t[i][(k + 1) % 3])] = 1;
  }
  EdgeRules rules;
  rules.sharp = !line.empty();
  const KeptLines lines(source, surface, rules, std::max(distance / 2, meanEdge(m)));
  std::vector<V3> to = m.v;
  std::vector<std::uint8_t> found(m.v.size(), 0);
  parallelFor(m.v.size(), 1000, [&](std::size_t a, std::size_t b) {
    for (std::size_t i = a; i < b; ++i) {
      const float free = 1 - m.maskAt(i);
      if (free <= 0) continue;
      if (!line.empty() && line[i]) {
        const auto at = lines.nearest(m.v[i]);
        if (at.seg >= 0 && at.dist2 <= distance * distance) {
          to[i] = m.v[i] + (at.point - m.v[i]) * free, found[i] = 1;
          continue;
        }
      }
      const auto at = surface.nearestFacing(m.v[i], n[i], 0.3f, distance * distance);
      if (at.tri >= 0) to[i] = m.v[i] + (at.point - m.v[i]) * free, found[i] = 1;
    }
  });
  m.v = std::move(to);
  return std::size_t(std::count(found.begin(), found.end(), std::uint8_t(1)));
}

TriMesh relevel(TriMesh base, const TriMesh& source, Levels& out) {
  out = {};
  const float least = bounds(source).diagonal() * 0.002f;
  auto project = [&](TriMesh& m) {
    std::vector<float> held;  // the mask is for the brush: here everything has to follow
    std::swap(held, m.mask);
    projectDetail(m, source, std::max(meanEdge(m) * 2, least));
    std::swap(held, m.mask);
  };
  project(base);
  // Even faces need some more than the source had to hold everything it showed.
  while (double(base.t.size()) < double(source.t.size()) * 1.25 && base.t.size() * 4 <= kMaxTriangles) {
    out.divide(base, true);
    project(base);
    out.entered(base);
  }
  return base;
}

}  // namespace ak::sculpt
