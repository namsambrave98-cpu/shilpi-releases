#include <akriti/tracking.hpp>

#include <algorithm>
#include <cmath>

namespace ak::tracking {

namespace {
constexpr double kDeg = 3.14159265358979323846 / 180.0;
constexpr double kSame = 1e-7;
}  // namespace

void Points::add(const Point& p, int max) {
  Point n = p;
  auto it = std::find_if(points_.begin(), points_.end(), [&](const Point& q) { return (q.at - p.at).length() < kSame; });
  if (it != points_.end()) {
    if (n.tangents.empty()) n.tangents = it->tangents;
    points_.erase(it);
  }
  points_.push_back(std::move(n));
  while (int(points_.size()) > std::max(1, max)) points_.erase(points_.begin());
}

bool restingCaptures(const std::string& k) {
  return k == "End" || k == "Point" || k == "Mid" || k == "Cen" || k == "Vertex";
}

std::vector<Line> lines(const std::vector<Point>& points, const Plane& cp, double orthoAngle, const Settings& s) {
  std::vector<Line> out;
  const Vec3 n = cp.normal();
  const double step = std::clamp(std::abs(orthoAngle), 5.0, 180.0);
  auto add = [&](const Vec3& at, const Vec3& dir, int point, Line::Kind kind) {
    if (dir.length() < 1e-9) return;
    const Vec3 u = dir.normalized();
    for (const Line& l : out)
      if (l.point == point && std::abs(l.dir.dot(u)) > 1 - 1e-9) return;
    out.push_back({at, u, point, kind});
  };
  for (int i = 0; i < int(points.size()); ++i) {
    const Point& p = points[std::size_t(i)];
    // A line each way through the point, so half a turn covers them all.
    for (double a = 0; a < 180 - 1e-6; a += step) add(p.at, cp.xAxis * std::cos(a * kDeg) + cp.yAxis * std::sin(a * kDeg), i, Line::Kind::Ortho);
    add(p.at, n, i, Line::Kind::Ortho);
    if (s.smartTangents)
      for (const Vec3& t : p.tangents) {
        add(p.at, t, i, Line::Kind::Tangent);
        add(p.at, n.cross(t), i, Line::Kind::Perp);
      }
  }
  if (s.parallels && s.smartTangents)
    for (int i = 0; i < int(points.size()); ++i)
      for (int j = 0; j < int(points.size()); ++j)
        if (i != j)
          for (const Vec3& t : points[std::size_t(j)].tangents) add(points[std::size_t(i)].at, t, i, Line::Kind::Parallel);
  return out;
}

std::optional<Hold> hold(const std::vector<Line>& lines, const std::vector<Point>& points, const Vec3& ro,
                         const Vec3& rdIn, double mx, double my, double reach, const Project& project) {
  const Vec3 rd = rdIn.normalized();
  auto offBy = [&](const Vec3& p) {
    double sx, sy;
    return project(p, sx, sy) ? std::hypot(sx - mx, sy - my) : 1e300;
  };
  int tracked = -1;
  double best = reach;
  for (int i = 0; i < int(points.size()); ++i)
    if (const double d = offBy(points[std::size_t(i)].at); d < best) best = d, tracked = i;
  if (tracked >= 0) return Hold{points[std::size_t(tracked)].at, {}, tracked};

  struct On {
    int line;
    Vec3 at;
    double off;
  };
  std::vector<On> on;
  for (int i = 0; i < int(lines.size()); ++i) {
    const Line& l = lines[std::size_t(i)];
    const Vec3 w = l.at - ro;
    const double b = l.dir.dot(rd), den = 1 - b * b;
    if (den < 1e-9) continue;  // seen end on
    const Vec3 at = l.at + l.dir * ((b * rd.dot(w) - l.dir.dot(w)) / den);
    if (const double off = offBy(at); off < reach) on.push_back({i, at, off});
  }
  if (on.empty()) return std::nullopt;
  std::stable_sort(on.begin(), on.end(), [](const On& a, const On& b) { return a.off < b.off; });
  std::optional<Hold> cross;
  double nearest = reach;
  for (std::size_t i = 0; i < on.size(); ++i)
    for (std::size_t j = i + 1; j < on.size(); ++j) {
      const Line& p = lines[std::size_t(on[i].line)];
      const Line& q = lines[std::size_t(on[j].line)];
      const Vec3 n = p.dir.cross(q.dir);
      if (n.length() < 1e-6) continue;
      const Vec3 w = q.at - p.at;
      if (std::abs(w.dot(n)) / n.length() > 1e-6 * (1 + w.length())) continue;  // they pass each other
      const Vec3 x = p.at + p.dir * (w.cross(q.dir).dot(n) / n.dot(n));
      if (const double d = offBy(x); d < nearest) nearest = d, cross = Hold{x, {on[i].line, on[j].line}, -1};
    }
  if (cross) return cross;
  return Hold{on.front().at, {on.front().line}, -1};
}

Vec3 along(const Line& line, const Vec3& cursor, double distance) {
  const double side = (cursor - line.at).dot(line.dir) < 0 ? -1 : 1;
  return line.at + line.dir * (side * distance);
}

std::pair<double, double> polar(const Vec3& from, const Vec3& cursor, const Plane& cp) {
  const Vec3 d = cursor - from;
  double a = std::atan2(d.dot(cp.yAxis), d.dot(cp.xAxis)) / kDeg;
  if (a < 0) a += 360;
  return {d.length(), a};
}

}  // namespace ak::tracking
