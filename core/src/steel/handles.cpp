#include <set>
#include <akriti/steel/handles.hpp>

#include <akriti/geometry.hpp>
#include <akriti/steel/geometry.hpp>

#include <algorithm>
#include <cmath>

namespace ak::steel {

std::vector<Grip> handlesOf(const Entity& e, bool direct) {
  std::vector<Grip> out;
  if (e.owner != kNoObject) return out;
  if (const BoltData* b = e.as<BoltData>()) {
    if (direct) out.push_back({"origin", b->origin, Grip::Origin});
    return out;
  }
  const PartData* p = e.as<PartData>();
  if (!p || p->points.size() < 2) return out;
  const std::size_t n = p->points.size();
  if (p->form == PartData::PlateForm) {
    for (std::size_t i = 0; i < n; ++i) out.push_back({"p" + std::to_string(i + 1), p->points[i], Grip::Corner});
    if (direct)
      for (std::size_t i = 0; i < n; ++i)
        out.push_back({"edge" + std::to_string(i + 1), (p->points[i] + p->points[(i + 1) % n]) * 0.5, Grip::Edge});
    return out;
  }
  if (n == 2) {
    out.push_back({"start", p->points[0], Grip::Start});
    out.push_back({"end", p->points[1], Grip::End});
    if (direct) out.push_back({"middle", (p->points[0] + p->points[1]) * 0.5, Grip::Middle});
    return out;
  }
  for (std::size_t i = 0; i < n; ++i) out.push_back({"p" + std::to_string(i + 1), p->points[i], i ? Grip::End : Grip::Start});
  return out;
}

namespace {
bool crosses(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) {
  auto side = [](const Vec3& p, const Vec3& q, const Vec3& r) { return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x); };
  return side(a, b, c) * side(a, b, d) < -1e-6 && side(c, d, a) * side(c, d, b) < -1e-6;
}

void checkPlate(const PartData& p) {
  const std::size_t n = p.points.size();
  for (std::size_t i = 0; i < n; ++i)
    if ((p.points[i] - p.points[(i + 1) % n]).length() < 1) throw GeometryError("Two corners would lie on each other.");
  const parts::Frame f = plateFrame(p);
  std::vector<Vec3> flat;
  for (const Vec3& q : p.points) flat.push_back(f.localPoint(q));
  double area = 0;
  for (std::size_t i = 0; i < n; ++i) area += flat[i].x * flat[(i + 1) % n].y - flat[(i + 1) % n].x * flat[i].y;
  if (std::fabs(area) < 2) throw GeometryError("The plate would have no area.");
  for (std::size_t i = 0; i < n; ++i)
    for (std::size_t j = i + 2; j < n; ++j)
      if (!(i == 0 && j == n - 1) && crosses(flat[i], flat[(i + 1) % n], flat[j], flat[(j + 1) % n]))
        throw GeometryError("The plate would cross itself.");
}
}  // namespace

Entity moveHandle(const Entity& e, const std::string& name, const Vec3& to) {
  const std::vector<Grip> grips = handlesOf(e, true);
  const auto g = std::find_if(grips.begin(), grips.end(), [&](const Grip& x) { return x.name == name; });
  if (g == grips.end()) {
    if (e.owner != kNoObject) throw GeometryError("A component made this; change the component's settings.");
    throw GeometryError("It has no handle called " + name + ".");
  }
  Entity n = e;
  if (BoltData* b = n.as<BoltData>()) {
    b->origin = to;
    return n;
  }
  PartData& p = *n.as<PartData>();
  const std::size_t count = p.points.size();
  if (g->kind == Grip::Middle) {
    const Vec3 by = to - g->at;
    for (Vec3& q : p.points) q += by;
    return n;
  }
  const bool plate = p.form == PartData::PlateForm;
  const Vec3 normal = plate && count >= 3 ? plateFrame(p).z : Vec3{};
  if (g->kind == Grip::Edge) {
    const std::size_t i = std::size_t(std::stoi(name.substr(4))) - 1, k = (i + 1) % count;
    const Vec3 along = (p.points[k] - p.points[i]).normalized(), square = normal.cross(along).normalized();
    const Vec3 by = square * (to - g->at).dot(square);
    p.points[i] += by, p.points[k] += by;
  } else {
    const std::size_t i = name == "start" ? 0 : name == "end" ? 1 : std::size_t(std::stoi(name.substr(1))) - 1;
    p.points[i] = plate && count >= 3 ? to - normal * (to - p.points[i]).dot(normal) : to;
    if (!plate) {
      const bool before = i > 0 && (p.points[i] - p.points[i - 1]).length() < 1;
      const bool after = i + 1 < count && (p.points[i + 1] - p.points[i]).length() < 1;
      if (before || after) throw GeometryError("The member would be shorter than 1 mm.");
    }
  }
  if (plate) checkPlate(p);
  return n;
}

Entity moveHandles(const Entity& e, const std::vector<std::string>& names, const Vec3& by) {
  Entity n = e;
  PartData* p = n.as<PartData>();
  if (!p) return n;
  const std::size_t count = p->points.size();
  const bool plate = p->form == PartData::PlateForm;
  std::set<std::size_t> points;
  auto at = [&](const std::string& digits) { return std::size_t(std::stoul(digits)) - 1; };
  for (const std::string& name : names) {
    if (name == "start") points.insert(0);
    else if (name == "end") points.insert(1);
    else if (name == "middle")
      for (std::size_t i = 0; i < count; ++i) points.insert(i);
    else if (name.rfind("edge", 0) == 0) points.insert(at(name.substr(4))), points.insert((at(name.substr(4)) + 1) % count);
    else points.insert(at(name.substr(1)));
  }
  Vec3 step = by;
  if (plate && points.size() < count) {
    const Vec3 normal = plateFrame(*p).z;
    step = step - normal * step.dot(normal);
  }
  for (std::size_t i : points)
    if (i < count) p->points[i] += step;
  if (plate) {
    checkPlate(*p);
  } else {
    for (std::size_t i = 0; i + 1 < count; ++i)
      if ((p->points[i + 1] - p->points[i]).length() < 1) throw GeometryError("The member would have no length.");
  }
  return n;
}

}  // namespace ak::steel
