// Array commands: Array (a grid in x, y and z), ArrayLinear, ArrayPolar, ArrayCrv and
// ArrayCrvOnSrf. After the counts and distances the array shows on screen and every number can
// still be changed before Enter accepts it.
#include <akriti/modelling.hpp>
#include <akriti/surfaces.hpp>

#include "xform.hpp"

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>

namespace ak {

using namespace cmdutil;
using xf::Map;
using xf::Placement;
using xf::keyed;
using Opt = OptionSpec;
using Next = std::optional<InputSpec>;

namespace {

InputSpec count(const std::string& prompt, const std::string& def) {
  InputSpec s = num(prompt, def);
  s.kind = InputKind::Integer;
  return s;
}
int whole(double v, const char* what, int least = 1) {
  int n = int(std::lround(v));
  if (n < least) throw GeometryError(std::string(what) + " must be " + std::to_string(least) + " or more");
  if (n > 100000) throw GeometryError(std::string(what) + " is too large");
  return n;
}

using Where = std::function<std::vector<Placement>(const Answers&)>;

// An array never moves the originals: placements leave out the first place, where they stand.
void addArray(CommandRegistry& r, const char* name, std::vector<std::string> aliases, const char* help, std::vector<InputSpec> usual,
              std::function<Next(const Answers&)> next, Where where) {
  CommandDef d;
  d.name = name;
  d.aliases = std::move(aliases);
  d.help = help;
  d.group = "Transform";
  d.inputs = {xf::objects("Select objects to array")};
  for (auto& s : usual) d.inputs.push_back(s);
  d.next = [next](const Answers& a) -> Next {
    if (!a.has("obj")) return xf::objects("Select objects to array");
    return next(a);
  };
  d.run = [where](CommandContext& c) {
    auto a = c.a();
    auto at = where(a);
    xf::run(c, a.objects("obj"), at, true, "array");
    c.resultMessage = std::to_string(at.size() + 1) + " items";
  };
  d.preview = [where](CommandContext& c, CommandPreview& out) {
    auto a = c.a();
    if (a.opt("Preview") == "No") return;
    auto at = where(a);
    out.label = std::to_string(at.size() + 1) + " items";
    xf::show(c, out, a.objects("obj"), at);
  };
  add(r, std::move(d));
}

TopoDS_Wire asWire(const TopoDS_Shape& s) {
  if (s.ShapeType() == TopAbs_WIRE) return TopoDS::Wire(s);
  BRepBuilderAPI_MakeWire mw;
  TopTools_ListOfShape l;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) l.Append(e.Current());
  mw.Add(l);
  if (!mw.IsDone()) throw GeometryError("pick one connected curve");
  return mw.Wire();
}

// Places along a curve with a frame that turns with it.
struct Station {
  Vec3 p, t;     // point and tangent
  Vec3 up;       // carried along without twisting
};
std::vector<Station> stations(const TopoDS_Shape& curve, const std::vector<double>& at, const Vec3& up0, bool reverse) {
  BRepAdaptor_CompCurve cc(asWire(curve));
  double L = GCPnts_AbscissaPoint::Length(cc);
  auto eval = [&](double s) {
    GCPnts_AbscissaPoint ap(cc, std::clamp(reverse ? L - s : s, 0.0, L), cc.FirstParameter());
    gp_Pnt p;
    gp_Vec v;
    cc.D1(ap.Parameter(), p, v);
    Vec3 t = occ::toVec(v).normalized();
    return std::pair{occ::toVec(p), reverse ? -t : t};
  };
  auto square = [](const Vec3& t, const Vec3& u) {
    Vec3 r = u - t * u.dot(t);
    if (r.length() < 1e-6) r = std::abs(t.z) < 0.9 ? Vec3{0, 0, 1} - t * t.z : Vec3{1, 0, 0} - t * t.x;
    return r.normalized();
  };
  std::vector<Station> out;
  auto [p, t] = eval(0);
  Vec3 u = square(t, up0);
  double s = 0;
  for (double want : at) {
    int steps = std::max(1, int(std::ceil((want - s) / L * 200)));
    double from = s;
    for (int i = 1; i <= steps && want > from; ++i) {
      auto [q, t2] = eval(from + (want - from) * i / steps);
      // Double reflection keeps the frame from spinning about the curve.
      Vec3 v1 = q - p;
      if (double c1 = v1.dot(v1); c1 > 1e-24) {
        Vec3 uL = u - v1 * (2 / c1 * v1.dot(u)), tL = t - v1 * (2 / c1 * v1.dot(t)), v2 = t2 - tL;
        double c2 = v2.dot(v2);
        u = c2 > 1e-24 ? uL - v2 * (2 / c2 * v2.dot(uL)) : uL;
        u = square(t2, u);
      }
      p = q, t = t2;
    }
    s = want;
    out.push_back({p, t, u});
  }
  return out;
}
double curveLength(const TopoDS_Shape& s) { return geom::length(s); }

}  // namespace

void registerArrayCommands(CommandRegistry& r) {
  // ---------------------------------------------------------------- Array
  struct Grid {
    int n[3];
    double s[3];
  };
  auto grid = [](const Answers& a) {
    Grid g;
    const char* nk[3] = {"nx", "ny", "nz"};
    const char* no[3] = {"XNumber", "YNumber", "ZNumber"};
    const char* so[3] = {"XSpacing", "YSpacing", "ZSpacing"};
    BBox b = xf::boxOf(a.doc, a.objects("obj"));
    const Plane& p = a.cplane;
    // The objects' own size along the plane's axes, for Fill.
    double size[3] = {0, 0, 0};
    Vec3 ax[3] = {p.xAxis, p.yAxis, p.normal()};
    for (int k = 0; k < 3; ++k) size[k] = std::abs(b.size().x * ax[k].x) + std::abs(b.size().y * ax[k].y) + std::abs(b.size().z * ax[k].z);
    double d[3] = {0, 0, 0};
    if (a.isPoint("cell")) {
      Vec3 v = a.point("cell2") - a.point("cell");
      d[0] = v.dot(ax[0]), d[1] = v.dot(ax[1]);
      if (a.isNumber("height")) d[2] = a.number("height");
      else if (a.isPoint("height")) d[2] = (a.point("height") - a.point("cell2")).dot(ax[2]);
      else d[2] = std::abs(d[0]);
    } else {
      d[0] = a.number("cell");
      d[1] = a.number("sy", d[0]);
      d[2] = a.number("sz", d[1]);
    }
    const bool fill = a.opt("Mode") == "Fill";
    for (int k = 0; k < 3; ++k) {
      g.n[k] = whole(a.opt(no[k]).empty() ? a.number(nk[k]) : a.num(no[k]), "the number of items");
      const double extent = d[k];
      auto spacing = [&](int n) { return fill && n > 1 ? (extent < 0 ? -1 : 1) * (std::abs(extent) - size[k]) / (n - 1) : extent; };
      d[k] = spacing(g.n[k]);
      g.s[k] = a.has("accept") || !a.opt(so[k]).empty() ? a.num(so[k], d[k]) : d[k];
      // A spacing still as first offered was not typed: it follows the number, so the extent stays filled.
      if (fill && a.opt(so[k]) == fmt(spacing(whole(a.number(nk[k]), "the number of items")), 6)) g.s[k] = d[k];
    }
    if (double(g.n[0]) * g.n[1] * g.n[2] > 100000) throw GeometryError("that would make more than 100,000 items");
    return g;
  };
  addArray(r, "Array", {"ArrayRect"}, "Copies in rows, columns and levels along the construction plane's axes",
           {count("Number in X direction", "2"), count("Number in Y direction", "2"), count("Number in Z direction", "1"),
            num("X spacing, or first corner of the unit cell"), num("Y spacing"), num("Z spacing")},
           [grid](const Answers& a) -> Next {
             for (auto [k, p, def] : {std::tuple{"nx", "Number in X direction", "2"}, std::tuple{"ny", "Number in Y direction", "2"},
                                      std::tuple{"nz", "Number in Z direction", "1"}})
               if (!a.has(k)) return keyed(count(p, def), k);
             Opt mode = Opt::list("Mode", {"UnitCell", "Fill"}, "UnitCell"), show = Opt::toggle("Preview", true);
             const bool fill = a.opt("Mode") == "Fill", x = whole(a.number("nx"), "the number") > 1, y = a.number("ny") > 1.5, z = a.number("nz") > 1.5;
             if (!a.has("cell")) {
               InputSpec s = pt(fill ? "X extent, or first corner of the box to fill" : "X spacing, or first corner of the unit cell");
               s.orNumber = true;
               if (!x) s.defaultValue = "0";
               return keyed(s, "cell", {mode, show});
             }
             if (a.isPoint("cell")) {
               if (!a.has("cell2")) return keyed(pt("Opposite corner"), "cell2", {mode, show});
               if (z && !a.has("height")) {
                 InputSpec s = pt("Height (Enter: same as the width)");
                 s.orNumber = true;
                 s.minCount = 0;
                 s.alongLine = {a.point("cell2"), a.cplane.normal()};
                 return keyed(s, "height", {mode, show});
               }
             } else {
               if (y && !a.has("sy")) return keyed(num(fill ? "Y extent" : "Y spacing", fmt(a.number("cell"))), "sy", {mode, show});
               if (z && !a.has("sz")) return keyed(num(fill ? "Z extent" : "Z spacing", fmt(a.number("sy", a.number("cell")))), "sz", {mode, show});
             }
             if (a.has("accept")) return std::nullopt;
             Grid g = grid(a);
             std::vector<Opt> o;
             const char* names[3] = {"X", "Y", "Z"};
             for (int k = 0; k < 3; ++k) o.push_back(Opt::number(std::string(names[k]) + "Number", std::to_string(g.n[k]), false));
             for (int k = 0; k < 3; ++k) o.push_back(Opt::number(std::string(names[k]) + "Spacing", fmt(g.s[k], 6), false));
             o.push_back(show);
             return xf::accept(o);
           },
           [grid](const Answers& a) {
             Grid g = grid(a);
             const Plane& p = a.cplane;
             std::vector<Placement> out;
             for (int k = 0; k < g.n[2]; ++k)
               for (int j = 0; j < g.n[1]; ++j)
                 for (int i = 0; i < g.n[0]; ++i)
                   if (i || j || k) out.push_back({Map::move(p.xAxis * (i * g.s[0]) + p.yAxis * (j * g.s[1]) + p.normal() * (k * g.s[2]))});
             return out;
           });

  // ---------------------------------------------------------------- ArrayLinear
  addArray(r, "ArrayLinear", {}, "Copies spaced along a line",
           {count("Number of items", "3"), pt("First reference point"), pt("Second reference point")},
           [](const Answers& a) -> Next {
             Opt mode = Opt::list("Mode", {"UnitCell", "Fill"}, "UnitCell"), show = Opt::toggle("Preview", true);
             if (!a.has("n")) return keyed(count("Number of items", "3"), "n");
             if (!a.has("p1")) return keyed(pt("First reference point"), "p1", {mode, show});
             if (!a.has("p2")) return keyed(pt("Second reference point"), "p2", {mode, show});
             if (a.has("accept")) return std::nullopt;
             double d = (a.point("p2") - a.point("p1")).length();
             if (a.opt("Mode") == "Fill") d /= std::max(1, whole(a.number("n"), "the number of items") - 1);
             return xf::accept({Opt::number("Number", fmt(a.number("n")), false), Opt::number("Spacing", fmt(d, 6), false), show});
           },
           [](const Answers& a) {
             int n = whole(a.opt("Number").empty() ? a.number("n") : a.num("Number"), "the number of items");
             Vec3 v = a.point("p2") - a.point("p1");
             if (v.length() < 1e-9) throw GeometryError("pick two different points");
             double d = a.opt("Mode") == "Fill" ? v.length() / std::max(1, n - 1) : v.length();
             // A spacing still as first offered was not typed: in Fill mode it follows the number.
             const int first = whole(a.number("n"), "the number of items");
             if (a.opt("Mode") != "Fill" || a.opt("Spacing") != fmt(v.length() / std::max(1, first - 1), 6)) d = a.num("Spacing", d);
             std::vector<Placement> out;
             for (int i = 1; i < n; ++i) out.push_back({Map::move(v.normalized() * (d * i))});
             return out;
           });

  // ---------------------------------------------------------------- ArrayPolar
  static std::optional<std::pair<Vec3, Vec3>> lastAxis;
  auto axis = [](const Answers& a) -> std::pair<Vec3, Vec3> {
    if (a.on("UseLastAxis") && lastAxis) return *lastAxis;
    Vec3 d = a.isPoint("axis2") ? a.point("axis2") - a.point("centre") : a.cplane.normal();
    if (d.length() < 1e-9) throw GeometryError("the axis needs two different points");
    return {a.point("centre"), d.normalized()};
  };
  auto polar = [axis](const Answers& a) {
    int n = whole(a.opt("Items").empty() ? a.number("n") : a.num("Items"), "the number of items", 2);
    double fill = a.isNumber("fill") ? a.number("fill") : 360, step;
    if (a.isNumber("step")) {
      // The angle first offered was not typed: the step stays, whatever the number of items becomes.
      const int first = whole(a.number("n"), "the number of items", 2);
      fill = a.opt("FillAngle") == fmt(a.number("step") * (first - 1), 6) ? a.number("step") * (n - 1)
                                                                        : a.num("FillAngle", a.number("step") * (n - 1));
      return std::tuple{n, fill, fill / (n - 1)};
    }
    if (a.isPoint("fill")) {
      Plane p = a.cplane;
      p.origin = axis(a).first;
      fill = xf::angleOn(p, a.point("fill") - p.origin, a.point("fill2") - p.origin);
      if (fill <= 0) fill += 360;
    }
    fill = a.num("FillAngle", fill);
    step = std::abs(std::abs(fill) - 360.0) < 1e-9 ? fill / n : fill / std::max(1, n - 1);
    return std::tuple{n, fill, step};
  };
  addArray(r, "ArrayPolar", {"PolarArray"}, "Copies turned around a centre or an axis",
           {pt("Centre of polar array"), count("Number of items", "6"), num("Angle to fill", "360")},
           [axis, polar](const Answers& a) -> Next {
             Opt turn = Opt::toggle("Rotate", true), rise = Opt::number("ZOffset", "0", false), show = Opt::toggle("Preview", true);
             if (!(a.on("UseLastAxis") && lastAxis)) {
               if (!a.has("centre")) {
                 std::vector<Opt> o{Opt::action("Axis")};
                 if (lastAxis) o.push_back(Opt::action("UseLastAxis"));
                 return keyed(pt(a.on("Axis") ? "Start of axis" : "Centre of polar array"), "centre", a.on("Axis") ? std::vector<Opt>{} : o);
               }
               if (a.on("Axis") && !a.has("axis2")) {
                 auto s = keyed(pt("End of axis (Enter: straight up from the construction plane)"), "axis2");
                 s.minCount = 0;
                 return s;
               }
             }
             if (!a.has("n")) return keyed(count("Number of items", "6"), "n");
             if (!a.has("fill") && !a.has("step")) {
               auto s = keyed(pt("Angle to fill, or first reference point", "360"), "fill", {Opt::action("StepAngle"), turn, rise, show});
               s.orNumber = true;
               s.from = axis(a).first;
               if (a.on("StepAngle")) return keyed(num("Angle between items", "30"), "step");
               return s;
             }
             if (a.isPoint("fill") && !a.has("fill2")) {
               auto s = keyed(pt("Second reference point"), "fill2", {turn, rise, show});
               s.from = axis(a).first;
               return s;
             }
             if (a.has("accept")) return std::nullopt;
             auto [n, fill, step] = polar(a);
             (void)step;
             return xf::accept({Opt::number("Items", std::to_string(n), false), Opt::number("FillAngle", fmt(fill, 6), false), turn, rise, show});
           },
           [axis, polar](const Answers& a) {
             auto [n, fill, step] = polar(a);
             (void)fill;
             auto ax = axis(a);
             double rise = a.num("ZOffset");
             Vec3 mid = xf::boxOf(a.doc, a.objects("obj")).center();
             std::vector<Placement> out;
             for (int i = 1; i < n; ++i) {
               Map m = Map::rotate(ax.first, ax.second, step * i);
               if (a.opt("Rotate") == "No") m = Map::move(m(mid) - mid);
               out.push_back({m.then(Map::move(ax.second * (rise * i)))});
             }
             if (a.has("accept")) lastAxis = ax;
             return out;
           });

  // ---------------------------------------------------------------- ArrayCrv
  InputSpec path = obj1("Select path curve", isCurve);
  path.acceptEdges = true;
  auto alongCurve = [](const Answers& a) {
    auto crv = shapeOfRef(a.doc, a.object("path"));
    const double L = curveLength(crv);
    const bool closed = drafting::isClosed(crv);
    std::vector<double> at;
    bool byDistance = a.opt("Method") == "Distance";
    if (byDistance) {
      double d = a.num("Distance", a.number("d", 0));
      if (d <= 1e-9) throw GeometryError("the distance must be more than zero");
      if (L / d > 100000) throw GeometryError("that would make more than 100,000 items");
      for (double s = 0; s <= L + 1e-7 * L; s += d)
        if (!closed || s < L - 1e-6 * L) at.push_back(std::min(s, L));
    } else {
      int n = whole(a.opt("Items").empty() ? a.number("n") : a.num("Items"), "the number of items");
      for (int i = 0; i < n; ++i) at.push_back(n == 1 ? 0 : L * i / (closed ? n : n - 1));
    }
    std::string mode = a.opt("Orientation");
    Vec3 up = a.cplane.normal();
    // The run starts at the end that was clicked.
    bool other = a.on("FromOtherEnd");
    if (const auto end = a.pickedEnd("path")) {
      Vec3 s0, s1, t0, t1;
      mdl::curveEnds(crv, s0, s1, t0, t1);
      if ((*end - s1).length() < (*end - s0).length()) other = !other;
    }
    auto st = stations(crv, at, up, other);
    auto frame = [&](const Station& s, Vec3& x, Vec3& y, Vec3& z) {
      if (mode == "NoRotation") {
        x = {1, 0, 0}, y = {0, 1, 0}, z = {0, 0, 1};
        return;
      }
      if (mode == "Stairlike") {  // turns only about the construction plane's normal
        Vec3 h = xf::alongPlane(a.cplane, s.t);
        x = h.length() > 1e-6 ? h.normalized() : a.cplane.xAxis;
        z = up;
      } else if (mode == "Roadlike") {
        x = s.t;
        Vec3 u = up - s.t * up.dot(s.t);
        z = u.length() > 1e-6 ? u.normalized() : s.up;
      } else {
        x = s.t, z = s.up;
      }
      y = z.cross(x);
    };
    Vec3 from = a.isPoint("base") ? a.point("base") : st.front().p;
    Vec3 x0, y0, z0;
    frame(st.front(), x0, y0, z0);
    std::vector<Placement> out;
    // With a base point the objects are set onto the curve first, so the first place gets a copy too.
    for (std::size_t i = a.isPoint("base") ? 0 : 1; i < st.size(); ++i) {
      Vec3 x, y, z;
      frame(st[i], x, y, z);
      if (a.isPoint("base") && mode != "NoRotation") x0 = a.cplane.xAxis, y0 = a.cplane.yAxis, z0 = up;
      out.push_back({Map::frames(from, x0, y0, z0, st[i].p, x, y, z)});
    }
    return out;
  };
  addArray(r, "ArrayCrv", {}, "Copies spaced along a curve, turning with it",
           {path, count("Number of items", "5")},
           [path](const Answers& a) -> Next {
             Opt method = Opt::list("Method", {"Items", "Distance"}, "Items"),
                 way = Opt::list("Orientation", {"Freeform", "Roadlike", "Stairlike", "NoRotation"}, "Freeform"),
                 other = Opt::toggle("FromOtherEnd", false, false), show = Opt::toggle("Preview", true);
             if (a.on("Basepoint") && !a.has("base")) return keyed(pt("Base point on the objects"), "base");
             if (!a.has("path")) {
               auto s = keyed(path, "path", a.has("base") ? std::vector<Opt>{} : std::vector<Opt>{Opt::action("Basepoint")});
               return s;
             }
             if (a.opt("Method") == "Distance") {
               if (!a.has("d") && !a.has("n")) return keyed(num("Distance between items", "100"), "d", {method, way, other, show});
             } else if (!a.has("n") && !a.has("d")) {
               return keyed(count("Number of items", "5"), "n", {method, way, other, show});
             }
             if (a.has("accept")) return std::nullopt;
             std::vector<Opt> o{method};
             double L = curveLength(shapeOfRef(a.doc, a.object("path")));
             if (a.opt("Method") == "Distance") o.push_back(Opt::number("Distance", fmt(a.number("d", L / std::max(1.0, a.number("n", 5) - 1)), 6), false));
             else o.push_back(Opt::number("Items", fmt(a.number("n", 5)), false));
             o.push_back(way), o.push_back(other), o.push_back(show);
             return xf::accept(o);
           },
           alongCurve);

  // ---------------------------------------------------------------- ArrayCrvOnSrf
  InputSpec srfIn = obj1("Select surface", hasFaces);
  srfIn.acceptFaces = true;
  addArray(r, "ArrayCrvOnSrf", {}, "Copies along a curve on a surface, standing on the surface's normal",
           {pt("Base point"), path, srfIn, count("Number of items", "5")},
           [path, srfIn](const Answers& a) -> Next {
             Opt method = Opt::list("Place", {"Divide", "Multiple", "Points"}, "Divide");
             if (!a.has("base")) return keyed(pt("Base point"), "base");
             if (!a.has("path")) return keyed(path, "path");
             if (!a.has("srf")) return keyed(srfIn, "srf");
             std::string m = a.opt("Place");
             if (a.has("n") || a.has("d") || a.has("at")) return std::nullopt;
             if (m == "Points") {
               auto s = keyed(pts("Points along the curve", 1), "at", {method});
               s.onShape = shapeOfRef(a.doc, a.object("path"));
               s.rubberBand = false;
               return s;
             }
             if (m == "Multiple") return keyed(num("Distance between items", "100"), "d", {method});
             return keyed(count("Number of items", "5"), "n", {method});
           },
           [](const Answers& a) {
             auto crv = shapeOfRef(a.doc, a.object("path")), srf = shapeOfRef(a.doc, a.object("srf"));
             std::vector<Vec3> at;
             if (a.has("at")) at = a.points("at");
             else if (a.has("d")) at = mdl::divideLength(crv, a.number("d"));
             else {
               int n = whole(a.number("n"), "the number of items");
               double L = curveLength(crv);
               bool closed = drafting::isClosed(crv);
               std::vector<double> s;
               for (int i = 0; i < n; ++i) s.push_back(n == 1 ? 0 : L * i / (closed ? n : n - 1));
               for (auto& st : stations(crv, s, a.cplane.normal(), false)) at.push_back(st.p);
             }
             const Plane& cp = a.cplane;
             std::vector<Placement> out;
             for (auto& p : at) {
               auto f = srf::frameAt(srf, p);
               // x follows the curve, z the surface
               double L = curveLength(crv);
               (void)L;
               Vec3 q0, q1, t0, t1;
               mdl::curveEnds(crv, q0, q1, t0, t1);
               Vec3 t = t0;
               double best = 1e300;
               for (TopExp_Explorer e(crv, TopAbs_EDGE); e.More(); e.Next()) {
                 BRepAdaptor_Curve cu(TopoDS::Edge(e.Current()));
                 for (int i = 0; i <= 64; ++i) {
                   gp_Pnt pp;
                   gp_Vec v;
                   cu.D1(cu.FirstParameter() + (cu.LastParameter() - cu.FirstParameter()) * i / 64, pp, v);
                   double d = pp.Distance(occ::P(p));
                   if (d < best && v.Magnitude() > 1e-12) best = d, t = occ::toVec(v).normalized() * (e.Current().Orientation() == TopAbs_REVERSED ? -1.0 : 1.0);
                 }
               }
               Vec3 x = t - f.normal * t.dot(f.normal);
               x = x.length() > 1e-9 ? x.normalized() : f.xAxis;
               out.push_back({Map::frames(a.point("base"), cp.xAxis, cp.yAxis, cp.normal(), f.origin, x, f.normal.cross(x), f.normal)});
             }
             return out;
           });
}

}  // namespace ak
