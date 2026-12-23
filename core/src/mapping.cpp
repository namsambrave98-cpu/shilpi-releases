#include <akriti/mapping.hpp>
#include <akriti/mesh.hpp>

#include "occt_util.hpp"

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
    if (auto a = findAffine(was, now)) {
      Vec3 k;
      bool mir;
      m->frame = carry(m->frame, *a, k, mir);
      if (mir) m->mirrored = !m->mirrored;
      for (auto& c : m->channels) {
        c.frame = carry(c.frame, *a, k, mir);
        c.size = {c.size.x * k.x, c.size.y * k.y, c.size.z * (mir ? -k.z : k.z)};
        if (!c.custom.IsNull()) {
          const Vec3 &x = a->x, &y = a->y, &z = a->z, &t = a->t;
          const double g = x.length();
          const bool rigid = std::abs(y.length() - g) < 1e-9 * g && std::abs(z.length() - g) < 1e-9 * g && std::abs(x.dot(y)) < 1e-9 * g * g &&
                             std::abs(y.dot(z)) < 1e-9 * g * g && std::abs(x.dot(z)) < 1e-9 * g * g;
          if (rigid) {
            gp_Trsf tr;
            tr.SetValues(x.x, y.x, z.x, t.x, x.y, y.y, z.y, t.y, x.z, y.z, z.z, t.z);
            c.custom = geom::transform({c.custom, {}}, tr).shape;
          }
        }
        if (c.layout && std::abs(k.x - 1) > 1e-9) {
          auto l = std::make_shared<UvLayout>(*c.layout);
          l->mmPerUnit *= std::cbrt(std::abs(a->det()));
          c.layout = l;
        }
      }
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

std::vector<float> customCoordinates(const TopoDS_Shape& s, const TextureMapping& m, const DisplayMesh& mesh) {
  const std::size_t n = mesh.positions.size() / 3;
  std::vector<float> out(n * 2, 0);
  if (m.type == MappingType::Unwrap && m.layout) {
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
