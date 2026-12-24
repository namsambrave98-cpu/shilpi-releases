#include <akriti/cursor.hpp>

#include <cmath>
#include <cstdlib>

namespace ak::cursor {

namespace {

constexpr double kDeg = 3.14159265358979323846 / 180.0;

bool hitPlane(const Vec3& o, const Vec3& d, const Vec3& origin, const Vec3& n, Vec3& out) {
  double den = d.dot(n);
  if (std::abs(den) < 1e-9) return false;
  double t = (origin - o).dot(n) / den;
  out = o + d * t;
  return true;
}

// Parameter along the line (p, unit u) closest to the ray (o, d).
double alongLine(const Vec3& p, const Vec3& u, const Vec3& o, const Vec3& d) {
  Vec3 w = p - o;
  double b = u.dot(d), c = d.dot(d), dd = u.dot(w), e = d.dot(w);
  double den = c - b * b;
  if (std::abs(den) < 1e-12) return 0;  // looking straight along the line
  return (b * e - c * dd) / den;
}

// A typed distance: exactly this far, or the nearest multiple of a negative one.
double heldDistance(double have, double typedDistance) {
  double step = std::abs(typedDistance);
  if (typedDistance > 0 || step < 1e-12) return step;
  return std::max(1.0, std::round(have / step)) * step;
}

bool number(const std::string& s, double& v) {
  if (s.empty()) return false;
  char* end = nullptr;
  v = std::strtod(s.c_str(), &end);
  return end && *end == 0 && std::isfinite(v);
}

}  // namespace

void Aids::pressTab(const Vec3& at) {
  if (lock == Lock::None) {
    lock = Lock::Line;
    lockPoint = at;
  } else if (lock == Lock::Line) {
    lock = Lock::Circle;
  } else {
    lock = Lock::None;
  }
}

Track track(const Vec3& ro, const Vec3& rdIn, const Plane& cp, const std::optional<Vec3>& base,
            const std::optional<Vec3>& osnap, const Aids& a) {
  Track r;
  const Vec3 rd = rdIn.normalized();
  const Vec3 n = cp.normal();
  auto gridRound = [&](double t) { return a.grid && a.gridStep > 0 ? std::round(t / a.gridStep) * a.gridStep : t; };

  // Elevator: up and down a line square to the construction plane.
  if (a.elevator) {
    const Vec3 e = *a.elevator, u = a.elevatorAxis;
    double t = osnap ? (*osnap - e).dot(u) : gridRound(alongLine(e, u, ro, rd));
    if (a.angle && base) {
      // The line from the last point to the elevator rises at a multiple of the angle.
      Vec3 h = e - *base;
      double rise = h.dot(u), run = (h - u * rise).length();
      double now = std::atan2(rise + t, run) / kDeg, step = std::max(1e-6, std::abs(*a.angle));
      double deg = std::round(now / step) * step;
      if (std::abs(deg) < 89.999) t = run * std::tan(deg * kDeg) - rise;
    } else if (a.distance) {
      t = (t < 0 ? -1 : 1) * heldDistance(std::abs(t), *a.distance);
    }
    r.point = e + u * t;
    r.kind = "Elevator";
    r.guides.push_back({e, e + u});
    return r;
  }

  // The free point: the object snap, or where the ray meets the construction plane. Once a
  // point is held to the last one, it is measured in the level through that point.
  const bool held = base && (a.planar || a.ortho || a.angle || a.distance);
  const Vec3 level = held ? *base : cp.origin;
  Vec3 p;
  if (osnap) {
    p = *osnap;
  } else {
    if (!hitPlane(ro, rd, level, n, p)) p = base ? *base : cp.origin;
    if (a.grid && a.gridStep > 0) {
      Vec3 d = p - cp.origin;
      double u = gridRound(d.dot(cp.xAxis)), v = gridRound(d.dot(cp.yAxis));
      p = cp.origin + cp.xAxis * u + cp.yAxis * v + n * d.dot(n);
      r.kind = "Grid";
    }
    if (a.planar && base) r.kind = r.kind.empty() ? "Planar" : r.kind;
  }
  r.point = p;
  if (!base) return r;
  const Vec3 b = *base;

  if (a.lock == Aids::Lock::Line && (a.lockPoint - b).length() > 1e-9) {
    const Vec3 u = (a.lockPoint - b).normalized();
    double t = osnap ? (*osnap - b).dot(u) : alongLine(b, u, ro, rd);
    if (a.distance) {
      t = (t < 0 ? -1 : 1) * heldDistance(std::abs(t), *a.distance);
    } else if (!osnap && a.grid && a.gridStep > 0) {
      // Where the locked line crosses the nearest grid line.
      double best = 1e300, bt = t;
      for (const Vec3& ax : {cp.xAxis, cp.yAxis}) {
        double du = u.dot(ax);
        if (std::abs(du) < 1e-9) continue;
        double c0 = (b - cp.origin).dot(ax), ct = (gridRound(c0 + t * du) - c0) / du;
        if (std::abs(ct - t) < best) best = std::abs(ct - t), bt = ct;
      }
      t = bt;
    }
    r.point = b + u * t;
    r.kind = "Lock";
    r.guides.push_back({b, b + u});
    return r;
  }
  if (a.lock == Aids::Lock::Circle && (a.lockPoint - b).length() > 1e-9) {
    double rad = (a.lockPoint - b).length();
    Vec3 q = p;
    if (!osnap && !hitPlane(ro, rd, b, n, q)) q = p;
    Vec3 d = q - b;
    d = d - n * d.dot(n);
    if (d.length() < 1e-9) d = a.lockPoint - b;
    r.point = b + d.normalized() * rad;
    r.kind = "Circle";
    r.circle = true;
    r.radius = rad;
    return r;
  }

  // Ortho gives way to an object snap; a typed angle holds even then.
  std::optional<double> step;
  if (a.angle) step = std::abs(*a.angle);
  else if (a.ortho && !osnap) step = a.orthoAngle;
  if (step && *step > 1e-6) {
    Vec3 d = p - b;
    double x = d.dot(cp.xAxis), y = d.dot(cp.yAxis);
    double deg = std::round(std::atan2(y, x) / kDeg / *step) * *step;
    Vec3 u = cp.xAxis * std::cos(deg * kDeg) + cp.yAxis * std::sin(deg * kDeg);
    // The part of the way there that lies along the held direction.
    r.point = b + u * (d - n * d.dot(n)).dot(u);
    r.kind = a.angle ? "Angle" : "Ortho";
    r.guides.push_back({b, b + u});
    p = r.point;
  }
  if (a.distance) {
    Vec3 d = p - b;
    if (d.length() < 1e-9) d = cp.xAxis;
    double len = heldDistance(d.length(), *a.distance);
    r.point = b + d.normalized() * len;
    r.kind = step ? r.kind : "Distance";
    if (!step) {
      r.circle = true;
      r.radius = len;
    }
  }
  return r;
}

Typed typed(const std::string& text, const std::optional<Vec3>& base, Aids& a, Vec3& point, LengthUnit units) {
  double v = 0;
  if (!text.empty() && text[0] == '<') {
    if (!number(text.substr(1), v) || (!base && !a.elevator)) return Typed::No;
    if (std::abs(v) < 1e-9) a.angle.reset();
    else a.angle = v;
    return Typed::Constraint;
  }
  if (!parseLengthText(text, units, v) || !std::isfinite(v)) return Typed::No;
  if (a.elevator) {
    point = *a.elevator + a.elevatorAxis * v;
    return Typed::Point;
  }
  if (!base || std::abs(v) < 1e-12) return Typed::No;
  a.distance = v;
  return Typed::Constraint;
}

}  // namespace ak::cursor
