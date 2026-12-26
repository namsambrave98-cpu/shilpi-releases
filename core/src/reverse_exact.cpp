// Machined parts: find the planes, cylinders, cones, spheres and tori a mesh is made of, and
// cut them against each other into a solid with exact faces and edges.
//
// The mesh is first split where it folds. A piece that is one surface is taken whole; one that
// runs on smoothly from surface to surface (a fillet) is divided by growing each surface from a
// small patch. Each border between two surfaces is then not taken from the mesh but worked out:
// its points are moved onto both surfaces and the line, circle or ellipse through them is made.
#include "reverse_common.hpp"

#include "occt_util.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepOffsetAPI_MakeFilling.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepPrimAPI_MakeTorus.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <ElCLib.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <GeomAPI_PointsToBSpline.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_Circle.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Ellipse.hxx>
#include <Geom_Plane.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <ShapeBuild_ReShape.hxx>
#include <ShapeFix_Edge.hxx>
#include <ShapeFix_Face.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Standard_Failure.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax3.hxx>
#include <gp_Circ.hxx>
#include <gp_Elips.hxx>

#include <optional>
#include <set>
#include <sstream>

namespace ak::reverse {
namespace {

using Kind = Region::Kind;

Vec3 sideways(const Vec3& a) { return a.cross(std::abs(a.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}).normalized(); }

struct Prim {
  Kind kind = Region::Free;
  Vec3 o, a{0, 0, 1};
  double r = 0, r2 = 0, half = 0;
  double sign = 1;  // +1 when the mesh faces away from the axis or centre

  Vec3 radial(const Vec3& q) const {
    Vec3 x = q - a * q.dot(a);
    const double l = x.length();
    return l > 1e-12 ? x / l : sideways(a);
  }
  // signed: positive away from the axis or centre, or in front of the plane
  double distance(const Vec3& p) const {
    const Vec3 q = p - o;
    switch (kind) {
      case Region::Plane: return q.dot(a);
      case Region::Sphere: return q.length() - r;
      case Region::Cylinder: return (q - a * q.dot(a)).length() - r;
      case Region::Cone: return (q - a * q.dot(a)).length() * std::cos(half) - q.dot(a) * std::sin(half);
      case Region::Torus: return std::hypot((q - a * q.dot(a)).length() - r, q.dot(a)) - r2;
      default: return 0;
    }
  }
  Vec3 normal(const Vec3& p) const {
    const Vec3 q = p - o;
    switch (kind) {
      case Region::Plane: return a;
      case Region::Sphere: return q.normalized();
      case Region::Cylinder: return radial(q);
      case Region::Cone: return radial(q) * std::cos(half) - a * std::sin(half);
      case Region::Torus: {
        const Vec3 x = radial(q);
        return (p - (o + x * r)).normalized();
      }
      default: return {};
    }
  }
  bool revolved() const { return kind == Region::Cylinder || kind == Region::Cone || kind == Region::Torus || kind == Region::Sphere; }
};

// ---- small linear algebra ------------------------------------------------------------------------

template <int N>
bool gauss(double (&m)[N][N], double (&b)[N], int n) {
  for (int c = 0; c < n; ++c) {
    int p = c;
    for (int i = c + 1; i < n; ++i)
      if (std::abs(m[i][c]) > std::abs(m[p][c])) p = i;
    if (std::abs(m[p][c]) < 1e-14) return false;
    std::swap(b[p], b[c]);
    for (int k = 0; k < n; ++k) std::swap(m[p][k], m[c][k]);
    for (int i = c + 1; i < n; ++i) {
      const double f = m[i][c] / m[c][c];
      for (int k = c; k < n; ++k) m[i][k] -= f * m[c][k];
      b[i] -= f * b[c];
    }
  }
  for (int i = n - 1; i >= 0; --i) {
    for (int k = i + 1; k < n; ++k) b[i] -= m[i][k] * b[k];
    b[i] /= m[i][i];
  }
  return true;
}

// Circle through flat points, algebraic least squares. False when they lie on a line.
bool circle2(const std::vector<std::array<double, 2>>& p, double& cx, double& cy, double& r) {
  if (p.size() < 3) return false;
  double mx = 0, my = 0, spread = 0;
  for (auto& q : p) mx += q[0], my += q[1];
  mx /= double(p.size()), my /= double(p.size());
  for (auto& q : p) spread = std::max(spread, std::hypot(q[0] - mx, q[1] - my));
  if (spread <= 0) return false;
  double m[3][3] = {}, b[3] = {};
  for (auto& q : p) {
    const double x = (q[0] - mx) / spread, y = (q[1] - my) / spread, z = x * x + y * y;
    const double row[3] = {x, y, 1};
    for (int i = 0; i < 3; ++i) {
      for (int k = 0; k < 3; ++k) m[i][k] += row[i] * row[k];
      b[i] += row[i] * z;
    }
  }
  if (!gauss<3>(m, b, 3)) return false;
  const double a = b[0] / 2, c = b[1] / 2, rr = b[2] + a * a + c * c;
  if (rr <= 0) return false;
  cx = mx + a * spread, cy = my + c * spread, r = std::sqrt(rr) * spread;
  return r < spread * 1e4;
}

// ---- fitting -------------------------------------------------------------------------------------

struct Data {
  std::vector<Vec3> p;                // points of the region
  std::vector<int> face;
};

struct Fitting {
  const Soup& s;
  std::vector<Vec3> n;                // face normals
  std::vector<double> area;
  std::vector<Vec3> mid;              // circumcentre of each face: its normal line meets the axis exactly
  double size = 0, tol = 0;
  double flatTurn = 15, roundTurn = 15;  // degrees a face may differ from the surface it is gathered into

  Fitting(const Soup& s_, double tol_) : s(s_), tol(tol_) {
    BBox b;
    for (auto& p : s.v) b.add(p);
    size = b.diagonal();
    for (int f = 0; f < int(s.t.size()); ++f) {
      const Vec3 r = rawNormal(s, f);
      n.push_back(r.normalized()), area.push_back(r.length() / 2);
      const Vec3 A = s.v[size_t(s.t[size_t(f)][0])], B = s.v[size_t(s.t[size_t(f)][1])], C = s.v[size_t(s.t[size_t(f)][2])];
      const Vec3 a = A - C, c = B - C, x = a.cross(c);
      Vec3 m = triCentre(s, f);
      if (x.dot(x) > 0) {
        const Vec3 cc = C + (c * a.dot(a) - a * c.dot(c)).cross(x * -1.0) / (2 * x.dot(x));
        const double longest = std::max({a.length(), c.length(), (A - B).length()});
        if ((cc - m).length() < longest) m = cc;
      }
      mid.push_back(m);
    }
  }

  std::vector<Vec3> points(const std::vector<int>& faces) const {
    std::vector<int> id;
    for (int f : faces)
      for (int k : s.t[size_t(f)]) id.push_back(k);
    std::sort(id.begin(), id.end());
    id.erase(std::unique(id.begin(), id.end()), id.end());
    std::vector<Vec3> p;
    const std::size_t step = id.size() > 3000 ? id.size() / 3000 : 1;
    for (std::size_t i = 0; i < id.size(); i += step) p.push_back(s.v[size_t(id[i])]);
    return p;
  }

  std::optional<Prim> plane(const std::vector<Vec3>& p, const std::vector<int>& faces) const {
    Vec3 c;
    for (auto& q : p) c += q / double(p.size());
    Sym3 m;
    for (auto& q : p) m.add(q - c);
    Prim r;
    r.kind = Region::Plane, r.o = c, r.a = m.eigen().vector[0];
    Vec3 nn;
    for (int f : faces) nn += n[size_t(f)] * area[size_t(f)];
    if (nn.dot(r.a) < 0) r.a = -r.a;
    return r;
  }

  std::optional<Prim> sphere(const std::vector<Vec3>& p) const {
    if (p.size() < 5) return {};
    Vec3 c;
    for (auto& q : p) c += q / double(p.size());
    double spread = 0;
    for (auto& q : p) spread = std::max(spread, (q - c).length());
    if (spread <= 0) return {};
    double m[4][4] = {}, b[4] = {};
    for (auto& q : p) {
      const Vec3 d = (q - c) / spread;
      const double row[4] = {2 * d.x, 2 * d.y, 2 * d.z, 1}, z = d.dot(d);
      for (int i = 0; i < 4; ++i) {
        for (int k = 0; k < 4; ++k) m[i][k] += row[i] * row[k];
        b[i] += row[i] * z;
      }
    }
    if (!gauss<4>(m, b, 4)) return {};
    const Vec3 o{b[0], b[1], b[2]};
    const double rr = b[3] + o.dot(o);
    if (rr <= 0) return {};
    Prim s2;
    s2.kind = Region::Sphere, s2.o = c + o * spread, s2.r = std::sqrt(rr) * spread;
    return s2;
  }

  // circle of the points seen along the axis
  bool round(const std::vector<Vec3>& p, const Vec3& axis, Vec3& centre, double& radius) const {
    const Vec3 u = sideways(axis), v = axis.cross(u);
    std::vector<std::array<double, 2>> q;
    double along = 0;
    for (auto& x : p) q.push_back({x.dot(u), x.dot(v)}), along += x.dot(axis) / double(p.size());
    double cx, cy;
    if (!circle2(q, cx, cy, radius)) return false;
    centre = u * cx + v * cy + axis * along;
    return true;
  }

  std::optional<Prim> cylinder(const std::vector<Vec3>& p, const std::vector<int>& faces) const {
    Sym3 m;
    for (int f : faces) m.add(n[size_t(f)], area[size_t(f)]);
    Prim r;
    r.kind = Region::Cylinder, r.a = m.eigen().vector[0];
    if (!round(p, r.a, r.o, r.r)) return {};
    return r;
  }

  std::optional<Prim> cone(const std::vector<Vec3>& p, const std::vector<int>& faces) const {
    Vec3 mean;
    double w = 0;
    for (int f : faces) mean += n[size_t(f)] * area[size_t(f)], w += area[size_t(f)];
    if (w <= 0) return {};
    mean = mean / w;
    Sym3 spread, planes;
    for (int f : faces) spread.add(n[size_t(f)] - mean, area[size_t(f)]);
    Vec3 axis = spread.eigen().vector[0];
    // the apex is where the tangent planes meet
    Vec3 c;
    for (auto& q : p) c += q / double(p.size());
    double m[3][3] = {}, b[3] = {};
    for (int f : faces) {
      const Vec3 nn = n[size_t(f)];
      const double v[3] = {nn.x, nn.y, nn.z}, d = nn.dot(s.v[size_t(s.t[size_t(f)][0])] - c);
      for (int i = 0; i < 3; ++i) {
        for (int k = 0; k < 3; ++k) m[i][k] += area[size_t(f)] / w * v[i] * v[k];
        b[i] += area[size_t(f)] / w * v[i] * d;
      }
    }
    if (!gauss<3>(m, b, 3)) return {};
    Prim r;
    r.kind = Region::Cone, r.o = c + Vec3{b[0], b[1], b[2]};
    if ((c - r.o).dot(axis) < 0) axis = -axis;
    r.a = axis;
    double z = 0, rho = 0;
    for (auto& q : p) {
      const Vec3 d = q - r.o;
      z += d.dot(axis), rho += (d - axis * d.dot(axis)).length();
    }
    r.half = std::atan2(rho, z);
    if (r.half < 0.015 || r.half > 1.55) return {};
    return r;
  }

  // The axis of any surface of revolution: the line every normal line meets.
  bool axisOf(const std::vector<int>& faces, const Vec3& c, Vec3& point, Vec3& dir) const {
    double A[3][3] = {}, B[3][3] = {}, C[3][3] = {};
    for (int f : faces) {
      const Vec3 nn = n[size_t(f)], x = (mid[size_t(f)] - c) / std::max(size, 1e-9), pn = x.cross(nn);
      const double a[3] = {pn.x, pn.y, pn.z}, b[3] = {nn.x, nn.y, nn.z}, w = area[size_t(f)];
      for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) A[i][k] += w * a[i] * a[k], B[i][k] += w * a[i] * b[k], C[i][k] += w * b[i] * b[k];
    }
    // the moment that goes with a direction d is -C+ B' d
    Sym3 cs;
    for (int i = 0; i < 3; ++i)
      for (int k = 0; k < 3; ++k) cs.m[i][k] = C[i][k];
    const Eigen3 ce = cs.eigen();
    double inv[3][3] = {};
    for (int q = 0; q < 3; ++q) {
      if (ce.value[q] <= 1e-9 * ce.value[2]) continue;
      const double v[3] = {ce.vector[q].x, ce.vector[q].y, ce.vector[q].z};
      for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) inv[i][k] += v[i] * v[k] / ce.value[q];
    }
    double BC[3][3] = {};
    for (int i = 0; i < 3; ++i)
      for (int k = 0; k < 3; ++k)
        for (int q = 0; q < 3; ++q) BC[i][k] += B[i][q] * inv[q][k];
    Sym3 schur;
    for (int i = 0; i < 3; ++i)
      for (int k = 0; k < 3; ++k) {
        schur.m[i][k] = A[i][k];
        for (int q = 0; q < 3; ++q) schur.m[i][k] -= BC[i][q] * B[k][q];
      }
    dir = schur.eigen().vector[0];
    const double d[3] = {dir.x, dir.y, dir.z};
    double mo[3] = {};
    for (int i = 0; i < 3; ++i)
      for (int k = 0; k < 3; ++k)
        for (int q = 0; q < 3; ++q) mo[i] -= inv[i][k] * B[q][k] * d[q];
    const Vec3 moment{mo[0], mo[1], mo[2]};
    point = c + dir.cross(moment) * std::max(size, 1e-9);  // m = q x d  =>  q = d x m
    return true;
  }

  std::optional<Prim> torus(const std::vector<Vec3>& p, const std::vector<int>& faces) const {
    if (p.size() < 7) return {};
    Vec3 c;
    for (auto& q : p) c += q / double(p.size());
    Vec3 at, dir;
    if (!axisOf(faces, c, at, dir)) return {};
    return torusAbout(p, at, dir);
  }
  // The torus round a given axis: a circle in the half plane of radius and height.
  std::optional<Prim> torusAbout(const std::vector<Vec3>& p, const Vec3& at, const Vec3& dir) const {
    std::vector<std::array<double, 2>> prof;
    for (auto& q : p) {
      const Vec3 d = q - at;
      prof.push_back({(d - dir * d.dot(dir)).length(), d.dot(dir)});
    }
    double cr, cz, r;
    if (!circle2(prof, cr, cz, r) || cr <= r * 0.2) return {};
    Prim t;
    t.kind = Region::Torus, t.a = dir, t.o = at + dir * cz, t.r = cr, t.r2 = r;
    return t;
  }

  // Levenberg-Marquardt on the distances of the points.
  void refine(Prim& prim, const std::vector<Vec3>& p) const {
    if (prim.kind == Region::Plane || prim.kind == Region::Free) return;
    const int np = prim.kind == Region::Sphere ? 4 : prim.kind == Region::Cylinder ? 6 : prim.kind == Region::Cone ? 6 : 7;
    const Vec3 u = sideways(prim.a), v = prim.a.cross(u);
    auto moved = [&](const Prim& q, const double* d) {
      Prim r = q;
      r.o = q.o + Vec3{d[0], d[1], d[2]};
      if (q.kind == Region::Sphere) r.r = q.r + d[3];
      else {
        r.a = (q.a + u * d[3] + v * d[4]).normalized();
        if (q.kind == Region::Cylinder) r.r = q.r + d[5];
        else if (q.kind == Region::Cone) r.half = q.half + d[5];
        else r.r = q.r + d[5], r.r2 = q.r2 + d[6];
      }
      return r;
    };
    auto error = [&](const Prim& q) {
      double e = 0;
      for (auto& x : p) e += q.distance(x) * q.distance(x);
      return e;
    };
    double lambda = 1e-3, e = error(prim);
    const double h = std::max(size, 1.0) * 1e-7;
    for (int it = 0; it < 40; ++it) {
      double m[7][7] = {}, b[7] = {};
      Prim nudged[7];
      for (int i = 0; i < np; ++i) {
        double d[7] = {};
        d[i] = h;
        nudged[i] = moved(prim, d);
      }
      for (auto& x : p) {
        const double r0 = prim.distance(x);
        double j[7];
        for (int i = 0; i < np; ++i) j[i] = (nudged[i].distance(x) - r0) / h;
        for (int i = 0; i < np; ++i) {
          for (int k = 0; k < np; ++k) m[i][k] += j[i] * j[k];
          b[i] -= j[i] * r0;
        }
      }
      for (int i = 0; i < np; ++i) m[i][i] += lambda * (m[i][i] + 1e-6 * double(p.size()));
      if (!gauss<7>(m, b, np)) break;
      const Prim next = moved(prim, b);
      const double en = error(next);
      if (en < e) {
        const bool small = e - en < 1e-14 * e;
        prim = next, e = en, lambda *= 0.3;
        if (small) break;
      } else {
        lambda *= 10;
        if (lambda > 1e8) break;
      }
    }
  }

  struct Score {
    double rms = 1e300, far = 1e300, angle = 180;
  };
  // how far a face is from a surface: its corners, and how differently it faces
  void face(const Prim& prim, int f, double& dist, double& angle) const {
    dist = 0, angle = 0;
    for (int k : s.t[size_t(f)]) {
      dist = std::max(dist, std::abs(prim.distance(s.v[size_t(k)])));
      angle = std::max(angle, angleBetween(n[size_t(f)], prim.normal(s.v[size_t(k)]) * prim.sign));
    }
  }
  Score score(Prim& prim, const std::vector<int>& faces) const {
    double agree = 0;
    for (int f : faces) agree += area[size_t(f)] * n[size_t(f)].dot(prim.normal(mid[size_t(f)]));
    if (prim.kind != Region::Plane) prim.sign = agree < 0 ? -1 : 1;
    Score sc;
    std::vector<double> d, a;
    double sum = 0;
    const std::size_t step = faces.size() > 4000 ? faces.size() / 4000 : 1;
    for (std::size_t i = 0; i < faces.size(); i += step) {
      double x, y;
      face(prim, faces[i], x, y);
      d.push_back(x), a.push_back(y), sum += x * x;
    }
    if (d.empty()) return sc;
    std::sort(d.begin(), d.end()), std::sort(a.begin(), a.end());
    sc.rms = std::sqrt(sum / double(d.size()));
    sc.far = d[std::size_t(double(d.size() - 1) * 0.99)];
    sc.angle = a[std::size_t(double(a.size() - 1) * 0.97)];
    return sc;
  }

  bool sane(const Prim& p) const {
    switch (p.kind) {
      case Region::Plane: return true;
      case Region::Sphere:
      case Region::Cylinder: return p.r > 2 * tol && p.r < 20 * size;
      case Region::Cone: return p.half > 0.015 && p.half < 1.55;
      case Region::Torus: return p.r2 > 2 * tol && p.r > p.r2 * 0.2 && p.r < 5 * size && p.r2 < 3 * size;
      default: return false;
    }
  }
  bool passes(const Score& c) const { return c.far <= tol && c.angle <= 22; }

  std::optional<Prim> one(Kind kind, const std::vector<Vec3>& p, const std::vector<int>& faces, Score& sc) const {
    std::optional<Prim> r;
    switch (kind) {
      case Region::Plane: r = plane(p, faces); break;
      case Region::Cylinder: r = cylinder(p, faces); break;
      case Region::Sphere: r = sphere(p); break;
      case Region::Cone: r = cone(p, faces); break;
      case Region::Torus: r = torus(p, faces); break;
      default: break;
    }
    if (!r) return {};
    refine(*r, p);
    if (!sane(*r)) return {};
    sc = score(*r, faces);
    if (!passes(sc)) return {};
    return r;
  }

  // A rounding round a hole or a boss shares its axis: much surer than finding the axis anew.
  std::optional<Prim> coaxial(const Prim& with, const std::vector<Vec3>& p, const std::vector<int>& faces, Score& sc) const {
    auto r = torusAbout(p, with.o, with.a);
    if (!r || !sane(*r)) return {};
    sc = score(*r, faces);
    if (!passes(sc)) return {};
    return r;
  }

  // The simplest surface that the faces lie on, if any.
  std::optional<Prim> best(const std::vector<int>& faces) const {
    const auto p = points(faces);
    std::optional<Prim> pick;
    Score at;
    for (Kind k : {Region::Plane, Region::Cylinder, Region::Sphere, Region::Cone, Region::Torus}) {
      Score sc;
      auto r = one(k, p, faces, sc);
      if (r && (!pick || sc.rms < at.rms * 0.3 - tol * 1e-3)) pick = r, at = sc;
      if (pick && at.rms < tol * 0.02) break;
    }
    return pick;
  }
};

// ---- dividing the mesh ----------------------------------------------------------------------------

struct Parts {
  Soup s;
  std::vector<int> of;                // region of each face
  std::vector<Prim> prim;             // of each region
};

struct Divider {
  Fitting& fit;
  const Soup& s;
  Edges e;
  double fold;

  Divider(Fitting& f, double fold_) : fit(f), s(f.s), e(f.s), fold(fold_) {}

  std::vector<int> around(int f) const {
    std::vector<int> r;
    for (int k = 0; k < 3; ++k) {
      const int g = e.other(s.t[size_t(f)][size_t(k)], s.t[size_t(f)][size_t((k + 1) % 3)], f);
      if (g >= 0) r.push_back(g);
    }
    return r;
  }
  bool smoothAcross(int f, int g) const { return angleBetween(fit.n[size_t(f)], fit.n[size_t(g)]) <= fold; }

  std::vector<std::vector<int>> smoothPieces() const {
    std::vector<char> seen(s.t.size(), 0);
    std::vector<std::vector<int>> out;
    for (int f = 0; f < int(s.t.size()); ++f) {
      if (seen[size_t(f)]) continue;
      std::vector<int> piece{f};
      seen[size_t(f)] = 1;
      for (std::size_t i = 0; i < piece.size(); ++i)
        for (int g : around(piece[i]))
          if (!seen[size_t(g)] && smoothAcross(piece[i], g)) seen[size_t(g)] = 1, piece.push_back(g);
      out.push_back(std::move(piece));
    }
    return out;
  }

  // every face that hangs on to `from` and lies on the surface
  std::vector<int> grow(const Prim& prim, const std::vector<int>& from, const std::vector<char>& free_) const {
    std::vector<int> out = from;
    std::vector<char> in(s.t.size(), 0);
    for (int f : out) in[size_t(f)] = 1;
    for (std::size_t i = 0; i < out.size(); ++i)
      for (int g : around(out[i])) {
        if (in[size_t(g)] || !free_[size_t(g)] || !smoothAcross(out[i], g)) continue;
        double d, a;
        fit.face(prim, g, d, a);
        if (d > fit.tol || a > (prim.kind == Region::Plane ? fit.flatTurn : fit.roundTurn)) continue;
        in[size_t(g)] = 1, out.push_back(g);
      }
    return out;
  }

  // Flat faces of a tessellated model stand out: exactly flat, and far larger than the strips of
  // the rounded faces that run into them. They are taken first.
  void takeFlats(const std::vector<int>& piece, std::vector<int>& of, std::vector<Prim>& prims, std::vector<char>& free_) const {
    std::map<int, int> local;
    for (int i = 0; i < int(piece.size()); ++i) local[piece[size_t(i)]] = i;
    Sets flat(int(piece.size()));
    for (int f : piece)
      for (int g : around(f))
        if (local.count(g) && angleBetween(fit.n[size_t(f)], fit.n[size_t(g)]) < 0.3) flat.join(local[f], local[g]);
    std::map<int, std::vector<int>> groups;
    std::map<int, double> area, beside;
    for (int f : piece) groups[flat.find(local[f])].push_back(f), area[flat.find(local[f])] += fit.area[size_t(f)];
    for (int f : piece)
      for (int g : around(f)) {
        if (!local.count(g) || !smoothAcross(f, g)) continue;
        const int a = flat.find(local[f]), b = flat.find(local[g]);
        if (a != b) beside[a] = std::max(beside[a], area[b]);
      }
    for (auto& [id, faces] : groups) {
      if (faces.size() < 2 || area[id] < 3 * beside[id]) continue;
      Fitting::Score sc;
      auto r = fit.one(Region::Plane, fit.points(faces), faces, sc);
      if (!r) continue;
      for (int f : faces) of[size_t(f)] = int(prims.size()), free_[size_t(f)] = 0;
      prims.push_back(*r);
    }
  }

  // Divide a smooth piece that is more than one surface.
  void divide(const std::vector<int>& piece, std::vector<int>& of, std::vector<Prim>& prims) const {
    std::vector<char> free_(s.t.size(), 0);
    for (int f : piece) free_[size_t(f)] = 1;
    takeFlats(piece, of, prims, free_);
    // start where the piece is smoothest, on the largest faces
    std::vector<std::pair<std::pair<int, double>, int>> order;
    for (int f : piece) {
      double bend = 0;
      for (int g : around(f))
        if (free_[size_t(g)]) bend = std::max(bend, angleBetween(fit.n[size_t(f)], fit.n[size_t(g)]));
      order.push_back({{int(bend / 2), -fit.area[size_t(f)]}, f});
    }
    std::sort(order.begin(), order.end());
    int misses = 0;
    for (auto& [key, seed] : order) {
      if (!free_[size_t(seed)] || misses > 300) continue;
      std::optional<Prim> pick;
      std::vector<int> got;
      double gotArea = 0;
      for (std::size_t want : {std::size_t(200), std::size_t(60), std::size_t(16), std::size_t(5)}) {
        std::vector<int> patch{seed};
        std::set<int> in{seed};
        for (std::size_t i = 0; i < patch.size() && patch.size() < want; ++i)
          for (int g : around(patch[i]))
            if (free_[size_t(g)] && smoothAcross(patch[i], g) && in.insert(g).second) patch.push_back(g);
        if (patch.size() < 2) break;
        const auto p = fit.points(patch);
        std::vector<Prim> axes;
        for (auto& q : prims)
          if (q.kind == Region::Cylinder || q.kind == Region::Cone) axes.push_back(q);
        const auto take = [&](Prim now, Kind k, Fitting::Score sc, bool fixedAxis) {
          std::vector<int> all = grow(now, patch, free_);
          for (int round = 0; round < 6; ++round) {  // fit again on what was gathered, and gather again
            auto better = fixedAxis ? fit.coaxial(now, fit.points(all), all, sc) : fit.one(k, fit.points(all), all, sc);
            if (!better) break;
            auto more = grow(*better, all.size() > patch.size() * 2 ? patch : all, free_);
            if (more.size() <= all.size()) {
              now = *better;
              break;
            }
            now = *better, all = std::move(more);
          }
          double area = 0;
          for (int f : all) area += fit.area[size_t(f)];
          const double need = k == Region::Plane || k == Region::Cylinder ? 1.03 : 1.2;
          if (area > gotArea * need) pick = now, got = std::move(all), gotArea = area;
        };
        for (Kind k : {Region::Plane, Region::Cylinder, Region::Sphere, Region::Cone, Region::Torus}) {
          Fitting::Score sc;
          if (auto r = fit.one(k, p, patch, sc)) take(*r, k, sc, false);
        }
        for (auto& axis : axes) {
          Fitting::Score sc;
          if (auto r = fit.coaxial(axis, p, patch, sc)) take(*r, Region::Torus, sc, true);
        }
        if (pick) break;
      }
      // a handful of faces lies on some ball or ring whatever they are: not enough to go by
      if (!pick || got.size() < 2 || (pick->kind != Region::Plane && got.size() < 8)) {
        ++misses;
        continue;
      }
      const int id = int(prims.size());
      prims.push_back(*pick);
      for (int f : got) of[size_t(f)] = id, free_[size_t(f)] = 0;
    }
  }

  Parts run() {
    Parts out;
    out.s = s;
    out.of.assign(s.t.size(), -1);
    for (auto& piece : smoothPieces()) {
      if (auto p = fit.best(piece)) {
        for (int f : piece) out.of[size_t(f)] = int(out.prim.size());
        out.prim.push_back(*p);
      } else {
        divide(piece, out.of, out.prim);
      }
    }
    // Faces left over go to a neighbouring surface they nearly lie on.
    for (int pass = 0; pass < 8; ++pass) {
      bool any = false;
      for (int f = 0; f < int(s.t.size()); ++f) {
        if (out.of[size_t(f)] >= 0) continue;
        double best = 1e300;
        int to = -1;
        for (int g : around(f)) {
          const int r = out.of[size_t(g)];
          if (r < 0 || out.prim[size_t(r)].kind == Region::Free) continue;
          double d, a;
          fit.face(out.prim[size_t(r)], f, d, a);
          const double turn = out.prim[size_t(r)].kind == Region::Plane ? fit.flatTurn * 1.5 : fit.roundTurn * 2;
          if (d <= 1.5 * fit.tol && a <= turn && d / fit.tol + a / 10 < best) best = d / fit.tol + a / 10, to = r;
        }
        if (to >= 0) out.of[size_t(f)] = to, any = true;
      }
      if (!any) break;
    }
    // Borders between smooth neighbours settle where each face fits best.
    for (int pass = 0; pass < 10; ++pass) {
      bool any = false;
      for (int f = 0; f < int(s.t.size()); ++f) {
        const int r = out.of[size_t(f)];
        if (r < 0) continue;
        double d, a;
        fit.face(out.prim[size_t(r)], f, d, a);
        double best = d / fit.tol + a / 10;
        int to = r, same = 0;
        for (int g : around(f)) {
          const int q = out.of[size_t(g)];
          if (q == r) ++same;
          if (q < 0 || q == r || !smoothAcross(f, g) || out.prim[size_t(q)].kind == Region::Free) continue;
          double d2, a2;
          fit.face(out.prim[size_t(q)], f, d2, a2);
          if (d2 <= fit.tol && d2 / fit.tol + a2 / 10 < best - 0.05) best = d2 / fit.tol + a2 / 10, to = q;
        }
        if (to != r && same <= 2) out.of[size_t(f)] = to, any = true;
      }
      if (!any) break;
    }
    // What is still left becomes freeform regions.
    for (int f = 0; f < int(s.t.size()); ++f) {
      if (out.of[size_t(f)] >= 0) continue;
      const int id = int(out.prim.size());
      out.prim.push_back({});
      std::vector<int> list{f};
      out.of[size_t(f)] = id;
      for (std::size_t i = 0; i < list.size(); ++i)
        for (int g : around(list[i]))
          if (out.of[size_t(g)] < 0 && smoothAcross(list[i], g)) out.of[size_t(g)] = id, list.push_back(g);
    }
    absorb(out);
    merge(out);
    absorb(out);  // once more for scraps that only now stand alone
    merge(out);
    return out;
  }

  // Slivers that were left out for the way they face, but whose points lie on the surface next to
  // them (round the pole of a ball, say), belong to it.
  void absorb(Parts& p) const {
    std::vector<std::vector<int>> faces(p.prim.size());
    std::vector<double> area(p.prim.size(), 0);
    for (int f = 0; f < int(s.t.size()); ++f) faces[size_t(p.of[size_t(f)])].push_back(f), area[size_t(p.of[size_t(f)])] += fit.area[size_t(f)];
    for (std::size_t r = 0; r < p.prim.size(); ++r) {
      if (faces[r].empty()) continue;
      std::set<int> next;
      for (int f : faces[r])
        for (int g : around(f))
          if (p.of[size_t(g)] != int(r) && smoothAcross(f, g)) next.insert(p.of[size_t(g)]);
      for (int q : next) {
        if (p.prim[size_t(q)].kind == Region::Free || area[r] > 0.08 * area[size_t(q)]) continue;
        bool on = true;
        for (int f : faces[r]) {
          for (int k : s.t[size_t(f)]) on &= std::abs(p.prim[size_t(q)].distance(s.v[size_t(k)])) <= fit.tol * 1.2;
          on &= std::abs(p.prim[size_t(q)].distance(triCentre(s, f))) <= fit.tol * 1.5;
        }
        if (!on) continue;
        for (int f : faces[r]) p.of[size_t(f)] = q;
        faces[size_t(q)].insert(faces[size_t(q)].end(), faces[r].begin(), faces[r].end());
        area[size_t(q)] += area[r];
        faces[r].clear();
        break;
      }
    }
  }

  // Neighbours on one and the same surface become one region; every region is one connected piece.
  void merge(Parts& p) const {
    const int n = int(p.prim.size());
    std::vector<std::vector<int>> faces{size_t(n)};
    for (int f = 0; f < int(s.t.size()); ++f) faces[size_t(p.of[size_t(f)])].push_back(f);
    Sets sets(n);
    std::set<std::pair<int, int>> pairs;
    for (auto& [key, use] : e.at)
      if (use.size() == 2 && p.of[size_t(use[0])] != p.of[size_t(use[1])] && smoothAcross(use[0], use[1]))
        pairs.insert(std::minmax(p.of[size_t(use[0])], p.of[size_t(use[1])]));
    for (auto [a, b] : pairs) {
      const int x = sets.find(a), y = sets.find(b);
      if (x == y || p.prim[size_t(x)].kind != p.prim[size_t(y)].kind || p.prim[size_t(x)].kind == Region::Free) continue;
      std::vector<int> both = faces[size_t(x)];
      both.insert(both.end(), faces[size_t(y)].begin(), faces[size_t(y)].end());
      Fitting::Score sc;
      if (auto r = fit.one(p.prim[size_t(x)].kind, fit.points(both), both, sc)) {
        sets.join(x, y);
        const int k = sets.find(x);
        p.prim[size_t(k)] = *r, faces[size_t(k)] = std::move(both);
      }
    }
    // renumber by connected pieces
    std::vector<int> of(s.t.size(), -1);
    std::vector<Prim> prim;
    for (int f = 0; f < int(s.t.size()); ++f) {
      if (of[size_t(f)] >= 0) continue;
      const int r = sets.find(p.of[size_t(f)]), id = int(prim.size());
      prim.push_back(p.prim[size_t(r)]);
      std::vector<int> list{f};
      of[size_t(f)] = id;
      for (std::size_t i = 0; i < list.size(); ++i)
        for (int g : around(list[i]))
          if (of[size_t(g)] < 0 && sets.find(p.of[size_t(g)]) == r) of[size_t(g)] = id, list.push_back(g);
    }
    p.of = std::move(of), p.prim = std::move(prim);
  }
};

// Directions that nearly agree with an axis or with each other are made the same, and a round
// surface that all but touches a flat one is made to touch it.
void square(Parts& p, const Fitting& fit, double angle) {
  const double c = std::cos(angle * kPi / 180);
  std::vector<std::vector<int>> faces(p.prim.size());
  for (int f = 0; f < int(p.of.size()); ++f) faces[size_t(p.of[size_t(f)])].push_back(f);
  std::vector<int> order(p.prim.size());
  std::iota(order.begin(), order.end(), 0);
  std::vector<double> area(p.prim.size(), 0);
  for (std::size_t r = 0; r < p.prim.size(); ++r)
    for (int f : faces[r]) area[r] += fit.area[size_t(f)];
  std::sort(order.begin(), order.end(), [&](int a, int b) { return area[size_t(a)] > area[size_t(b)]; });
  // A flat face is judged by the faces that are truly flat with it, not by strays at its edges.
  for (std::size_t r = 0; r < p.prim.size(); ++r) {
    Prim& q = p.prim[r];
    if (q.kind != Region::Plane) continue;
    for (int pass = 0; pass < 2; ++pass) {
      Vec3 nn;
      double with = 0;
      std::vector<int> flat;
      for (int f : faces[r])
        if (angleBetween(fit.n[size_t(f)], q.a) < (pass == 0 ? 2.0 : 0.5)) nn += fit.n[size_t(f)] * fit.area[size_t(f)], with += fit.area[size_t(f)], flat.push_back(f);
      if (with < 0.5 * area[r] || nn.length() <= 0) break;
      const auto pts = fit.points(flat);
      q.a = nn.normalized();
      std::vector<double> d;
      for (auto& x : pts) d.push_back((x - q.o).dot(q.a));
      std::nth_element(d.begin(), d.begin() + std::ptrdiff_t(d.size() / 2), d.end());
      q.o += q.a * d[d.size() / 2];
    }
  }
  std::vector<Vec3> ways{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  for (int r : order) {
    Prim& q = p.prim[size_t(r)];
    if (q.kind == Region::Free || q.kind == Region::Sphere) continue;
    bool found = false;
    for (auto& w : ways)
      if (std::abs(q.a.dot(w)) >= c) {
        Prim t = q;
        t.a = w * (q.a.dot(w) < 0 ? -1 : 1);
        const auto pts = fit.points(faces[size_t(r)]);
        if (t.kind == Region::Plane) {
          std::vector<double> d;  // the middle one: strays at the edge of the face do not shift it
          for (auto& x : pts) d.push_back((x - q.o).dot(t.a));
          std::nth_element(d.begin(), d.begin() + std::ptrdiff_t(d.size() / 2), d.end());
          t.o = q.o + t.a * d[d.size() / 2];
        } else if (t.kind == Region::Cylinder) {
          if (!fit.round(pts, t.a, t.o, t.r)) break;
        } else if (t.kind == Region::Torus) {
          std::vector<std::array<double, 2>> prof;
          for (auto& x : pts) {
            const Vec3 d = x - q.o;
            prof.push_back({(d - t.a * d.dot(t.a)).length(), d.dot(t.a)});
          }
          double cr, cz, rr;
          if (!circle2(prof, cr, cz, rr)) break;
          t.r = cr, t.r2 = rr, t.o = q.o + t.a * cz;
        }
        const auto sc = fit.score(t, faces[size_t(r)]);
        if (sc.far <= fit.tol) q = t, found = true;
        break;
      }
    if (!found) ways.push_back(q.a);
  }
  // Surfaces that all but touch are made to touch exactly: a rounding runs into its faces.
  const double near = fit.tol * 3;
  for (auto& q : p.prim) {
    if (q.kind != Region::Cylinder) continue;
    for (auto& pl : p.prim)
      if (pl.kind == Region::Plane && std::abs(pl.a.dot(q.a)) < 0.01) {
        const double d = std::abs(pl.distance(q.o));
        if (std::abs(d - q.r) < near) q.r = d;
      }
  }
  for (auto& q : p.prim) {
    if (q.kind == Region::Sphere) {
      for (auto& cy : p.prim) {
        if (cy.kind != Region::Cylinder) continue;
        const Vec3 off = (q.o - cy.o) - cy.a * (q.o - cy.o).dot(cy.a);
        if (std::abs(q.r - cy.r) < near && off.length() < near) q.o -= off, q.r = cy.r;
      }
    } else if (q.kind == Region::Torus) {
      for (auto& cy : p.prim) {
        if (cy.kind != Region::Cylinder || std::abs(cy.a.dot(q.a)) < c) continue;
        const Vec3 off = (q.o - cy.o) - cy.a * (q.o - cy.o).dot(cy.a);
        if (off.length() >= near) continue;
        if (std::abs(q.r + q.r2 - cy.r) < near) q.o -= off, q.r = cy.r - q.r2;
        else if (std::abs(q.r - q.r2 - cy.r) < near) q.o -= off, q.r = cy.r + q.r2;
      }
      for (auto& pl : p.prim)
        if (pl.kind == Region::Plane && std::abs(pl.a.dot(q.a)) >= c) {
          const double d = std::abs(pl.distance(q.o));
          if (std::abs(d - q.r2) < near) q.r2 = d;
        }
    }
  }
}

// ---- borders -------------------------------------------------------------------------------------

struct Constraint {
  enum { Surface, Height, Radial } what = Surface;
  const Prim* prim = nullptr;
  Vec3 o, a;
  double r = 0;
  double value(const Vec3& p, Vec3& grad) const {
    if (what == Surface) {
      grad = prim->normal(p);
      return prim->distance(p);
    }
    const Vec3 q = p - o;
    if (what == Height) {
      grad = a;
      return q.dot(a);
    }
    const Vec3 x = q - a * q.dot(a);
    grad = x.normalized();
    return x.length() - r;
  }
};

// Where two surfaces only touch, their normals agree and moving onto both is no good way to
// find the border; the line or circle of touching is worked out instead.
bool touching(const Prim& x, const Prim& y, double tol, std::vector<Constraint>& out) {
  const Prim* a = &x;
  const Prim* b = &y;
  if (b->kind == Region::Plane) std::swap(a, b);
  auto same = [](const Vec3& u, const Vec3& v) { return std::abs(u.dot(v)) > 0.9999; };
  auto line = [&](const Vec3& through, const Vec3& dir) {
    const Vec3 u = sideways(dir), v = dir.cross(u);
    out.push_back({Constraint::Height, nullptr, through, u, 0});
    out.push_back({Constraint::Height, nullptr, through, v, 0});
  };
  auto ring = [&](const Vec3& centre, const Vec3& axis, double radius) {
    out.push_back({Constraint::Height, nullptr, centre, axis, 0});
    out.push_back({Constraint::Radial, nullptr, centre, axis, radius});
  };
  if (a->kind == Region::Plane) {
    if (b->kind == Region::Cylinder && std::abs(a->a.dot(b->a)) < 0.01 && std::abs(std::abs(a->distance(b->o)) - b->r) < tol) {
      line(b->o - a->a * a->distance(b->o), b->a);
      return true;
    }
    if (b->kind == Region::Torus && same(a->a, b->a) && std::abs(std::abs(a->distance(b->o)) - b->r2) < tol) {
      ring(b->o - a->a * a->distance(b->o), b->a, b->r);
      return true;
    }
    return false;
  }
  if (b->kind == Region::Plane) return false;
  if (a->kind != Region::Cylinder && b->kind == Region::Cylinder) std::swap(a, b);
  if (a->kind == Region::Cylinder && b->kind == Region::Torus && same(a->a, b->a) && ((b->o - a->o) - a->a * (b->o - a->o).dot(a->a)).length() < tol) {
    if (std::abs(a->r - (b->r + b->r2)) < tol || std::abs(a->r - (b->r - b->r2)) < tol) {
      ring(b->o, b->a, a->r);
      return true;
    }
  }
  if (a->kind == Region::Cylinder && b->kind == Region::Sphere && std::abs(a->r - b->r) < tol && ((b->o - a->o) - a->a * (b->o - a->o).dot(a->a)).length() < tol) {
    ring(b->o, a->a, a->r);
    return true;
  }
  if (a->kind == Region::Cylinder && b->kind == Region::Cylinder && same(a->a, b->a)) {
    const Vec3 d = (b->o - a->o) - a->a * (b->o - a->o).dot(a->a);
    const double gap = d.length();
    if (gap > tol && (std::abs(gap - a->r - b->r) < tol || std::abs(gap - std::abs(a->r - b->r)) < tol)) {
      line(a->o + d.normalized() * (std::abs(gap - a->r - b->r) < tol || a->r > b->r ? a->r : -a->r), a->a);
      return true;
    }
  }
  return false;
}

// The nearest point to p on everything given (damped Gauss-Newton, smallest step).
Vec3 onto(Vec3 p, const std::vector<Constraint>& c) {
  if (c.empty()) return p;
  for (int it = 0; it < 60; ++it) {
    double m[3][3] = {}, b[3] = {}, worst = 0;
    for (auto& k : c) {
      Vec3 g;
      const double r = k.value(p, g);
      worst = std::max(worst, std::abs(r));
      const double v[3] = {g.x, g.y, g.z};
      for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) m[i][j] += v[i] * v[j];
        b[i] -= v[i] * r;
      }
    }
    if (worst < 1e-10) break;
    for (int i = 0; i < 3; ++i) m[i][i] += 1e-7;
    if (!gauss<3>(m, b, 3)) break;
    Vec3 d{b[0], b[1], b[2]};
    p += d;
    if (d.length() < 1e-11) break;
  }
  return p;
}

struct Chain {
  std::vector<int> v;                 // mesh points, in order
  int left = -1, right = -1;          // regions; left is the one that runs forward along it
  TopoDS_Edge edge;
};

struct Builder {
  Parts& p;
  const Fitting& fit;
  Edges e;
  std::vector<Chain> chains;
  std::vector<Vec3> at;               // mesh points as moved onto the surfaces
  std::vector<std::vector<int>> regionsAt;
  std::map<std::pair<int, int>, std::pair<int, bool>> where;  // directed mesh edge -> chain, forward
  std::map<int, TopoDS_Vertex> vertex;
  std::map<int, int> same;            // ends of borders too short to be edges: one point
  std::set<int> gone;                 // those borders
  std::vector<std::string> notes;
  int end(int v) const {
    for (auto it = same.find(v); it != same.end(); it = same.find(v)) v = it->second;
    return v;
  }

  // Where several surfaces should meet in one point the mesh often has two or three, a hair apart.
  void collapse(double shortest) {
    std::vector<int> moved;
    for (int i = 0; i < int(chains.size()); ++i) {
      const auto& v = chains[size_t(i)].v;
      double length = 0;
      for (std::size_t k = 0; k + 1 < v.size(); ++k) length += (at[size_t(v[k + 1])] - at[size_t(v[k])]).length();
      if (length >= shortest) continue;
      gone.insert(i);
      const int a = end(v.front()), b = end(v.back());
      if (a == b) continue;
      same[b] = a;
      for (int r : regionsAt[size_t(b)])
        if (std::find(regionsAt[size_t(a)].begin(), regionsAt[size_t(a)].end(), r) == regionsAt[size_t(a)].end()) regionsAt[size_t(a)].push_back(r);
      at[size_t(a)] = (at[size_t(a)] + at[size_t(b)]) * 0.5;
      moved.push_back(a);
    }
    for (int v : moved)
      if (end(v) == v) at[size_t(v)] = onto(at[size_t(v)], constraints(regionsAt[size_t(v)]));
    for (auto& [from, to] : same) at[size_t(from)] = at[size_t(end(from))];
  }

  Builder(Parts& p_, const Fitting& f) : p(p_), fit(f), e(p_.s) {}

  std::vector<Constraint> constraints(const std::vector<int>& regions) const {
    std::vector<Constraint> c;
    std::vector<char> covered(regions.size(), 0);
    for (std::size_t i = 0; i < regions.size(); ++i)
      for (std::size_t j = i + 1; j < regions.size(); ++j) {
        const Prim &a = p.prim[size_t(regions[i])], &b = p.prim[size_t(regions[j])];
        if (a.kind == Region::Free || b.kind == Region::Free) continue;
        if (touching(a, b, fit.tol * 2, c)) {
          // the curved one of the two is fully said by the touching line; the flat one too
          covered[i] = covered[j] = 1;
        }
      }
    for (std::size_t i = 0; i < regions.size(); ++i) {
      const Prim& a = p.prim[size_t(regions[i])];
      if (a.kind == Region::Free || covered[i]) continue;
      c.push_back({Constraint::Surface, &a, {}, {}, 0});
    }
    return c;
  }

  void borders() {
    const Soup& s = p.s;
    at = s.v;
    std::map<int, std::vector<int>> nb;  // point -> points joined to it by a border edge
    std::map<std::uint64_t, std::pair<int, int>> sides;  // border edge -> left, right
    std::map<std::uint64_t, std::pair<int, int>> dir;
    for (int f = 0; f < int(s.t.size()); ++f)
      for (int k = 0; k < 3; ++k) {
        const int a = s.t[size_t(f)][size_t(k)], b = s.t[size_t(f)][size_t((k + 1) % 3)];
        const int g = e.other(a, b, f);
        const int r = p.of[size_t(f)], q = g < 0 ? -1 : p.of[size_t(g)];
        if (r == q) continue;
        const auto key = edgeKey(a, b);
        if (sides.count(key)) continue;
        sides[key] = {r, q}, dir[key] = {a, b};
        nb[a].push_back(b), nb[b].push_back(a);
      }
    auto pairOf = [&](int a, int b) {
      auto [r, q] = sides[edgeKey(a, b)];
      return std::minmax({r, q});  // by value: r and q end with this function
    };
    auto apex = [&](int v) {
      auto [r, q] = sides[edgeKey(v, nb[v][0])];
      for (int k : {r, q})
        if (k >= 0 && p.prim[size_t(k)].kind == Region::Cone && (p.s.v[size_t(v)] - p.prim[size_t(k)].o).length() < fit.tol * 2) return true;
      return false;
    };
    auto junction = [&](int v) { return nb[v].size() != 2 || pairOf(v, nb[v][0]) != pairOf(v, nb[v][1]) || apex(v); };
    std::set<std::uint64_t> used;
    auto walk = [&](int from, int to) {
      std::vector<int> line{from, to};
      used.insert(edgeKey(from, to));
      while (!junction(line.back()) && line.back() != line.front()) {
        const int v = line.back(), prev = line[line.size() - 2];
        const int next = nb[v][0] == prev ? nb[v][1] : nb[v][0];
        if (!used.insert(edgeKey(v, next)).second) break;
        line.push_back(next);
      }
      return line;
    };
    std::vector<std::vector<int>> lines;
    for (auto& [v, list] : nb)
      if (junction(v))
        for (int w : list)
          if (!used.count(edgeKey(v, w))) lines.push_back(walk(v, w));
    for (auto& [v, list] : nb)
      for (int w : list)
        if (!used.count(edgeKey(v, w))) lines.push_back(walk(v, w));
    for (auto& l : lines) {
      // a ring is cut in two, so that every edge has two ends
      if (l.front() == l.back() && l.size() > 3) {
        const std::size_t half = l.size() / 2;
        add({l.begin(), l.begin() + std::ptrdiff_t(half) + 1}, sides, dir);
        add({l.begin() + std::ptrdiff_t(half), l.end()}, sides, dir);
      } else {
        add(l, sides, dir);
      }
    }
    regionsAt.assign(s.v.size(), {});
    for (auto& c : chains)
      for (int v : c.v)
        for (int r : {c.left, c.right})
          if (r >= 0 && std::find(regionsAt[size_t(v)].begin(), regionsAt[size_t(v)].end(), r) == regionsAt[size_t(v)].end()) regionsAt[size_t(v)].push_back(r);
    for (auto& c : chains)
      for (int v : c.v) at[size_t(v)] = onto(p.s.v[size_t(v)], constraints(regionsAt[size_t(v)]));
  }

  void add(std::vector<int> v, std::map<std::uint64_t, std::pair<int, int>>& sides, std::map<std::uint64_t, std::pair<int, int>>& dir) {
    Chain c;
    c.v = std::move(v);
    const auto key = edgeKey(c.v[0], c.v[1]);
    const auto [r, q] = sides[key];
    const bool forward = dir[key].first == c.v[0];
    c.left = forward ? r : q, c.right = forward ? q : r;
    for (std::size_t i = 0; i + 1 < c.v.size(); ++i) {
      where[{c.v[i], c.v[i + 1]}] = {int(chains.size()), true};
      where[{c.v[i + 1], c.v[i]}] = {int(chains.size()), false};
    }
    chains.push_back(std::move(c));
  }

  TopoDS_Vertex vert(int v) {
    v = end(v);
    auto it = vertex.find(v);
    if (it != vertex.end()) return it->second;
    BRep_Builder b;
    TopoDS_Vertex x;
    b.MakeVertex(x, occ::P(at[size_t(v)]), 1e-7);
    vertex[v] = x;
    return x;
  }

  TopoDS_Edge finish(Handle(Geom_Curve) curve, double t0, double t1, int a, int b) {
    BRep_Builder bb;
    TopoDS_Edge ed;
    TopoDS_Vertex va = vert(a), vb = vert(b);
    const double ga = curve->Value(t0).Distance(occ::P(at[size_t(a)])), gb = curve->Value(t1).Distance(occ::P(at[size_t(b)]));
    bb.UpdateVertex(va, std::max(BRep_Tool::Tolerance(va), ga * 1.01 + 1e-7));
    bb.UpdateVertex(vb, std::max(BRep_Tool::Tolerance(vb), gb * 1.01 + 1e-7));
    bb.MakeEdge(ed, curve, 1e-7);
    bb.Add(ed, va.Oriented(TopAbs_FORWARD));
    bb.Add(ed, vb.Oriented(TopAbs_REVERSED));
    bb.Range(ed, t0, t1);
    return ed;
  }

  // The border's curve: a line, a circle or an ellipse where it is one, else a spline.
  void curve(Chain& c) {
    std::vector<int> regions;
    for (int r : {c.left, c.right})
      if (r >= 0) regions.push_back(r);
    const auto on = constraints(regions);
    std::vector<Vec3> q{at[size_t(c.v.front())]};
    for (std::size_t i = 0; i + 1 < c.v.size(); ++i) {
      const Vec3 a = p.s.v[size_t(c.v[i])], b = p.s.v[size_t(c.v[i + 1])];
      q.push_back(onto((a + b) * 0.5, on));
      q.push_back(i + 2 == c.v.size() ? at[size_t(c.v.back())] : onto(b, on));
    }
    const Vec3 p0 = q.front(), p1 = q.back(), pm = q[q.size() / 2];
    const int va = c.v.front(), vb = c.v.back();
    const double loose = std::max(fit.tol * 0.25, 1e-7);
    // a line
    const Vec3 d = p1 - p0;
    if (d.length() > 1e-9) {
      bool straight = true;
      for (auto& x : q) straight &= (x - p0).cross(d).length() / d.length() <= loose;
      if (straight) {
        BRepBuilderAPI_MakeEdge mk(vert(va), vert(vb));
        if (mk.IsDone()) {
          c.edge = mk.Edge();
          return;
        }
      }
    }
    // a circle
    Vec3 mean;
    for (auto& x : q) mean += x / double(q.size());
    Sym3 sm;
    for (auto& x : q) sm.add(x - mean);
    const Vec3 nn = sm.eigen().vector[0], u = sideways(nn), v = nn.cross(u);
    bool flat = true;
    std::vector<std::array<double, 2>> q2;
    for (auto& x : q) flat &= std::abs((x - mean).dot(nn)) <= loose, q2.push_back({(x - mean).dot(u), (x - mean).dot(v)});
    double cx, cy, r;
    if (flat && circle2(q2, cx, cy, r)) {
      bool round = true;
      for (auto& x : q2) round &= std::abs(std::hypot(x[0] - cx, x[1] - cy) - r) <= loose;
      if (round) {
        GC_MakeArcOfCircle arc(occ::P(p0), occ::P(pm), occ::P(p1));
        if (arc.IsDone()) {
          Handle(Geom_TrimmedCurve) t = arc.Value();
          c.edge = finish(t->BasisCurve(), t->FirstParameter(), t->LastParameter(), va, vb);
          return;
        }
      }
    }
    // an ellipse: a cylinder cut at a slant
    if (regions.size() == 2) {
      const Prim* pl = &p.prim[size_t(regions[0])];
      const Prim* cy_ = &p.prim[size_t(regions[1])];
      if (cy_->kind == Region::Plane) std::swap(pl, cy_);
      if (pl->kind == Region::Plane && cy_->kind == Region::Cylinder && std::abs(pl->a.dot(cy_->a)) > 0.02) {
        const double t = -pl->distance(cy_->o) / pl->a.dot(cy_->a);
        const Vec3 centre = cy_->o + cy_->a * t;
        const Vec3 major = (cy_->a - pl->a * cy_->a.dot(pl->a)).normalized();
        if (major.length() > 0.5) {
          const gp_Elips el(gp_Ax2(occ::P(centre), occ::D(pl->a), occ::D(major)), cy_->r / std::abs(pl->a.dot(cy_->a)), cy_->r);
          double t0 = ElCLib::Parameter(el, occ::P(p0)), t1 = ElCLib::Parameter(el, occ::P(p1)), tm = ElCLib::Parameter(el, occ::P(pm));
          auto after = [](double x, double from) {
            while (x <= from) x += 2 * kPi;
            while (x > from + 2 * kPi) x -= 2 * kPi;
            return x;
          };
          if (ElCLib::Value(tm, el).Distance(occ::P(pm)) <= loose * 2) {
            const double m = after(tm, t0), end = after(t1, t0);
            Handle(Geom_Curve) g = new Geom_Ellipse(el);
            if (m < end) {
              c.edge = finish(g, t0, end, va, vb);
            } else {  // the other way round
              c.edge = TopoDS::Edge(finish(g, t1, after(t0, t1), vb, va).Reversed());
            }
            return;
          }
        }
      }
    }
    // a spline
    std::vector<Vec3> pts{q.front()};
    for (auto& x : q)
      if ((x - pts.back()).length() > 1e-6) pts.push_back(x);
    pts.back() = p1;
    Handle(Geom_BSplineCurve) sp;
    try {
      TColgp_Array1OfPnt a(1, int(pts.size()));
      for (int i = 0; i < int(pts.size()); ++i) a.SetValue(i + 1, occ::P(pts[size_t(i)]));
      if (pts.size() >= 8) {
        GeomAPI_PointsToBSpline mk(a, 3, 8, GeomAbs_C2, loose);
        if (mk.IsDone()) sp = mk.Curve();
      }
      if (sp.IsNull()) {
        Handle(TColgp_HArray1OfPnt) h = new TColgp_HArray1OfPnt(1, int(pts.size()));
        for (int i = 0; i < int(pts.size()); ++i) h->SetValue(i + 1, occ::P(pts[size_t(i)]));
        GeomAPI_Interpolate mk(h, Standard_False, 1e-9);
        mk.Perform();
        if (mk.IsDone()) sp = mk.Curve();
      }
    } catch (const Standard_Failure&) {
    }
    if (!sp.IsNull()) c.edge = finish(sp, sp->FirstParameter(), sp->LastParameter(), va, vb);
    else {
      BRepBuilderAPI_MakeEdge mk(vert(va), vert(vb));
      if (mk.IsDone()) c.edge = mk.Edge();
    }
  }
};

// A region that goes right round its axis is cut in two along a plane through the axis, so that
// every face is a simple patch. The halves are joined up again once the solid stands.
void cutRound(Parts& p, const Fitting& fit0) {
  const int regions = int(p.prim.size());
  std::vector<std::vector<int>> faces{size_t(regions)};
  for (int f = 0; f < int(p.of.size()); ++f) faces[size_t(p.of[size_t(f)])].push_back(f);
  for (int r = 0; r < regions; ++r) {
    Prim& q = p.prim[size_t(r)];
    if (!q.revolved()) continue;
    if (q.kind == Region::Sphere) {
      // turn the sphere's poles away from the region's middle
      Vec3 mid;
      for (int f : faces[size_t(r)]) mid += (fit0.mid[size_t(f)] - q.o) * fit0.area[size_t(f)];
      q.a = mid.length() > 1e-9 ? sideways(mid.normalized()) : Vec3{0, 0, 1};
      continue;
    }
    // a whole torus has no border and needs no cutting
    {
      const Edges e(p.s);
      bool border = false;
      for (int f : faces[size_t(r)])
        for (int k = 0; k < 3; ++k) {
          const int g = e.other(p.s.t[size_t(f)][size_t(k)], p.s.t[size_t(f)][size_t((k + 1) % 3)], f);
          border |= g < 0 || p.of[size_t(g)] != r;
        }
      if (!border) continue;
    }
    const Vec3 u = sideways(q.a), v = q.a.cross(u);
    std::vector<double> ang;
    for (int f : faces[size_t(r)])
      for (int k : p.s.t[size_t(f)]) {
        const Vec3 d = p.s.v[size_t(k)] - q.o;
        const Vec3 x = d - q.a * d.dot(q.a);
        if (x.length() > 1e-6) ang.push_back(std::atan2(x.dot(v), x.dot(u)));
      }
    std::sort(ang.begin(), ang.end());
    if (ang.empty()) continue;
    double gap = ang.front() + 2 * kPi - ang.back();
    for (std::size_t i = 1; i < ang.size(); ++i) gap = std::max(gap, ang[i] - ang[i - 1]);
    if (gap > kPi * 0.5) continue;
    // cut the triangles where they cross the plane
    const Vec3 nn = v;  // the plane holds the axis and u
    const double eps = std::max(fit0.tol * 0.05, 1e-7);
    std::set<int> mine(faces[size_t(r)].begin(), faces[size_t(r)].end());
    auto side = [&](int k) {
      const double d = (p.s.v[size_t(k)] - q.o).dot(nn);
      return d > eps ? 1 : d < -eps ? -1 : 0;
    };
    std::map<std::uint64_t, int> cut;
    for (int f : faces[size_t(r)])
      for (int k = 0; k < 3; ++k) {
        const int a = p.s.t[size_t(f)][size_t(k)], b = p.s.t[size_t(f)][size_t((k + 1) % 3)];
        if (side(a) * side(b) >= 0 || cut.count(edgeKey(a, b))) continue;
        const double da = (p.s.v[size_t(a)] - q.o).dot(nn), db = (p.s.v[size_t(b)] - q.o).dot(nn);
        cut[edgeKey(a, b)] = int(p.s.v.size());
        p.s.v.push_back(p.s.v[size_t(a)] + (p.s.v[size_t(b)] - p.s.v[size_t(a)]) * (da / (da - db)));
      }
    if (!cut.empty()) {
      const std::size_t count = p.s.t.size();
      for (std::size_t f = 0; f < count; ++f) {
        const Tri t = p.s.t[f];
        int m[3], n = 0;
        for (int k = 0; k < 3; ++k) {
          auto it = cut.find(edgeKey(t[size_t(k)], t[size_t((k + 1) % 3)]));
          m[k] = it == cut.end() ? -1 : it->second;
          n += m[k] >= 0;
        }
        if (!n) continue;
        std::vector<Tri> out;
        int k = 0;
        if (n == 1) {
          while (m[k] < 0) ++k;
          const int a = t[size_t(k)], b = t[size_t((k + 1) % 3)], c = t[size_t((k + 2) % 3)];
          out = {{a, m[k], c}, {m[k], b, c}};
        } else if (n == 2) {
          while (m[k] >= 0) ++k;  // the side left whole
          const int a = t[size_t(k)], b = t[size_t((k + 1) % 3)], c = t[size_t((k + 2) % 3)];
          const int bc = m[(k + 1) % 3], ca = m[(k + 2) % 3];
          out = {{ca, bc, c}, {a, b, bc}, {a, bc, ca}};
        } else {
          out = {{t[0], m[0], m[2]}, {m[0], t[1], m[1]}, {m[2], m[1], t[2]}, {m[0], m[1], m[2]}};
        }
        p.s.t[f] = out[0];
        for (std::size_t i = 1; i < out.size(); ++i) {
          if (p.of[f] == r) mine.insert(int(p.s.t.size()));
          p.s.t.push_back(out[i]), p.of.push_back(p.of[f]);
        }
      }
    }
    const int other = int(p.prim.size());
    p.prim.push_back(q);
    for (int f : mine) {
      if ((triCentre(p.s, f) - q.o).dot(nn) < 0) p.of[size_t(f)] = other;
    }
    faces.resize(p.prim.size());
    // later regions read the cut mesh
    for (auto& list : faces) list.clear();
    for (int f = 0; f < int(p.of.size()); ++f) faces[size_t(p.of[size_t(f)])].push_back(f);
  }
}

// The exact surface of a region, turned so that its seam lies away from it. `reversed` when the
// mesh faces against the surface's own side.
Handle(Geom_Surface) surfaceOf(const Prim& q, const std::vector<int>& faces, const Parts& p, bool& reversed) {
  Vec3 mid;
  for (int f : faces) mid += triCentre(p.s, f) * triArea(p.s, f);
  double area = 0;
  for (int f : faces) area += triArea(p.s, f);
  mid = mid / std::max(area, 1e-30);
  reversed = q.sign < 0;
  const Vec3 axis = q.a;
  Vec3 x;
  if (q.revolved()) {
    // the middle of the region's angles, weighed by area
    Vec3 d;
    for (int f : faces) {
      Vec3 r = triCentre(p.s, f) - q.o;
      r = r - axis * r.dot(axis);
      d += r.normalized() * triArea(p.s, f);
    }
    x = d - axis * d.dot(axis);
    if (x.length() < 1e-9 * area) x = sideways(axis);
  } else {
    x = sideways(axis);
  }
  const gp_Ax3 at(occ::P(q.kind == Region::Plane ? mid - axis * q.distance(mid) : q.o), occ::D(axis), occ::D(x.normalized()));
  switch (q.kind) {
    case Region::Plane: reversed = false; return new Geom_Plane(at);
    case Region::Cylinder: return new Geom_CylindricalSurface(at, q.r);
    case Region::Cone: return new Geom_ConicalSurface(at, q.half, 0);
    case Region::Sphere: return new Geom_SphericalSurface(at, q.r);
    case Region::Torus: return new Geom_ToroidalSurface(at, q.r, q.r2);
    default: return {};
  }
}

TopoDS_Shape wholeOf(const Prim& q) {
  const gp_Ax2 at(occ::P(q.o), occ::D(q.a));
  if (q.kind == Region::Sphere) return BRepPrimAPI_MakeSphere(at, q.r).Shape();
  if (q.kind == Region::Torus) return BRepPrimAPI_MakeTorus(at, q.r, q.r2).Shape();
  return {};
}

Parts divide(const Mesh& m, const ExactOptions& how, double& tol, std::unique_ptr<Soup>& keep) {
  keep = std::make_unique<Soup>(welded(m));
  Soup& s = *keep;
  if (s.t.empty()) throw GeometryError("the mesh has no faces");
  if (s.t.size() > 1500000) throw GeometryError("this mesh is too fine for this; reduce it first (ReduceMesh)");
  BBox b;
  for (auto& p : s.v) b.add(p);
  tol = how.tolerance > 0 ? how.tolerance : std::max(b.diagonal() / 2000, 1e-5);
  // A clean mesh (tessellated CAD) is divided far better with a tight limit; only if that leaves
  // much of it unexplained is the limit opened to what was asked.
  Parts p;
  for (int stage = 0; stage < 2; ++stage) {
    Fitting fit(s, stage == 0 ? tol * 0.15 : tol);
    if (stage == 0) fit.flatTurn = 3, fit.roundTurn = 12;
    Divider d(fit, how.foldAngle);
    p = d.run();
    double loose = 0, all = 0;
    for (std::size_t f = 0; f < p.of.size(); ++f) {
      all += fit.area[f];
      if (p.prim[size_t(p.of[f])].kind == Region::Free) loose += fit.area[f];
    }
    square(p, fit, how.squareAngle);
    if (loose < all * 0.02 && p.prim.size() < 2000) break;
  }
  return p;
}

}  // namespace

Segmentation segment(const Mesh& m, const ExactOptions& how) {
  Segmentation out;
  std::unique_ptr<Soup> keep;
  const Parts p = divide(m, how, out.tolerance, keep);
  out.mesh.v = p.s.v;
  for (auto& t : p.s.t) out.mesh.f.push_back({t[0], t[1], t[2]});
  for (auto& q : p.prim) {
    Region r;
    r.kind = q.kind, r.origin = q.o, r.axis = q.a, r.radius = q.r, r.radius2 = q.r2, r.halfAngle = q.half;
    out.regions.push_back(r);
  }
  for (int f = 0; f < int(p.of.size()); ++f) out.regions[size_t(p.of[size_t(f)])].faces.push_back(f);
  return out;
}

Result exact(const Mesh& m, const ExactOptions& how, const Progress& progress) {
  Result res;
  double tol = 0;
  std::unique_ptr<Soup> keep;
  if (progress) progress("finding the surfaces");
  Parts p = divide(m, how, tol, keep);
  for (auto& q : p.prim) {
    switch (q.kind) {
      case Region::Plane: ++res.planes; break;
      case Region::Cylinder: ++res.cylinders; break;
      case Region::Cone: ++res.cones; break;
      case Region::Sphere: ++res.spheres; break;
      case Region::Torus: ++res.tori; break;
      default: ++res.freeform; break;
    }
  }
  if (p.prim.size() > 4000) throw GeometryError("that comes to " + std::to_string(p.prim.size()) + " separate surfaces: this is not a machined part; use AutoSurface");
  if (progress) progress("cutting the surfaces against each other");
  const Soup original = *keep;
  Fitting before(original, tol);
  cutRound(p, before);
  Fitting fit(p.s, tol);
  Builder build(p, fit);
  build.borders();
  build.collapse(tol);
  for (std::size_t i = 0; i < build.chains.size(); ++i)
    if (!build.gone.count(int(i))) build.curve(build.chains[i]);

  std::vector<std::vector<int>> faces(p.prim.size());
  for (int f = 0; f < int(p.of.size()); ++f) faces[size_t(p.of[size_t(f)])].push_back(f);
  BRep_Builder b;
  TopoDS_Shell shell;
  b.MakeShell(shell);
  std::vector<TopoDS_Shape> whole;
  bool sew = false;
  int lost = 0;
  Handle(ShapeBuild_ReShape) context = new ShapeBuild_ReShape;
  for (std::size_t r = 0; r < p.prim.size(); ++r) {
    if (faces[r].empty()) continue;
    const Prim& q = p.prim[r];
    // round the region: every border edge has it on its left
    std::set<std::pair<int, int>> todo;
    for (int f : faces[r])
      for (int k = 0; k < 3; ++k) {
        const int a = p.s.t[size_t(f)][size_t(k)], c = p.s.t[size_t(f)][size_t((k + 1) % 3)];
        const int g = build.e.other(a, c, f);
        if (g < 0 || p.of[size_t(g)] != int(r)) todo.insert({a, c});
      }
    std::map<std::pair<int, int>, int> faceOf;
    for (int f : faces[r])
      for (int k = 0; k < 3; ++k) faceOf[{p.s.t[size_t(f)][size_t(k)], p.s.t[size_t(f)][size_t((k + 1) % 3)]}] = f;
    std::vector<std::vector<std::pair<int, bool>>> loops;  // chain, forward
    while (!todo.empty()) {
      auto start = *todo.begin();
      auto here = start;
      std::vector<std::pair<int, bool>> loop;
      while (todo.erase(here)) {
        auto it = build.where.find(here);
        if (it != build.where.end() && !build.gone.count(it->second.first) && (loop.empty() || loop.back().first != it->second.first)) loop.push_back(it->second);
        // turn about the far end of the edge until the next border edge
        int f = faceOf[here];
        const int v = here.second;
        std::pair<int, int> next{-1, -1};
        for (int guard = 0; guard < 1000; ++guard) {
          int k = 0;
          while (p.s.t[size_t(f)][size_t(k)] != v) ++k;
          const int w = p.s.t[size_t(f)][size_t((k + 1) % 3)];
          const int g = build.e.other(v, w, f);
          if (g < 0 || p.of[size_t(g)] != int(r)) {
            next = {v, w};
            break;
          }
          f = g;
        }
        if (next.first < 0) break;
        here = next;
      }
      if (loop.size() > 1 && loop.front().first == loop.back().first) loop.pop_back();
      double length = 0;
      std::set<int> counted;
      for (auto [c, fwd] : loop) {
        if (!counted.insert(c).second) continue;
        const auto& v = build.chains[size_t(c)].v;
        for (std::size_t i = 0; i + 1 < v.size(); ++i) length += (build.at[size_t(v[i + 1])] - build.at[size_t(v[i])]).length();
      }
      if (!loop.empty() && length > 8 * tol) loops.push_back(std::move(loop));
    }
    if (loops.empty()) {
      if (auto w = wholeOf(q); !w.IsNull()) whole.push_back(w);
      else ++lost;
      continue;
    }
    try {
      if (q.kind == Region::Free) {
        BRepOffsetAPI_MakeFilling filling;
        for (auto [c, fwd] : loops[0]) filling.Add(build.chains[size_t(c)].edge, GeomAbs_C0);
        std::set<int> inner;
        for (int f : faces[r])
          for (int k : p.s.t[size_t(f)])
            if (build.regionsAt[size_t(k)].empty()) inner.insert(k);
        const std::size_t step = std::max<std::size_t>(inner.size() / 60, 1);
        std::size_t i = 0;
        for (int k : inner)
          if (i++ % step == 0) filling.Add(occ::P(p.s.v[size_t(k)]));
        filling.Build();
        if (!filling.IsDone() || loops.size() > 1) {
          ++lost;
          continue;
        }
        b.Add(shell, filling.Shape());
        sew = true;
        continue;
      }
      bool reversed = false;
      Handle(Geom_Surface) surf = surfaceOf(q, faces[r], p, reversed);
      // A cap of a sphere inside one circle: its pole goes in the middle, and a seam is added.
      bool cap = false;
      if (q.kind == Region::Sphere && loops.size() == 1) {
        std::vector<Vec3> ring;
        for (auto [c, fwd] : loops[0])
          for (int v : build.chains[size_t(c)].v) ring.push_back(build.at[size_t(v)]);
        Vec3 c0;
        for (auto& x : ring) c0 += x / double(ring.size());
        Sym3 sm;
        for (auto& x : ring) sm.add(x - c0);
        Vec3 nn = sm.eigen().vector[0];
        cap = true;
        for (auto& x : ring) cap &= std::abs((x - c0).dot(nn)) <= tol;
        if (cap) {
          Vec3 mid;
          for (int f : faces[r]) mid += (triCentre(p.s, f) - q.o) * triArea(p.s, f);
          if (mid.dot(nn) < 0) nn = -nn;
          Vec3 x = build.at[size_t(build.chains[size_t(loops[0][0].first)].v.front())] - q.o;
          x = x - nn * x.dot(nn);
          if (x.length() > tol) surf = new Geom_SphericalSurface(gp_Ax3(occ::P(q.o), occ::D(nn), occ::D(x.normalized())), q.r);
        }
      }
      TopoDS_Face face;
      b.MakeFace(face, surf, 1e-7);
      for (auto& loop : loops) {
        TopoDS_Wire wire;
        b.MakeWire(wire);
        const std::size_t n = loop.size();
        for (std::size_t i = 0; i < n; ++i) {
          const auto [c, fwd] = loop[reversed ? n - 1 - i : i];
          const TopoDS_Edge& ed = build.chains[size_t(c)].edge;
          if (ed.IsNull()) throw Standard_Failure("no edge");
          b.Add(wire, fwd != reversed ? ed : TopoDS::Edge(ed.Reversed()));
        }
        wire.Closed(true);
        b.Add(face, wire);
      }
      ShapeFix_Edge fe;
      for (TopExp_Explorer x(face, TopAbs_EDGE); x.More(); x.Next()) {
        const TopoDS_Edge ed = TopoDS::Edge(x.Current());
        fe.FixAddPCurve(ed, face, Standard_False, 1e-7);
        fe.FixSameParameter(ed, face, 0);
        fe.FixVertexTolerance(ed, face);
      }
      if (reversed) face.Reverse();
      if (cap) {
        ShapeFix_Face sf(face);
        sf.SetContext(context);
        sf.FixAddNaturalBoundMode() = 0;
        sf.Perform();
        face = sf.Face();
      }
      b.Add(shell, face);
    } catch (const Standard_Failure&) {
      ++lost;
    }
  }
  if (lost) res.notes.push_back(std::to_string(lost) + " regions could not be made into a face, so the result has openings");

  auto valid = [](const TopoDS_Shape& s) { return !s.IsNull() && BRepCheck_Analyzer(s).IsValid(); };
  TopoDS_Shape out;
  if (TopExp_Explorer(shell, TopAbs_FACE).More()) {
    out = context->Apply(shell);  // edges a seam divided are divided in the neighbours too
    if (sew) {
      BRepBuilderAPI_Sewing sewing(tol * 2);
      sewing.Add(shell);
      sewing.Perform();
      out = sewing.SewedShape();
    }
    BRepLib::SameParameter(out, 1e-6, Standard_True);
    if (!valid(out)) {
      Handle(ShapeFix_Shape) fix = new ShapeFix_Shape(out);
      fix->Perform();
      out = fix->Shape();
    }
    // closed all round?
    TopTools_IndexedDataMapOfShapeListOfShape map;
    TopExp::MapShapesAndAncestors(out, TopAbs_EDGE, TopAbs_FACE, map);
    bool closed = true;
    for (int i = 1; i <= map.Extent(); ++i)
      if (!BRep_Tool::Degenerated(TopoDS::Edge(map.FindKey(i)))) closed &= map(i).Extent() == 2;
    if (closed) {
      BRepBuilderAPI_MakeSolid mk;
      int shells = 0;
      for (TopExp_Explorer x(out, TopAbs_SHELL); x.More(); x.Next()) mk.Add(TopoDS::Shell(x.Current())), ++shells;
      if (shells) {
        // the faces were made to agree, so only inside and outside can be the wrong way round
        TopoDS_Solid solid = mk.Solid();
        GProp_GProps props;
        BRepGProp::VolumeProperties(solid, props);
        if (props.Mass() < 0) solid.Reverse();
        out = solid;
      }
    }
    // join up the halves and any faces on one surface
    try {
      ShapeUpgrade_UnifySameDomain u(out, Standard_True, Standard_True, Standard_False);
      u.SetLinearTolerance(tol * 0.5);
      u.SetAngularTolerance(1e-4);
      u.Build();
      if (valid(u.Shape()) || !valid(out)) out = u.Shape();
    } catch (const Standard_Failure&) {
    }
  }
  if (!whole.empty()) {
    if (out.IsNull() && whole.size() == 1) out = whole[0];
    else {
      TopoDS_Compound comp;
      b.MakeCompound(comp);
      if (!out.IsNull()) b.Add(comp, out);
      for (auto& w : whole) b.Add(comp, w);
      out = comp;
    }
  }
  if (out.IsNull()) throw GeometryError("no surface could be made from this mesh; try AutoSurface");
  res.shape = out;
  res.solid = out.ShapeType() == TopAbs_SOLID;
  for (TopExp_Explorer x(out, TopAbs_FACE); x.More(); x.Next()) ++res.faces;
  res.valid = valid(out);
  if (progress) progress("checking the fit");
  res.deviation = deviation(m, out, tol, nullptr, &res.overshoot);
  if (res.freeform) res.notes.push_back(std::to_string(res.freeform) + " regions are not flat or round; they were filled with freeform surfaces, which are less exact");
  return res;
}

}  // namespace ak::reverse
