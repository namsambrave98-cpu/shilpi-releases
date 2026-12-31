#include "joint_helpers.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ak::steel::joint {

Vec3 unit(const Vec3& v, const Vec3& otherwise) { return v.length() > 1e-9 ? v.normalized() : otherwise; }

Vec3 centreAt(const InputPart& p, double along) { return p.frame.origin + p.frame.x * along; }
double projectOn(const InputPart& p, const Vec3& q) { return (q - p.frame.origin).dot(p.frame.x); }

End endNear(const InputPart& s, const InputPart& main) {
  auto offAxis = [&](const Vec3& q) {
    if (main.part.form == PartData::PlateForm) return std::fabs((q - main.frame.origin).dot(main.frame.z));
    const Vec3 v = q - main.frame.origin;
    const double t = std::clamp(v.dot(main.frame.x), 0.0, main.length);
    return (v - main.frame.x * t).length();
  };
  const Vec3 a = centreAt(s, 0), b = centreAt(s, s.length);
  End e;
  if (offAxis(a) <= offAxis(b)) e.which = 0, e.point = a, e.toMain = s.frame.x * -1.0;
  else e.which = 1, e.point = b, e.toMain = s.frame.x;
  return e;
}

double clearWeb(const parts::Section& s) {
  if (s.shape == parts::Shape::Box) return s.h - 4 * s.tw;
  return s.h - s.tf - s.bottomThickness() - 2 * s.r1;
}

Face faceTowards(const InputPart& main, const InputPart& s, const End& e, JointOutput& out) {
  Face f;
  const parts::Section& m = main.section;
  const Vec3 back = e.toMain * -1.0;  // from the main part towards the secondary
  const double dy = back.dot(main.frame.y), dz = back.dot(main.frame.z);
  Vec3 onFace;
  const Vec3 axisPoint = main.frame.origin;
  if (std::fabs(dy) < 0.15 && std::fabs(dz) < 0.15) {
    // Coming along the main part: its end is the face.
    const double at = back.dot(main.frame.x) > 0 ? main.length : 0;
    f.normal = main.frame.x * (at > 0 ? 1.0 : -1.0);
    onFace = centreAt(main, at);
    f.thickness = m.tf, f.width = m.b;
  } else if (m.shape == parts::Shape::Pipe || m.shape == parts::Shape::Rod) {
    const Vec3 r = unit(back - main.frame.x * back.dot(main.frame.x), main.frame.y);
    f.normal = r, onFace = axisPoint + r * (m.h / 2);
    f.thickness = m.tw, f.width = m.h;
  } else if (std::fabs(dy) >= std::fabs(dz)) {
    const double side = dy > 0 ? 1 : -1;
    f.normal = main.frame.y * side;
    onFace = axisPoint + main.frame.y * (side * m.h / 2);
    const bool angle = m.shape == parts::Shape::Angle;
    f.thickness = side > 0 ? (angle ? m.tw : m.tf) : m.bottomThickness();
    f.width = side > 0 ? m.b : m.bottomWidth();
    if (m.shape == parts::Shape::Box || m.shape == parts::Shape::Flat) f.thickness = m.shape == parts::Shape::Box ? m.tw : m.h;
  } else {
    const double side = dz > 0 ? 1 : -1;
    f.normal = main.frame.z * side;
    double out_ = m.tw / 2;
    f.thickness = m.tw;
    f.web = true;
    if (m.shape == parts::Shape::Box) out_ = m.b / 2, f.web = false;
    else if (m.shape == parts::Shape::Flat) out_ = m.b / 2, f.thickness = m.b, f.web = false;
    else if (m.shape == parts::Shape::Channel || m.shape == parts::Shape::Angle || m.shape == parts::Shape::Lipped)
      out_ = side > 0 ? -m.b / 2 + m.tw : m.b / 2;  // the web stands on -z
    onFace = axisPoint + main.frame.z * (side * out_);
    f.width = clearWeb(m);
  }
  const double along = e.toMain.dot(f.normal);
  if (std::fabs(along) < 0.2) {
    out.fail("The secondary part runs nearly along the face of the main part.");
    f.point = e.point;
  } else {
    f.point = e.point + e.toMain * ((onFace - e.point).dot(f.normal) / along);
  }
  Vec3 up = s.frame.y - f.normal * s.frame.y.dot(f.normal);
  if (up.length() < 0.2) up = s.frame.z - f.normal * s.frame.z.dot(f.normal);
  f.up = unit(up, {0, 0, 1});
  if (f.up.z < -0.5) f.up = f.up * -1.0;  // up is up, whichever way the secondary was drawn
  f.across = unit(f.up.cross(f.normal), {0, 1, 0});
  return f;
}

Cut fitting(const InputPart&, const End& e, const Vec3& onPlane, const Vec3& normal, const std::string& key) {
  Cut c;
  c.key = key;
  c.cut.kind = parts::Cut::Plane;
  c.cut.fitting = true;
  c.cut.atEnd = e.which;
  c.cut.point = onPlane;
  c.cut.normal = unit(normal);
  return c;
}

Entity plateFrom(const std::vector<Vec3>& corners, const Vec3& normal, double t, const std::string& material, const std::string& name) {
  PartData p;
  p.form = PartData::PlateForm;
  p.points = corners;
  p.planeNormal = unit(normal);
  p.material = material;
  p.name = name;
  p.type = "Plate";
  p.klass = 6;
  p.partSeries = {"p", 1001};
  p.assemblySeries = {"P", 1};
  char s[48];
  std::snprintf(s, sizeof s, "PL%g", t);
  p.profile = s;
  Entity e;
  e.data = std::move(p);
  return e;
}

Entity plate(const Vec3& centre, const Vec3& up, const Vec3& across, const Vec3& normal, double height, double width, double t,
             const std::string& material, const std::string& name, double chamfer) {
  const Vec3 u = unit(up) * (height / 2), a = unit(across) * (width / 2);
  Entity e = plateFrom({centre - u - a, centre - u + a, centre + u + a, centre + u - a}, normal, t, material, name);
  if (chamfer > 0) e.as<PartData>()->chamfers = {chamfer, chamfer, chamfer, chamfer};
  return e;
}

Entity member(const Vec3& from, const Vec3& to, const Vec3& yDir, const std::string& profile, const std::string& material,
              const std::string& name) {
  PartData p;
  p.profile = profile;
  p.material = material;
  p.name = name;
  p.points = {from, to};
  p.planeNormal = unit(yDir, {0, 0, 1});
  p.position = {OnPlane::Middle, 0, Turn::Top, 0, Depth::Middle, 0};
  p.klass = 6;
  p.partSeries = {"l", 1001};
  p.assemblySeries = {"L", 1};
  p.type = "Cleat";
  Entity e;
  e.data = std::move(p);
  return e;
}

BoltData boltsOf(const JointContext& c, double size, ObjectId boltTo, std::vector<ObjectId> others, const Vec3& origin,
                 const Vec3& xDir, const Vec3& normal, int nx, double px, int ny, double py, double cut) {
  BoltData b;
  b.boltTo = boltTo;
  b.others = std::move(others);
  b.origin = origin;
  b.xDir = unit(xDir);
  b.normal = unit(normal);
  b.size = size;
  b.standard = boltStandard(c.text("standard", "IS1364-8.8"));
  b.threadInMaterial = c.on("thread", true);
  b.site = c.text("boltAt", "site") != "workshop";
  b.dx.assign(std::size_t(std::max(nx - 1, 0)), px);
  b.dy.assign(std::size_t(std::max(ny - 1, 0)), py);
  if (b.dx.empty()) b.dx = {0};
  if (b.dy.empty()) b.dy = {0};
  b.tolerance = c.num("tolerance", size >= 27 ? 3 : size >= 16 ? 2 : 1);
  b.cutLength = cut;
  return b;
}

Entity boltEntity(const BoltData& b) {
  Entity e;
  e.data = b;
  return e;
}

Entity weldEntity(ObjectId main, std::vector<ObjectId> others, double size, const std::vector<std::pair<Vec3, Vec3>>& path, bool site,
                  bool around) {
  WeldData w;
  w.main = main;
  w.others = std::move(others);
  w.above = {10, size, 0, 0};
  w.below = {around ? 0 : 10, around ? 0 : size, 0, 0};
  w.around = around;
  w.site = site;
  w.path = path;
  Entity e;
  e.data = std::move(w);
  return e;
}

std::vector<std::pair<Vec3, Vec3>> rectPath(const Vec3& centre, const Vec3& u, const Vec3& v, double du, double dv) {
  const Vec3 a = unit(u) * (du / 2), b = unit(v) * (dv / 2);
  const Vec3 p0 = centre - a - b, p1 = centre + a - b, p2 = centre + a + b, p3 = centre - a + b;
  return {{p0, p1}, {p1, p2}, {p2, p3}, {p3, p0}};
}

// M16 8.8 at every depth, as a Tekla user's components start (Options > Components); the
// spacing and the plate still go by the depth. Anchors have their own size.
Defaults defaultsFor(double h) {
  if (h <= 150) return {kJointBoltSize, 50, 30, 8, 10, 2};
  if (h <= 225) return {kJointBoltSize, 60, 35, 8, 10, 2};
  if (h <= 300) return {kJointBoltSize, 60, 40, 10, 12, 3};
  if (h <= 400) return {kJointBoltSize, 70, 40, 10, 12, 4};
  if (h <= 500) return {kJointBoltSize, 70, 40, 10, 16, 5};
  if (h <= 600) return {kJointBoltSize, 75, 50, 12, 20, 6};
  return {kJointBoltSize, 80, 50, 12, 20, 9};
}

void fitRows(Defaults& d, double clear, JointOutput& out) {
  while (d.rows > 2 && (d.rows - 1) * d.pitch + 2 * d.edge > clear) --d.rows;
  if ((d.rows - 1) * d.pitch + 2 * d.edge > clear) {
    if (d.bolt > 12) d.bolt = d.bolt > 20 ? 20 : d.bolt > 16 ? 16 : 12;
    d.pitch = std::ceil(2.5 * d.bolt / 5) * 5;
    d.edge = std::ceil(1.7 * (d.bolt + 2) / 5) * 5;
  }
  checkRows(d, clear, out);
}

// Also for a number of rows the person typed, which is kept as it is.
void checkRows(const Defaults& d, double clear, JointOutput& out) {
  if ((d.rows - 1) * d.pitch + 2 * d.edge > clear + 1) out.problem("The bolt rows do not fit the depth of the section.");
}

double stockPlate(double t) {
  for (double s : {5.0, 6.0, 8.0, 10.0, 12.0, 14.0, 16.0, 18.0, 20.0, 22.0, 25.0, 28.0, 32.0, 36.0, 40.0, 45.0, 50.0, 56.0, 63.0})
    if (s >= t - 1e-6) return s;
  return std::ceil(t / 10) * 10;
}

double filletFor(double a, double b) { return std::clamp(std::ceil(0.7 * std::min(a, b)), 5.0, 12.0); }

void checkBoltRules(double d, double edge, double pitch, const std::string& where, JointOutput& out) {
  const double d0 = d + (d >= 27 ? 3 : d >= 16 ? 2 : 1);
  char s[160];
  if (edge < 1.5 * d0 - 1e-6) {
    std::snprintf(s, sizeof s, "Bolt edge distance %g on %s is less than %g (1.5 x %g).", edge, where.c_str(), 1.5 * d0, d0);
    out.problem(s);
  }
  if (pitch > 0 && pitch < 2.5 * d - 1e-6) {
    std::snprintf(s, sizeof s, "Bolt pitch %g on %s is less than %g (2.5 x %g).", pitch, where.c_str(), 2.5 * d, d);
    out.problem(s);
  }
}

void notchClear(const JointContext& c, const InputPart& main, const InputPart& s, const End& e, const Face& f, double endFromFace,
                JointOutput& out, const std::string& keyPrefix) {
  if (!f.web) return;
  const parts::Section& m = main.section;
  const parts::Section& t = s.section;
  if (m.shape != parts::Shape::I && m.shape != parts::Shape::Channel && m.shape != parts::Shape::Tee) return;
  const Vec3 Y = main.frame.y.dot(f.up) >= 0 ? main.frame.y : main.frame.y * -1.0;
  const Vec3 sUp = s.frame.y.dot(Y) >= 0 ? s.frame.y : s.frame.y * -1.0;
  // The secondary's top and bottom against the inside of the main part's flanges.
  const double centre = (f.point - main.frame.origin).dot(Y);
  const double sHalf = t.h / 2 * std::fabs(s.frame.y.dot(Y)) + t.b / 2 * std::fabs(s.frame.z.dot(Y));
  const double clearance = c.num("notchClearance", 10);
  const double length = std::max(20.0, std::max(m.b, m.bottomWidth()) - (m.shape == parts::Shape::Channel ? m.tw : (m.b + m.tw) / 2) -
                                           endFromFace + clearance);
  for (int side : {1, -1}) {
    const bool topSide = side > 0;
    const double flange = (topSide == (main.frame.y.dot(Y) > 0)) ? m.tf : m.bottomThickness();
    if (m.shape == parts::Shape::Tee && !topSide) continue;
    const double inner = m.h / 2 - flange;                 // from the main centre to the flange's inside
    const double reach = side * centre + sHalf;            // how far the secondary reaches that way
    if (reach <= inner - 1) continue;
    const double depth = std::ceil((reach - inner + std::max(m.r1, 5.0) + 2) / 5) * 5;
    if (depth >= t.h * 0.6) {
      out.problem("The notch would take more than half the secondary's depth.");
    }
    const Vec3 up = sUp * double(side);
    const Vec3 away = e.toMain * -1.0;
    const Vec3 corner = e.point + e.toMain * ((f.point - e.point).dot(f.normal) / e.toMain.dot(f.normal)) + away * (endFromFace - 30);
    const double top = t.h / 2 + 30, bottom = t.h / 2 - depth;
    Cut cut;
    cut.key = keyPrefix + (topSide ? "notch.top" : "notch.bottom");
    cut.cut.kind = parts::Cut::Prism;
    cut.cut.dir = s.frame.z;
    cut.cut.from = -std::max(t.b, 100.0), cut.cut.to = std::max(t.b, 100.0);
    cut.cut.outline = {corner + up * bottom, corner + away * (length + 30) + up * bottom, corner + away * (length + 30) + up * top,
                       corner + up * top};
    out.cuts.push_back({s.id, cut});
  }
}

Haunch haunchBelow(const JointContext& c, JointOutput& out, const InputPart& raf, const Vec3& cut, const Vec3& n, const Vec3& along,
                   const Vec3& ry, const std::vector<ObjectId>& endPlate, const std::string& prefix) {
  const parts::Section& t = raf.section;
  const double half = t.h / 2;
  const double length = c.num("length", std::round(std::max(1.5 * t.h, 0.1 * raf.length) / 10) * 10);
  const double depth = c.num("depth", std::round(t.h / 10) * 10);
  const std::string material = c.text("material", raf.part.material);
  auto onPlate = [&](const Vec3& p) { return p + along * ((cut - p).dot(n) / along.dot(n)); };
  // `cut` lies on the plate's face, a plate's thickness off an inclined axis: take the soffit
  // from the axis itself.
  const Vec3 under0 = centreAt(raf, projectOn(raf, cut)) - ry * half;
  const Vec3 start = onPlate(under0), deep = onPlate(under0 - ry * depth);
  const Vec3 tip = under0 + along * (length / std::max(along.dot(n), 0.3));
  const Vec3 nz = unit(raf.frame.z);
  const ObjectId webId = out.add(prefix + "haunch.web", plateFrom({start, tip, deep}, nz, c.num("tw", stockPlate(t.tw)), material, "HAUNCH_WEB"));
  const Vec3 down = unit(tip - deep);
  const double flen = (tip - deep).length();
  const double ft = c.num("tf", stockPlate(t.tf));
  Vec3 fn = unit(nz.cross(down));
  if (fn.dot(ry) > 0) fn = fn * -1.0;  // below the haunch web
  const ObjectId flangeId =
      out.add(prefix + "haunch.flange", plate((deep + tip) * 0.5 + fn * (ft / 2), down, nz, fn, flen, t.b, ft, material, "HAUNCH_FLANGE"));
  std::vector<ObjectId> onFlange{flangeId, webId};
  std::vector<ObjectId> onWeb{webId};
  onWeb.insert(onWeb.end(), endPlate.begin(), endPlate.end());
  out.add("weld." + prefix + "web", weldEntity(raf.id, onWeb, filletFor(t.tw, t.tw), {{start, tip}}));
  out.add("weld." + prefix + "flange", weldEntity(raf.id, onFlange, filletFor(t.tw, ft), {{deep, tip}, {start, deep}}));
  return {(under0 - deep).dot(ry), ft};
}

}  // namespace ak::steel::joint
