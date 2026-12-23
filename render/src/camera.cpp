#include <akriti/render/camera.hpp>

#include <algorithm>
#include <cmath>

namespace ak::render {

namespace {
constexpr double kPi = 3.14159265358979323846;
double rad(double d) { return d * kPi / 180.0; }

Mat4 mul(const Mat4& a, const Mat4& b) {
  Mat4 r{};
  for (int c = 0; c < 4; ++c)
    for (int rr = 0; rr < 4; ++rr) {
      double s = 0;
      for (int k = 0; k < 4; ++k) s += double(a[k * 4 + rr]) * double(b[c * 4 + k]);
      r[c * 4 + rr] = float(s);
    }
  return r;
}

// Right-handed look-at; eye given relative to the target.
Mat4 lookAt(const Vec3& eye, const Vec3& f, const Vec3& up) {
  Vec3 s = f.cross(up).normalized();
  Vec3 u = s.cross(f);
  Mat4 m{};
  m[0] = float(s.x), m[4] = float(s.y), m[8] = float(s.z);
  m[1] = float(u.x), m[5] = float(u.y), m[9] = float(u.z);
  m[2] = float(-f.x), m[6] = float(-f.y), m[10] = float(-f.z);
  m[12] = float(-s.dot(eye));
  m[13] = float(-u.dot(eye));
  m[14] = float(f.dot(eye));
  m[15] = 1;
  return m;
}

// WebGPU clip space with reversed depth: the near plane maps to 1 and the far
// plane (infinity for perspective) to 0. With a 32-bit float depth buffer this
// keeps precision from 0.001 mm details to kilometre-long site models.
Mat4 perspectiveReversedInfinite(double fovy, double aspect, double n) {
  double t = 1.0 / std::tan(fovy / 2);
  Mat4 m{};
  m[0] = float(t / aspect);
  m[5] = float(t);
  m[10] = 0;
  m[11] = -1;
  m[14] = float(n);
  return m;
}

Mat4 orthoReversed(double l, double r, double b, double t, double n, double f) {
  Mat4 m{};
  m[0] = float(2 / (r - l));
  m[5] = float(2 / (t - b));
  m[10] = float(1 / (f - n));
  m[12] = float(-(r + l) / (r - l));
  m[13] = float(-(t + b) / (t - b));
  m[14] = float(f / (f - n));
  m[15] = 1;
  return m;
}
}  // namespace

const char* viewName(ViewKind v) {
  switch (v) {
    case ViewKind::Top: return "Top";
    case ViewKind::Bottom: return "Bottom";
    case ViewKind::Front: return "Front";
    case ViewKind::Back: return "Back";
    case ViewKind::Right: return "Right";
    case ViewKind::Left: return "Left";
    case ViewKind::Perspective: return "Perspective";
  }
  return "Perspective";
}

ViewKind viewFromName(const std::string& n) {
  for (auto v : {ViewKind::Top, ViewKind::Bottom, ViewKind::Front, ViewKind::Back, ViewKind::Right, ViewKind::Left})
    if (n == viewName(v)) return v;
  return ViewKind::Perspective;
}

Vec3 Camera::forward() const {
  switch (kind) {
    case ViewKind::Top: return {0, 0, -1};
    case ViewKind::Bottom: return {0, 0, 1};
    case ViewKind::Front: return {0, 1, 0};
    case ViewKind::Back: return {0, -1, 0};
    case ViewKind::Right: return {-1, 0, 0};
    case ViewKind::Left: return {1, 0, 0};
    case ViewKind::Perspective: {
      double cp = std::cos(rad(pitchDeg)), sp = std::sin(rad(pitchDeg));
      double cy = std::cos(rad(yawDeg)), sy = std::sin(rad(yawDeg));
      return Vec3{-cp * cy, -cp * sy, -sp}.normalized();
    }
  }
  return {0, 0, -1};
}

Vec3 Camera::up() const {
  Vec3 u = plainUp();
  if (rollDeg == 0) return u;
  Vec3 r = forward().cross(u).normalized();
  return (u * std::cos(rad(rollDeg)) + r * std::sin(rad(rollDeg))).normalized();
}

Vec3 Camera::plainUp() const {
  switch (kind) {
    case ViewKind::Top: return {0, 1, 0};
    case ViewKind::Bottom: return {0, -1, 0};
    default: break;
  }
  if (kind != ViewKind::Perspective) return {0, 0, 1};
  Vec3 f = forward();
  Vec3 r = f.cross({0, 0, 1});
  if (r.length() < 1e-9) r = {1, 0, 0};
  return r.normalized().cross(f).normalized();
}

Vec3 Camera::right() const { return forward().cross(up()).normalized(); }
Vec3 Camera::eye() const { return target - forward() * distance; }

Plane Camera::cplane() const {
  if (customCPlane) return *customCPlane;
  switch (kind) {
    case ViewKind::Front:
    case ViewKind::Back: return Plane::worldXZ();
    case ViewKind::Right:
    case ViewKind::Left: return Plane::worldYZ();
    default: return Plane::worldXY();
  }
}

Mat4 Camera::viewProjection(double aspect) const {
  if (!crop) return wholeProjection(aspect);
  double w = std::max(crop->x1 - crop->x0, 1e-9), h = std::max(crop->y1 - crop->y0, 1e-9);
  Mat4 c{};
  c[0] = float(1 / w), c[5] = float(1 / h), c[10] = c[15] = 1;
  c[12] = float((1 - crop->x0 - crop->x1) / w);
  c[13] = float((crop->y0 + crop->y1 - 1) / h);
  return mul(c, wholeProjection(aspect));
}

Mat4 Camera::wholeProjection(double aspect) const {
  Vec3 f = forward();
  double R = std::max(sceneRadius, 1e-3);
  if (perspective()) {
    Vec3 eyeRel = f * -distance;
    double n = std::max(distance * 1e-3, 1e-5);
    return mul(perspectiveReversedInfinite(rad(fovYDeg), aspect, n), lookAt(eyeRel, f, up()));
  }
  // Parallel views: put the eye well outside the scene so nothing is clipped.
  double D = std::max(distance, 4 * R) + 4 * R;
  Vec3 eyeRel = f * -D;
  double h = orthoHeight / 2, w = h * aspect;
  return mul(orthoReversed(-w, w, -h, h, D * 1e-6, 2 * D), lookAt(eyeRel, f, up()));
}

// With a crop, a pixel of the part becomes a pixel of the whole picture.
void Camera::uncrop(double& w, double& h, double& x0, double& y0) const {
  x0 = y0 = 0;
  if (!crop) return;
  w /= std::max(crop->x1 - crop->x0, 1e-9), h /= std::max(crop->y1 - crop->y0, 1e-9);
  x0 = crop->x0 * w, y0 = crop->y0 * h;
}

Ray Camera::rayAt(double px, double py, double w, double h) const {
  double x0, y0;
  uncrop(w, h, x0, y0);
  px += x0, py += y0;
  double nx = (2 * px / w) - 1, ny = 1 - (2 * py / h);
  Vec3 f = forward(), u = up(), r = right();
  if (perspective()) {
    double t = std::tan(rad(fovYDeg) / 2);
    Vec3 d = (f + r * (nx * t * w / h) + u * (ny * t)).normalized();
    return {eye(), d};
  }
  double hh = orthoHeight / 2, hw = hh * w / h;
  Vec3 o = target + r * (nx * hw) + u * (ny * hh) - f * (distance + 4 * sceneRadius);
  return {o, f};
}

double Camera::mmPerPixel(double h) const {
  double w = 1, x0, y0;
  uncrop(w, h, x0, y0);
  if (perspective()) return 2 * distance * std::tan(rad(fovYDeg) / 2) / std::max(h, 1.0);
  return orthoHeight / std::max(h, 1.0);
}

bool Camera::project(const Vec3& p, double w, double h, double& px, double& py) const {
  double x0, y0;
  uncrop(w, h, x0, y0);
  Vec3 f = forward(), u = up(), r = right();
  Vec3 d = p - target;
  double x = d.dot(r), y = d.dot(u);
  if (perspective()) {
    Vec3 e = p - eye();
    double z = e.dot(f);
    if (z <= 1e-9) return false;
    double t = std::tan(rad(fovYDeg) / 2);
    double nx = (e.dot(r) / z) / (t * w / h), ny = (e.dot(u) / z) / t;
    px = (nx + 1) * 0.5 * w - x0;
    py = (1 - ny) * 0.5 * h - y0;
    return true;
  }
  double hh = orthoHeight / 2, hw = hh * w / h;
  px = (x / hw + 1) * 0.5 * w - x0;
  py = (1 - y / hh) * 0.5 * h - y0;
  return true;
}

void Camera::setParallel(bool on) {
  if (kind != ViewKind::Perspective || on == parallel) return;
  double t = std::tan(rad(fovYDeg) / 2);
  if (on) orthoHeight = 2 * distance * t;
  else distance = orthoHeight / (2 * t);
  parallel = on;
}

void Camera::orbit(double dx, double dy) {
  if (kind != ViewKind::Perspective) {
    // Orbiting a parallel view turns it into a perspective, like most modellers.
    Vec3 f = forward();
    kind = ViewKind::Perspective;
    yawDeg = std::atan2(-f.y, -f.x) * 180 / kPi;
    pitchDeg = std::asin(std::clamp(-f.z, -1.0, 1.0)) * 180 / kPi;
    distance = orthoHeight / (2 * std::tan(rad(fovYDeg) / 2));
  }
  yawDeg -= dx * 0.4;
  pitchDeg = std::clamp(pitchDeg + dy * 0.4, -89.5, 89.5);
}

void Camera::pan(double dx, double dy, double h) {
  double s = mmPerPixel(h);
  target = target - right() * (dx * s) + up() * (dy * s);
}

void Camera::zoom(double factor) {
  if (perspective()) distance = std::max(distance * factor, 1e-4);
  else orthoHeight = std::max(orthoHeight * factor, 1e-4);
}

void Camera::zoomAt(double factor, double px, double py, double w, double h) {
  // Keep the model point under the cursor fixed while zooming.
  Ray before = rayAt(px, py, w, h);
  Plane p;
  p.origin = target;
  p.xAxis = right();
  p.yAxis = up();
  Vec3 hit0;
  bool ok0 = intersect(before, p, hit0);
  zoom(factor);
  Ray after = rayAt(px, py, w, h);
  Vec3 hit1;
  if (ok0 && intersect(after, p, hit1)) target = target + (hit0 - hit1);
}

void Camera::zoomExtents(const BBox& box, double aspect) {
  if (!box.valid()) {
    target = {0, 0, 0};
    orthoHeight = 500;
    distance = 1500;
    sceneRadius = 1000;
    return;
  }
  target = box.center();
  double r = std::max(box.diagonal() / 2, 1e-3);
  sceneRadius = r;
  double fit = r * 2 * extentsBorder;
  orthoHeight = aspect >= 1 ? fit : fit / aspect;
  distance = (r * 1.045 * extentsBorder) / std::sin(rad(fovYDeg) / 2) / std::min(1.0, aspect);
}

void Camera::setView(ViewKind k) {
  kind = k;
  if (k != ViewKind::Perspective) parallel = false;
}

bool intersect(const Ray& r, const Plane& p, Vec3& hit) {
  Vec3 n = p.normal();
  double d = r.dir.dot(n);
  if (std::abs(d) < 1e-12) return false;
  double t = (p.origin - r.origin).dot(n) / d;
  hit = r.origin + r.dir * t;
  return true;
}

}  // namespace ak::render
