#include "snaps.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace ak::app {

namespace {

// Does a ray hit any shaded triangle before distance `tMax`?
bool blocked(const render::SceneCache& cache, const render::Ray& ray, double tMax, double eps) {
  for (auto& [id, e] : cache.entries()) {
    if (!e.mesh || e.mesh->indices.empty()) continue;
    const auto& m = *e.mesh;
    // slab test against the object's box
    double t0 = 0, t1 = tMax;
    const double o[3] = {ray.origin.x, ray.origin.y, ray.origin.z}, d[3] = {ray.dir.x, ray.dir.y, ray.dir.z};
    const double lo[3] = {m.box.min.x - eps, m.box.min.y - eps, m.box.min.z - eps};
    const double hi[3] = {m.box.max.x + eps, m.box.max.y + eps, m.box.max.z + eps};
    bool miss = false;
    for (int k = 0; k < 3 && !miss; ++k) {
      if (std::abs(d[k]) < 1e-15) {
        if (o[k] < lo[k] || o[k] > hi[k]) miss = true;
        continue;
      }
      double a = (lo[k] - o[k]) / d[k], b = (hi[k] - o[k]) / d[k];
      if (a > b) std::swap(a, b);
      t0 = std::max(t0, a);
      t1 = std::min(t1, b);
      if (t0 > t1) miss = true;
    }
    if (miss) continue;
    // Möller–Trumbore against each triangle, in the mesh's local frame.
    Vec3 org = ray.origin - m.origin;
    auto P = [&](std::uint32_t i) {
      return Vec3{m.positions[3 * i], m.positions[3 * i + 1], m.positions[3 * i + 2]};
    };
    for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
      Vec3 a = P(m.indices[i]), b = P(m.indices[i + 1]), c = P(m.indices[i + 2]);
      Vec3 e1 = b - a, e2 = c - a, pv = ray.dir.cross(e2);
      double det = e1.dot(pv);
      if (std::abs(det) < 1e-18) continue;
      double inv = 1 / det;
      Vec3 tv = org - a;
      double u = tv.dot(pv) * inv;
      if (u < 0 || u > 1) continue;
      Vec3 qv = tv.cross(e1);
      double v = ray.dir.dot(qv) * inv;
      if (v < 0 || u + v > 1) continue;
      double t = e2.dot(qv) * inv;
      if (t > eps && t < tMax - eps) return true;
    }
  }
  return false;
}

}  // namespace

std::optional<Vec3> hitObject(const render::SceneCache& cache, const render::Ray& ray, ObjectId id) {
  auto it = cache.entries().find(id);
  if (it == cache.entries().end() || !it->second.mesh) return std::nullopt;
  const auto& m = *it->second.mesh;
  if (m.indices.empty()) {  // a curve: its point nearest the line of sight
    std::optional<Vec3> r;
    double least = 1e300;
    const Vec3 d = ray.dir.normalized();
    auto flat = [&](const Vec3& p) { return p - ray.origin - d * (p - ray.origin).dot(d); };
    for (auto& pl : m.edgePolylines)
      for (std::size_t i = 1; i < pl.size(); ++i) {
        const Vec3 a = flat(pl[i - 1]), ab = flat(pl[i]) - a;
        const double L = ab.dot(ab), t = L > 0 ? std::clamp(-a.dot(ab) / L, 0.0, 1.0) : 0.0, g = (a + ab * t).length();
        if (g < least) least = g, r = pl[i - 1] + (pl[i] - pl[i - 1]) * t;
      }
    return r;
  }
  Vec3 org = ray.origin - m.origin;
  auto P = [&](std::uint32_t i) { return Vec3{m.positions[3 * i], m.positions[3 * i + 1], m.positions[3 * i + 2]}; };
  double best = 1e300;
  for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
    Vec3 a = P(m.indices[i]), b = P(m.indices[i + 1]), c = P(m.indices[i + 2]);
    Vec3 e1 = b - a, e2 = c - a, pv = ray.dir.cross(e2);
    double det = e1.dot(pv);
    if (std::abs(det) < 1e-18) continue;
    double inv = 1 / det;
    Vec3 tv = org - a;
    double u = tv.dot(pv) * inv;
    if (u < 0 || u > 1) continue;
    Vec3 qv = tv.cross(e1);
    double v = ray.dir.dot(qv) * inv;
    if (v < 0 || u + v > 1) continue;
    double t = e2.dot(qv) * inv;
    if (t > 0 && t < best) best = t;
  }
  if (best > 1e299) return std::nullopt;
  return ray.origin + ray.dir * best;
}

SnapResult snap(const Document& doc, const render::SceneCache& cache, const render::Camera& cam, double px, double py,
                double w, double h, const SnapSettings& s) {
  SnapResult r;
  Plane cp = cam.cplane();
  render::Ray ray = cam.rayAt(px, py, w, h);
  Vec3 onPlane;
  if (!render::intersect(ray, cp, onPlane)) onPlane = cam.target;
  r.point = onPlane;

  // Candidates within reach of the cursor; the nearest one that is not hidden wins.
  struct Cand {
    double d2;
    Vec3 p;
    const char* kind;
    double sx, sy;
  };
  std::vector<Cand> cands;
  const double reach = s.radiusPx * s.radiusPx;
  auto consider = [&](const Vec3& p, const char* kind) {
    double sx, sy;
    if (!cam.project(p, w, h, sx, sy)) return;
    double d = (sx - px) * (sx - px) + (sy - py) * (sy - py);
    if (d < reach) cands.push_back({d, p, kind, sx, sy});
  };

  if (s.osnap) {
    for (auto& [id, e] : cache.entries()) {
      auto o = doc.get(id);
      if (!o || !doc.isVisible(*o) || !e.mesh || (s.skip && s.skip->count(id))) continue;
      // Quick reject: skip objects whose box is far from the cursor on screen.
      const auto& m = *e.mesh;
      if (s.end || s.point)
        for (auto& v : m.vertices) consider(v, e.pointCount ? "Point" : "End");
      if (s.mid)
        for (auto& v : m.edgeMidpoints) consider(v, "Mid");
      if (s.center)
        for (auto& v : m.arcCenters) consider(v, "Cen");
      if (s.near) {
        for (auto& pl : m.edgePolylines)
          for (std::size_t i = 1; i < pl.size(); ++i) {
            double ax, ay, bx, by;
            if (!cam.project(pl[i - 1], w, h, ax, ay) || !cam.project(pl[i], w, h, bx, by)) continue;
            double dx = bx - ax, dy = by - ay, L = dx * dx + dy * dy;
            double t = L > 0 ? std::clamp(((px - ax) * dx + (py - ay) * dy) / L, 0.0, 1.0) : 0.0;
            consider(pl[i - 1] + (pl[i] - pl[i - 1]) * t, "Near");
          }
      }
    }
  }

  // Exact points first; Near only when no exact point is in reach.
  std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
    bool an = std::string(a.kind) == "Near", bn = std::string(b.kind) == "Near";
    if (an != bn) return bn;
    return a.d2 < b.d2;
  });
  double sceneSize = 0;
  for (auto& [id, e] : cache.entries())
    if (e.mesh) sceneSize = std::max(sceneSize, e.mesh->box.diagonal());
  int tested = 0;
  for (auto& c : cands) {
    if (s.hideBehind && tested < 12) {
      ++tested;
      render::Ray rr = cam.rayAt(c.sx, c.sy, w, h);
      double tp = (c.p - rr.origin).dot(rr.dir);
      double eps = 1e-4 * std::max(1.0, sceneSize);
      if (tp > eps && blocked(cache, rr, tp, eps)) continue;
    }
    r.point = c.p;
    r.kind = c.kind;
    r.snapped = true;
    break;
  }

  return r;
}

}  // namespace ak::app
