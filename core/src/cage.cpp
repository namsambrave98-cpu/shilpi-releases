// Cage editing: see cage.hpp. Also the commands Cage, CageEdit, ReleaseFromCage, SelCaptives,
// SelControls and ExtractOriginalCaptives.
#include <akriti/cage.hpp>

#include "curve_chain.hpp"
#include "nurbs_core.hpp"
#include "xform.hpp"

#include <akriti/mesh.hpp>
#include <akriti/nurbs.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GC_MakeSegment.hxx>
#include <GeomConvert.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_Curve.hxx>
#include <Geom_Surface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TopExp.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Vertex.hxx>

#include <algorithm>
#include <array>

namespace ak::cage {

namespace {

constexpr double kFlat = 1e-7;  // two points of a cage never quite meet: an edge needs a length

// The weights of n control points at t for a curve of degree p that starts and ends on its
// outer points, with evenly spaced knots, and how they change with t.
void basis(int n, int p, double t, std::vector<double>& w, std::vector<double>& d) {
  const int spans = n - p;
  auto knot = [&](int i) { return std::clamp(double(i - p) / spans, 0.0, 1.0); };
  auto level = [&](int deg) {
    std::vector<double> b(std::size_t(n + p), 0.0);
    const int k = std::clamp(int(t * spans), 0, spans - 1) + p;
    b[std::size_t(k)] = 1;
    for (int q = 1; q <= deg; ++q)
      for (int i = 0; i + q < n + p; ++i) {
        const double a = knot(i + q) - knot(i), c = knot(i + q + 1) - knot(i + 1);
        b[std::size_t(i)] = (a > 0 ? (t - knot(i)) / a * b[std::size_t(i)] : 0) + (c > 0 ? (knot(i + q + 1) - t) / c * b[std::size_t(i + 1)] : 0);
      }
    return b;
  };
  const auto hi = level(p), lo = level(p - 1);
  w.assign(hi.begin(), hi.begin() + n), d.resize(std::size_t(n));
  for (int i = 0; i < n; ++i) {
    const double a = knot(i + p) - knot(i), c = knot(i + p + 1) - knot(i + 1);
    d[std::size_t(i)] = p * ((a > 0 ? lo[std::size_t(i)] / a : 0) - (c > 0 ? lo[std::size_t(i + 1)] / c : 0));
  }
}

struct Volume {
  CageGrid g;
  std::vector<Vec3> p;
  struct At {
    Vec3 point, du, dv, dw;
  };
  // Outside 0..1 it goes on straight, as the border runs there.
  At at(const Vec3& t) const {
    const Vec3 c{std::clamp(t.x, 0.0, 1.0), std::clamp(t.y, 0.0, 1.0), std::clamp(t.z, 0.0, 1.0)};
    std::vector<double> a, da, b, db, e, de;
    basis(g.nx, g.px, c.x, a, da), basis(g.ny, g.py, c.y, b, db), basis(g.nz, g.pz, c.z, e, de);
    At r;
    for (int k = 0; k < g.nz; ++k)
      for (int j = 0; j < g.ny; ++j) {
        const double y = b[std::size_t(j)], z = e[std::size_t(k)], dy = db[std::size_t(j)], dz = de[std::size_t(k)];
        if (y == 0 && z == 0 && dy == 0 && dz == 0) continue;
        for (int i = 0; i < g.nx; ++i) {
          const Vec3& q = p[std::size_t((k * g.ny + j) * g.nx + i)];
          const double x = a[std::size_t(i)];
          r.point += q * (x * y * z), r.du += q * (da[std::size_t(i)] * y * z), r.dv += q * (x * dy * z), r.dw += q * (x * y * dz);
        }
      }
    r.point += r.du * (t.x - c.x) + r.dv * (t.y - c.y) + r.dw * (t.z - c.z);
    return r;
  }
  // The place in the cage that lies at q.
  Vec3 find(const Vec3& q) const {
    Vec3 t{0.5, 0.5, 0.5};
    double was = 1e300;
    for (int it = 0; it < 60; ++it) {
      const At a = at(t);
      const Vec3 e = q - a.point;
      if (e.length() < 1e-9 * (1 + q.length())) return t;
      const double det = a.du.dot(a.dv.cross(a.dw));
      if (std::abs(det) < 1e-14 * a.du.length() * a.dv.length() * a.dw.length() || det == 0) throw GeometryError("the cage is flat somewhere; it needs some depth in every direction");
      Vec3 s{e.dot(a.dv.cross(a.dw)) / det, a.du.dot(e.cross(a.dw)) / det, a.du.dot(a.dv.cross(e)) / det};
      if (e.length() >= was * 0.999 && it > 12) s = s * 0.5;
      const double big = std::max({std::abs(s.x), std::abs(s.y), std::abs(s.z)});
      if (it < 20 && big > 2) s = s * (2 / big);
      was = e.length(), t += s;
    }
    if (was > 1e-4 * (1 + q.length())) throw GeometryError("a point could not be found in the cage; its starting shape folds over itself");
    return t;
  }
};

int count(const CageGrid& g) { return g.nx * g.ny * g.nz; }

// The turn that carries direction a onto b by the shortest way.
Vec3 turned(const Vec3& v, const Vec3& a, const Vec3& b) {
  const Vec3 axis = a.cross(b);
  const double s = axis.length(), c = a.dot(b);
  if (s < 1e-12) return c > 0 ? v : v * -1.0;
  const Vec3 k = axis / s;
  return v * c + k.cross(v) * s + k * (k.dot(v) * (1 - c));
}

double fade(double away, double falloff) {
  if (away <= 0) return 1;
  if (falloff <= 0 || away >= falloff) return 0;
  const double t = 1 - away / falloff;
  return t * t * (3 - 2 * t);
}

TopoDS_Shape bent(const TopoDS_Shape& s, const std::function<Vec3(const Vec3&)>& w) {
  if (classify(s) != GeomKind::Point) return srf::deform(s, w);
  BRep_Builder b;
  TopoDS_Compound all;
  b.MakeCompound(all);
  int n = 0;
  TopoDS_Shape one;
  for (TopExp_Explorer x(s, TopAbs_VERTEX); x.More(); x.Next(), ++n) b.Add(all, one = geom::point(w(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(x.Current()))))).shape);
  return n == 1 ? one : TopoDS_Shape(all);
}

}  // namespace

Object lattice(const std::vector<Vec3>& p, const CageGrid& g) {
  for (auto [n, d] : {std::pair{g.nx, g.px}, {g.ny, g.py}, {g.nz, g.pz}})
    if (n < 2 || n > 100 || d < 1 || d >= n) throw GeometryError("a cage needs 2 or more points each way, and more of them than the degree");
  if (int(p.size()) != count(g)) throw GeometryError("the cage has the wrong number of points");
  BRep_Builder b;
  TopoDS_Compound all;
  b.MakeCompound(all);
  auto at = [&](int i, int j, int k) { return p[std::size_t((k * g.ny + j) * g.nx + i)]; };
  auto edge = [&](Vec3 a, Vec3 c) {
    if ((a - c).length() < kFlat) c = a + Vec3{0, 0, kFlat * 2};
    b.Add(all, BRepBuilderAPI_MakeEdge(occ::P(a), occ::P(c)).Edge());
  };
  for (int k = 0; k < g.nz; ++k)
    for (int j = 0; j < g.ny; ++j)
      for (int i = 0; i + 1 < g.nx; ++i) edge(at(i, j, k), at(i + 1, j, k));
  for (int k = 0; k < g.nz; ++k)
    for (int i = 0; i < g.nx; ++i)
      for (int j = 0; j + 1 < g.ny; ++j) edge(at(i, j, k), at(i, j + 1, k));
  for (int j = 0; j < g.ny; ++j)
    for (int i = 0; i < g.nx; ++i)
      for (int k = 0; k + 1 < g.nz; ++k) edge(at(i, j, k), at(i, j, k + 1));
  Object o;
  o.shape = all, o.cage = g, o.name = "Cage";
  return o;
}

Object boxed(const Vec3& corner, const Vec3& x, const Vec3& y, const Vec3& z, const CageGrid& g) {
  if (std::abs(x.cross(y).dot(z)) < 1e-12) throw GeometryError("the cage needs a width, a depth and a height");
  std::vector<Vec3> p;
  for (int k = 0; k < g.nz; ++k)
    for (int j = 0; j < g.ny; ++j)
      for (int i = 0; i < g.nx; ++i) p.push_back(corner + x * (double(i) / (g.nx - 1)) + y * (double(j) / (g.ny - 1)) + z * (double(k) / (g.nz - 1)));
  return lattice(p, g);
}

namespace {
std::vector<Vec3> pointsOf(const TopoDS_Shape& s, const CageGrid& g) {
  // The first edges run along x: each gives its first point, and the last of a row its end too.
  std::vector<Vec3> p;
  int i = 0;
  for (TopExp_Explorer x(s, TopAbs_EDGE); x.More() && int(p.size()) < count(g); x.Next()) {
    const TopoDS_Edge e = TopoDS::Edge(x.Current());
    p.push_back(occ::toVec(BRep_Tool::Pnt(TopExp::FirstVertex(e, true))));
    if (++i == g.nx - 1) p.push_back(occ::toVec(BRep_Tool::Pnt(TopExp::LastVertex(e, true)))), i = 0;
  }
  if (int(p.size()) != count(g)) throw GeometryError("the cage is damaged");
  return p;
}
}  // namespace

std::vector<Vec3> points(const Object& o) {
  if (!o.cage) throw GeometryError("that is not a cage");
  return pointsOf(o.shape, *o.cage);
}

TopoDS_Shape movePoints(const Object& o, const std::vector<int>& which, const Vec3& delta) {
  auto p = points(o);
  for (int i : which) {
    if (i < 0 || i >= int(p.size())) throw GeometryError("no such cage point");
    p[std::size_t(i)] += delta;
  }
  return lattice(p, *o.cage).shape;
}

std::function<Vec3(const Vec3&)> warp(const TopoDS_Shape& was, const TopoDS_Shape& now, const CaptiveLink& link) {
  const bool local = link.local;
  const double falloff = link.falloff;
  if (link.grid) {
    const Volume a{*link.grid, pointsOf(was, *link.grid)}, b{*link.grid, pointsOf(now, *link.grid)};
    return [=](const Vec3& p) {
      const Vec3 t = a.find(p);
      const Vec3 q = b.at(t).point;
      if (!local) return q;
      const Vec3 c{std::clamp(t.x, 0.0, 1.0), std::clamp(t.y, 0.0, 1.0), std::clamp(t.z, 0.0, 1.0)};
      return p + (q - p) * fade((p - a.at(c).point).length(), falloff);
    };
  }
  if (classify(was) == GeomKind::Curve) {
    const Chain a(was), b(now);
    return [=](const Vec3& p) {
      const double s = a.nearest(p), at = s / a.end() * b.end();
      const Vec3 on = a.point(s), q = b.point(at) + turned(p - on, a.tangent(s), b.tangent(at));
      return local ? p + (q - p) * fade((p - on).length(), falloff) : q;
    };
  }
  Handle(Geom_BSplineSurface) a, b;
  nurbs::faceNurbs(was, a), nurbs::faceNurbs(now, b);
  auto find = std::make_shared<ShapeAnalysis_Surface>(a);
  double r[8];
  a->Bounds(r[0], r[1], r[2], r[3]), b->Bounds(r[4], r[5], r[6], r[7]);
  const std::array<double, 8> k{r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]};
  return [=](const Vec3& p) {
    const gp_Pnt2d uv = find->ValueOfUV(occ::P(p), 1e-7);
    const double u = std::clamp(uv.X(), k[0], k[1]), v = std::clamp(uv.Y(), k[2], k[3]);
    const double fu = (k[5] - k[4]) / (k[1] - k[0]), fv = (k[7] - k[6]) / (k[3] - k[2]);
    gp_Pnt x, y;
    gp_Vec du, dv, eu, ev;
    a->D1(u, v, x, du, dv), b->D1(k[4] + (u - k[0]) * fu, k[6] + (v - k[2]) * fv, y, eu, ev);
    const Vec3 U = occ::toVec(du), V = occ::toVec(dv), E = occ::toVec(eu) * fu, F = occ::toVec(ev) * fv;
    const Vec3 n = U.cross(V), m = E.cross(F), rest = p - occ::toVec(x);
    if (n.length() < 1e-12 || m.length() < 1e-12) return occ::toVec(y) + rest;
    const double h = rest.dot(n.normalized());
    // What lies past the border goes on along the surface's own directions.
    const Vec3 flat = rest - n.normalized() * h;
    const double uu = U.dot(U), vv = V.dot(V), w = U.dot(V), det = uu * vv - w * w;
    const double cu = (flat.dot(U) * vv - flat.dot(V) * w) / det, cv = (flat.dot(V) * uu - flat.dot(U) * w) / det;
    const Vec3 q = occ::toVec(y) + E * cu + F * cv + m.normalized() * h;
    return local ? p + (q - p) * fade(rest.length(), falloff) : q;
  };
}

void capture(Document& doc, ObjectId captive, ObjectId control, bool local, double falloff) {
  const auto o = doc.get(captive), c = doc.get(control);
  if (!o || !c) throw GeometryError("the object is gone");
  if (captive == control) throw GeometryError("an object cannot be its own control");
  if (o->block || o->annotation || hatching::isHatch(*o) || o->clip || o->detail) throw GeometryError("blocks, text, dimensions and hatches cannot be bent; explode them first");
  for (auto up = c; up && up->captive;) {
    if (up->captive->control == captive) throw GeometryError("these two would bend each other");
    up = doc.get(up->captive->control);
  }
  if (!c->cage && !(c->kind() == GeomKind::Curve || c->kind() == GeomKind::Surface)) throw GeometryError("the control has to be a cage, a curve or a single surface");
  auto k = std::make_shared<CaptiveLink>();
  k->control = control, k->shape = o->shape, k->rest = c->shape, k->grid = c->cage.get(), k->local = local, k->falloff = falloff, k->made = o->shape;
  warp(k->rest, k->rest, *k);  // says now if it cannot work
  Object n = *o;
  n.captive = k, n.history.reset();
  doc.replace(captive, n);
}

void release(Document& doc, ObjectId id) {
  if (auto o = doc.get(id); o && o->captive) {
    Object n = *o;
    n.captive.reset();
    doc.replace(id, n);
  }
}

std::set<ObjectId> follow(Document& doc, const std::set<ObjectId>& changed, const std::function<void(const std::string&)>& print) {
  std::set<ObjectId> out, moved = changed;
  std::vector<ObjectId> held;
  for (auto& [id, o] : doc.state().objects)
    if (o->captive) held.push_back(id);
  if (held.empty()) return out;
  // A captive may itself be the control of others.
  for (int round = 0; round < 10 && !moved.empty(); ++round) {
    std::set<ObjectId> next;
    for (auto id : held) {
      const auto o = doc.get(id);
      if (!o || !o->captive) continue;
      const auto& k = *o->captive;
      const auto c = doc.get(k.control);
      if (!c) {
        release(doc, id);
        continue;
      }
      if (!moved.count(k.control)) {
        // Moved or edited by itself, or a copy: it no longer follows.
        if (round == 0 && changed.count(id) && !o->shape.IsEqual(k.made)) release(doc, id);
        continue;
      }
      try {
        if (k.grid && c->cage != k.grid) throw GeometryError("the cage has other points now");
        Object n = *o;
        auto link = std::make_shared<CaptiveLink>(k);
        n.shape = bent(k.shape, warp(k.rest, c->shape, k));
        const bool was = TopExp_Explorer(o->shape, TopAbs_SOLID).More(), is = TopExp_Explorer(n.shape, TopAbs_SOLID).More();
        if (print && was && !is) print("Object " + std::to_string(id) + " no longer closes in its cage: it is now surfaces, not a solid");
        n.names = nameFresh(n.shape, nextTag("cage"));
        link->made = n.shape, n.captive = link;
        doc.replace(id, n);
        next.insert(id), out.insert(id);
      } catch (const std::exception& e) {
        if (print) print("Object " + std::to_string(id) + " let go of its cage: " + e.what());
        release(doc, id);
      }
    }
    moved = std::move(next);
  }
  return out;
}

}  // namespace ak::cage

namespace ak {

using namespace cmdutil;
using xf::keyed;
using Opt = OptionSpec;

void registerCageCommands(CommandRegistry& r) {
  using Next = std::optional<InputSpec>;
  auto isControl = [](const Object& o) { return o.cage || o.kind() == GeomKind::Curve || o.kind() == GeomKind::Surface; };
  auto grid = [](const Answers& a) {
    CageGrid g;
    auto n = [&](const char* k) { return std::clamp(int(std::lround(a.num(k, 4))), 2, 100); };
    auto d = [&](const char* k, int n) { return std::clamp(int(std::lround(a.num(k, 3))), 1, n - 1); };
    g.nx = n("XPointCount"), g.ny = n("YPointCount"), g.nz = n("ZPointCount");
    g.px = d("XDegree", g.nx), g.py = d("YDegree", g.ny), g.pz = d("ZDegree", g.nz);
    return g;
  };
  auto counts = [] {
    return std::vector<Opt>{Opt::number("XPointCount", "4"), Opt::number("YPointCount", "4"), Opt::number("ZPointCount", "4"),
                            Opt::number("XDegree", "3"), Opt::number("YDegree", "3"), Opt::number("ZDegree", "3")};
  };
  // The box about some objects, along the construction plane.
  auto around = [grid](CommandContext& c, const std::vector<ObjectId>& ids) {
    const Plane& p = c.cplane();
    Vec3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
    gp_Trsf t;
    t.SetTransformation(gp_Ax3(occ::P(p.origin), occ::D(p.normal()), occ::D(p.xAxis)));
    for (auto id : ids) {
      const BBox b = geom::boundingBox(c.doc().get(refObject(id))->shape.Moved(TopLoc_Location(t)));
      lo = {std::min(lo.x, b.min.x), std::min(lo.y, b.min.y), std::min(lo.z, b.min.z)};
      hi = {std::max(hi.x, b.max.x), std::max(hi.y, b.max.y), std::max(hi.z, b.max.z)};
    }
    Vec3 s = hi - lo;
    const double least = std::max({s.x, s.y, s.z, 1.0}) * 0.1;  // flat things still get a cage with some height
    for (auto [v, at] : {std::pair{&s.x, &lo.x}, {&s.y, &lo.y}, {&s.z, &lo.z}})
      if (*v < 1e-6 * least) *at -= least / 2, *v = least;
    return cage::boxed(p.origin + p.xAxis * lo.x + p.yAxis * lo.y + p.normal() * lo.z, p.xAxis * s.x, p.yAxis * s.y, p.normal() * s.z, grid(c.a()));
  };
  auto fromBox = [grid](CommandContext& c) {
    const Answers a = c.a();
    const Plane& p = c.cplane();
    const Vec3 d = a.point("b") - a.point("a");
    const double h = a.isPoint("h") ? (a.point("h") - a.point("b")).dot(p.normal()) : a.number("h");
    return cage::boxed(a.point("a"), p.xAxis * d.dot(p.xAxis), p.yAxis * d.dot(p.yAxis), p.normal() * h, grid(a));
  };
  auto askBox = [](const Answers& a, const std::vector<Opt>& o) -> Next {
    if (!a.has("a")) return keyed(pt("First corner of the cage"), "a", o);
    if (!a.has("b")) return keyed(pt("Opposite corner"), "b", o);
    if (!a.has("h")) return keyed(num("Height"), "h", o);
    return std::nullopt;
  };
  auto place = [](CommandContext& c, Object o) {
    o.layer = c.doc().state().currentLayer;
    const ObjectId id = c.doc().add(std::move(o));
    c.created.push_back(id);
    return id;
  };

  CommandDef d;
  d.name = "Cage", d.group = "Transform", d.persona = Persona::Model;
  d.help = "Box of points to bend other objects with (CageEdit ties them to it)";
  d.inputs = {pt("First corner of the cage"), pt("Opposite corner"), num("Height")};
  d.next = [=](const Answers& a) -> Next {
    auto o = counts();
    o.insert(o.begin(), Opt::action("BoundingBox"));
    if (!a.opt("BoundingBox").empty()) {
      if (!a.has("objects")) return keyed(objs("Objects to put the cage around"), "objects", counts());
      return std::nullopt;
    }
    return askBox(a, o);
  };
  d.run = [=](CommandContext& c) { place(c, c.a().has("objects") ? around(c, c.a().objects("objects")) : fromBox(c)); };
  add(r, d);

  d = {};
  d.name = "CageEdit", d.group = "Transform", d.persona = Persona::Model;
  d.help = "Bend objects smoothly by moving the points of a cage, a curve or a surface";
  d.inputs = {objs("Objects to bend"), choice("Control", {"BoundingBox", "Object", "Line", "Rectangle", "Box"}, "BoundingBox")};
  d.next = [=](const Answers& a) -> Next {
    std::vector<Opt> o{Opt::list("Control", {"BoundingBox", "Object", "Line", "Rectangle", "Box"}, "BoundingBox"), Opt::list("Region", {"Global", "Local"}, "Global").as("Bend"), Opt::number("Falloff", "10")};
    for (auto& x : counts()) o.push_back(x);
    if (!a.has("objects")) return keyed(objs("Objects to bend", [](const Object& x) { return notEmpty(x) && !x.cage; }), "objects", o);
    const std::string by = a.opt("Control");
    if (by == "Object") {
      InputSpec s = obj1("Control: a cage, a curve or a single surface", isControl);
      s.fresh = true;
      if (!a.has("control")) return keyed(s, "control", o);
    } else if (by == "Line") {
      if (!a.has("a")) return keyed(pt("Start of the control line"), "a", o);
      if (!a.has("b")) return keyed(pt("End of the control line"), "b", o);
    } else if (by == "Rectangle") {
      if (!a.has("a")) return keyed(pt("First corner of the control rectangle"), "a", o);
      if (!a.has("b")) return keyed(pt("Opposite corner"), "b", o);
    } else if (by == "Box") {
      return askBox(a, o);
    }
    return std::nullopt;
  };
  d.run = [=](CommandContext& c) {
    const Answers a = c.a();
    const auto ids = a.objects("objects");
    const std::string by = a.opt("Control");
    const CageGrid g = grid(a);
    ObjectId control = kNoObject;
    if (by == "Object") {
      control = refObject(a.object("control"));
      c.created.push_back(control);
    } else if (by == "Line") {
      const Vec3 p = a.point("a"), q = a.point("b");
      if ((q - p).length() < 1e-9) throw GeometryError("pick two different points");
      TColgp_Array1OfPnt poles(1, g.nx);
      for (int i = 0; i < g.nx; ++i) poles.SetValue(i + 1, occ::P(p + (q - p) * (double(i) / (g.nx - 1))));
      const int spans = g.nx - g.px;
      TColStd_Array1OfReal knots(1, spans + 1);
      TColStd_Array1OfInteger mult(1, spans + 1);
      for (int i = 0; i <= spans; ++i) knots.SetValue(i + 1, double(i) / spans), mult.SetValue(i + 1, i == 0 || i == spans ? g.px + 1 : 1);
      Object o;
      o.shape = BRepBuilderAPI_MakeEdge(new Geom_BSplineCurve(poles, knots, mult, g.px)).Edge(), o.name = "Control";
      control = place(c, o);
    } else if (by == "Rectangle") {
      const Plane& p = c.cplane();
      const Vec3 e = a.point("b") - a.point("a");
      const double w = e.dot(p.xAxis), h = e.dot(p.yAxis);
      if (std::abs(w) < 1e-9 || std::abs(h) < 1e-9) throw GeometryError("pick two opposite corners");
      TColgp_Array2OfPnt poles(1, g.nx, 1, g.ny);
      for (int i = 0; i < g.nx; ++i)
        for (int j = 0; j < g.ny; ++j) poles.SetValue(i + 1, j + 1, occ::P(a.point("a") + p.xAxis * (w * i / (g.nx - 1)) + p.yAxis * (h * j / (g.ny - 1))));
      const int su = g.nx - g.px, sv = g.ny - g.py;
      TColStd_Array1OfReal ku(1, su + 1), kv(1, sv + 1);
      TColStd_Array1OfInteger mu(1, su + 1), mv(1, sv + 1);
      for (int i = 0; i <= su; ++i) ku.SetValue(i + 1, double(i) / su), mu.SetValue(i + 1, i == 0 || i == su ? g.px + 1 : 1);
      for (int i = 0; i <= sv; ++i) kv.SetValue(i + 1, double(i) / sv), mv.SetValue(i + 1, i == 0 || i == sv ? g.py + 1 : 1);
      Object o;
      o.shape = BRepBuilderAPI_MakeFace(new Geom_BSplineSurface(poles, ku, kv, mu, mv, g.px, g.py), 1e-7).Face(), o.name = "Control";
      o.names = nameFresh(o.shape, nextTag("control"));
      control = place(c, o);
    } else {
      control = place(c, by == "Box" ? fromBox(c) : around(c, ids));
    }
    const bool local = a.opt("Region") == "Local";
    int n = 0;
    for (auto id : ids)
      if (refObject(id) != control) cage::capture(c.doc(), refObject(id), control, local, std::max(a.num("Falloff", 10), 0.0)), ++n;
    if (!n) throw GeometryError("pick something other than the control to bend");
    c.doc().selectOnly({control});
    c.resultMessage = std::to_string(n) + (n == 1 ? " object follows" : " objects follow") + " the control. Move its points (PointsOn) to bend " + (n == 1 ? "it." : "them.");
  };
  add(r, d);

  auto held = [](const Object& o) { return o.captive != nullptr; };
  add(r, {"ReleaseFromCage", {}, "Let objects go from the cage that bends them; they keep their shape", "Transform", Persona::Model, {objs("Objects to let go", held)},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) cage::release(c.doc(), refObject(id));
            c.resultMessage = "Let go of " + std::to_string(c.objects(0).size()) + (c.objects(0).size() == 1 ? " object" : " objects");
          }});
  add(r, {"ExtractOriginalCaptives", {}, "Copies of bent objects as they were before a cage bent them", "Transform", Persona::Model, {objs("Bent objects", held)},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(refObject(id));
              o.shape = o.captive->shape, o.names = nameFresh(o.shape, nextTag("copy"));
              o.id = kNoObject, o.captive.reset();
              c.created.push_back(c.doc().add(std::move(o)));
            }
          }});
  auto sel = [&](const std::string& name, const std::string& help, std::vector<InputSpec> in, CommandFn run) {
    CommandDef s{name, {}, help, "Select", Persona::Model, std::move(in), std::move(run)};
    s.modifiesDocument = false;
    add(r, s);
  };
  sel("SelCaptives", "Select the objects that a control bends", {objs("Controls", isControl)}, [](CommandContext& c) {
    std::set<ObjectId> of;
    for (auto id : c.objects(0)) of.insert(refObject(id));
    std::vector<ObjectId> found;
    for (auto& [id, o] : c.doc().state().objects)
      if (o->captive && of.count(o->captive->control) && c.doc().isSelectable(*o)) found.push_back(id);
    c.doc().selectOnly(found);
    c.resultMessage = std::to_string(found.size()) + " selected";
  });
  sel("SelControls", "Select every cage and control that bends something", {}, [](CommandContext& c) {
    std::set<ObjectId> found;
    for (auto& [id, o] : c.doc().state().objects) {
      if (o->captive) found.insert(o->captive->control);
      if (o->cage) found.insert(id);
    }
    int n = 0;
    for (auto id : found)
      if (auto o = c.doc().get(id); o && c.doc().isSelectable(*o)) c.doc().select(id), ++n;
    c.resultMessage = std::to_string(n) + " selected";
  });
}

}  // namespace ak
