#include "snaps.hpp"

#include <cmath>

namespace ak::app {

SnapResult snap(const Document& doc, const render::SceneCache& cache, const render::Camera& cam, double px, double py,
                double w, double h, const SnapSettings& s, const std::optional<Vec3>& lastPoint) {
  SnapResult r;
  Plane cp = cam.cplane();
  render::Ray ray = cam.rayAt(px, py, w, h);
  Vec3 onPlane;
  if (!render::intersect(ray, cp, onPlane)) onPlane = cam.target;
  r.point = onPlane;

  double best = s.radiusPx * s.radiusPx;
  auto consider = [&](const Vec3& p, const char* kind) {
    double sx, sy;
    if (!cam.project(p, w, h, sx, sy)) return;
    double d = (sx - px) * (sx - px) + (sy - py) * (sy - py);
    if (d < best) {
      best = d;
      r.point = p;
      r.kind = kind;
      r.snapped = true;
    }
  };

  if (s.enabled) {
    for (auto& [id, e] : cache.entries()) {
      auto o = doc.get(id);
      if (!o || !doc.isVisible(*o) || !e.mesh) continue;
      // Quick reject: skip objects whose box is far from the cursor on screen.
      const auto& m = *e.mesh;
      if (s.end || s.point)
        for (auto& v : m.vertices) consider(v, e.pointCount ? "Point" : "End");
      if (s.mid)
        for (auto& v : m.edgeMidpoints) consider(v, "Mid");
      if (s.center)
        for (auto& v : m.arcCenters) consider(v, "Cen");
      if (s.near && !r.snapped) {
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

  if (!r.snapped) {
    Vec3 p = onPlane;
    if (s.grid && s.gridStep > 0) {
      Vec3 d = p - cp.origin;
      double u = std::round(d.dot(cp.xAxis) / s.gridStep) * s.gridStep;
      double v = std::round(d.dot(cp.yAxis) / s.gridStep) * s.gridStep;
      p = cp.toWorld(u, v);
      r.kind = "Grid";
    }
    if (s.ortho && lastPoint) {
      Vec3 d = p - *lastPoint;
      double du = d.dot(cp.xAxis), dv = d.dot(cp.yAxis);
      p = std::abs(du) >= std::abs(dv) ? *lastPoint + cp.xAxis * du : *lastPoint + cp.yAxis * dv;
      r.kind = "Ortho";
    }
    r.point = p;
  }
  return r;
}

}  // namespace ak::app
