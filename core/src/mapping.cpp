#include <akriti/flat.hpp>
#include <akriti/mapping.hpp>
#include <akriti/mesh.hpp>

#include "occt_util.hpp"
#include "mesh_tree.hpp"
#include "xform.hpp"

#include <akriti/geometry.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <Geom_Surface.hxx>
#include <Poly_Triangulation.hxx>
#include <Precision.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace ak {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

const char* mappingTypeName(MappingType t) {
  switch (t) {
    case MappingType::Surface: return "Surface";
    case MappingType::Planar: return "Planar";
    case MappingType::Cylindrical: return "Cylindrical";
    case MappingType::Spherical: return "Spherical";
    case MappingType::Box: return "Box";
    case MappingType::Custom: return "Custom";
    case MappingType::Unwrap: return "Unwrap";
  }
  return "Surface";
}
std::optional<MappingType> mappingTypeFromName(const std::string& n) {
  for (auto t : {MappingType::Surface, MappingType::Planar, MappingType::Cylindrical, MappingType::Spherical, MappingType::Box,
                 MappingType::Custom, MappingType::Unwrap})
    if (n == mappingTypeName(t)) return t;
  return std::nullopt;
}

const TextureMapping* ObjectMapping::channel(int n) const {
  for (auto& c : channels)
    if (c.channel == n) return &c;
  return nullptr;
}

namespace mapping {

namespace {

// ---- following the shape -----------------------------------------------------------------------

// A few points tied to the shape's own parameters: they move with it whatever moved it.
std::vector<Vec3> referencePoints(const TopoDS_Shape& s) {
  std::vector<Vec3> out;
  if (auto m = mesh::of(s)) {
    out.push_back({double(m->v.size()), double(m->f.size()), 1});
    for (std::size_t i = 0, step = std::max<std::size_t>(1, m->v.size() / 16); i < m->v.size() && out.size() < 20; i += step) out.push_back(m->v[i]);
    return out;
  }
  TopTools_IndexedMapOfShape verts, faces;
  TopExp::MapShapes(s, TopAbs_VERTEX, verts);
  TopExp::MapShapes(s, TopAbs_FACE, faces);
  const int nv = verts.Extent(), nf = faces.Extent();
  // The counts come first, so a different shape never looks like a moved one.
  out.push_back({double(nv), double(nf), 0});
  const int vs = std::max(1, nv / 16);
  for (int i = 1; i <= nv && out.size() < 20; i += vs) out.push_back(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(verts(i)))));
  const int fs = std::max(1, nf / 6);
  int used = 0;
  for (int i = 1; i <= nf && used < 6; i += fs, ++used) {
    try {
      const TopoDS_Face& f = TopoDS::Face(faces(i));
      BRepAdaptor_Surface a(f, false);
      if (a.GetType() == GeomAbs_Plane) continue;  // its corners say enough, and its parameters may shift
      double u0, u1, v0, v1;
      BRepTools::UVBounds(f, u0, u1, v0, v1);
      for (auto [x, y] : {std::pair{0.31, 0.43}, std::pair{0.72, 0.27}})
        out.push_back(occ::toVec(a.Value(u0 + (u1 - u0) * x, v0 + (v1 - v0) * y)));
    } catch (...) {
    }
  }
  return out;
}

struct Affine {
  Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, t;  // columns and shift
  Vec3 dir(const Vec3& v) const { return x * v.x + y * v.y + z * v.z; }
  Vec3 point(const Vec3& p) const { return dir(p) + t; }
  double det() const { return x.dot(y.cross(z)); }
};

// The map that takes points a to points b, if there is one (move, turn, mirror, scale, shear).
std::optional<Affine> findAffine(const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
  if (a.size() != b.size() || a.size() < 2 || !(a[0] == b[0])) return std::nullopt;
  const std::size_t n = a.size();
  // Four corners that span as much room as possible: far point, farthest from the line, from the plane.
  std::size_t i0 = 1, i1 = 1, i2 = 1, i3 = 1;
  double best = 0, size = 0;
  for (std::size_t i = 2; i < n; ++i)
    if (double d = (a[i] - a[i0]).length(); d > best) best = d, i1 = i;
  size = best;
  if (best < 1e-9) {
    // A single point can only have moved.
    Affine m;
    m.t = b[1] - a[1];
    return m;
  }
  Vec3 e1 = (a[i1] - a[i0]).normalized();
  best = 0;
  for (std::size_t i = 1; i < n; ++i)
    if (double d = (a[i] - a[i0]).cross(e1).length(); d > best) best = d, i2 = i;
  if (best < 1e-6 * size) return std::nullopt;  // all on a line: the turn about it is unknown
  Vec3 nrm = e1.cross(a[i2] - a[i0]).normalized();
  best = 0;
  for (std::size_t i = 1; i < n; ++i)
    if (double d = std::abs((a[i] - a[i0]).dot(nrm)); d > best) best = d, i3 = i;
  Vec3 p1 = a[i1] - a[i0], p2 = a[i2] - a[i0], q1 = b[i1] - b[i0], q2 = b[i2] - b[i0], p3, q3;
  if (best > 1e-6 * size) {
    p3 = a[i3] - a[i0], q3 = b[i3] - b[i0];
  } else {
    // A flat shape: its normal goes with it.
    p3 = p1.cross(p2), q3 = q1.cross(q2);
    double lp = p3.length(), lq = q3.length();
    if (lp < 1e-12 || lq < 1e-12) return std::nullopt;
    p3 = p3 / lp, q3 = q3 / lq;
  }
  // M * [p1 p2 p3] = [q1 q2 q3]
  double d = p1.dot(p2.cross(p3));
  if (std::abs(d) < 1e-15) return std::nullopt;
  Vec3 r1 = p2.cross(p3) / d, r2 = p3.cross(p1) / d, r3 = p1.cross(p2) / d;  // rows of the inverse
  Affine m;
  m.x = q1 * r1.x + q2 * r2.x + q3 * r3.x;
  m.y = q1 * r1.y + q2 * r2.y + q3 * r3.y;
  m.z = q1 * r1.z + q2 * r2.z + q3 * r3.z;
  m.t = b[i0] - m.dir(a[i0]);
  if (std::abs(m.det()) < 1e-9) return std::nullopt;
  const double tol = 1e-5 * std::max(1.0, size);
  for (std::size_t i = 1; i < n; ++i)
    if ((m.point(a[i]) - b[i]).length() > tol) return std::nullopt;
  return m;
}

// Carry a frame through a map; returns how much each axis was stretched, and whether it was mirrored.
Plane carry(const Plane& p, const Affine& m, Vec3& stretch, bool& mirror) {
  Vec3 x = m.dir(p.xAxis), y = m.dir(p.yAxis), z = m.dir(p.normal());
  stretch = {x.length(), y.length(), z.length()};
  Plane q;
  q.origin = m.point(p.origin);
  q.xAxis = x.normalized();
  q.yAxis = (y - q.xAxis * y.dot(q.xAxis)).normalized();
  mirror = m.det() < 0;
  return q;
}

// The surface of a custom mapping, moved or stretched along.
TopoDS_Shape carried(const TopoDS_Shape& s, const Affine& a) {
  xf::Map f;
  const Vec3* col[3] = {&a.x, &a.y, &a.z};
  for (int c = 0; c < 3; ++c) f.m[0][c] = col[c]->x, f.m[1][c] = col[c]->y, f.m[2][c] = col[c]->z;
  f.t = a.t;
  try {
    return xf::apply(s, f);
  } catch (...) {
    return s;
  }
}

// After an edit the net of each face goes with the face of that name; new faces have none.
void renumber(ObjectMapping& m, const std::vector<std::string>& names) {
  if (names.empty()) return;
  for (auto& c : m.channels) {
    if (!c.layout || c.layout->names.empty() || c.layout->names == names || c.layout->names.size() != c.layout->faces.size()) continue;
    std::map<std::string, std::size_t> at;
    for (std::size_t i = 0; i < c.layout->names.size(); ++i) at.emplace(c.layout->names[i], i);
    auto l = std::make_shared<UvLayout>();
    l->mmPerUnit = c.layout->mmPerUnit, l->names = names;
    for (auto& n : names) {
      auto it = at.find(n);
      // A piece of a face that was cut keeps that face's net: it is found by the surface's parameters.
      for (std::string q = n; it == at.end() && q.find_last_of('/') != std::string::npos;) q.erase(q.find_last_of('/')), it = at.find(q);
      l->faces.push_back(it == at.end() ? UvFace{} : c.layout->faces[it->second]);
    }
    c.layout = l;
  }
}

// A stretch can give a face other parameters than it had (a plane counts in lengths): the net goes along.
void refit(const TopoDS_Shape& s, UvLayout& l) {
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(s, TopAbs_FACE, faces);
  for (int i = 1; i <= faces.Extent() && std::size_t(i) <= l.faces.size(); ++i) {
    auto& st = l.faces[std::size_t(i) - 1].st;
    if (st.size() < 4) continue;
    double to[4];
    BRepTools::UVBounds(TopoDS::Face(faces(i)), to[0], to[1], to[2], to[3]);
    for (std::size_t k = 0; k < 2; ++k) {
      double lo = 1e300, hi = -1e300;
      for (std::size_t c = k; c < st.size(); c += 2) lo = std::min(lo, double(st[c])), hi = std::max(hi, double(st[c]));
      const double a = to[k * 2], b = to[k * 2 + 1], tol = 1e-4 * std::max(std::abs(b - a), 1e-9);
      if (hi - lo < 1e-12 || (std::abs(a - lo) < tol && std::abs(b - hi) < tol)) continue;
      for (std::size_t c = k; c < st.size(); c += 2) st[c] = float(a + (st[c] - lo) * (b - a) / (hi - lo));
    }
  }
}

// How much longer things on the part became, for the real size of an unwrapped layout: by the areas its net
// covers on the part now and before, since a stretch in one direction leaves some faces as they were.
double layoutGrowth(const TopoDS_Shape& s, const UvLayout& l, const Affine& a) {
  const double even = std::cbrt(std::abs(a.det()));
  if (mesh::isMesh(s)) {
    auto m = mesh::of(s);
    if (!m) return even;
    double now = 0, was = 0;
    const Vec3 r1 = a.y.cross(a.z) / a.det(), r2 = a.z.cross(a.x) / a.det(), r3 = a.x.cross(a.y) / a.det();
    auto back = [&](const Vec3& d) { return Vec3{r1.dot(d), r2.dot(d), r3.dot(d)}; };
    for (auto& f : m->f)
      for (int k = 1; k + 1 < f.size(); ++k) {
        const Vec3 e = m->v[std::size_t(f[k])] - m->v[std::size_t(f[0])], g = m->v[std::size_t(f[k + 1])] - m->v[std::size_t(f[0])];
        now += e.cross(g).length(), was += back(e).cross(back(g)).length();
      }
    return was > 0 ? std::sqrt(now / was) : even;
  }
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(s, TopAbs_FACE, faces);
  const Vec3 r1 = a.y.cross(a.z) / a.det(), r2 = a.z.cross(a.x) / a.det(), r3 = a.x.cross(a.y) / a.det();
  auto back = [&](const Vec3& d) { return Vec3{r1.dot(d), r2.dot(d), r3.dot(d)}; };
  double now = 0, was = 0;
  try {
    for (int i = 1; i <= faces.Extent() && std::size_t(i) <= l.faces.size(); ++i) {
      const auto& f = l.faces[std::size_t(i) - 1];
      BRepAdaptor_Surface srf(TopoDS::Face(faces(i)), false);
      std::vector<Vec3> p;
      for (std::size_t k = 0; k + 1 < f.st.size(); k += 2) p.push_back(occ::toVec(srf.Value(f.st[k], f.st[k + 1])));
      for (std::size_t k = 0; k + 2 < f.tri.size(); k += 3) {
        const Vec3 e = p[f.tri[k + 1]] - p[f.tri[k]], g = p[f.tri[k + 2]] - p[f.tri[k]];
        now += e.cross(g).length(), was += back(e).cross(back(g)).length();
      }
    }
  } catch (...) {
    return even;
  }
  return was > 0 && now > 0 ? std::sqrt(now / was) : even;
}

bool nearly(const Vec3& a, const Vec3& b, double tol) { return (a - b).length() < tol; }

// ---- one point under a mapping -----------------------------------------------------------------

Vec3 toUnit(const TextureMapping& m, const Vec3& p) {
  Vec3 d = p - m.frame.origin;
  auto h = [](double s) { return std::abs(s) > 1e-12 ? 2 / s : 1; };
  return {d.dot(m.frame.xAxis) * h(m.size.x), d.dot(m.frame.yAxis) * h(m.size.y), d.dot(m.frame.normal()) * h(m.size.z)};
}
Vec3 normalToUnit(const TextureMapping& m, const Vec3& n) {
  return Vec3{n.dot(m.frame.xAxis) * m.size.x, n.dot(m.frame.yAxis) * m.size.y, n.dot(m.frame.normal()) * m.size.z}.normalized();
}

// The hit nearest to the start of a line p + t n, among the solutions of a quadratic.
bool nearestRoot(double a, double b, double c, double& t) {
  if (std::abs(a) < 1e-14) return false;
  double d = b * b - 4 * a * c;
  if (d < 0) return false;
  d = std::sqrt(d);
  double t0 = (-b - d) / (2 * a), t1 = (-b + d) / (2 * a);
  t = std::abs(t0) <= std::abs(t1) ? t0 : t1;
  return true;
}
double turn(double y, double x) {
  double u = (x == 0 && y == 0) ? 0 : std::atan2(y, x) / (2 * kPi);
  return u < -1e-12 ? u + 1 : std::max(u, 0.0);
}

}  // namespace

// Which side of a box a unit point with a unit-space normal is laid on: 1, 2 = -x, +x; 3, 4 = -y, +y; 5, 6 = -z, +z.
static int boxSide(const Vec3& r, const Vec3& n, bool capped) {
  auto pick = [&](const Vec3& v) {
    double ax = std::abs(v.x), ay = std::abs(v.y), az = std::abs(v.z);
    int axis = ax >= ay ? 0 : 1;
    if (capped && az > std::max(ax, ay)) axis = 2;
    double c = axis == 0 ? v.x : axis == 1 ? v.y : v.z;
    return std::pair{2 * axis + (c < 0 ? 1 : 2), c != 0};
  };
  auto byN = pick(n);
  return byN.second ? byN.first : pick(r).first;
}

TextureMapping decalMapping(const Decal& d) {
  TextureMapping m = d.place;
  m.channel = 1, m.divided = false, m.offset = {}, m.repeat = {1, 1, 1}, m.rotation = {};
  auto part = [](double lo, double hi, double& k, double& o) {   // lo..hi of the mapping becomes 0..1
    const double w = std::abs(hi - lo) > 1e-9 ? hi - lo : 1;
    k = 1 / w, o = -lo / w;
  };
  if (m.type == MappingType::Cylindrical || m.type == MappingType::Spherical) {
    m.capped = false;
    // Turned to where the picture begins, so that it never runs across the mapping's own seam.
    const double q = d.from * kPi / 180, c = std::cos(q), s = std::sin(q);
    const Vec3 x = m.frame.xAxis, y = m.frame.yAxis;
    m.frame.xAxis = x * c + y * s, m.frame.yAxis = y * c - x * s;
    double span = d.to - d.from;
    while (span <= 0) span += 360;
    m.repeat.x = 360 / std::min(span, 360.0);
    if (m.type == MappingType::Spherical) part(d.low / 180 + 0.5, d.high / 180 + 0.5, m.repeat.y, m.offset.y);
  } else if (m.type == MappingType::Surface) {
    part(d.areaLow.x, d.areaHigh.x, m.repeat.x, m.offset.x), part(d.areaLow.y, d.areaHigh.y, m.repeat.y, m.offset.y);
  }
  return m;
}

TextureMap2D decalTexture(const Decal& d) {
  TextureMap2D t;
  t.pattern = TexturePattern::Image, t.image = d.image, t.on = d.on;
  t.amount = std::clamp(1 - d.transparency, 0.0, 1.0);
  t.projection = TexProjection::Channel, t.channel = 1, t.realSize = false, t.repeat = false, t.useAlpha = true;
  return t;
}

void setDecals(Document& doc, ObjectId id, std::vector<Decal> all) {
  auto o = doc.get(id);
  if (!o) throw GeometryError("no object " + std::to_string(id));
  Object n = *o;
  n.decals = all.empty() ? nullptr : std::make_shared<const std::vector<Decal>>(std::move(all));
  doc.replace(id, std::move(n));
}
void addDecal(Document& doc, ObjectId id, const Decal& d) {
  auto o = doc.get(id);
  std::vector<Decal> all = o && o->decals ? *o->decals : std::vector<Decal>{};
  all.push_back(d);
  setDecals(doc, id, std::move(all));
}

Vec3 evaluate(const TextureMapping& m, const Vec3& p, const Vec3& nrm, int* sideOut) {
  Vec3 r = toUnit(m, p), n = normalToUnit(m, nrm), T;
  int side = 1;
  switch (m.type) {
    case MappingType::Planar:
      if (m.ray && std::abs(n.z) > 1e-6) {
        double t = -r.z / n.z;
        r.x += t * n.x, r.y += t * n.y;
      }
      T = {0.5 * r.x + 0.5, 0.5 * r.y + 0.5, m.uvw ? r.z : 0};
      break;
    case MappingType::Spherical: {
      double rad = r.length(), t;
      if (m.ray && nearestRoot(n.dot(n), 2 * r.dot(n), r.dot(r) - 1, t)) r = r + n * t;
      T = {turn(r.y, r.x), std::clamp(std::atan2(r.z, std::hypot(r.x, r.y)) / kPi + 0.5, 0.0, 1.0), rad};
      break;
    }
    case MappingType::Cylindrical: {
      double rad = std::hypot(r.x, r.y), t;
      if (m.capped) {
        // The ends: outside past them, or inside with a normal that mostly looks along the axis.
        if (std::abs(r.z) > 1 + 1e-8) {
          if (std::abs(r.z) > rad) side = r.z < 0 ? 2 : 3;
        } else if (rad <= 1.001 && std::abs(n.z) > std::abs(n.x) && std::abs(n.z) > std::abs(n.y)) {
          side = n.z < 0 ? 2 : 3;
        }
      }
      if (side == 1) {
        if (m.ray && nearestRoot(n.x * n.x + n.y * n.y, 2 * (r.x * n.x + r.y * n.y), rad * rad - 1, t)) r = r + n * t;
        T.x = turn(r.y, r.x);
        if (m.divided) T.x *= 2.0 / 3;
        T.y = 0.5 * r.z + 0.5;
        if (m.capped) T.y = std::clamp(T.y, 0.0, 1.0);
      } else {
        if (side == 2) r.x = -r.x;
        if (rad > 1) r.x /= rad, r.y /= rad;
        T.x = std::clamp(0.5 * r.x + 0.5, 0.0, 1.0);
        T.y = std::clamp(0.5 * r.y + 0.5, 0.0, 1.0);
        if (m.divided) T.x = (2.0 + side + T.x) / 6;
      }
      T.z = rad;
      break;
    }
    case MappingType::Box: {
      side = boxSide(r, n, m.capped);
      if (m.ray) {   // along the normal to the side's plane
        const int axis = (side - 1) / 2;
        const double na = axis == 0 ? n.x : axis == 1 ? n.y : n.z, ra = axis == 0 ? r.x : axis == 1 ? r.y : r.z;
        if (std::abs(na) > 1e-6) r = r + n * (((side & 1 ? -1.0 : 1.0) - ra) / na);
      }
      double a = 0, b = r.z, shift = 0;
      switch (side) {
        case 1: a = -r.y, shift = 3; break;
        case 2: a = r.y, shift = 1; break;
        case 3: a = r.x, shift = 0; break;
        case 4: a = -r.x, shift = 2; break;
        case 5: a = -r.x, b = r.y, shift = 4; break;
        default: a = r.x, b = r.y, shift = 5; break;
      }
      T = {0.5 * a + 0.5, 0.5 * b + 0.5, 0};
      if (m.divided) T.x = (shift + T.x) / (m.capped ? 6 : 4);
      break;
    }
    default:
      break;
  }
  if (sideOut) *sideOut = side;
  return T;
}

Vec3 adjust(const TextureMapping& m, const Vec3& t) {
  // Repeat, then turn about the origin, then shift.
  Vec3 q{t.x * m.repeat.x, t.y * m.repeat.y, t.z * m.repeat.z};
  auto rot = [](double& a, double& b, double deg) {
    if (deg == 0) return;
    double c = std::cos(deg * kPi / 180), s = std::sin(deg * kPi / 180), x = a;
    a = c * x - s * b;
    b = s * x + c * b;
  };
  rot(q.y, q.z, m.rotation.x);
  rot(q.z, q.x, m.rotation.y);
  rot(q.x, q.y, m.rotation.z);
  return q + m.offset;
}

void unitSize(const TextureMapping& m, int side, double& u, double& v) {
  const double sx = std::abs(m.size.x), sy = std::abs(m.size.y), sz = std::abs(m.size.z);
  u = sx, v = sy;
  switch (m.type) {
    case MappingType::Box:
      u = side <= 2 ? sy : sx;
      v = side <= 4 ? sz : sy;
      if (m.divided) u *= m.capped ? 6 : 4;
      break;
    case MappingType::Cylindrical:
      if (side == 1) u = kPi * 0.5 * (sx + sy) * (m.divided ? 1.5 : 1), v = sz;
      else if (m.divided) u *= 6;
      break;
    case MappingType::Spherical:
      u = kPi * 0.5 * (sx + sy), v = kPi * 0.5 * sz;
      break;
    case MappingType::Unwrap:
      u = v = m.layout ? m.layout->mmPerUnit : 1000;
      break;
    default: break;
  }
  if (u <= 0) u = 1;
  if (v <= 0) v = 1;
}

// ---- frames ------------------------------------------------------------------------------------

Plane autoFrame(const TopoDS_Shape& s) {
  Vec3 N, X;
  double best = 0;
  TopoDS_Face main;
  if (mesh::isMesh(s)) return {};
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
    const TopoDS_Face& f = TopoDS::Face(e.Current());
    BRepAdaptor_Surface a(f, false);
    if (a.GetType() != GeomAbs_Plane) continue;
    double u0, u1, v0, v1;
    BRepTools::UVBounds(f, u0, u1, v0, v1);
    if (double ar = (u1 - u0) * (v1 - v0); ar > best * (1 + 1e-6) && ar < 1e20) best = ar, main = f, N = occ::toVec(a.Plane().Axis().Direction());
  }
  if (main.IsNull()) return {};
  double len = 0;
  for (TopExp_Explorer e(main, TopAbs_EDGE); e.More(); e.Next()) {
    const TopoDS_Edge& ed = TopoDS::Edge(e.Current());
    if (BRep_Tool::Degenerated(ed)) continue;
    BRepAdaptor_Curve c(ed);
    if (c.GetType() != GeomAbs_Line) continue;
    if (double l = c.LastParameter() - c.FirstParameter(); l > len * (1 + 1e-6)) len = l, X = occ::toVec(c.Line().Direction());
  }
  if (len == 0) {
    // A round plate: no edge to go by, so the world axis lying flattest in it.
    X = std::abs(N.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    X = (X - N * X.dot(N)).normalized();
  }
  // Of all ways to name these three axes, the one nearest the world's.
  Vec3 ax[3] = {X, N.cross(X).normalized(), N};
  auto closest = [&](const Vec3& w, int skip) {
    int k = -1;
    double d = -1;
    for (int i = 0; i < 3; ++i)
      if (i != skip && std::abs(ax[i].dot(w)) > d + 1e-9) d = std::abs(ax[i].dot(w)), k = i;
    return std::pair{k, ax[k].dot(w) < 0 ? -ax[k] : ax[k]};
  };
  auto [kz, z] = closest({0, 0, 1}, -1);
  auto [kx, x] = closest({1, 0, 0}, kz);
  (void)kx;
  Plane p;
  p.xAxis = x;
  p.yAxis = z.cross(x).normalized();
  if (nearly(p.xAxis, {1, 0, 0}, 1e-6) && nearly(p.yAxis, {0, 1, 0}, 1e-6)) return {};
  return p;
}

Plane grainFrame(const ObjectMapping& m, bool& mirrored) {
  mirrored = m.mirrored;
  if (m.frameSet) return m.frame;  // set by hand: its X is the grain
  Vec3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
  Vec3 z = m.frame.normal();
  for (std::size_t i = 1; i < m.ref.size(); ++i) {
    Vec3 q{m.ref[i].dot(m.frame.xAxis), m.ref[i].dot(m.frame.yAxis), m.ref[i].dot(z)};
    lo = {std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z)};
    hi = {std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z)};
  }
  Vec3 e = hi - lo;
  Plane p = m.frame;
  if (m.ref.size() < 3) return p;
  const double eps = 1 + 1e-6;
  if (e.y > e.x * eps && e.y >= e.z * (1 / eps)) p.xAxis = m.frame.yAxis, p.yAxis = -m.frame.xAxis;
  else if (e.z > e.x * eps && e.z > e.y * eps) p.xAxis = z, p.yAxis = m.frame.yAxis;
  return p;
}

void carryAlong(ObjectMapping& m, std::vector<Decal>& decals, const TopoDS_Shape& now, const Vec3& x, const Vec3& y, const Vec3& z, const Vec3& t) {
  const Affine a{x, y, z, t};
  Vec3 k;
  bool mir;
  m.frame = carry(m.frame, a, k, mir);
  if (mir) m.mirrored = !m.mirrored;
  for (auto& c : m.channels) {
    c.frame = carry(c.frame, a, k, mir);
    c.size = {c.size.x * k.x, c.size.y * k.y, c.size.z * (mir ? -k.z : k.z)};
    if (!c.custom.IsNull()) c.custom = carried(c.custom, a);
    if (c.layout && (std::abs(k.x - 1) > 1e-9 || std::abs(k.y - 1) > 1e-9 || std::abs(k.z - 1) > 1e-9)) {
      auto l = std::make_shared<UvLayout>(*c.layout);
      if (!mesh::isMesh(now)) refit(now, *l);
      l->mmPerUnit *= layoutGrowth(now, *l, a);
      c.layout = l;
    }
  }
  for (auto& d : decals) {
    d.place.frame = carry(d.place.frame, a, k, mir);
    d.place.size = {d.place.size.x * k.x, d.place.size.y * k.y, d.place.size.z * (mir ? -k.z : k.z)};
  }
}

void follow(Object& o) {
  if (o.block) return void(o.mapping.reset());  // its members carry their own
  if (o.shape.IsNull() || o.annotation) return;
  if (!TopExp_Explorer(o.shape, TopAbs_FACE).More()) return;
  if (o.mapping && !o.mapping->ref.empty()) {
    // Most edits (a colour, a name) leave the shape alone.
    auto now = referencePoints(o.shape);
    const auto& was = o.mapping->ref;
    bool same = now.size() == was.size();
    for (std::size_t i = 0; same && i < now.size(); ++i) same = nearly(now[i], was[i], 1e-7);
    if (same) return;
    auto m = std::make_shared<ObjectMapping>(*o.mapping);
    renumber(*m, o.names.faces);
    if (auto a = findAffine(was, now)) {
      std::vector<Decal> d;
      if (o.decals) d = *o.decals;
      carryAlong(*m, d, o.shape, a->x, a->y, a->z, a->t);
      if (!d.empty()) o.decals = std::make_shared<const std::vector<Decal>>(std::move(d));
    } else if (!m->frameSet && m->channels.empty() && nearly(m->frame.xAxis, {1, 0, 0}, 1e-9) && nearly(m->frame.yAxis, {0, 1, 0}, 1e-9) &&
               nearly(m->frame.origin, {}, 1e-9) && !m->mirrored) {
      m->frame = autoFrame(o.shape);  // rebuilt, and never moved by hand: look again
    }
    m->ref = std::move(now);
    o.mapping = m;
    return;
  }
  auto m = o.mapping ? std::make_shared<ObjectMapping>(*o.mapping) : std::make_shared<ObjectMapping>();
  if (!o.mapping) m->frame = autoFrame(o.shape);
  for (auto& c : m->channels)   // read from a file, where the faces may have had other names
    if (c.layout && c.layout->names != o.names.faces && c.layout->faces.size() == o.names.faces.size()) {
      auto l = std::make_shared<UvLayout>(*c.layout);
      l->names = o.names.faces;
      c.layout = l;
    }
  m->ref = referencePoints(o.shape);
  o.mapping = m;
}

// ---- coordinates of a mesh -----------------------------------------------------------------------

SurfaceUv surfaceCoordinates(const TopoDS_Shape& s, const DisplayMesh& mesh) {
  SurfaceUv out;
  const std::size_t n = mesh.positions.size() / 3;
  out.uv.assign(n * 2, 0);
  out.mm.assign(n * 2, 0);
  if (auto m = mesh::of(s)) {
    // A mesh brings its own texture coordinates, or none.
    std::size_t i = 0;
    for (auto& f : m->f)
      for (int k = 0; k < f.size() && i < n && !m->uv.empty(); ++k, ++i)
        out.uv[i * 2] = float(m->uv[f[k]][0]), out.uv[i * 2 + 1] = float(m->uv[f[k]][1]);
    // Real lengths: how far one unit of u and of v goes on the mesh, over all of it.
    double lu = 0, lv = 0, all = 0;
    if (!m->uv.empty())
      for (auto& f : m->f)
        for (int k = 1; k + 1 < f.size(); ++k) {
          const Vec3 e1 = m->v[f[k]] - m->v[f[0]], e2 = m->v[f[k + 1]] - m->v[f[0]];
          const double a = m->uv[f[k]][0] - m->uv[f[0]][0], b = m->uv[f[k]][1] - m->uv[f[0]][1], c = m->uv[f[k + 1]][0] - m->uv[f[0]][0], d = m->uv[f[k + 1]][1] - m->uv[f[0]][1];
          const double det = a * d - b * c, area = e1.cross(e2).length();
          if (std::abs(det) < 1e-14 || area <= 0) continue;
          lu += ((e1 * d - e2 * b) / det).length() * area, lv += ((e2 * a - e1 * c) / det).length() * area, all += area;
        }
    if (all > 0)
      for (std::size_t k = 0; k < n; ++k) out.mm[k * 2] = float(out.uv[k * 2] * lu / all), out.mm[k * 2 + 1] = float(out.uv[k * 2 + 1] * lv / all);
    return out;
  }
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(s, TopAbs_FACE, faces);
  std::size_t at = 0;
  for (int fi = 1; fi <= faces.Extent(); ++fi) {
    const TopoDS_Face& f = TopoDS::Face(faces(fi));
    TopLoc_Location loc;
    Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(f, loc);
    if (tri.IsNull()) continue;
    const std::size_t count = std::size_t(tri->NbNodes());
    if (at + count > n) break;
    if (tri->HasUVNodes()) {
      BRepAdaptor_Surface a(f, false);
      double u0 = a.FirstUParameter(), u1 = a.LastUParameter(), v0 = a.FirstVParameter(), v1 = a.LastVParameter();
      // Endless surfaces (planes, cylinders, extrusions) are taken as far as the face goes.
      if (Precision::IsInfinite(u0) || Precision::IsInfinite(u1) || Precision::IsInfinite(v0) || Precision::IsInfinite(v1)) {
        double a0, a1, b0, b1;
        BRepTools::UVBounds(f, a0, a1, b0, b1);
        if (Precision::IsInfinite(u0) || Precision::IsInfinite(u1)) u0 = a0, u1 = a1;
        if (Precision::IsInfinite(v0) || Precision::IsInfinite(v1)) v0 = b0, v1 = b1;
      }
      const double du = std::max(u1 - u0, 1e-12), dv = std::max(v1 - v0, 1e-12);
      // Real length across the middle of the surface each way.
      auto run = [&](bool alongU) {
        double len = 0;
        gp_Pnt prev;
        for (int i = 0; i <= 24; ++i) {
          double t = i / 24.0;
          gp_Pnt p = alongU ? a.Value(u0 + du * t, v0 + dv * 0.5) : a.Value(u0 + du * 0.5, v0 + dv * t);
          if (i) len += p.Distance(prev);
          prev = p;
        }
        return std::max(len, 1e-6);
      };
      double lu = 1, lv = 1;
      try {
        lu = run(true), lv = run(false);
      } catch (...) {
      }
      const bool flip = f.Orientation() == TopAbs_REVERSED;  // seen from behind its surface
      for (std::size_t i = 0; i < count; ++i) {
        gp_Pnt2d q = tri->UVNode(int(i) + 1);
        double u = (q.X() - u0) / du, v = (q.Y() - v0) / dv;
        if (flip) u = 1 - u;
        std::size_t k = (at + i) * 2;
        out.uv[k] = float(u), out.uv[k + 1] = float(v);
        out.mm[k] = float(u * lu), out.mm[k + 1] = float(v * lv);
      }
    }
    at += count;
  }
  return out;
}

namespace {

// Coordinates of an unwrapped face at a surface parameter: the triangle holding it, else the nearest one.
struct NetLookup {
  const UvFace& f;
  // Triangles sorted into a coarse grid, so a big face is quick to search.
  int n = 1;
  double s0 = 1e300, s1 = -1e300, t0 = 1e300, t1 = -1e300;
  std::vector<std::vector<int>> grid;
  explicit NetLookup(const UvFace& face) : f(face) {
    for (std::size_t i = 0; i + 1 < f.st.size(); i += 2)
      s0 = std::min(s0, double(f.st[i])), s1 = std::max(s1, double(f.st[i])), t0 = std::min(t0, double(f.st[i + 1])), t1 = std::max(t1, double(f.st[i + 1]));
    n = std::clamp(int(std::sqrt(double(f.tri.size() / 3))), 1, 64);
    grid.resize(std::size_t(n) * n);
    for (std::size_t t = 0; t + 2 < f.tri.size(); t += 3) {
      int a0 = n, a1 = 0, b0 = n, b1 = 0;
      for (int k = 0; k < 3; ++k) {
        int a = cell(f.st[f.tri[t + k] * 2], s0, s1), b = cell(f.st[f.tri[t + k] * 2 + 1], t0, t1);
        a0 = std::min(a0, a), a1 = std::max(a1, a), b0 = std::min(b0, b), b1 = std::max(b1, b);
      }
      for (int a = a0; a <= a1; ++a)
        for (int b = b0; b <= b1; ++b) grid[std::size_t(b) * n + a].push_back(int(t));
    }
  }
  int cell(double x, double lo, double hi) const { return std::clamp(int((x - lo) / std::max(hi - lo, 1e-12) * n), 0, n - 1); }
  bool at(double s, double t, float& u, float& v) const {
    double best = 1e300;
    auto look = [&](const std::vector<int>& list) {
      for (int k : list) {
        const auto *a = &f.st[f.tri[k] * 2], *b = &f.st[f.tri[k + 1] * 2], *c = &f.st[f.tri[k + 2] * 2];
        double d = (double(b[0]) - a[0]) * (double(c[1]) - a[1]) - (double(c[0]) - a[0]) * (double(b[1]) - a[1]);
        if (std::abs(d) < 1e-300) continue;
        double wb = ((s - a[0]) * (double(c[1]) - a[1]) - (double(c[0]) - a[0]) * (t - a[1])) / d;
        double wc = ((double(b[0]) - a[0]) * (t - a[1]) - (s - a[0]) * (double(b[1]) - a[1])) / d;
        double wa = 1 - wb - wc;
        double out = std::max({-wa, -wb, -wc, 0.0});
        if (out >= best) continue;
        best = out;
        // Just outside the net (the face was re-meshed) the triangle is simply carried on.
        const auto *ua = &f.uv[f.tri[k] * 2], *ub = &f.uv[f.tri[k + 1] * 2], *uc = &f.uv[f.tri[k + 2] * 2];
        u = float(wa * ua[0] + wb * ub[0] + wc * uc[0]);
        v = float(wa * ua[1] + wb * ub[1] + wc * uc[1]);
        if (out <= 1e-6) return;
      }
    };
    look(grid[std::size_t(cell(t, t0, t1)) * n + cell(s, s0, s1)]);
    if (best > 1e-3)
      for (auto& g : grid) {
        look(g);
        if (best <= 1e-6) break;
      }
    return best < 1e300;
  }
};

}  // namespace

// A custom mapping by a mesh that brings texture coordinates, or by a surface looked at along the normal.
static std::vector<float> customByTriangles(const TextureMapping& m, const DisplayMesh& mesh) {
  const std::size_t n = mesh.positions.size() / 3;
  std::vector<float> out(n * 2, 0);
  meshtree::Tris all;
  std::vector<std::array<double, 2>> uv;
  if (auto poly = mesh::of(m.custom)) {
    if (poly->uv.size() != poly->v.size()) return out;
    meshtree::gather(all, *poly);
    uv = poly->uv;
  } else {
    const DisplayMesh q = tessellate(m.custom);
    const auto own = surfaceCoordinates(m.custom, q).uv;
    for (std::size_t i = 0; i < q.positions.size() / 3; ++i)
      all.v.push_back({q.positions[i * 3] + q.origin.x, q.positions[i * 3 + 1] + q.origin.y, q.positions[i * 3 + 2] + q.origin.z}), uv.push_back({own[i * 2], own[i * 2 + 1]});
    for (std::size_t i = 0; i + 2 < q.indices.size(); i += 3) all.t.push_back({int(q.indices[i]), int(q.indices[i + 1]), int(q.indices[i + 2])});
  }
  if (all.t.empty()) return out;
  const meshtree::Tree tree(all);
  auto point = [&](std::size_t i) { return Vec3{mesh.positions[i * 3] + mesh.origin.x, mesh.positions[i * 3 + 1] + mesh.origin.y, mesh.positions[i * 3 + 2] + mesh.origin.z}; };
  // At a seam a corner lies on two triangles whose coordinates are far apart. Looking from a little
  // inside the face that the corner belongs to finds the right one.
  std::vector<Vec3> in(n);
  std::vector<char> known(n, 0);
  for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
    const Vec3 mid = (point(mesh.indices[t]) + point(mesh.indices[t + 1]) + point(mesh.indices[t + 2])) / 3;
    for (std::size_t k = 0; k < 3; ++k)
      if (const std::size_t i = mesh.indices[t + k]; !known[i]) known[i] = 1, in[i] = mid;
  }
  for (std::size_t i = 0; i < n; ++i) {
    const Vec3 p = point(i), from = known[i] ? p + (in[i] - p) * 0.01 : p;
    int tri = -1;
    Vec3 at = p;
    if (m.ray) {
      const Vec3 d = Vec3{mesh.normals[i * 3], mesh.normals[i * 3 + 1], mesh.normals[i * 3 + 2]}.normalized();
      int a = -1, b = -1;
      const double f = tree.ray(from, d, -1e-9, &a), g = tree.ray(from, d * -1, -1e-9, &b);
      if (f < 1e299 || g < 1e299) tri = f <= g ? a : b, at = p + d * (f <= g ? f : -g);
    }
    if (tri < 0) {
      Vec3 q;
      const double far = tree.nearest(from, 1e300, q, &tri);
      if (tri < 0) continue;
      at = far > 0 && known[i] ? p + (q - from) : q;
    }
    const auto& t = all.t[std::size_t(tri)];
    const Vec3 a = all.v[std::size_t(t[0])], e = all.v[std::size_t(t[1])] - a, f = all.v[std::size_t(t[2])] - a, w = at - a;
    const double ee = e.dot(e), ef = e.dot(f), ff = f.dot(f), we = w.dot(e), wf = w.dot(f), det = ee * ff - ef * ef;
    if (std::abs(det) < 1e-30) continue;
    double x = (ff * we - ef * wf) / det, y = (ee * wf - ef * we) / det;
    // Carried on a hair past the triangle's sides where the corner lies there, and no further.
    x = std::clamp(x, -0.05, 1.05), y = std::clamp(y, -0.05, 1.05);
    for (int k = 0; k < 2; ++k) {
      const double u0 = uv[std::size_t(t[0])][std::size_t(k)], u1 = uv[std::size_t(t[1])][std::size_t(k)], u2 = uv[std::size_t(t[2])][std::size_t(k)];
      out[i * 2 + std::size_t(k)] = float(u0 + (u1 - u0) * x + (u2 - u0) * y);
    }
  }
  return out;
}

std::vector<float> customCoordinates(const TopoDS_Shape& s, const TextureMapping& m, const DisplayMesh& mesh) {
  const std::size_t n = mesh.positions.size() / 3;
  std::vector<float> out(n * 2, 0);
  if (m.type == MappingType::Unwrap && m.layout) {
    if (auto poly = mesh::of(s)) {
      std::vector<std::size_t> start{0};
      for (auto& f : poly->f) start.push_back(start.back() + std::size_t(f.size()));
      for (auto& f : m.layout->faces)
        for (std::size_t i = 0; i + 1 < f.st.size() && i + 1 < f.uv.size(); i += 2) {
          const std::size_t face = std::size_t(f.st[i]), corner = std::size_t(f.st[i + 1]);
          if (face >= poly->f.size() || corner >= std::size_t(poly->f[face].size()) || start[face] + corner >= n) continue;
          out[(start[face] + corner) * 2] = f.uv[i], out[(start[face] + corner) * 2 + 1] = f.uv[i + 1];
        }
      return out;
    }
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(s, TopAbs_FACE, faces);
    std::size_t at = 0;
    for (int fi = 1; fi <= faces.Extent(); ++fi) {
      TopLoc_Location loc;
      Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(TopoDS::Face(faces(fi)), loc);
      if (tri.IsNull()) continue;
      const std::size_t count = std::size_t(tri->NbNodes());
      if (at + count > n) break;
      if (std::size_t(fi) <= m.layout->faces.size() && tri->HasUVNodes()) {
        const UvFace& f = m.layout->faces[std::size_t(fi) - 1];
        // The usual case: the same mesh as when it was unwrapped.
        bool same = f.st.size() == count * 2 && f.uv.size() == count * 2;
        for (std::size_t i = 0; same && i < count; ++i) {
          gp_Pnt2d q = tri->UVNode(int(i) + 1);
          same = f.st[i * 2] == float(q.X()) && f.st[i * 2 + 1] == float(q.Y());
        }
        if (same) {
          std::copy(f.uv.begin(), f.uv.end(), out.begin() + long(at * 2));
        } else if (!f.tri.empty()) {
          NetLookup net(f);
          for (std::size_t i = 0; i < count; ++i) {
            gp_Pnt2d q = tri->UVNode(int(i) + 1);
            net.at(q.X(), q.Y(), out[(at + i) * 2], out[(at + i) * 2 + 1]);
          }
        }
      }
      at += count;
    }
    return out;
  }
  if (m.type == MappingType::Custom && !m.custom.IsNull()) {
    if (mesh::isMesh(m.custom) || m.ray) return customByTriangles(m, mesh);
    // The closest point on the custom surface, in that surface's own 0..1 coordinates.
    struct Src {
      TopoDS_Face face;
      Handle(Geom_Surface) surf;
      double u0, u1, v0, v1;
    };
    std::vector<Src> src;
    for (TopExp_Explorer e(m.custom, TopAbs_FACE); e.More(); e.Next()) {
      Src x;
      x.face = TopoDS::Face(e.Current());
      x.surf = BRep_Tool::Surface(x.face);
      if (x.surf.IsNull()) continue;
      BRepTools::UVBounds(x.face, x.u0, x.u1, x.v0, x.v1);
      src.push_back(x);
    }
    std::vector<GeomAPI_ProjectPointOnSurf> proj(src.size());
    for (std::size_t k = 0; k < src.size(); ++k)
      proj[k].Init(src[k].surf, src[k].u0, src[k].u1, src[k].v0, src[k].v1);
    for (std::size_t i = 0; i < n; ++i) {
      gp_Pnt p(mesh.positions[i * 3] + mesh.origin.x, mesh.positions[i * 3 + 1] + mesh.origin.y, mesh.positions[i * 3 + 2] + mesh.origin.z);
      double best = 1e300;
      for (std::size_t k = 0; k < src.size(); ++k) {
        double u = 0, v = 0, d = 1e300;
        proj[k].Perform(p);
        if (proj[k].NbPoints() > 0) {
          d = proj[k].LowerDistance();
          proj[k].LowerDistanceParameters(u, v);
        } else {
          // Past the edge: the closest point is on the border.
          BRepExtrema_DistShapeShape dd(BRepBuilderAPI_MakeVertex(p).Vertex(), src[k].face);
          if (!dd.IsDone() || dd.NbSolution() < 1) continue;
          d = dd.Value();
          GeomAPI_ProjectPointOnSurf q(dd.PointOnShape2(1), src[k].surf, src[k].u0, src[k].u1, src[k].v0, src[k].v1);
          if (q.NbPoints() < 1) continue;
          q.LowerDistanceParameters(u, v);
        }
        if (d >= best) continue;
        best = d;
        out[i * 2] = float((u - src[k].u0) / std::max(src[k].u1 - src[k].u0, 1e-12));
        out[i * 2 + 1] = float((v - src[k].v0) / std::max(src[k].v1 - src[k].v0, 1e-12));
      }
    }
  }
  return out;
}

std::vector<float> coordinates(const TopoDS_Shape& s, const TextureMapping& m, const DisplayMesh& mesh) {
  const std::size_t n = mesh.positions.size() / 3;
  std::vector<float> out;
  if (m.type == MappingType::Surface) out = surfaceCoordinates(s, mesh).uv;
  else if (m.type == MappingType::Custom || m.type == MappingType::Unwrap) out = customCoordinates(s, m, mesh);
  else {
    out.resize(n * 2);
    for (std::size_t i = 0; i < n; ++i) {
      Vec3 p{mesh.positions[i * 3] + mesh.origin.x, mesh.positions[i * 3 + 1] + mesh.origin.y, mesh.positions[i * 3 + 2] + mesh.origin.z};
      Vec3 t = evaluate(m, p, {mesh.normals[i * 3], mesh.normals[i * 3 + 1], mesh.normals[i * 3 + 2]});
      out[i * 2] = float(t.x), out[i * 2 + 1] = float(t.y);
    }
  }
  for (std::size_t i = 0; i < n; ++i) {
    Vec3 t = adjust(m, {out[i * 2], out[i * 2 + 1], 0});
    out[i * 2] = float(t.x), out[i * 2 + 1] = float(t.y);
  }
  return out;
}

std::shared_ptr<const UvLayout> baked(const TopoDS_Shape& s, const TextureMapping& m, const DisplayMesh& mesh) {
  const std::vector<float> uv = coordinates(s, m, mesh);
  auto out = std::make_shared<UvLayout>();
  if (auto poly = mesh::of(s)) {
    // Faces whose coordinates agree along the edge between them are one piece.
    const auto topo = mesh::topologyOf(s);
    std::vector<std::size_t> start{0};
    for (auto& f : poly->f) start.push_back(start.back() + std::size_t(f.size()));
    if (start.back() * 2 > uv.size()) return out;
    std::vector<int> piece(poly->f.size(), -1);
    auto same = [&](std::size_t a, std::size_t b) { return std::abs(uv[a * 2] - uv[b * 2]) < 1e-5f && std::abs(uv[a * 2 + 1] - uv[b * 2 + 1]) < 1e-5f; };
    for (std::size_t f0 = 0; f0 < poly->f.size(); ++f0) {
      if (piece[f0] >= 0) continue;
      UvFace u;
      u.island = int(out->faces.size());
      std::vector<int> todo{int(f0)};
      piece[f0] = u.island;
      for (std::size_t h = 0; h < todo.size(); ++h) {
        const std::size_t f = std::size_t(todo[h]);
        const auto& q = poly->f[f];
        const std::uint32_t first = std::uint32_t(u.st.size() / 2);
        for (int k = 0; k < q.size(); ++k) {
          const std::size_t c = start[f] + std::size_t(k);
          u.st.push_back(float(f)), u.st.push_back(float(k)), u.uv.push_back(uv[c * 2]), u.uv.push_back(uv[c * 2 + 1]);
          if (k >= 2)
            for (std::uint32_t x : {0u, std::uint32_t(k - 1), std::uint32_t(k)}) u.tri.push_back(first + x);
          const int e = topo->sides[f][std::size_t(k)];
          if (e < 0 || topo->edges[std::size_t(e)].uses.size() != 2) continue;
          for (auto& w : topo->edges[std::size_t(e)].uses) {
            const std::size_t g = std::size_t(w[0]);
            if (g == f || piece[g] >= 0) continue;
            const auto& r = poly->f[g];
            const std::size_t a = start[f] + std::size_t(k), b = start[f] + std::size_t((k + 1) % q.size()), x = start[g] + std::size_t(w[1]), y = start[g] + std::size_t((w[1] + 1) % r.size());
            if ((same(a, x) && same(b, y)) || (same(a, y) && same(b, x))) piece[g] = u.island, todo.push_back(int(g));
          }
        }
      }
      out->faces.push_back(std::move(u));
    }
    return out;
  }
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(s, TopAbs_FACE, faces);
  std::size_t at = 0;
  for (int fi = 1; fi <= faces.Extent(); ++fi) {
    UvFace f;
    f.island = fi - 1;
    TopLoc_Location loc;
    Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(TopoDS::Face(faces(fi)), loc);
    if (!tri.IsNull()) {
      const std::size_t count = std::size_t(tri->NbNodes());
      if (tri->HasUVNodes() && (at + count) * 2 <= uv.size()) {
        for (std::size_t i = 0; i < count; ++i) {
          const gp_Pnt2d q = tri->UVNode(int(i) + 1);
          f.st.push_back(float(q.X())), f.st.push_back(float(q.Y()));
        }
        f.uv.assign(uv.begin() + long(at * 2), uv.begin() + long((at + count) * 2));
        for (int i = 1; i <= tri->NbTriangles(); ++i) {
          int a, b, c;
          tri->Triangle(i).Get(a, b, c);
          for (int k : {a, b, c}) f.tri.push_back(std::uint32_t(k - 1));
        }
      }
      at += count;
    }
    out->faces.push_back(std::move(f));
  }
  return out;
}

namespace {
// The exact shape with the very triangles that tessellate() gave for the same thing.
TopoDS_Shape withTriangles(const Shape& s) {
  if (!s.flat()) return s.get();
  TopoDS_Shape t = s.flat()->meshed();
  if (t.IsNull()) {
    t = s.fresh();
    tessellate(t);
    return t;
  }
  if (s.Orientation() == TopAbs_REVERSED) t.Reverse();
  return t.Located(s.Location());
}
}  // namespace

SurfaceUv surfaceCoordinates(const Shape& s, const DisplayMesh& mesh) { return surfaceCoordinates(withTriangles(s), mesh); }
std::vector<float> customCoordinates(const Shape& s, const TextureMapping& m, const DisplayMesh& mesh) { return customCoordinates(withTriangles(s), m, mesh); }
std::vector<float> coordinates(const Shape& s, const TextureMapping& m, const DisplayMesh& mesh) { return coordinates(withTriangles(s), m, mesh); }
std::shared_ptr<const UvLayout> baked(const Shape& s, const TextureMapping& m, const DisplayMesh& mesh) { return baked(withTriangles(s), m, mesh); }

TopoDS_Shape asMesh(const TopoDS_Shape& s, const TextureMapping& m) {
  const DisplayMesh q = tessellate(s);
  const auto uv = coordinates(s, m, q);
  Mesh out;
  for (std::size_t i = 0; i < q.positions.size() / 3; ++i) {
    out.v.push_back({q.positions[i * 3] + q.origin.x, q.positions[i * 3 + 1] + q.origin.y, q.positions[i * 3 + 2] + q.origin.z});
    out.uv.push_back({uv[i * 2], uv[i * 2 + 1]});
  }
  for (std::size_t i = 0; i + 2 < q.indices.size(); i += 3) out.f.push_back({int(q.indices[i]), int(q.indices[i + 1]), int(q.indices[i + 2])});
  return mesh::toShape(std::move(out));
}

// ---- fitting --------------------------------------------------------------------------------------

std::vector<Vec3> shapePoints(const TopoDS_Shape& s) {
  std::vector<Vec3> out;
  if (auto m = mesh::of(s)) return m->v;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
    const TopoDS_Edge& ed = TopoDS::Edge(e.Current());
    if (BRep_Tool::Degenerated(ed)) continue;
    BRepAdaptor_Curve c(ed);
    const int k = c.GetType() == GeomAbs_Line ? 1 : 16;
    for (int i = 0; i <= k; ++i) out.push_back(occ::toVec(c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * i / k)));
  }
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
    const TopoDS_Face& f = TopoDS::Face(e.Current());
    BRepAdaptor_Surface a(f, false);
    if (a.GetType() == GeomAbs_Plane) continue;
    double u0, u1, v0, v1;
    BRepTools::UVBounds(f, u0, u1, v0, v1);
    for (int i = 0; i <= 12; ++i)
      for (int j = 0; j <= 12; ++j) out.push_back(occ::toVec(a.Value(u0 + (u1 - u0) * i / 12, v0 + (v1 - v0) * j / 12)));
  }
  return out;
}

TextureMapping fit(MappingType t, const Plane& axes, const std::vector<Vec3>& pts) {
  Vec3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300}, z = axes.normal();
  for (auto& p : pts) {
    Vec3 d = p - axes.origin, q{d.dot(axes.xAxis), d.dot(axes.yAxis), d.dot(z)};
    lo = {std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z)};
    hi = {std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z)};
  }
  TextureMapping m;
  m.type = t;
  m.frame = axes;
  if (pts.empty()) return m;
  Vec3 c = (lo + hi) * 0.5, e = hi - lo;
  m.frame.origin = axes.toWorld(c.x, c.y, c.z);
  auto some = [](double x) { return x > 1e-6 ? x : 1.0; };
  m.size = {some(e.x), some(e.y), some(e.z)};
  if (t == MappingType::Cylindrical || t == MappingType::Spherical) {
    // Round about its centre, just holding the part.
    double r2 = 0;
    for (auto& p : pts) {
      Vec3 d = p - m.frame.origin;
      double h = d.dot(z);
      r2 = std::max(r2, d.dot(d) - (t == MappingType::Cylindrical ? h * h : 0));
    }
    double d = 2 * std::sqrt(std::max(r2, 1e-6));
    m.size.x = m.size.y = d;
    if (t == MappingType::Spherical) m.size.z = d;
  }
  return m;
}

TextureMapping fit(MappingType t, const BBox& b) {
  std::vector<Vec3> p;
  if (b.valid())
    for (int i = 0; i < 8; ++i) p.push_back({i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z});
  return fit(t, Plane{}, p);
}

void setChannel(Document& doc, ObjectId id, const TextureMapping& m) {
  auto o = doc.get(id);
  if (!o) throw GeometryError("no object " + std::to_string(id));
  auto n = o->mapping ? std::make_shared<ObjectMapping>(*o->mapping) : std::make_shared<ObjectMapping>();
  auto it = std::find_if(n->channels.begin(), n->channels.end(), [&](auto& c) { return c.channel == m.channel; });
  if (it != n->channels.end()) *it = m;
  else n->channels.push_back(m);
  std::sort(n->channels.begin(), n->channels.end(), [](auto& a, auto& b) { return a.channel < b.channel; });
  Object x = *o;
  x.mapping = n;
  doc.replace(id, std::move(x));
}

bool removeChannel(Document& doc, ObjectId id, int channel) {
  auto o = doc.get(id);
  if (!o || !o->mapping || !o->mapping->channel(channel)) return false;
  auto n = std::make_shared<ObjectMapping>(*o->mapping);
  std::erase_if(n->channels, [&](auto& c) { return c.channel == channel; });
  Object x = *o;
  x.mapping = n;
  doc.replace(id, std::move(x));
  return true;
}

std::vector<Vec3> outline(const TextureMapping& m) {
  std::vector<Vec3> out;
  const Vec3 h = m.size * 0.5;
  auto at = [&](double x, double y, double z) { return m.frame.toWorld(x * h.x, y * h.y, z * h.z); };
  auto line = [&](const Vec3& a, const Vec3& b) { out.push_back(a), out.push_back(b); };
  auto ring = [&](auto f) {
    for (int i = 0; i < 48; ++i) line(f(2 * kPi * i / 48), f(2 * kPi * (i + 1) / 48));
  };
  switch (m.type) {
    case MappingType::Planar:
      line(at(-1, -1, 0), at(1, -1, 0)), line(at(1, -1, 0), at(1, 1, 0)), line(at(1, 1, 0), at(-1, 1, 0)), line(at(-1, 1, 0), at(-1, -1, 0));
      break;
    case MappingType::Box:
      for (int k : {-1, 1})
        line(at(-1, -1, k), at(1, -1, k)), line(at(1, -1, k), at(1, 1, k)), line(at(1, 1, k), at(-1, 1, k)), line(at(-1, 1, k), at(-1, -1, k));
      for (int a : {-1, 1})
        for (int b : {-1, 1}) line(at(a, b, -1), at(a, b, 1));
      break;
    case MappingType::Cylindrical:
      for (int k : {-1, 1}) ring([&](double a) { return at(std::cos(a), std::sin(a), k); });
      line(at(1, 0, -1), at(1, 0, 1));  // the seam
      line(at(-1, 0, -1), at(-1, 0, 1)), line(at(0, 1, -1), at(0, 1, 1)), line(at(0, -1, -1), at(0, -1, 1));
      break;
    case MappingType::Spherical:
      ring([&](double a) { return at(std::cos(a), std::sin(a), 0); });
      ring([&](double a) { return at(std::cos(a), 0, std::sin(a)); });
      ring([&](double a) { return at(0, std::cos(a), std::sin(a)); });
      break;
    default: break;
  }
  return out;
}

}  // namespace mapping

}  // namespace ak
