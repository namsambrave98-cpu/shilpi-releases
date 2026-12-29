// Mesh commands, part one: making meshes, turning other things into them and back, combining and
// cutting them, point clouds. Names and prompts follow McNeel's public command help; the workings
// are Akriti's own.
#include "mesh_cmd.hpp"

#include <TopoDS.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <akriti/mapping.hpp>
#include <akriti/subd.hpp>

#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/surfaces.hpp>
#include <akriti/tessellate.hpp>

#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_ExtPF.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <Geom_Surface.hxx>
#include <BRepTools.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>

#include <algorithm>
#include <map>
#include <set>

namespace ak {

using namespace meshcmd;

namespace {

Plane at(const Plane& p, const Vec3& o) { return planeAt(p, o); }
double up(const Plane& p, const Vec3& o, const Vec3& q) { return (q - o).dot(p.normal()); }
double flatDistance(const Plane& p, const Vec3& a, const Vec3& b) {
  const Vec3 d = b - a;
  return std::hypot(d.dot(p.xAxis), d.dot(p.yAxis));
}
int whole(const Answers& a, const char* name, int least) { return std::max(least, int(std::lround(a.num(name, least)))); }

// ---- the simple shapes: one function gives both the preview and the result ---------------------

InputSpec orNum(InputSpec s) {
  s.orNumber = true;
  return s;
}
// A radius typed or picked; with Diameter=Yes what is given is the width across.
double lengthOf(const Answers& a, const std::string& key, const std::string& from) {
  return (a.isNumber(key) ? a.number(key) : flatDistance(a.cplane, a.point(from), a.point(key))) * (a.on("Diameter") ? 0.5 : 1);
}
double ballRadius(const Answers& a) {
  return (a.isNumber("radius") ? a.number("radius") : (a.point("radius") - a.point("base")).length()) * (a.on("Diameter") ? 0.5 : 1);
}
// A sphere by its centre and radius, the two ends of a diameter (2Point), or three points around it (3Point).
std::pair<Plane, double> ballOf(const Answers& a) {
  if (a.on("2Point")) {
    Plane p = a.cplane;
    p.origin = (a.point("p1") + a.point("p2")) * 0.5;
    return {p, (a.point("p2") - a.point("p1")).length() * 0.5};
  }
  if (a.on("3Point")) {
    const Vec3 p1 = a.point("p1"), u = a.point("p2") - p1, v = a.point("p3") - p1, w = u.cross(v);
    if (w.length() <= 1e-9 * u.length() * v.length()) throw GeometryError("the three points are in a line");
    const Vec3 mid = p1 + (v.cross(w) * u.dot(u) + w.cross(u) * v.dot(v)) * (1.0 / (2 * w.dot(w)));
    Plane p;
    p.origin = mid, p.xAxis = (p1 - mid).normalized(), p.yAxis = w.normalized().cross(p.xAxis);
    return {p, (p1 - mid).length()};
  }
  return {at(a.cplane, a.point("base")), ballRadius(a)};
}
double heightOf(const Answers& a, const std::string& key, const std::string& from) {
  if (a.isNumber(key)) return a.number(key);
  const double h = up(a.cplane, a.point(from), a.point(key));
  return std::abs(h) > 1e-9 ? h : (a.point(key) - a.point(from)).length();
}
InputSpec upward(const std::string& prompt, const std::string& key) {
  auto s = orNum(keyed(pt(prompt), key));
  s.adjust = nullptr;
  return s;
}

}  // namespace
SubD softShape(const std::string& name, const Mesh& m, const Answers& a);  // subd_commands.cpp
namespace {
void primitive(CommandRegistry& r, const std::string& name, const std::string& help, std::vector<InputSpec> in, std::vector<Opt> opts,
               std::function<Mesh(const Answers&)> make, const std::string& liftFrom = "", const std::string& liftKey = "") {
  CommandDef d{name, {}, help, "Mesh", Persona::All, std::move(in), nullptr};
  d = flow(std::move(d), std::move(opts));
  if (!liftKey.empty()) {
    // The height is picked on the line straight up from the base.
    auto next = d.next;
    d.next = [next, liftFrom, liftKey](const Answers& a) {
      auto s = next(a);
      if (s && s->key == "height" && a.on("Cube")) return std::optional<InputSpec>{};   // a cube's height is its side
      if (s && s->key == liftKey && a.isPoint(liftFrom)) s->alongLine = std::pair{a.point(liftFrom), a.cplane.normal()}, s->from = a.point(liftFrom);
      return s;
    };
  }
  if (name == "SubDSphere" || name == "MeshSphere") {
    auto next = d.next;
    d.next = [next](const Answers& a) -> std::optional<InputSpec> {
      auto s = next(a);
      const bool two = a.on("2Point"), three = a.on("3Point");
      if (!two && !three) {
        if (s && s->key == "base") s->options.push_back(OptionSpec::action("2Point")), s->options.push_back(OptionSpec::action("3Point"));
        return s;
      }
      const char* prompts[] = {two ? "Start of diameter" : "First point on the sphere", two ? "End of diameter" : "Second point", "Third point"};
      for (int i = 0; i < (two ? 2 : 3); ++i) {
        const std::string key = "p" + std::to_string(i + 1);
        if (a.has(key)) continue;
        InputSpec p = pt(prompts[i]);
        p.key = key;
        if (s) p.options = s->options;
        return p;
      }
      return std::nullopt;
    };
  }
  if (name.rfind("SubD", 0) == 0) {
    d.group = "SubD", d.persona = Persona::Model;
    d.run = [make, name](CommandContext& c) { c.created.push_back(c.doc().add(subd::object(softShape(name, make(c.a()), c.a()), "subd"))); };
    d.preview = [make, name](CommandContext& c, CommandPreview& out) { out.shapes.push_back(subd::form(softShape(name, make(c.a()), c.a()))->shape); };
    return add(r, std::move(d));
  }
  d.run = [make](CommandContext& c) { c.addResult(fresh(make(c.a()))); };
  d.preview = [make](CommandContext& c, CommandPreview& out) { out.shapes.push_back(mesh::toShape(make(c.a()))); };
  add(r, std::move(d));
}

Mesh round(const Answers& a, double r0, double r1, double h, bool capStart, bool capEnd) {
  if (std::max(r0, r1) <= 0 || std::abs(h) < 1e-9) throw GeometryError("the radius and the height must not be zero");
  const int n = whole(a, "VerticalFaces", 1);
  std::vector<std::array<double, 2>> prof;
  for (int i = 0; i <= n; ++i) prof.push_back({r0 + (r1 - r0) * i / n, h * i / n});
  Plane base = at(a.cplane, a.point("base"));
  if (a.on("BothSides")) {   // as far the other way
    base.origin = base.origin - base.normal() * h;
    for (auto& p : prof) p[1] *= 2;
  }
  Mesh m = mesh::revolved(base, prof, whole(a, "AroundFaces", 3), capStart, capEnd, true);
  return h < 0 ? mesh::flipped(m) : m;
}

void registerShapes(CommandRegistry& r) {
  auto n = [](const char* name, int v) { return Opt::number(name, std::to_string(v)); };
  // The base rectangle: from its corner and sizes. With Center=Yes the first point is its middle.
  struct Foot {
    Plane plane;
    double x, y;
  };
  auto boxAt = [](const Answers& a) {
    Plane p = at(a.cplane, a.point("first"));
    const Vec3 d = a.point("other") - p.origin;
    double x = d.dot(p.xAxis), y = d.dot(p.yAxis);
    if (a.on("Cube")) y = std::copysign(std::abs(x), y);
    if (a.on("Center")) {
      p.origin = p.origin - p.xAxis * x - p.yAxis * y;
      x *= 2, y *= 2;
    }
    return Foot{p, x, y};
  };
  primitive(r, "SubDPlane", "Flat SubD between two corners",
            {keyed(pt("First corner"), "first"), keyed(pt("Other corner"), "other")}, {n("XFaces", 4), n("YFaces", 4), Opt::toggle("Center", false).as("First point is the middle")}, [boxAt](const Answers& a) {
              const auto [plane, x, y] = boxAt(a);
              if (std::abs(x) < 1e-9 || std::abs(y) < 1e-9) throw GeometryError("the two corners must differ both ways");
              return mesh::plane(plane, x, y, whole(a, "XFaces", 1), whole(a, "YFaces", 1));
            });
  primitive(r, "SubDBox", "Box as a SubD: rounded, or with sharp edges",
            {keyed(pt("First corner of base"), "first"), keyed(pt("Other corner of base"), "other"), upward("Height", "height")},
            {n("XFaces", 2), n("YFaces", 2), n("ZFaces", 2), Opt::toggle("Crease", false).as("Sharp edges"), Opt::toggle("Center", false).as("First point is the middle"),
             Opt::toggle("Cube", false).as("All sides the same as the first")},
            [boxAt](const Answers& a) {
              const auto [plane, x, y] = boxAt(a);
              return mesh::box(plane, x, y, a.on("Cube") ? std::abs(x) : a.has("height") ? heightOf(a, "height", "other") : 1e-3, whole(a, "XFaces", 1), whole(a, "YFaces", 1), whole(a, "ZFaces", 1));
            },
            "other", "height");
  primitive(r, "SubDSphere", "Sphere as a SubD", {keyed(pt("Centre of sphere"), "base"), orNum(keyed(pt("Radius"), "radius"))}, {n("QuadFaces", 2), Opt::toggle("Diameter", false)}, [](const Answers& a) {
    const auto [p, q] = ballOf(a);
    if (q <= 1e-9) throw GeometryError("the radius must not be zero");
    return mesh::quadBall(p, {q, q, q}, whole(a, "QuadFaces", 1));
  });
  primitive(r, "SubDEllipsoid", "Ellipsoid as a SubD, by its centre and three radii",
            {keyed(pt("Centre of ellipsoid"), "base"), orNum(keyed(pt("First radius"), "x")), orNum(keyed(pt("Second radius"), "y")), orNum(keyed(pt("Third radius"), "z"))}, {n("QuadFaces", 2)},
            [](const Answers& a) {
              Plane p = at(a.cplane, a.point("base"));
              const Vec3 up = p.normal();
              if (a.isPoint("x")) {
                Vec3 x = a.point("x") - p.origin;
                x = x - up * x.dot(up);
                if (x.length() > 1e-9) p.xAxis = x.normalized(), p.yAxis = up.cross(p.xAxis);
              }
              auto len = [&](const char* k) { return a.isNumber(k) ? a.number(k) : (a.point(k) - p.origin).length(); };
              const double x = len("x"), y = a.has("y") ? len("y") : x, z = a.has("z") ? len("z") : y;
              if (std::min({x, y, z}) <= 1e-9) throw GeometryError("no radius may be zero");
              return mesh::quadBall(p, {x, y, z}, whole(a, "QuadFaces", 1));
            });
  auto softSteps = [n] {
    return std::vector<Opt>{n("VerticalFaces", 2), n("AroundFaces", 8), Opt::toggle("Cap", true), Opt::toggle("Diameter", false), Opt::toggle("BothSides", false)};
  };
  primitive(r, "SubDCylinder", "Cylinder as a SubD",
            {keyed(pt("Base of cylinder"), "base"), orNum(keyed(pt("Radius"), "radius")), upward("End of cylinder", "height")}, softSteps(),
            [](const Answers& a) {
              const double q = lengthOf(a, "radius", "base");
              return round(a, q, q, a.has("height") ? heightOf(a, "height", "base") : q * 0.01, false, false);
            },
            "base", "height");
  primitive(r, "SubDCone", "Cone as a SubD",
            {keyed(pt("Base of cone"), "base"), orNum(keyed(pt("Radius"), "radius")), upward("End of cone", "height")}, softSteps(),
            [](const Answers& a) {
              const double q = lengthOf(a, "radius", "base");
              return round(a, q, 0, a.has("height") ? heightOf(a, "height", "base") : q * 0.01, false, false);
            },
            "base", "height");
  primitive(r, "SubDTruncatedCone", "Cone with its tip cut off, as a SubD",
            {keyed(pt("Base of truncated cone"), "base"), orNum(keyed(pt("Radius at base"), "radius")), upward("End of truncated cone", "height"), orNum(keyed(pt("Radius at end"), "end"))}, softSteps(),
            [](const Answers& a) {
              const double q = lengthOf(a, "radius", "base");
              return round(a, q, a.has("end") ? lengthOf(a, "end", "base") : q, a.has("height") ? heightOf(a, "height", "base") : q * 0.01, false, false);
            },
            "base", "height");
  primitive(r, "SubDTorus", "Torus as a SubD",
            {keyed(pt("Centre of torus"), "base"), orNum(keyed(pt("Radius"), "radius")), orNum(keyed(pt("Second radius (the tube)"), "tube"))}, {n("AroundFaces", 8), n("TubeFaces", 6), Opt::toggle("Diameter", false)}, [](const Answers& a) {
              const double R = lengthOf(a, "radius", "base");
              const double t = !a.has("tube") ? R / 4 : a.isNumber("tube") ? a.number("tube") : std::abs(flatDistance(a.cplane, a.point("base"), a.point("tube")) - R);
              if (R <= 0 || t <= 0 || t >= R) throw GeometryError("the tube's radius must be smaller than the ring's");
              return mesh::torus(at(a.cplane, a.point("base")), R, t, whole(a, "AroundFaces", 3), whole(a, "TubeFaces", 3));
            });
  primitive(r, "MeshPlane", "Flat mesh between two corners",
            {keyed(pt("First corner"), "first"), keyed(pt("Other corner"), "other")}, {n("XFaces", 10), n("YFaces", 10), Opt::toggle("Center", false).as("First point is the middle")}, [boxAt](const Answers& a) {
              const auto [plane, x, y] = boxAt(a);
              if (std::abs(x) < 1e-9 || std::abs(y) < 1e-9) throw GeometryError("the two corners must differ both ways");
              return mesh::plane(plane, x, y, whole(a, "XFaces", 1), whole(a, "YFaces", 1));
            });
  primitive(r, "MeshBox", "Box as a mesh, with a chosen number of faces each way",
            {keyed(pt("First corner of base"), "first"), keyed(pt("Other corner of base"), "other"), upward("Height", "height")},
            {n("XFaces", 10), n("YFaces", 10), n("ZFaces", 10), Opt::toggle("Center", false).as("First point is the middle"), Opt::toggle("Cube", false).as("All sides the same as the first")},
            [boxAt](const Answers& a) {
              const auto [plane, x, y] = boxAt(a);
              return mesh::box(plane, x, y, a.on("Cube") ? std::abs(x) : a.has("height") ? heightOf(a, "height", "other") : 0, whole(a, "XFaces", 1),
                               whole(a, "YFaces", 1), whole(a, "ZFaces", 1));
            },
            "other", "height");
  primitive(r, "MeshSphere", "Sphere as a mesh, by rings or by even quads",
            {keyed(pt("Centre of sphere"), "base"), orNum(keyed(pt("Radius"), "radius"))},
            {Opt::list("Style", {"UV", "Quad"}, "UV"), n("VerticalFaces", 16), n("AroundFaces", 32), n("QuadFaces", 8), Opt::toggle("Diameter", false)}, [](const Answers& a) {
              const auto [p, q] = ballOf(a);
              if (q <= 1e-9) throw GeometryError("the radius must not be zero");
              return a.opt("Style") == "Quad" ? mesh::quadBall(p, {q, q, q}, whole(a, "QuadFaces", 1))
                                              : mesh::ellipsoid(p, {q, q, q}, whole(a, "AroundFaces", 3), whole(a, "VerticalFaces", 2));
            });
  primitive(r, "MeshEllipsoid", "Ellipsoid as a mesh, by its centre and three radii",
            {keyed(pt("Centre of ellipsoid"), "base"), orNum(keyed(pt("First radius"), "x")), orNum(keyed(pt("Second radius"), "y")),
             orNum(keyed(pt("Third radius"), "z"))},
            {Opt::list("Style", {"UV", "Quad"}, "UV"), n("VerticalFaces", 16), n("AroundFaces", 32), n("QuadFaces", 8)}, [](const Answers& a) {
              Plane p = at(a.cplane, a.point("base"));
              const Vec3 up = p.normal();
              if (a.isPoint("x")) {
                Vec3 x = a.point("x") - p.origin;
                x = x - up * x.dot(up);
                if (x.length() > 1e-9) p.xAxis = x.normalized(), p.yAxis = up.cross(p.xAxis);
              }
              auto len = [&](const char* k) { return a.isNumber(k) ? a.number(k) : (a.point(k) - p.origin).length(); };
              const double x = len("x"), y = a.has("y") ? len("y") : x, z = a.has("z") ? len("z") : y;
              if (std::min({x, y, z}) <= 1e-9) throw GeometryError("no radius may be zero");
              return a.opt("Style") == "Quad" ? mesh::quadBall(p, {x, y, z}, whole(a, "QuadFaces", 1))
                                              : mesh::ellipsoid(p, {x, y, z}, whole(a, "AroundFaces", 3), whole(a, "VerticalFaces", 2));
            });
  auto roundSteps = [n] {
    return std::vector<Opt>{n("VerticalFaces", 10), n("AroundFaces", 32), Opt::toggle("Cap", true), Opt::toggle("Diameter", false), Opt::toggle("BothSides", false)};
  };
  primitive(r, "MeshCylinder", "Cylinder as a mesh",
            {keyed(pt("Base of cylinder"), "base"), orNum(keyed(pt("Radius"), "radius")), upward("End of cylinder", "height")}, roundSteps(),
            [](const Answers& a) {
              const double q = lengthOf(a, "radius", "base");
              return round(a, q, q, a.has("height") ? heightOf(a, "height", "base") : 1e-6, a.on("Cap"), a.on("Cap"));
            },
            "base", "height");
  primitive(r, "MeshCone", "Cone as a mesh",
            {keyed(pt("Base of cone"), "base"), orNum(keyed(pt("Radius"), "radius")), upward("End of cone", "height")}, roundSteps(),
            [](const Answers& a) {
              return round(a, lengthOf(a, "radius", "base"), 0, a.has("height") ? heightOf(a, "height", "base") : 1e-6, a.on("Cap"), false);
            },
            "base", "height");
  primitive(r, "MeshTruncatedCone", "Cone with its tip cut off, as a mesh",
            {keyed(pt("Base of truncated cone"), "base"), orNum(keyed(pt("Radius at base"), "radius")), upward("End of truncated cone", "height"),
             orNum(keyed(pt("Radius at end"), "end"))},
            roundSteps(),
            [](const Answers& a) {
              const double q = lengthOf(a, "radius", "base");
              return round(a, q, a.has("end") ? lengthOf(a, "end", "base") : q, a.has("height") ? heightOf(a, "height", "base") : 1e-6, a.on("Cap"),
                           a.on("Cap"));
            },
            "base", "height");
  primitive(r, "MeshTorus", "Torus as a mesh",
            {keyed(pt("Centre of torus"), "base"), orNum(keyed(pt("Radius"), "radius")), orNum(keyed(pt("Second radius (the tube)"), "tube"))},
            {n("AroundFaces", 32), n("TubeFaces", 16), Opt::toggle("Diameter", false)}, [](const Answers& a) {
              const double R = lengthOf(a, "radius", "base");
              const double t = !a.has("tube") ? R / 4 : a.isNumber("tube") ? a.number("tube") : std::abs(flatDistance(a.cplane, a.point("base"), a.point("tube")) - R);
              if (R <= 0 || t <= 0 || t >= R) throw GeometryError("the tube's radius must be smaller than the ring's");
              return mesh::torus(at(a.cplane, a.point("base")), R, t, whole(a, "AroundFaces", 3), whole(a, "TubeFaces", 3));
            });
}

// ---- points, curves and lines ---------------------------------------------------------------------

std::vector<Vec3> pointsOf(const TopoDS_Shape& s) {
  std::vector<Vec3> p;
  for (TopExp_Explorer e(s, TopAbs_VERTEX); e.More(); e.Next()) p.push_back(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(e.Current()))));
  return p;
}
std::vector<Vec3> outlineOf(const TopoDS_Shape& s, double deflection) {
  std::vector<std::array<Vec3, 2>> seg;
  TessellationOptions o;
  o.linearDeflection = deflection;
  for (auto& l : tessellate(s, o).edgePolylines)
    for (std::size_t i = 1; i < l.size(); ++i) seg.push_back({l[i - 1], l[i]});
  auto c = mesh::chained(std::move(seg), 1e-3);
  return c.empty() ? std::vector<Vec3>{} : c[0];
}
bool closedLine(const std::vector<Vec3>& l) { return l.size() > 3 && (l.front() - l.back()).length() < 1e-2; }

Plane bestPlane(const std::vector<Vec3>& p) {
  // Newell's normal of the ring.
  Vec3 n{}, c{};
  for (auto& q : p) c += q / double(p.size());
  for (std::size_t i = 0; i < p.size(); ++i) n += (p[i] - c).cross(p[(i + 1) % p.size()] - c);
  n = n.normalized();
  if (n.length() < 0.5) return at(Plane::worldXY(), c);
  const Vec3 x = n.cross(std::abs(n.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}).normalized();
  return {c, x, n.cross(x)};
}

// Triangles over rings and free points, seen square to `p`. Heights come from the points themselves.
Mesh covered(const std::vector<Vec3>& pts, const std::vector<std::vector<int>>& rings, const std::vector<std::array<int, 2>>& lines, const Plane& p) {
  std::vector<std::array<double, 2>> q;
  for (auto& v : pts) q.push_back({(v - p.origin).dot(p.xAxis), (v - p.origin).dot(p.yAxis)});
  const auto t = mesh::triangulate(q, rings, lines);
  Mesh m;
  m.v = pts;
  for (std::size_t i = pts.size(); i < q.size(); ++i) m.v.push_back(p.toWorld(q[i][0], q[i][1]));
  for (auto& f : t) m.f.push_back({f[0], f[1], f[2]});
  if (m.f.empty()) throw GeometryError("those points do not span a surface");
  return mesh::compact(m);
}

struct Gathered {
  std::vector<Vec3> p;
  std::map<std::array<long long, 3>, int> at;
  int add(const Vec3& v) {
    std::array<long long, 3> k{std::llround(v.x * 1e4), std::llround(v.y * 1e4), std::llround(v.z * 1e4)};
    auto [it, fresh] = at.emplace(k, int(p.size()));
    if (fresh) p.push_back(v);
    return it->second;
  }
};

void registerFromCurves(CommandRegistry& r) {
  add(r, {"MeshPolyline", {}, "Fill closed polylines with a mesh", "Mesh", Persona::All, {objs("Closed polylines", isClosedCurveObj)}, [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto l = outlineOf(c.doc().get(id)->shape, 0.05);
              if (!closedLine(l)) throw GeometryError("the curve must be closed");
              l.pop_back();
              Mesh m;
              if (l.size() <= 4) {
                m.v = l;
                m.f.push_back(l.size() == 3 ? Mesh::Face{0, 1, 2} : Mesh::Face{0, 1, 2, 3});
              } else {
                std::vector<int> ring(l.size());
                for (std::size_t i = 0; i < l.size(); ++i) ring[i] = int(i);
                m = covered(l, {ring}, {}, bestPlane(l));
              }
              c.addResult(fresh(m));
            }
          }});
  add(r, flow({"PlanarMesh", {}, "Fill flat closed curves with a mesh; curves inside others become holes", "Mesh", Persona::All,
               {objs("Flat closed curves", isClosedCurveObj)}, [](CommandContext& c) {
                 auto a = c.a();
                 Gathered g;
                 std::vector<std::vector<int>> rings;
                 std::vector<Vec3> first;
                 for (auto id : a.objects("a0")) {
                   auto l = outlineOf(c.doc().get(id)->shape, std::max(1e-3, a.num("MaxDistance", 0.1)));
                   if (!closedLine(l)) throw GeometryError("every curve must be closed");
                   l.pop_back();
                   if (first.empty()) first = l;
                   std::vector<int> ring;
                   for (auto& p : l) ring.push_back(g.add(p));
                   rings.push_back(ring);
                 }
                 const Plane p = bestPlane(first);
                 for (auto& v : g.p)
                   if (std::abs(up(p, p.origin, v)) > 0.01) throw GeometryError("the curves must lie in one plane");
                 c.addResult(fresh(covered(g.p, rings, {}, p)));
               }},
              {Opt::number("MaxDistance", "0.1")}));
  add(r, {"MeshFromPoints", {"Delaunay"}, "Triangle mesh through points, seen square to the construction plane", "Mesh", Persona::All,
          {objs("Points or point clouds", [](const Object& o) { return o.kind() == GeomKind::Point && !o.annotation; })}, [](CommandContext& c) {
            Gathered g;
            for (auto id : c.objects(0))
              for (auto& p : pointsOf(c.doc().get(id)->shape)) g.add(p);
            if (g.p.size() < 3) throw GeometryError("at least three points are needed");
            c.addResult(fresh(covered(g.p, {}, {}, c.cplane())));
          }});
  add(r, flow({"MeshPatch", {}, "Mesh through points and curves; a closed curve can be the border", "Mesh", Persona::All,
               {objs("Points, curves and meshes to go through", [](const Object& o) { return o.kind() == GeomKind::Point || o.kind() == GeomKind::Curve || isMesh(o); })},
               [](CommandContext& c) {
                 auto a = c.a();
                 Gathered g;
                 std::vector<std::vector<int>> rings;
                 std::vector<std::array<int, 2>> lines;
                 const double step = std::max(1e-3, a.num("MaxDistance", 0.1));
                 for (auto id : a.objects("a0")) {
                   auto o = c.doc().get(id);
                   if (auto m = mesh::of(o->shape)) {
                     for (auto& p : m->v) g.add(p);
                   } else if (o->kind() == GeomKind::Point) {
                     for (auto& p : pointsOf(o->shape)) g.add(p);
                   } else {
                     auto l = outlineOf(o->shape, step);
                     std::vector<int> k;
                     for (auto& p : l) k.push_back(g.add(p));
                     const bool ring = closedLine(l);
                     if (ring && k.front() == k.back()) k.pop_back();
                     if (ring && a.opt("Border") != "Hull") rings.push_back(k);
                     for (std::size_t i = 1; i < k.size(); ++i) lines.push_back({k[i - 1], k[i]});
                   }
                 }
                 if (g.p.size() < 3) throw GeometryError("at least three points are needed");
                 c.addResult(fresh(covered(g.p, rings, lines, c.cplane())));
               }},
              {Opt::list("Border", {"ClosedCurves", "Hull"}, "ClosedCurves"), Opt::number("MaxDistance", "0.1")}));
  add(r, flow({"MeshFromLines", {}, "Mesh from a net of lines: every loop of 3 or 4 lines becomes a face", "Mesh", Persona::All,
               {objs("Lines or polylines", isCurve, 3)}, [](CommandContext& c) {
                 auto a = c.a();
                 Gathered g;
                 std::set<std::array<int, 2>> have;
                 std::vector<std::vector<int>> next;
                 for (auto id : a.objects("a0"))
                   for (TopExp_Explorer e(c.doc().get(id)->shape, TopAbs_EDGE); e.More(); e.Next()) {
                     BRepAdaptor_Curve k(TopoDS::Edge(e.Current()));
                     int p = g.add(occ::toVec(k.Value(k.FirstParameter()))), q = g.add(occ::toVec(k.Value(k.LastParameter())));
                     if (p == q) continue;
                     next.resize(g.p.size());
                     if (have.insert({std::min(p, q), std::max(p, q)}).second) next[std::size_t(p)].push_back(q), next[std::size_t(q)].push_back(p);
                   }
                 next.resize(g.p.size());
                 const int most = std::clamp(int(a.num("MaxSides", 4)), 3, 12);
                 // Shortest loops without a shortcut across, each found once.
                 std::set<std::vector<int>> seen;
                 std::vector<std::vector<int>> loops;
                 std::vector<int> path;
                 std::function<void(int)> grow = [&](int v) {
                   if (loops.size() > 200000) return;
                   for (int w : next[std::size_t(v)]) {
                     if (w < path[0]) continue;
                     if (w == path[0] && path.size() > 2 && path[1] < path.back()) {
                       auto key = path;
                       std::sort(key.begin(), key.end());
                       bool chord = false;
                       for (std::size_t i = 0; i < path.size() && !chord; ++i)
                         for (std::size_t j = i + 2; j < path.size(); ++j)
                           if (!(i == 0 && j + 1 == path.size()) && have.count({std::min(path[i], path[j]), std::max(path[i], path[j])})) chord = true;
                       if (!chord && seen.insert(key).second) loops.push_back(path);
                       continue;
                     }
                     if (int(path.size()) >= most || std::find(path.begin(), path.end(), w) != path.end()) continue;
                     path.push_back(w);
                     grow(w);
                     path.pop_back();
                   }
                 };
                 for (int v = 0; v < int(next.size()); ++v) path = {v}, grow(v);
                 Mesh m;
                 m.v = g.p;
                 for (auto& l : loops) {
                   if (l.size() <= 4) m.f.push_back(l.size() == 3 ? Mesh::Face{l[0], l[1], l[2]} : Mesh::Face{l[0], l[1], l[2], l[3]});
                   else {
                     std::vector<Vec3> ring;
                     for (int i : l) ring.push_back(g.p[std::size_t(i)]);
                     const Plane p = bestPlane(ring);
                     std::vector<std::array<double, 2>> q;
                     std::vector<int> k;
                     for (auto& v : ring) k.push_back(int(q.size())), q.push_back({(v - p.origin).dot(p.xAxis), (v - p.origin).dot(p.yAxis)});
                     for (auto& t : mesh::triangulate(q, {k}))
                       if (std::max({t[0], t[1], t[2]}) < int(l.size())) m.f.push_back({l[std::size_t(t[0])], l[std::size_t(t[1])], l[std::size_t(t[2])]});
                   }
                 }
                 if (m.f.empty()) throw GeometryError("no loops of lines whose ends meet were found");
                 c.addResult(fresh(mesh::unified(mesh::compact(m))));
               }},
              {Opt::number("MaxSides", "4")}));
  {
    auto last = keyed(pt("Fourth corner (Enter: a triangle)"), "d");
    last.minCount = 0;
    auto def = flow({"3DFace", {}, "One mesh face by three or four corners; Chain=Yes goes on face after face", "Mesh", Persona::All,
                     {keyed(pt("First corner"), "a"), keyed(pt("Second corner"), "b"),
                      keyed(pt("Third corner"), "c"), last}, [](CommandContext& c) {
                       auto a = c.a();
                       Mesh m;
                       m.v = {a.point("a"), a.point("b"), a.point("c")};
                       m.f.push_back({0, 1, 2});
                       if (a.isPoint("d")) m.v.push_back(a.point("d")), m.f[0] = {0, 1, 2, 3};
                       // The edge the next face goes on from, turned so that both faces look the same way.
                       int p = a.isPoint("d") ? 3 : 0, q = 2;
                       for (int k = 0; a.on("Chain") && a.isPoint("e" + std::to_string(k)); ++k) {
                         const std::string f = "f" + std::to_string(k);
                         const int e = int(m.v.size());
                         m.v.push_back(a.point("e" + std::to_string(k)));
                         if (a.isPoint(f)) {
                           m.v.push_back(a.point(f));
                           m.f.push_back({p, q, e, e + 1});
                           p = e + 1, q = e;
                         } else {
                           m.f.push_back({p, q, e});
                           q = e;
                         }
                       }
                       if (mesh::area(m) < 1e-12) throw GeometryError("the corners must not lie on one line");
                       c.addResult(fresh(m));
                     }}, {OptionSpec::toggle("Chain", false)});
    def.next = [inputs = def.inputs](const Answers& a) -> std::optional<InputSpec> {
      for (const auto& in : inputs)
        if (!a.has(in.key)) return in;
      if (!a.on("Chain")) return std::nullopt;
      for (int k = 0; k < 10000; ++k) {
        const std::string e = "e" + std::to_string(k), f = "f" + std::to_string(k);
        if (!a.has(e)) {
          auto in = keyed(pt("Next face: third corner (Enter: done)"), e);
          in.minCount = 0, in.options = inputs[0].options;
          return in;
        }
        if (!a.isPoint(e)) return std::nullopt;
        if (!a.has(f)) {
          auto in = keyed(pt("Next face: fourth corner (Enter: a triangle)"), f);
          in.minCount = 0;
          return in;
        }
      }
      return std::nullopt;
    };
    add(r, std::move(def));
  }
}

// ---- from surfaces and back ------------------------------------------------------------------------

void registerConversions(CommandRegistry& r) {
  add(r, flow({"Mesh", {"M2"}, "Make a mesh from surfaces, polysurfaces and solids", "Mesh", Persona::All,
               {objs("Surfaces, polysurfaces or solids to mesh", hasFaces)}, [](CommandContext& c) {
                 auto a = c.a();
                 std::size_t faces = 0;
                 for (auto id : a.objects("a0")) {
                   const auto s = subd::smoothShape(*c.doc().get(id));
                   const double size = geom::boundingBox(s).diagonal();
                   double dist = a.num("MaxDistance", 0);
                   if (dist <= 0) dist = std::clamp(size * 0.002, 1e-4, 50.0);
                   double angle = std::clamp(a.num("MaxAngle", 20), 1.0, 90.0);
                   // Density, when it is given, sets both: 0 is coarse, 1 is very fine.
                   if (const double d = a.num("Density", -1); d >= 0) {
                     const double coarse = 1 - std::min(d, 1.0);
                     dist = std::clamp(size * (0.0002 + 0.02 * coarse * coarse), 1e-4, 100.0), angle = 4 + 41 * coarse;
                   }
                   Mesh m = mesh::fromShape(s, dist, angle, a.num("MaxEdgeLength", 0), a.on("Quads"));
                   faces += m.f.size();
                   addLike(c, id, mesh::toShape(m));
                 }
                 c.resultMessage = count(c.created.size(), "mesh", "meshes") + " with " + count(faces, "face");
               }},
              {Opt::number("MaxDistance", "0").as("Farthest from the surface (0 = by size)"), Opt::number("MaxAngle", "20"),
               Opt::number("MaxEdgeLength", "0").as("Longest edge (0 = any)"), Opt::toggle("Quads", true),
               Opt::number("Density", "-1", false).as("0 coarse to 1 fine; -1 uses the two above")}));
  add(r, {"ExtractRenderMesh", {}, "Copy the mesh that shaded views show", "Mesh", Persona::All, {objs("Objects", hasFaces)}, [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              const auto s = c.doc().get(id)->shape;
              addLike(c, id, mesh::toShape(mesh::fromShape(s, std::clamp(geom::boundingBox(s).diagonal() * 0.002, 1e-5, 50.0), 15, 0, false)));
            }
          }});
  add(r, flow({"ExtractAnalysisMesh", {"CurvatureColours", "CurvatureColors"}, "Copy a finer mesh, as the surface analysis displays use; Colours= paints it by the surface's curvature", "Mesh", Persona::All,
               {objs("Objects", hasFaces)}, [](CommandContext& c) {
                 const Answers a = c.a();
                 const std::string by = a.opt("Colours");
                 for (auto id : a.objects("a0")) {
                   const auto s = c.doc().get(id)->shape;
                   const double fine = std::clamp(geom::boundingBox(s).diagonal() * 0.0005, 1e-5, 20.0);
                   if (by.empty() || by == "None") {
                     addLike(c, id, mesh::toShape(mesh::fromShape(s, fine, 6, 0, false)));
                     continue;
                   }
                   // Face by face, so that each vertex knows the surface whose curvature it shows.
                   std::vector<MeshPtr> parts;
                   std::vector<double> value;
                   for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next()) {
                     const TopoDS_Face face = TopoDS::Face(x.Current());
                     auto part = std::make_shared<Mesh>(mesh::fromShape(face, fine * 4, 10, 0, false));
                     const BRepAdaptor_Surface surface(face);
                     const Handle(Geom_Surface) g = BRep_Tool::Surface(face);
                     double u0, u1, v0, v1;
                     BRepTools::UVBounds(face, u0, u1, v0, v1);
                     GeomAPI_ProjectPointOnSurf onto;
                     onto.Init(g, u0, u1, v0, v1);
                     for (auto& p : part->v) {
                       double k = 0;
                       onto.Perform(gp_Pnt(p.x, p.y, p.z));
                       if (onto.NbPoints()) {
                         double u, v;
                         onto.LowerDistanceParameters(u, v);
                         // A hair inside the edges: at a pole the surface has no curvature of its own to give.
                         u = std::clamp(u, u0 + (u1 - u0) * 1e-4, u1 - (u1 - u0) * 1e-4);
                         v = std::clamp(v, v0 + (v1 - v0) * 1e-4, v1 - (v1 - v0) * 1e-4);
                         BRepLProp_SLProps at(surface, u, v, 2, 1e-7);
                         if (at.IsCurvatureDefined()) {
                           const double k1 = at.MaxCurvature(), k2 = at.MinCurvature();
                           const double sharpest = std::max(std::abs(k1), std::abs(k2)), flattest = std::min(std::abs(k1), std::abs(k2));
                           k = by == "Gaussian" ? k1 * k2 : by == "Mean" ? std::abs(k1 + k2) / 2 : by == "MinRadius" ? sharpest : flattest;
                         }
                       }
                       value.push_back(k);
                     }
                     parts.push_back(part);
                   }
                   Mesh m = mesh::joined(parts);
                   if (m.v.size() != value.size()) throw GeometryError("the curvature could not be matched to the mesh");
                   // The scale: what Range gives, else what all but the most extreme twentieth lies within.
                   double top = a.num("Range", 0);
                   if (top <= 0) {
                     std::vector<double> sizes;
                     for (double k : value) sizes.push_back(std::abs(k));
                     std::sort(sizes.begin(), sizes.end());
                     top = sizes[std::size_t(double(sizes.size() - 1) * 0.95)];
                   }
                   top = std::max(top, 1e-12);
                   // Blue for least, green between, red for most; Gaussian has green at nought and blue for saddles.
                   auto place = [&](double k) { return std::clamp(by == "Gaussian" ? 0.5 + k / (2 * top) : k / top, 0.0, 1.0); };
                   auto paint = [](double t) {
                     const double red = std::clamp(2 * t - 1, 0.0, 1.0), green = 1 - std::abs(2 * t - 1), blue = std::clamp(1 - 2 * t, 0.0, 1.0);
                     return Color{std::uint8_t(std::lround(red * 255)), std::uint8_t(std::lround(green * 255)), std::uint8_t(std::lround(blue * 255)), 255};
                   };
                   m.color.clear();
                   for (double k : value) m.color.push_back(paint(place(k)));
                   // A view draws one colour to an object, so the copy comes as a group of bands, each painted its own.
                   constexpr int kBands = 9;
                   std::vector<std::vector<int>> bands(kBands);
                   for (std::size_t f = 0; f < m.f.size(); ++f) {
                     double k = 0;
                     for (int i = 0; i < m.f[f].size(); ++i) k += value[std::size_t(m.f[f][i])] / m.f[f].size();
                     bands[std::size_t(std::min(int(place(k) * kBands), kBands - 1))].push_back(int(f));
                   }
                   std::string group;
                   std::set<std::string> used;
                   for (auto& [other, o] : c.doc().state().objects) used.insert(o->groups.begin(), o->groups.end());
                   for (int i = 1; group.empty() || used.count(group); ++i) group = "Curvature" + std::to_string(i);
                   for (int b = 0; b < kBands; ++b) {
                     if (bands[std::size_t(b)].empty()) continue;
                     Object o;
                     o.shape = mesh::toShape(mesh::compact(mesh::withFaces(m, bands[std::size_t(b)])));
                     o.layer = c.doc().get(id)->layer;
                     o.color = paint((b + 0.5) / kBands);
                     o.groups = {group};
                     o.names = nameFresh(o.shape, nextTag("curvature"));
                     c.created.push_back(c.doc().add(std::move(o)));
                   }
                   c.print(by + " curvature: green to red up to " + fmt(top, 6) + (by == "Gaussian" ? " per mm squared, blue for saddles" : " per mm, blue where flat"));
                 }
               }},
              {Opt::list("Colours", {"None", "Gaussian", "Mean", "MaxRadius", "MinRadius"}, "None"), Opt::number("Range", "0", false).as("Curvature shown full red (0 = by itself)")}));
  add(r, flow({"MeshToNURB", {"MeshToBrep"}, "Turn meshes into polysurfaces with flat faces, or solids when closed", "Mesh", Persona::All, {meshes()},
               [](CommandContext& c) {
                 auto a = c.a();
                 for (auto id : a.objects("a0")) addLike(c, id, mesh::toBrep(*meshOf(c.doc(), id), a.on("MergeFlatFaces")));
                 if (a.on("DeleteInput"))
                   for (auto id : a.objects("a0")) c.doc().remove(id);
               }},
              {Opt::toggle("MergeFlatFaces", true), Opt::toggle("DeleteInput", false)}));
  add(r, {"ExtractUVMesh", {}, "Flat mesh of the texture coordinates of objects, one unit square large or at real size", "Mesh", Persona::All,
          {objs("Objects", cuttable), num("Mapping channel", "1"), choice("Size", {"UnitSquare", "RealSize"}, "UnitSquare")}, [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              const auto o = c.doc().get(id);
              const TextureMapping* ch = o->mapping ? o->mapping->channel(int(c.number(1))) : nullptr;
              auto own = mesh::of(o->shape);
              if (own && !ch && own->uv.empty()) throw GeometryError("this mesh has no texture coordinates");
              Mesh m = own && !ch ? *own : *mesh::of(mapping::asMesh(o->shape, ch ? *ch : TextureMapping{}));
              const double k = c.text(2) == "RealSize" && ch && ch->layout ? ch->layout->mmPerUnit : 1;
              for (std::size_t i = 0; i < m.v.size(); ++i) m.v[i] = c.cplane().toWorld(m.uv[i][0] * k, m.uv[i][1] * k);
              m.n.clear();
              addLike(c, id, mesh::toShape(mesh::withoutDegenerate(m, 1e-12)));
            }
          }});
  add(r, {"ApplyMesh", {}, "Lay a mesh's faces out on a surface, following its texture coordinates", "Mesh", Persona::All,
          {obj1("Mesh with the pattern of faces", isMesh), obj1("Surface to follow", [](const Object& o) { return o.kind() == GeomKind::Surface; })},
          [](CommandContext& c) {
            Mesh m = *meshOf(c.doc(), c.object(0));
            if (m.uv.empty()) throw GeometryError("this mesh has no texture coordinates; meshes made from surfaces have them");
            const TopoDS_Face f = TopoDS::Face(TopExp_Explorer(c.doc().get(c.object(1))->shape, TopAbs_FACE).Current());
            double u0, u1, v0, v1;
            BRepTools::UVBounds(f, u0, u1, v0, v1);
            std::array<double, 2> lo{1e300, 1e300}, hi{-1e300, -1e300};
            for (auto& q : m.uv)
              for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], q[k]), hi[k] = std::max(hi[k], q[k]);
            Handle(Geom_Surface) s = BRep_Tool::Surface(f);
            for (std::size_t i = 0; i < m.v.size(); ++i) {
              const double u = (m.uv[i][0] - lo[0]) / std::max(1e-12, hi[0] - lo[0]), v = (m.uv[i][1] - lo[1]) / std::max(1e-12, hi[1] - lo[1]);
              m.v[i] = occ::toVec(s->Value(u0 + (u1 - u0) * u, v0 + (v1 - v0) * v));
            }
            m.n.clear();
            c.addResult(fresh(m));
          }});
}

// ---- combining and cutting ------------------------------------------------------------------------

Mesh asMesh(const Document& d, ObjectId id) {
  const auto s = subd::smoothShape(*d.get(id));
  if (auto m = mesh::of(s)) return *m;
  return mesh::fromShape(s, std::clamp(geom::boundingBox(s).diagonal() * 0.001, 1e-4, 20.0), 12, 0, false);
}
Mesh together(const Document& d, const std::vector<ObjectId>& ids) {
  std::vector<MeshPtr> p;
  for (auto id : ids) p.push_back(std::make_shared<Mesh>(asMesh(d, id)));
  return p.size() == 1 ? *p[0] : mesh::joined(p);
}
// What cuts meshes: meshes and surfaces as they are; a curve as a wall standing square to the construction
// plane, tall enough to pass right through what it cuts.
Mesh cutting(const Document& d, const std::vector<ObjectId>& ids, const std::vector<ObjectId>& targets, const Vec3& up) {
  BBox reach;
  for (auto id : targets) reach.add(geom::boundingBox(d.get(id)->shape));
  std::vector<MeshPtr> p;
  for (auto id : ids) {
    const auto o = d.get(id);
    if (o->kind() != GeomKind::Curve) {
      p.push_back(std::make_shared<Mesh>(asMesh(d, id)));
      continue;
    }
    BBox all = reach;
    all.add(geom::boundingBox(o->shape));
    const double far = all.diagonal() + 1;
    const TopoDS_Shape wall = geom::extrude(geom::move({o->shape, {}}, up * -far), up * (2 * far), false).shape;
    p.push_back(std::make_shared<Mesh>(mesh::fromShape(wall, std::clamp(all.diagonal() * 0.0005, 1e-4, 20.0), 6, 0, false)));
  }
  return p.size() == 1 ? *p[0] : mesh::joined(p);
}
// Several cutters that may overlap: their union when all are closed, else side by side.
Mesh cutter(const Document& d, const std::vector<ObjectId>& ids) {
  Mesh m = asMesh(d, ids[0]);
  for (std::size_t i = 1; i < ids.size(); ++i) {
    const Mesh b = asMesh(d, ids[i]);
    m = mesh::closed(m) && mesh::closed(b) ? mesh::boolean(m, b, mesh::Bool::Union)
                                           : mesh::joined({std::make_shared<Mesh>(m), std::make_shared<Mesh>(b)});
  }
  return m;
}
void needClosed(const Mesh& m, const char* what) {
  if (!mesh::closed(m)) throw GeometryError(std::string(what) + " must be closed meshes; FillMeshHoles or MeshRepair can close them");
}

void registerCombining(CommandRegistry& r) {
  auto del = Opt::toggle("DeleteInput", true);
  // Surfaces and solids go in as meshes of themselves, as in Rhino.
  auto meshable = [](const Object& o) { return o.kind() == GeomKind::Mesh || hasFaces(o); };
  auto taken = [](const Document& d, ObjectId id) {
    return std::make_shared<Mesh>(asMesh(d, refObject(id)));
  };
  add(r, flow({"MeshBooleanUnion", {}, "Join closed meshes that overlap into one", "Mesh", Persona::All, {objs("Closed meshes or solids to join", meshable, 2)},
               [taken](CommandContext& c) {
                 auto a = c.a();
                 auto ids = a.objects("a0");
                 Mesh m = *taken(c.doc(), ids[0]);
                 needClosed(m, "the parts");
                 for (std::size_t i = 1; i < ids.size(); ++i) {
                   auto b = taken(c.doc(), ids[i]);
                   needClosed(*b, "the parts");
                   m = mesh::boolean(m, *b, mesh::Bool::Union);
                 }
                 addLike(c, ids[0], mesh::toShape(m));
                 if (a.on("DeleteInput"))
                   for (auto id : ids) c.doc().remove(id);
               }},
              {del}));
  auto pair = [&](const char* name, const char* help, mesh::Bool op) {
    add(r, flow({name, {}, help, "Mesh", Persona::All, {objs(op == mesh::Bool::Difference ? "Meshes to take away from" : "First set of meshes", meshable),
                                                       objs(op == mesh::Bool::Difference ? "Meshes to take away" : "Second set of meshes", meshable)},
                 [op, taken](CommandContext& c) {
                   auto a = c.a();
                   auto first = a.objects("a0"), second = a.objects("a1");
                   std::erase_if(second, [&](ObjectId id) { return std::find(first.begin(), first.end(), id) != first.end(); });
                   if (second.empty()) throw GeometryError("the second set must hold other meshes than the first");
                   const Mesh b = cutter(c.doc(), second);
                   needClosed(b, "the meshes to cut with");
                   int gone = 0;
                   for (auto id : first) {
                     auto m = taken(c.doc(), id);
                     try {
                       addLike(c, id, mesh::toShape(mesh::boolean(*m, b, op)));
                     } catch (const GeometryError&) {
                       ++gone;  // nothing left of this one
                     }
                   }
                   if (c.created.empty()) throw GeometryError(op == mesh::Bool::Intersection ? "the meshes do not overlap" : "nothing would be left");
                   if (gone) c.resultMessage = count(std::size_t(gone), "mesh", "meshes") + " vanished completely";
                   if (a.on("DeleteInput")) {
                     for (auto id : first) c.doc().remove(id);
                     for (auto id : second) c.doc().remove(id);
                   }
                 }},
                {del}));
  };
  pair("MeshBooleanDifference", "Cut the volume of closed meshes away from others", mesh::Bool::Difference);
  pair("MeshBooleanIntersection", "Keep only what two sets of closed meshes share", mesh::Bool::Intersection);
  add(r, flow({"MeshBooleanSplit", {}, "Divide closed meshes into the parts inside and outside of others", "Mesh", Persona::All,
               {objs("Meshes or solids to split", meshable), objs("Meshes or solids to cut with", meshable)}, [taken](CommandContext& c) {
                 auto a = c.a();
                 const Mesh b = cutter(c.doc(), a.objects("a1"));
                 needClosed(b, "the meshes to cut with");
                 std::vector<ObjectId> divided;
                 for (auto id : a.objects("a0")) {
                   auto m = taken(c.doc(), id);
                   needClosed(*m, "the meshes to split");
                   std::vector<TopoDS_Shape> parts;
                   for (auto op : {mesh::Bool::Difference, mesh::Bool::Intersection}) try {
                       parts.push_back(mesh::toShape(mesh::boolean(*m, b, op)));
                     } catch (const GeometryError&) {
                     }
                   // A mesh the cutter misses stays as it is: no second copy, and it is not deleted.
                   if (parts.size() < 2) {
                     c.print("One mesh was not divided: the cutter does not pass through it");
                     continue;
                   }
                   for (auto& part : parts) addLike(c, id, part);
                   divided.push_back(id);
                 }
                 if (divided.empty()) throw GeometryError("the cutter does not pass through any of the meshes");
                 if (a.on("DeleteInput")) {
                   for (auto id : divided) c.doc().remove(id);
                   for (auto id : a.objects("a1"))
                     if (c.doc().get(id)) c.doc().remove(id);
                 }
               }},
              {Opt::toggle("DeleteInput", false)}));
  add(r, {"MeshIntersect", {}, "Curves where meshes and surfaces cross", "Mesh", Persona::All, {objs("Meshes and surfaces that cross", meshable, 2)},
          [](CommandContext& c) {
            auto ids = c.objects(0);
            std::vector<Mesh> m;
            for (auto id : ids) m.push_back(asMesh(c.doc(), id));
            for (std::size_t i = 0; i < m.size(); ++i)
              for (std::size_t j = i + 1; j < m.size(); ++j) addLines(c, mesh::meet(m[i], m[j]), "cut");
            if (c.created.empty()) c.resultMessage = "The meshes do not cross";
          }});
  add(r, {"MeshSelfIntersect", {}, "Curves where a mesh passes through itself", "Mesh", Persona::All, {meshes()}, [](CommandContext& c) {
            for (auto id : c.objects(0)) addLines(c, mesh::selfMeet(*meshOf(c.doc(), id)), "cut");
            if (c.created.empty()) c.resultMessage = "No place where a mesh crosses itself";
          }});
  auto cuts = [](const Object& o) { return o.kind() == GeomKind::Mesh || hasFaces(o) || o.kind() == GeomKind::Curve; };
  add(r, {"MeshSplit", {}, "Cut meshes into pieces where other meshes, surfaces or curves (seen from above) pass through them", "Mesh", Persona::All,
          {objs("Meshes to split", isMesh), objs("Cutting meshes, surfaces or curves", cuts)}, [](CommandContext& c) {
            auto cut = c.objects(1);
            int whole = 0;
            for (auto id : c.objects(0)) {
              auto with = cut;
              std::erase(with, id);
              if (with.empty()) continue;
              auto p = mesh::split(*meshOf(c.doc(), id), cutting(c.doc(), with, {id}, c.cplane().normal()));
              if (p.size() < 2) {
                ++whole;
                continue;
              }
              for (auto& m : p) addLike(c, id, mesh::toShape(m));
              c.doc().remove(id);
            }
            if (c.created.empty()) throw GeometryError("the cutters do not divide the mesh; they must pass all the way through it");
            if (whole) c.resultMessage = count(std::size_t(whole), "mesh was", "meshes were") + " not divided";
          }});
  add(r, {"MeshTrim", {}, "Cut meshes with others (or curves, seen from above) and take away the piece you click", "Mesh", Persona::All,
          {objs("Cutting meshes, surfaces or curves", cuts), obj1("Mesh to trim", isMesh),
           [] {
             auto s = pt("Click the piece to take away");
             s.onObject = 1;
             return s;
           }()},
          [](CommandContext& c) {
            const ObjectId id = c.object(1);
            auto with = c.objects(0);
            std::erase(with, id);
            if (with.empty()) throw GeometryError("the cutter must be another object");
            auto p = mesh::split(*meshOf(c.doc(), id), cutting(c.doc(), with, {id}, c.cplane().normal()));
            if (p.size() < 2) throw GeometryError("the cutters do not divide the mesh; they must pass all the way through it");
            std::size_t best = 0;
            double d = 1e300;
            for (std::size_t i = 0; i < p.size(); ++i)
              if (double e = (mesh::closestPoint(p[i], c.point(2)) - c.point(2)).length(); e < d) d = e, best = i;
            std::vector<MeshPtr> rest;
            for (std::size_t i = 0; i < p.size(); ++i)
              if (i != best) rest.push_back(std::make_shared<Mesh>(p[i]));
            replaceMesh(c, id, rest.size() == 1 ? *rest[0] : mesh::matchedEdges(mesh::joined(rest), 1e-5));
            c.created.push_back(id);
          }});
  add(r, {"SplitMeshWithCurve", {}, "Cut meshes along curves seen square to the construction plane", "Mesh", Persona::All, {meshes(), objs("Curves", isCurve)},
          [](CommandContext& c) {
            const Vec3 n = c.cplane().normal();
            for (auto id : c.objects(0)) {
              auto m = meshOf(c.doc(), id);
              double lo = 1e300, hi = -1e300;
              for (auto& v : m->v) lo = std::min(lo, v.dot(n)), hi = std::max(hi, v.dot(n));
              const double room = (hi - lo) * 0.05 + 1;
              Mesh wall;
              for (auto k : c.objects(1)) {
                auto l = outlineOf(c.doc().get(k)->shape, 0.05);
                const int b = int(wall.v.size());
                for (auto& p : l) wall.v.push_back(p + n * (lo - room - p.dot(n))), wall.v.push_back(p + n * (hi + room - p.dot(n)));
                for (int i = 0; i + 1 < int(l.size()); ++i) wall.f.push_back({b + 2 * i, b + 2 * i + 2, b + 2 * i + 3, b + 2 * i + 1});
              }
              auto p = mesh::split(*m, wall);
              if (p.size() < 2) continue;
              for (auto& x : p) addLike(c, id, mesh::toShape(x));
              c.doc().remove(id);
            }
            if (c.created.empty()) throw GeometryError("the curves do not divide the mesh; they must reach across it");
          }});
  add(r, {"MeshOutline", {}, "Outline of meshes as seen in the view, drawn on the construction plane", "Mesh", Persona::All, {objs("Meshes", meshable)},
          [](CommandContext& c) {
            const Vec3 n = towardViewer(c);
            // Drawn on the construction plane along the line of sight; seen edge on, on a plane facing the view.
            Plane p = c.cplane();
            if (std::abs(n.dot(p.normal())) < 0.1) p.xAxis = c.view().screen.xAxis, p.yAxis = c.view().screen.yAxis;
            const Vec3 on = p.normal();
            for (auto id : c.objects(0)) {
              const Mesh m = asMesh(c.doc(), id);
              const mesh::Topology t(m);
              std::vector<std::array<double, 2>> q;
              for (int i : t.first) {
                const Vec3 at = m.v[i] - n * ((m.v[i] - p.origin).dot(on) / n.dot(on));
                q.push_back({(at - p.origin).dot(p.xAxis), (at - p.origin).dot(p.yAxis)});
              }
              // Edges that can lie on the outline: open ones, and those between a face towards us and one away.
              std::vector<std::array<int, 2>> lines;
              for (auto& e : t.edges) {
                int front = 0, back = 0;
                for (auto& u : e.uses) (mesh::faceNormal(m, u[0]).dot(n) > 1e-9 ? front : back)++;
                if (e.uses.size() == 1 || (front && back)) lines.push_back({e.a, e.b});
              }
              std::vector<int> used(q.size(), -1);
              std::vector<std::array<double, 2>> pts;
              for (auto& l : lines)
                for (int& k : l) {
                  if (used[std::size_t(k)] < 0) used[std::size_t(k)] = int(pts.size()), pts.push_back(q[std::size_t(k)]);
                  k = used[std::size_t(k)];
                }
              const auto cells = mesh::triangulate(pts, {}, lines);
              // A cell is covered when a face of the mesh lies over its middle.
              struct T2 {
                std::array<double, 2> a, b, c;
              };
              std::vector<T2> tri;
              BBox b;
              for (auto& f : mesh::triangles(m)) tri.push_back({q[std::size_t(t.at[f[0]])], q[std::size_t(t.at[f[1]])], q[std::size_t(t.at[f[2]])]});
              for (auto& x : q) b.add({x[0], x[1], 0});
              const int cellsAcross = std::clamp(int(std::sqrt(double(tri.size()))), 1, 400);
              const double w = std::max(1e-9, b.size().x) / cellsAcross, h = std::max(1e-9, b.size().y) / cellsAcross;
              std::vector<std::vector<int>> bin(std::size_t(cellsAcross * cellsAcross));
              auto col = [&](double x) { return std::clamp(int((x - b.min.x) / w), 0, cellsAcross - 1); };
              auto row = [&](double y) { return std::clamp(int((y - b.min.y) / h), 0, cellsAcross - 1); };
              for (std::size_t i = 0; i < tri.size(); ++i) {
                const auto& f = tri[i];
                for (int y = row(std::min({f.a[1], f.b[1], f.c[1]})); y <= row(std::max({f.a[1], f.b[1], f.c[1]})); ++y)
                  for (int x = col(std::min({f.a[0], f.b[0], f.c[0]})); x <= col(std::max({f.a[0], f.b[0], f.c[0]})); ++x)
                    bin[std::size_t(y * cellsAcross + x)].push_back(int(i));
              }
              auto coveredAt = [&](double x, double y) {
                for (int i : bin[std::size_t(row(y) * cellsAcross + col(x))]) {
                  const auto& f = tri[std::size_t(i)];
                  auto side = [&](const auto& s, const auto& e) { return (e[0] - s[0]) * (y - s[1]) - (e[1] - s[1]) * (x - s[0]); };
                  const double s1 = side(f.a, f.b), s2 = side(f.b, f.c), s3 = side(f.c, f.a);
                  if ((s1 >= 0 && s2 >= 0 && s3 >= 0) || (s1 <= 0 && s2 <= 0 && s3 <= 0)) return true;
                }
                return false;
              };
              std::map<std::array<int, 2>, int> rim;
              for (auto& f : cells) {
                const double x = (pts[std::size_t(f[0])][0] + pts[std::size_t(f[1])][0] + pts[std::size_t(f[2])][0]) / 3;
                const double y = (pts[std::size_t(f[0])][1] + pts[std::size_t(f[1])][1] + pts[std::size_t(f[2])][1]) / 3;
                if (!coveredAt(x, y)) continue;
                for (int e = 0; e < 3; ++e) ++rim[{std::min(f[std::size_t(e)], f[std::size_t((e + 1) % 3)]), std::max(f[std::size_t(e)], f[std::size_t((e + 1) % 3)])}];
              }
              std::vector<std::array<Vec3, 2>> seg;
              for (auto& [e, k] : rim)
                if (k == 1) seg.push_back({p.toWorld(pts[std::size_t(e[0])][0], pts[std::size_t(e[0])][1]), p.toWorld(pts[std::size_t(e[1])][0], pts[std::size_t(e[1])][1])});
              addLines(c, mesh::chained(std::move(seg), 1e-5), "outline");
            }
            if (c.created.empty()) throw GeometryError("the mesh has no outline from this side");
          }});
  add(r, {"PolylineOnMesh", {}, "Polyline that lies on a mesh, by clicking points on it", "Mesh", Persona::All,
          {obj1("Mesh to draw on", isMesh),
           [] {
             auto s = pts("Points on the mesh. Enter when done", 2);
             s.onObject = 0;
             return s;
           }()},
          [](CommandContext& c) {
            auto m = meshOf(c.doc(), c.object(0));
            const mesh::Topology t(*m);
            std::vector<Vec3> out;
            auto p = c.points(1);
            for (auto& q : p) q = mesh::closestPoint(*m, q);
            for (std::size_t i = 0; i < p.size(); ++i) {
              if (i == 0) {
                out.push_back(p[0]);
                continue;
              }
              // Cut the mesh with the plane through both points and the faces' direction there; keep the stretch between them.
              int f0 = 0, f1 = 0;
              mesh::closestPoint(*m, p[i - 1], &f0), mesh::closestPoint(*m, p[i], &f1);
              const Vec3 n = mesh::faceNormal(*m, f0) + mesh::faceNormal(*m, f1), d = p[i] - p[i - 1];
              std::vector<Vec3> way;
              if (Vec3 side = d.cross(n).normalized(); side.length() > 0.5 && f0 != f1) {
                const Vec3 x = d.normalized();
                double best = 1e300;
                for (auto l : mesh::section(*m, {p[i - 1], x, side.cross(x)})) {
                  const bool ring = closedLine(l);
                  auto put = [&](const Vec3& q) {
                    std::size_t at = 0;
                    double e = 1e300;
                    Vec3 on;
                    for (std::size_t k = 1; k < l.size(); ++k) {
                      const Vec3 u = l[k] - l[k - 1];
                      const double s = std::clamp((q - l[k - 1]).dot(u) / std::max(1e-300, u.dot(u)), 0.0, 1.0);
                      const Vec3 h = l[k - 1] + u * s;
                      if (double g = (h - q).length(); g < e) e = g, at = k, on = h;
                    }
                    if ((on - q).length() > 1e-3) return false;
                    l.insert(l.begin() + std::ptrdiff_t(at), q);
                    return true;
                  };
                  if (!put(p[i - 1]) || !put(p[i])) continue;
                  auto find = [&](const Vec3& q) {
                    for (std::size_t k = 0; k < l.size(); ++k)
                      if (l[k] == q) return k;
                    return std::size_t(0);
                  };
                  const std::size_t s = find(p[i - 1]), e = find(p[i]);
                  auto stretch = [&](int step) {
                    std::vector<Vec3> w{l[s]};
                    const std::size_t size = ring ? l.size() - 1 : l.size();
                    for (std::size_t k = s, g = 0; k != e && g <= l.size(); ++g) {
                      if (!ring && ((step > 0 && k + 1 >= size) || (step < 0 && k == 0))) return std::vector<Vec3>{};
                      k = (k + size + std::size_t(step + int(size))) % size;
                      w.push_back(l[k]);
                      if (l[k] == l[e]) break;
                    }
                    return w;
                  };
                  for (int step : {1, -1}) {
                    auto w = stretch(step);
                    double len = 0;
                    for (std::size_t k = 1; k < w.size(); ++k) len += (w[k] - w[k - 1]).length();
                    if (w.size() > 1 && len < best) best = len, way = w;
                  }
                }
              }
              if (way.empty()) way = {p[i - 1], p[i]};
              for (std::size_t k = 1; k < way.size(); ++k)
                if ((way[k] - out.back()).length() > 1e-7) out.push_back(way[k]);
            }
            if (out.size() < 2) throw GeometryError("the points must differ");
            c.addResult(out.size() == 2 ? geom::line(out[0], out[1]) : geom::polyline(out));
          }});
}

// ---- point clouds: one object of many points -------------------------------------------------------

NamedShape cloud(const std::vector<Vec3>& p) {
  BRep_Builder b;
  TopoDS_Compound s;
  b.MakeCompound(s);
  for (auto& q : p) b.Add(s, BRepBuilderAPI_MakeVertex(occ::P(q)).Vertex());
  return {s, {}};
}
bool isPoints(const Object& o) { return o.kind() == GeomKind::Point && !o.annotation; }
bool isCloud(const Object& o) { return isPoints(o) && o.shape.ShapeType() == TopAbs_COMPOUND; }

void registerClouds(CommandRegistry& r) {
  add(r, {"PointCloud", {}, "Gather points, and the vertices of meshes, into one point cloud", "Points", Persona::All,
          {objs("Points, point clouds or meshes", [](const Object& o) { return isPoints(o) || isMesh(o); })}, [](CommandContext& c) {
            std::vector<Vec3> all;
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              const auto p = isMesh(*o) ? mesh::of(o->shape)->v : pointsOf(o->shape);
              all.insert(all.end(), p.begin(), p.end());
              if (!isMesh(*o)) c.doc().remove(id);
            }
            c.addResult(cloud(all));
            c.resultMessage = "Point cloud of " + count(all.size(), "point");
          }});
  add(r, flow({"ReducePointCloud", {}, "Thin a point cloud out evenly", "Points", Persona::All, {objs("Point clouds", isCloud), keyed(num("How many points to keep", "1000"), "keep")},
               [](CommandContext& c) {
                 auto a = c.a();
                 for (auto id : a.objects("a0")) {
                   auto p = pointsOf(c.doc().get(id)->shape);
                   const std::size_t keep = std::size_t(std::max(1.0, a.number("keep")));
                   if (p.size() <= keep) continue;
                   std::vector<Vec3> out;
                   for (std::size_t i = 0; i < keep; ++i) out.push_back(p[i * p.size() / keep]);
                   c.doc().replaceShape(id, cloud(out).shape, {});
                 }
               }}));
  // A cloud has no surface, so a section takes the points close to the plane and strings them up.
  auto slice = [](CommandContext& c, const std::vector<Vec3>& p, const Plane& s, double reach, bool curves) {
    const Vec3 n = s.normal();
    std::vector<Vec3> q;
    for (auto& v : p)
      if (std::abs((v - s.origin).dot(n)) <= reach) q.push_back(v - n * (v - s.origin).dot(n));
    if (q.size() < 2) return;
    if (!curves) {
      c.addResult(cloud(q));
      return;
    }
    // Nearest neighbour after nearest neighbour; a jump of many usual steps begins a new line.
    std::vector<double> step;
    std::vector<char> used(q.size(), 0);
    std::vector<Vec3> line{q[0]};
    used[0] = 1;
    std::vector<std::vector<Vec3>> lines;
    for (std::size_t k = 1; k < q.size(); ++k) {
      std::size_t best = 0;
      double d = 1e300;
      for (std::size_t i = 0; i < q.size(); ++i)
        if (!used[i])
          if (double e = (q[i] - line.back()).length(); e < d) d = e, best = i;
      used[best] = 1;
      double usual = d;
      if (!step.empty()) {
        auto t = step;
        std::nth_element(t.begin(), t.begin() + std::ptrdiff_t(t.size() / 2), t.end());
        usual = t[t.size() / 2];
      }
      if (d > 6 * usual) lines.push_back(line), line.clear();
      step.push_back(d);
      line.push_back(q[best]);
    }
    lines.push_back(line);
    for (auto& l : lines)
      if (l.size() > 2 && (l.front() - l.back()).length() < 3 * step[step.size() / 2]) l.push_back(l.front());
    std::erase_if(lines, [](auto& l) { return l.size() < 2; });
    addLines(c, lines, "section");
  };
  add(r, flow({"PointCloudSection", {}, "Curves or points where a vertical plane passes a point cloud", "Points", Persona::All,
               {objs("Point clouds", isCloud), keyed(pt("Start of section"), "p"), keyed(pt("End of section"), "q")}, [slice](CommandContext& c) {
                 auto a = c.a();
                 const Vec3 d = (a.point("q") - a.point("p")).normalized();
                 if (d.length() < 0.5) throw GeometryError("the two points must differ");
                 for (auto id : a.objects("a0"))
                   slice(c, pointsOf(c.doc().get(id)->shape), {a.point("p"), d, a.cplane.normal()}, std::max(1e-6, a.num("MaxDistance", 1)), a.on("Curves"));
                 if (c.created.empty()) throw GeometryError("no points close enough to that plane; raise MaxDistance");
               }},
              {Opt::number("MaxDistance", "1"), Opt::toggle("Curves", true)}));
  add(r, flow({"PointCloudContour", {}, "Curves or points through a point cloud at even spacing", "Points", Persona::All,
               {objs("Point clouds", isCloud), keyed(pt("Contour plane base point"), "p"), keyed(pt("Direction square to the contour planes"), "q"),
                keyed(num("Distance between contours", "10"), "step")},
               [slice](CommandContext& c) {
                 auto a = c.a();
                 const Vec3 n = (a.point("q") - a.point("p")).normalized();
                 const double step = a.number("step");
                 if (n.length() < 0.5 || step <= 0) throw GeometryError("the direction and the distance must not be zero");
                 const Vec3 x = n.cross(std::abs(n.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}).normalized();
                 for (auto id : a.objects("a0")) {
                   auto p = pointsOf(c.doc().get(id)->shape);
                   double lo = 1e300, hi = -1e300;
                   for (auto& v : p) lo = std::min(lo, (v - a.point("p")).dot(n)), hi = std::max(hi, (v - a.point("p")).dot(n));
                   if ((hi - lo) / step > 5000) throw GeometryError("that would make more than 5000 contours");
                   for (double k = std::ceil(lo / step); k * step <= hi; ++k)
                     slice(c, p, {a.point("p") + n * (k * step), x, n.cross(x)}, std::max(1e-6, a.num("MaxDistance", 1)), a.on("Curves"));
                 }
                 if (c.created.empty()) throw GeometryError("no points close enough to the planes; raise MaxDistance");
               }},
              {Opt::number("MaxDistance", "1"), Opt::toggle("Curves", true)}));
}

}  // namespace

void registerMeshCommands(CommandRegistry& r) {
  registerShapes(r);
  registerFromCurves(r);
  registerConversions(r);
  registerCombining(r);
  registerClouds(r);
}

}  // namespace ak
