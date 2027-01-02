#include <akriti/steel/geometry.hpp>

#include <akriti/mesh.hpp>
#include <akriti/parts/light.hpp>
#include <akriti/parts/section.hpp>
#include <akriti/parts/solid.hpp>

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Ax2.hxx>
#include <gp_Trsf.hxx>
#include <TopLoc_Location.hxx>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <tuple>

namespace ak::steel {

namespace {
constexpr double kPi = 3.14159265358979323846;

Vec3 unit(const Vec3& v, const Vec3& otherwise) { return v.length() > 1e-9 ? v.normalized() : otherwise; }

Vec3 turnAbout(const Vec3& v, const Vec3& axis, double degrees) {
  const double a = degrees * kPi / 180, c = std::cos(a), s = std::sin(a);
  return v * c + axis.cross(v) * s + axis * (axis.dot(v) * (1 - c));
}

// Newell's method: the normal of a polygon, also when it is not quite flat.
Vec3 polygonNormal(const std::vector<Vec3>& p) {
  Vec3 n;
  for (std::size_t i = 0; i < p.size(); ++i) {
    const Vec3 &a = p[i], &b = p[(i + 1) % p.size()];
    n.x += (a.y - b.y) * (a.z + b.z), n.y += (a.z - b.z) * (a.x + b.x), n.z += (a.x - b.x) * (a.y + b.y);
  }
  return unit(n, {0, 0, 1});
}

// The way the section is turned at `segment`, before end offsets: x, y (up the section) and the
// two directions the position moves along, s (on plane) and n (depth).
struct Axes {
  Vec3 p0, p1, x, y, z, s, n;
};
Axes axesOf(const PartData& p, std::size_t segment) {
  Axes a;
  a.p0 = p.points.size() > segment ? p.points[segment] : Vec3{};
  a.p1 = p.points.size() > segment + 1 ? p.points[segment + 1] : a.p0 + Vec3{1000, 0, 0};
  a.x = unit(a.p1 - a.p0, {1, 0, 0});
  Vec3 n = unit(p.planeNormal, {0, 0, 1});
  if (std::fabs(a.x.dot(n)) > 0.999) n = std::fabs(a.x.y) < 0.999 ? Vec3{0, -1, 0} : Vec3{1, 0, 0};
  n = unit(n - a.x * n.dot(a.x), {0, 0, 1});
  a.n = n;
  a.s = unit(n.cross(a.x), {0, 1, 0});
  switch (p.position.rotation) {
    case Turn::Top: a.y = a.n; break;
    case Turn::Front: a.y = a.s; break;
    case Turn::Back: a.y = a.s * -1.0; break;
    case Turn::Below: a.y = a.n * -1.0; break;
  }
  a.y = turnAbout(a.y, a.x, p.position.rotationOffset);
  a.z = a.x.cross(a.y);
  return a;
}
}  // namespace

std::optional<parts::Section> sectionFor(const std::string& profile) { return parts::Catalogue::instance().find(profile); }

double plateThickness(const std::string& profile) {
  const auto s = parts::parametric(profile);
  if (s && s->shape == parts::Shape::Flat) return s->b;
  return 0;
}

parts::Frame memberFrame(const PartData& p, std::size_t segment, double* length) {
  const Axes a = axesOf(p, segment);
  const auto sec = sectionFor(p.profile);
  const double h = sec ? sec->h : 100, b = sec ? std::max(sec->b, sec->bottomWidth()) : 100;
  // How far the turned section reaches along the two directions of the position.
  const double halfS = std::fabs(a.y.dot(a.s)) * h / 2 + std::fabs(a.z.dot(a.s)) * b / 2;
  const double halfN = std::fabs(a.y.dot(a.n)) * h / 2 + std::fabs(a.z.dot(a.n)) * b / 2;
  double ds = p.position.planeOffset, dn = p.position.depthOffset;
  if (p.position.plane == OnPlane::Left) ds += halfS;
  else if (p.position.plane == OnPlane::Right) ds = -(halfS + p.position.planeOffset);
  if (p.position.depth == Depth::Front) dn += halfN;
  else if (p.position.depth == Depth::Behind) dn = -(halfN + p.position.depthOffset);
  const Vec3 shift = a.s * ds + a.n * dn;
  Vec3 from = a.p0 + shift, to = a.p1 + shift;
  const std::size_t last = p.points.size() > 1 ? p.points.size() - 2 : 0;
  if (segment == 0) from += a.x * p.startOffset.x + a.y * p.startOffset.y + a.z * p.startOffset.z;
  if (segment == last) to += a.x * p.endOffset.x + a.y * p.endOffset.y + a.z * p.endOffset.z;
  parts::Frame f;
  f.origin = from;
  f.x = unit(to - from, a.x);
  f.y = unit(a.y - f.x * a.y.dot(f.x), a.y);
  f.z = f.x.cross(f.y);
  if (length) *length = (to - from).length();
  return f;
}

parts::Frame plateFrame(const PartData& p) {
  parts::Frame f;
  if (p.points.size() < 3) return f;
  Vec3 z = polygonNormal(p.points);
  const Vec3 wp = unit(p.planeNormal, {0, 0, 1});
  if (z.dot(wp) < -1e-6) z = z * -1.0;
  f.z = z;
  f.x = unit((p.points[1] - p.points[0]) - z * (p.points[1] - p.points[0]).dot(z), {1, 0, 0});
  f.y = z.cross(f.x);
  const double t = plateThickness(p.profile);
  double d = p.position.depthOffset;
  if (p.position.depth == Depth::Front) d += t / 2;
  else if (p.position.depth == Depth::Behind) d = -(t / 2 + p.position.depthOffset);
  f.origin = p.points[0] + z * d;
  return f;
}

namespace {
// Plate corners in the plate's plane, chamfered where asked.
std::vector<Vec3> plateOutline(const PartData& p, const parts::Frame& f) {
  std::vector<Vec3> flat;
  for (auto& q : p.points) {
    Vec3 l = f.localPoint(q);
    l.z = 0;
    flat.push_back(l);
  }
  if (std::all_of(p.chamfers.begin(), p.chamfers.end(), [](double c) { return c <= 0; })) return flat;
  std::vector<Vec3> out;
  const std::size_t n = flat.size();
  for (std::size_t i = 0; i < n; ++i) {
    const double c = i < p.chamfers.size() ? p.chamfers[i] : 0;
    const Vec3 &a = flat[(i + n - 1) % n], &b = flat[i], &d = flat[(i + 1) % n];
    const double la = (a - b).length(), ld = (d - b).length(), k = std::min({c, la * 0.49, ld * 0.49});
    if (k <= 0) out.push_back(b);
    else out.push_back(b + (a - b) * (k / la)), out.push_back(b + (d - b) * (k / ld));
  }
  return out;
}

parts::Cut localCut(const parts::Cut& c, const parts::Frame& f) {
  parts::Cut l = c;
  l.point = f.localPoint(c.point);
  l.normal = f.localDirection(c.normal);
  l.dir = f.localDirection(c.dir);
  for (auto& v : l.outline) v = f.localPoint(v);
  return l;
}
parts::Hole localHole(const parts::Hole& h, const parts::Frame& f) {
  parts::Hole l = h;
  l.at = f.localPoint(h.at);
  l.dir = f.localDirection(h.dir);
  l.slotDir = f.localDirection(h.slotDir);
  return l;
}
}  // namespace

std::vector<Placed> placedParts(const Entity& e) {
  std::vector<Placed> out;
  const PartData* p = e.as<PartData>();
  if (!p) return out;
  if (p->form == PartData::PlateForm) {
    if (p->points.size() < 3) return out;
    Placed one;
    one.frame = plateFrame(*p);
    one.part.form = parts::Part::Plate;
    one.part.thickness = plateThickness(p->profile);
    if (one.part.thickness <= 0) return out;
    one.part.outline = plateOutline(*p, one.frame);
    one.part.material = p->material;
    for (auto& c : p->cuts) one.part.cuts.push_back(localCut(c.cut, one.frame));
    for (auto& h : e.holes) one.part.holes.push_back(localHole(h, one.frame));
    out.push_back(std::move(one));
    return out;
  }
  const auto sec = sectionFor(p->profile);
  if (!sec || p->points.size() < 2) return out;
  const std::size_t runs = p->points.size() - 1;
  for (std::size_t i = 0; i < runs; ++i) {
    Placed one;
    double len = 0;
    one.frame = memberFrame(*p, i, &len);
    if (len < 0.1) continue;
    one.part.section = *sec;
    one.part.length = len;
    one.part.material = p->material;
    for (auto& c : p->cuts)
      if (!c.cut.fitting || (c.cut.atEnd == 0 && i == 0) || (c.cut.atEnd == 1 && i + 1 == runs)) one.part.cuts.push_back(localCut(c.cut, one.frame));
    // A polybeam's runs are mitred where they meet.
    for (int end = 0; end < 2 && runs > 1; ++end) {
      const std::size_t j = end == 0 ? i : i + 1;
      if (j == 0 || j == runs) continue;
      const Vec3 before = unit(p->points[j] - p->points[j - 1], {1, 0, 0}), after = unit(p->points[j + 1] - p->points[j], {1, 0, 0});
      const Vec3 n = unit(before + after, before);
      parts::Cut m;
      m.kind = parts::Cut::Plane, m.fitting = true, m.atEnd = end;
      const double len2 = 0;
      (void)len2;
      const Vec3 joint = end == 0 ? one.frame.origin : one.frame.origin + one.frame.x * len;
      m.point = one.frame.localPoint(joint);
      m.normal = one.frame.localDirection(end == 0 ? n * -1.0 : n);
      one.part.cuts.push_back(m);
    }
    for (auto& h : e.holes) one.part.holes.push_back(localHole(h, one.frame));
    out.push_back(std::move(one));
  }
  return out;
}

double memberLength(const PartData& p) {
  double total = 0;
  for (std::size_t i = 0; i + 1 < p.points.size(); ++i) {
    double len = 0;
    memberFrame(p, i, &len);
    total += len;
  }
  return total;
}

BBox localBox(const Entity& e) {
  BBox b;
  const auto ps = placedParts(e);
  if (ps.empty()) return b;
  const parts::Frame& f = ps.front().frame;
  for (auto& one : ps)
    for (auto& v : parts::lightMesh(one.part).v) b.add(f.localPoint(one.frame.point(v)));
  return b;
}

double cutLength(const Entity& e) {
  const PartData* p = e.as<PartData>();
  if (!p) return 0;
  const BBox b = localBox(e);
  if (!b.valid()) return 0;
  if (p->form == PartData::PlateForm) return std::max(b.max.x - b.min.x, b.max.y - b.min.y);
  if (p->points.size() > 2) return memberLength(*p);
  return b.max.x - b.min.x;
}

double plateArea(const PartData& p) {
  Vec3 sum;
  for (std::size_t i = 0; i < p.points.size(); ++i) sum += p.points[i].cross(p.points[(i + 1) % p.points.size()]);
  return sum.length() / 2;
}

double weightOf(const Entity& e) {
  if (const PartData* p = e.as<PartData>()) {
    if (p->form == PartData::PlateForm) {
      // The smallest rectangle's weight is what a shop quotes; here the outline's own area.
      return plateArea(*p) * plateThickness(p->profile) * 7850e-9;
    }
    const auto s = sectionFor(p->profile);
    return s ? parts::massPerMetre(*s) * cutLength(e) / 1000 : 0;
  }
  if (const BoltData* b = e.as<BoltData>()) {
    const BoltSize z = boltSize(b->size);
    const double v = kPi / 4 * z.d * z.d * e.boltLength + 0.866 * z.flats * z.flats * (z.head + z.nut);
    return v * 7850e-9 * double(e.boltAt.size());
  }
  return 0;
}

double areaOf(const Entity& e) {
  const PartData* p = e.as<PartData>();
  if (!p) return 0;
  if (p->form == PartData::PlateForm) return 2 * plateArea(*p) / 1e6;
  const auto s = sectionFor(p->profile);
  return s ? parts::paintPerMetre(*s) * cutLength(e) / 1000 : 0;
}

// ---- bolts --------------------------------------------------------------------------------
BoltSize boltSize(double d) {
  // d, pitch, head height, across flats, nut height, washer outside diameter, washer thickness
  static const BoltSize table[] = {{10, 1.5, 6.4, 16, 8.4, 20, 2},   {12, 1.75, 7.5, 18, 10.8, 24, 2.5}, {16, 2, 10, 24, 14.8, 30, 3},
                                   {20, 2.5, 12.5, 30, 18, 37, 3},   {22, 2.5, 14, 34, 19.4, 39, 3},     {24, 3, 15, 36, 21.5, 44, 4},
                                   {27, 3, 17, 41, 23.8, 50, 4},     {30, 3.5, 18.7, 46, 25.6, 56, 4},   {36, 4, 22.5, 55, 31, 66, 5}};
  for (auto& s : table)
    if (std::fabs(s.d - d) < 0.5) return s;
  return {d, 0.125 * d, 0.63 * d, 1.5 * d, 0.9 * d, 1.85 * d, 0.15 * d};
}

double stockLength(double needed) {
  const double step = needed <= 70 ? 5 : needed <= 160 ? 10 : 20;
  return std::max(20.0, std::ceil((needed - 1e-6) / step) * step);
}

std::string boltName(const BoltData& b, double length) {
  char s[64];
  std::snprintf(s, sizeof s, "M%gx%g", b.size, length);
  return s;
}

std::vector<Vec3> boltPositions(const BoltData& b) {
  std::vector<Vec3> out;
  const Vec3 n = unit(b.normal, {0, 0, 1});
  const Vec3 x = unit(b.xDir - n * b.xDir.dot(n), std::fabs(n.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0});
  const Vec3 y = n.cross(x);
  if (b.shape == BoltData::Circle) {
    for (int i = 0; i < b.count; ++i) {
      const double a = 2 * kPi * i / std::max(b.count, 1);
      out.push_back(b.origin + x * (std::cos(a) * b.diameter / 2) + y * (std::sin(a) * b.diameter / 2));
    }
    return out;
  }
  if (b.shape == BoltData::List) {
    for (std::size_t i = 0; i < b.dx.size() && i < b.dy.size(); ++i) out.push_back(b.origin + x * b.dx[i] + y * b.dy[i]);
    return out;
  }
  // Array: distances run from bolt to bolt; the group is centred across x.
  std::vector<double> xs{b.startDx}, ys{0};
  for (double d : b.dx)
    if (d > 0) xs.push_back(xs.back() + d);
  for (double d : b.dy)
    if (d > 0) ys.push_back(ys.back() + d);
  const double mid = ys.back() / 2;
  for (double px : xs)
    for (double py : ys) out.push_back(b.origin + x * px + y * (py - mid));
  return out;
}

const std::vector<int>& weldTypes() {
  static const std::vector<int> all{10, 2, 3, 4};
  return all;
}
std::string weldTypeName(int type) {
  return type == 10 ? "fillet" : type == 2 ? "square butt" : type == 3 ? "V butt" : type == 4 ? "bevel butt" : "other";
}

Color classColor(int klass) {
  static const Color c[] = {{150, 155, 160}, {170, 172, 176}, {196, 78, 66},   {86, 148, 92},  {74, 110, 178}, {66, 158, 170}, {214, 170, 62},
                            {168, 92, 156},  {110, 116, 128}, {200, 122, 128}, {96, 150, 128}, {122, 160, 204}, {212, 128, 62}, {140, 180, 108}, {188, 140, 180}};
  const int k = klass < 0 ? 0 : klass % 15;
  return c[k];
}

// ---- shapes -------------------------------------------------------------------------------
namespace {
TopoDS_Shape compoundOf(const std::vector<TopoDS_Shape>& all) {
  if (all.size() == 1) return all[0];
  TopoDS_Compound c;
  BRep_Builder bb;
  bb.MakeCompound(c);
  for (auto& s : all)
    if (!s.IsNull()) bb.Add(c, s);
  return c;
}

void addPrism(Mesh& m, const Vec3& centre, const Vec3& u, const Vec3& v, const Vec3& axis, double r, int sides, double from, double to) {
  const int base = int(m.v.size());
  for (double at : {from, to})
    for (int i = 0; i < sides; ++i) {
      const double a = 2 * kPi * i / sides;
      m.v.push_back(centre + u * (r * std::cos(a)) + v * (r * std::sin(a)) + axis * at);
    }
  std::vector<int> wall, cap0, cap1;
  const bool smooth = sides > 8;
  for (int i = 0; i < sides; ++i) {
    const int j = (i + 1) % sides;
    int a = base + i, b = base + j, c = base + sides + j, d = base + sides + i;
    if (!smooth) {  // a hexagon's flats are lit flat
      const int s = int(m.v.size());
      for (int k : {a, b, c, d}) m.v.push_back(m.v[std::size_t(k)]);
      a = s, b = s + 1, c = s + 2, d = s + 3;
    }
    wall.push_back(int(m.f.size()));
    m.f.push_back({a, b, c, d});
  }
  if (smooth) m.ngons.push_back(wall);
  const int ends = int(m.v.size());
  for (int i = 0; i < 2 * sides; ++i) m.v.push_back(m.v[std::size_t(base + i)]);
  for (int i = 1; i + 1 < sides; ++i) {
    cap0.push_back(int(m.f.size())), m.f.push_back({ends, ends + i + 1, ends + i});
    cap1.push_back(int(m.f.size())), m.f.push_back({ends + sides, ends + sides + i, ends + sides + i + 1});
  }
  m.ngons.push_back(cap0), m.ngons.push_back(cap1);
}

// Head at -grip/2, nut beyond +grip/2, in a bolt's own axis.
void boltInto(Mesh& m, const BoltData& b, const Vec3& at, double grip, double length) {
  const Vec3 n = unit(b.normal, {0, 0, 1});
  const Vec3 u = unit((std::fabs(n.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0}) - n * (std::fabs(n.x) < 0.9 ? n.x : n.y), {1, 0, 0});
  const Vec3 v = n.cross(u);
  const BoltSize z = boltSize(b.size);
  const double rHead = z.flats / std::sqrt(3.0);
  double head = -grip / 2;
  if (b.washer1) addPrism(m, at, u, v, n, z.washer / 2, 16, head - z.washerT, head), head -= z.washerT;
  if (b.bolt) {
    addPrism(m, at, u, v, n, rHead, 6, head - z.head, head);
    addPrism(m, at, u, v, n, z.d / 2, 12, head, head + length);
  }
  double nutAt = grip / 2;
  if (b.washer2) addPrism(m, at, u, v, n, z.washer / 2, 16, nutAt, nutAt + z.washerT), nutAt += z.washerT;
  if (b.nut1) addPrism(m, at, u, v, n, rHead, 6, nutAt, nutAt + z.nut), nutAt += z.nut;
  if (b.nut2) addPrism(m, at, u, v, n, rHead, 6, nutAt, nutAt + z.nut);
}

// Framed steel repeats the same bolt group again and again, and bolts are many triangles: groups that
// differ only in where they are share one mesh, moved into place.
TopoDS_Shape boltGroupShape(const Entity& e, const BoltData& b) {
  if (e.boltAt.empty()) return {};
  const Vec3 first = e.boltAt.front();
  std::vector<std::int64_t> key;
  const auto fine = [&key](double v) { key.push_back(std::llround(v * 1000)); };
  for (double v : {b.size, e.grip, e.boltLength, b.normal.x * 1000, b.normal.y * 1000, b.normal.z * 1000}) fine(v);
  key.push_back(b.washer1 | b.bolt << 1 | b.washer2 << 2 | b.nut1 << 3 | b.nut2 << 4);
  for (const Vec3& at : e.boltAt) fine(at.x - first.x), fine(at.y - first.y), fine(at.z - first.z);
  static std::mutex lock;
  static std::map<std::vector<std::int64_t>, TopoDS_Shape> kept;
  TopoDS_Shape s;
  {
    std::lock_guard<std::mutex> g(lock);
    auto it = kept.find(key);
    if (it != kept.end()) s = it->second;
  }
  if (s.IsNull()) {
    Mesh m;
    for (const Vec3& at : e.boltAt) boltInto(m, b, at - first, e.grip, e.boltLength);
    if (m.f.empty()) return {};
    s = mesh::toShape(std::move(m));
    std::lock_guard<std::mutex> g(lock);
    if (kept.size() >= 2000) {  // first those no object holds any more
      std::erase_if(kept, [](const auto& kv) { return kv.second.TShape()->GetRefCount() == 1; });
      if (kept.size() >= 2000) kept.clear();
    }
    kept[key] = s;
  }
  parts::Frame there;
  there.origin = first;
  return parts::placed(s, there);
}

TopoDS_Shape weldShape(const WeldData& w) {
  Mesh m;
  const double leg = std::max(w.above.type ? w.above.size : w.below.size, 3.0);
  for (auto& [a, b] : w.path) {
    const Vec3 d = unit(b - a, {1, 0, 0});
    const Vec3 u = unit(d.cross(std::fabs(d.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}), {0, 1, 0}), v = d.cross(u);
    const double len = (b - a).length();
    if (len < 0.1) continue;
    addPrism(m, a, u, v, d, leg * 0.6, 4, 0, len);
  }
  if (m.f.empty()) return {};
  return mesh::toShape(std::move(m));
}

TopoDS_Shape wires(const std::vector<std::pair<Vec3, Vec3>>& lines) {
  std::vector<TopoDS_Shape> all;
  for (auto& [a, b] : lines)
    if ((a - b).length() > 1e-6) all.push_back(BRepBuilderAPI_MakeEdge(gp_Pnt(a.x, a.y, a.z), gp_Pnt(b.x, b.y, b.z)).Edge());
  TopoDS_Compound c;
  BRep_Builder bb;
  bb.MakeCompound(c);
  for (auto& s : all) bb.Add(c, s);
  return c;
}

std::vector<std::pair<Vec3, Vec3>> gridLines(const GridData& g) {
  std::vector<std::pair<Vec3, Vec3>> out;
  if (g.x.empty() || g.y.empty() || g.z.empty()) return out;
  const double a = g.angle * kPi / 180;
  const Vec3 ux{std::cos(a), std::sin(a), 0}, uy{-std::sin(a), std::cos(a), 0};
  auto at = [&](double x, double y, double z) { return g.origin + ux * x + uy * y + Vec3{0, 0, z}; };
  const double x0 = g.x.front() - g.extension, x1 = g.x.back() + g.extension, y0 = g.y.front() - g.extension, y1 = g.y.back() + g.extension;
  for (double z : g.z) {
    for (double x : g.x) out.push_back({at(x, y0, z), at(x, y1, z)});
    for (double y : g.y) out.push_back({at(x0, y, z), at(x1, y, z)});
    break;  // the lines are drawn on the lowest level; the other levels are picked in views
  }
  return out;
}
}  // namespace

TopoDS_Shape displayShape(const Entity& e, int holeSides) {
  if (e.as<PartData>()) {
    std::vector<TopoDS_Shape> all;
    for (auto& one : placedParts(e)) {
      if (holeSides <= 0) one.part.holes.clear();
      // Equal parts share one mesh, moved into place.
      static std::mutex lock;
      static std::map<std::uint64_t, TopoDS_Shape> kept;
      const auto key = parts::geometryKey(one.part) + std::uint64_t(one.part.holes.empty() ? 0 : holeSides) * 0x9E3779B97F4A7C15ull;
      TopoDS_Shape s;
      {
        std::lock_guard<std::mutex> g(lock);
        auto it = kept.find(key);
        if (it != kept.end()) s = it->second;
      }
      if (s.IsNull()) {
        Mesh m = parts::lightMesh(one.part, holeSides);
        if (m.f.empty()) continue;
        s = mesh::toShape(std::move(m));
        std::lock_guard<std::mutex> g(lock);
        if (kept.size() > 200000) kept.clear();
        kept[key] = s;
      }
      all.push_back(parts::placed(s, one.frame));
    }
    if (all.empty()) return {};
    if (all.size() == 1) return all[0];
    // A polybeam's runs become one mesh.
    Mesh joined;
    for (auto& s : all) {
      const auto m = mesh::of(s);
      const int base = int(joined.v.size()), faces = int(joined.f.size());
      joined.v.insert(joined.v.end(), m->v.begin(), m->v.end());
      for (auto f : m->f) joined.f.push_back({f.a + base, f.b + base, f.c + base, f.d + base});
      for (auto g : m->ngons) {
        for (int& i : g) i += faces;
        joined.ngons.push_back(g);
      }
    }
    return mesh::toShape(std::move(joined));
  }
  if (const BoltData* b = e.as<BoltData>()) return boltGroupShape(e, *b);
  if (const WeldData* w = e.as<WeldData>()) return weldShape(*w);
  if (const JointData* j = e.as<JointData>()) {
    // A cone at the joint's place, as detailers know it.
    const Vec3 at = j->picks.empty() ? Vec3{} : j->picks.front();
    Mesh m;
    const double r = 22, h = 55, lift = 170;  // just above the joint, clear of the steel
    const int sides = 12;
    for (int i = 0; i < sides; ++i) {
      const double a = 2 * kPi * i / sides;
      m.v.push_back(at + Vec3{r * std::cos(a), r * std::sin(a), lift + h});
    }
    m.v.push_back(at + Vec3{0, 0, lift});
    m.v.push_back(at + Vec3{0, 0, lift + h});
    std::vector<int> side, top;
    for (int i = 0; i < sides; ++i) {
      const int k = (i + 1) % sides;
      side.push_back(int(m.f.size())), m.f.push_back({sides, k, i});
      top.push_back(int(m.f.size())), m.f.push_back({sides + 1, i, k});
    }
    m.ngons.push_back(side), m.ngons.push_back(top);
    return mesh::toShape(std::move(m));
  }
  if (const GridData* g = e.as<GridData>()) return wires(gridLines(*g));
  if (const ConstructionData* c = e.as<ConstructionData>()) return wires({{c->a, c->b}});
  return {};
}

TopoDS_Shape exactShape(const Entity& e) {
  if (e.as<PartData>()) {
    std::vector<TopoDS_Shape> all;
    for (auto& one : placedParts(e)) {
      const TopoDS_Shape s = parts::exactSolid(one.part);
      if (!s.IsNull()) all.push_back(parts::placed(s, one.frame));
    }
    return all.empty() ? TopoDS_Shape{} : compoundOf(all);
  }
  if (const BoltData* b = e.as<BoltData>()) {
    const Vec3 n = unit(b->normal, {0, 0, 1});
    const BoltSize z = boltSize(b->size);
    std::vector<TopoDS_Shape> all;
    // A washer, head, shank or nut of one size and direction is made once and moved to each place, so that
    // files that can hold one shape many times (STEP) hold it once.
    static std::mutex lock;
    static std::map<std::tuple<double, double, double, double, double, double>, TopoDS_Shape> made;
    const auto kept = [&](double hexFlats, double r, double length, const auto& build) {
      const std::lock_guard<std::mutex> g(lock);
      if (made.size() > 4000) made.clear();
      TopoDS_Shape& s = made[{hexFlats, r, length, n.x, n.y, n.z}];
      if (s.IsNull()) s = build();
      return s;
    };
    auto put = [&](TopoDS_Shape s, const Vec3& to) {
      gp_Trsf t;
      t.SetTranslation(gp_Vec(to.x, to.y, to.z));
      all.push_back(s.Moved(TopLoc_Location(t)));
    };
    auto cyl = [&](const Vec3& at, double r, double from, double to) {
      put(kept(0, r, to - from, [&] { return TopoDS_Shape(BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(n.x, n.y, n.z)), r, to - from).Shape()); }),
          at + n * from);
    };
    auto hex = [&](const Vec3& at, double from, double to) {
      put(kept(z.flats, 0, to - from,
               [&] {
                 const Vec3 u = unit((std::fabs(n.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0}) - n * (std::fabs(n.x) < 0.9 ? n.x : n.y), {1, 0, 0});
                 const Vec3 v = n.cross(u);
                 BRepBuilderAPI_MakePolygon poly;
                 for (int i = 0; i < 6; ++i) {
                   const double a = 2 * kPi * i / 6, r = z.flats / std::sqrt(3.0);
                   const Vec3 p = u * (r * std::cos(a)) + v * (r * std::sin(a));
                   poly.Add(gp_Pnt(p.x, p.y, p.z));
                 }
                 poly.Close();
                 return TopoDS_Shape(BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(poly.Wire()).Face(), gp_Vec(n.x, n.y, n.z) * (to - from)).Shape());
               }),
          at + n * from);
    };
    for (const Vec3& at : e.boltAt) {
      double head = -e.grip / 2;
      if (b->washer1) cyl(at, z.washer / 2, head - z.washerT, head), head -= z.washerT;
      if (b->bolt) hex(at, head - z.head, head), cyl(at, z.d / 2, head, head + e.boltLength);
      double nutAt = e.grip / 2;
      if (b->washer2) cyl(at, z.washer / 2, nutAt, nutAt + z.washerT), nutAt += z.washerT;
      if (b->nut1) hex(at, nutAt, nutAt + z.nut), nutAt += z.nut;
      if (b->nut2) hex(at, nutAt, nutAt + z.nut);
    }
    return all.empty() ? TopoDS_Shape{} : compoundOf(all);
  }
  return displayShape(e);
}

namespace {
// The shape drawn `f` times as large about the origin. Shapes that share their triangles go on sharing them.
TopoDS_Shape grown(const TopoDS_Shape& shape, double f) {
  const auto scaled = [f](const Vec3& p) { return p * f; };
  // Equal parts and bolt groups are held by their own stores; a shape made for one object alone is not worth keeping.
  const bool shared = shape.TShape()->GetRefCount() > 1;
  if (const auto m = mesh::of(shape.Located(TopLoc_Location()))) {
    static std::mutex lock;
    static std::map<std::pair<const TopoDS_TShape*, double>, std::pair<TopoDS_Shape, TopoDS_Shape>> kept;  // what was made, from what
    TopoDS_Shape out;
    if (shared) {
      const std::lock_guard<std::mutex> g(lock);
      if (const auto it = kept.find({shape.TShape().get(), f}); it != kept.end()) out = it->second.first;
    }
    if (out.IsNull()) {
      out = mesh::toShape(mesh::mapped(*m, scaled));
      if (!shared) {
        gp_Trsf at = shape.Location().Transformation();
        at.SetTranslationPart(gp_Vec(at.TranslationPart().X() * f, at.TranslationPart().Y() * f, at.TranslationPart().Z() * f));
        return out.Moved(TopLoc_Location(at));
      }
      const std::lock_guard<std::mutex> g(lock);
      if (kept.size() >= 2000) {  // first those no object holds any more
        std::erase_if(kept, [](const auto& kv) { return kv.second.first.TShape()->GetRefCount() == 1; });
        if (kept.size() >= 2000) kept.clear();
      }
      kept[{shape.TShape().get(), f}] = {out, shape.Located(TopLoc_Location())};  // the source is held so its address stays its own
    }
    gp_Trsf at = shape.Location().Transformation();
    at.SetTranslationPart(gp_Vec(at.TranslationPart().X() * f, at.TranslationPart().Y() * f, at.TranslationPart().Z() * f));
    return out.Moved(TopLoc_Location(at));
  }
  gp_Trsf t;
  t.SetScale(gp_Pnt(0, 0, 0), f);
  return BRepBuilderAPI_Transform(shape, t, true).Shape();
}
}  // namespace

TopoDS_Shape shownShape(const Entity& e, double mm, int holeSides) {
  const TopoDS_Shape s = displayShape(e, holeSides);
  return s.IsNull() || mm == 1 ? s : grown(s, 1 / mm);
}

double shownScale(const Entity& e, const TopoDS_Shape& shown) {
  const auto a = mesh::of(shown), b = mesh::of(displayShape(e));
  if (!a || !b) return 1;
  const double is = mesh::box(*a).diagonal(), made = mesh::box(*b).diagonal();
  if (is <= 0 || made <= 0 || std::fabs(is / made - 1) < 1e-6) return 1;
  return is / made;
}

TopoDS_Shape exactShape(const Entity& e, const TopoDS_Shape& shown) {
  const TopoDS_Shape s = exactShape(e);
  const double f = s.IsNull() ? 1 : shownScale(e, shown);
  if (f == 1) return s;
  gp_Trsf t;
  t.SetScale(gp_Pnt(0, 0, 0), f);
  return BRepBuilderAPI_Transform(s, t, true).Shape();
}

}  // namespace ak::steel
