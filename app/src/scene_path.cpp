// The way of a view from one scene to the next; apart from the panel so that it is tested on its own.
#include "scenes_panel.hpp"

#include <algorithm>
#include <cmath>

namespace ak::app {

namespace {
constexpr double kPi = 3.14159265358979323846;

// The same view as a freely turned one, so that flat views and perspective ones can lie on one way.
render::Camera turned(const render::Camera& c, double fov) {
  render::Camera r = c;
  const double half = std::tan(fov * kPi / 360);
  if (c.kind != render::ViewKind::Perspective) {
    const Vec3 f = c.forward();
    r.kind = render::ViewKind::Perspective, r.parallel = true;
    r.pitchDeg = std::clamp(std::asin(std::clamp(-f.z, -1.0, 1.0)) * 180 / kPi, -89.5, 89.5);
    if (std::abs(f.z) > 0.999) {   // straight down or up: turned so that the same side stays up
      const Vec3 u = c.up() * (f.z < 0 ? 1.0 : -1.0);
      r.yawDeg = std::atan2(-u.y, -u.x) * 180 / kPi;
    } else {
      r.yawDeg = std::atan2(-f.y, -f.x) * 180 / kPi;
    }
  }
  if (!r.perspective()) r.distance = r.orthoHeight / (2 * half);
  else r.orthoHeight = 2 * r.distance * std::tan(r.fovYDeg * kPi / 360);
  return r;
}
}  // namespace

render::Camera cameraBetween(const render::Camera& a0, const render::Camera& b0, double t) {
  if (t >= 1) return b0;
  if (t <= 0) return a0;
  const double e = t * t * (3 - 2 * t);   // sets off and arrives gently
  const render::Camera a = turned(a0, b0.fovYDeg), b = turned(b0, a0.fovYDeg);
  auto mix = [&](double x, double y) { return x + (y - x) * e; };
  auto grow = [&](double x, double y) { return x > 0 && y > 0 ? x * std::pow(y / x, e) : mix(x, y); };
  auto turn = [&](double x, double y) { return x + std::remainder(y - x, 360.0) * e; };   // the short way round
  render::Camera c = b;
  c.parallel = a.parallel && b.parallel;
  c.fovYDeg = mix(a.fovYDeg, b.fovYDeg);
  c.yawDeg = turn(a.yawDeg, b.yawDeg), c.pitchDeg = mix(a.pitchDeg, b.pitchDeg), c.rollDeg = turn(a.rollDeg, b.rollDeg);
  c.distance = grow(a.distance, b.distance), c.orthoHeight = grow(a.orthoHeight, b.orthoHeight);
  c.target = a.target + (b.target - a.target) * e;
  c.sceneRadius = std::max(a.sceneRadius, b.sceneRadius);
  return c;
}

}  // namespace ak::app
