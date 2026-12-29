// The everyday shapes, each with the other ways of drawing it that NURBS modellers expect: from a
// centre, from three points, standing up, by a diameter and so on. An option is picked at the
// prompt that offers it, by its name or its underlined letter. The plain path asks what it always
// did, in the same order, so scripts go on working.
#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>
#include <TopLoc_Location.hxx>
#include <akriti/commands.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/modelling.hpp>
#include <akriti/surfaces.hpp>

#include "command_helpers.hpp"

#include "occt_util.hpp"

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Wire.hxx>
#include <Geom_Surface.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <BRep_Tool.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>

#include <algorithm>
#include <cmath>

namespace ak {

using namespace cmdutil;
using Opt = OptionSpec;
using Next = std::optional<InputSpec>;

namespace {

constexpr double kPi = 3.14159265358979323846;

InputSpec point(const std::string& prompt, const std::string& key, std::vector<Opt> options = {}) {
  InputSpec s = pt(prompt);
  s.key = key, s.options = std::move(options);
  return s;
}
// A point, or a number typed in its place.
InputSpec either(const std::string& prompt, const std::string& key, std::vector<Opt> options = {}, const std::string& def = "") {
  InputSpec s = point(prompt, key, std::move(options));
  s.orNumber = true, s.defaultValue = def;
  return s;
}
InputSpec number(const std::string& prompt, const std::string& key, const std::string& def = "", std::vector<Opt> options = {}) {
  InputSpec s = num(prompt, def);
  s.key = key, s.options = std::move(options);
  return s;
}

// The part of a vector lying in the construction plane.
Vec3 flat(const Plane& cp, const Vec3& v) { return v - cp.normal() * v.dot(cp.normal()); }
Vec3 along(const Plane& cp, const Vec3& v) {
  const Vec3 f = flat(cp, v);
  return f.length() > 1e-9 ? f.normalized() : cp.xAxis;
}
Plane planeThrough(const Plane& cp, const Vec3& origin, const Vec3& xAxis) {
  Plane p;
  p.origin = origin, p.xAxis = xAxis, p.yAxis = cp.normal().cross(xAxis).normalized();
  return p;
}

// A height or length above a point: a typed number, or the clicked point's distance from it. It is
// measured square to the construction plane, or along `up` (the axis of a shape on a tilted base).
double rise(const Answers& a, const std::string& key, const Vec3& from, const Vec3& up) {
  return a.isNumber(key) ? a.number(key) : (a.point(key) - from).dot(up);
}
double rise(const Answers& a, const std::string& key, const Vec3& from) { return rise(a, key, from, a.cplane.normal()); }
InputSpec askRise(const std::string& prompt, const std::string& key, const Vec3& from, const Vec3& up, std::vector<Opt> options = {},
                  const std::string& def = "") {
  InputSpec s = either(prompt, key, std::move(options), def);
  s.from = from, s.alongLine = std::pair<Vec3, Vec3>{from, up};
  return s;
}
InputSpec askRise(const Answers& a, const std::string& prompt, const std::string& key, const Vec3& from, std::vector<Opt> options = {},
                  const std::string& def = "") {
  return askRise(prompt, key, from, a.cplane.normal(), std::move(options), def);
}
InputSpec moreThanZero(InputSpec s, const std::string& what) {
  s.check = [what](double v) { return v > 1e-9 ? std::string() : "The " + what + " must be more than zero"; };
  return s;
}

void command(CommandRegistry& r, const std::string& name, std::vector<std::string> aliases, const std::string& help,
             const std::string& group, Persona persona, std::vector<InputSpec> usual, std::function<Next(const Answers&)> next,
             std::function<std::vector<NamedShape>(CommandContext&)> make,
             std::function<void(CommandContext&)> after = {}, std::vector<OptionSpec> trailing = {},
             std::function<std::optional<TopoDS_Shape>(CommandContext&)> sketch = {}) {
  CommandDef d;
  d.trailing = std::move(trailing);
  d.name = name, d.aliases = std::move(aliases), d.help = help, d.group = group, d.persona = persona;
  d.inputs = std::move(usual);
  d.next = std::move(next);
  d.run = [make, after](CommandContext& c) {
    for (auto& s : make(c)) c.addResult(s);
    if (after) after(c);
  };
  // `sketch` shows what there is of the shape before the whole of it can be made.
  d.preview = [make, sketch](CommandContext& c, CommandPreview& out) {
    if (sketch)
      if (auto s = sketch(c)) {
        out.shapes.push_back(*s);
        return;
      }
    for (auto& s : make(c)) out.shapes.push_back(s.shape);
  };
  add(r, std::move(d));
}

// Flat curves drawn on the construction plane that may also be turned afterwards: Vertical stands the
// shape up on its first direction, AroundCurve turns it to face along the curve at its first point.
void orientable(CommandRegistry& r, const std::string& name, bool upright) {
  CommandDef d = *r.find(name);
  auto turned = [upright](CommandContext& c) -> std::optional<gp_Trsf> {
    const Answers a = c.a();
    // Rectangle and Plane have a Vertical of their own, drawn by their points.
    const bool stand = upright && a.on("Vertical"), around = a.on("AroundCurve");
    const char* first = a.isPoint("centre") ? "centre" : a.isPoint("a") ? "a" : nullptr;
    if (!first || (!stand && !around)) return std::nullopt;
    const Vec3 at = a.point(first), n = c.cplane().normal();
    Vec3 axis;
    double angle = 0;
    if (around) {
      ObjectId id = a.pointObject(first);
      if (id == kNoObject) {   // a typed point: the curve nearest to it
        double best = 1e300;
        for (auto i : c.doc().objectIds()) {
          const auto o = c.doc().get(i);
          if (!o || o->annotation || o->kind() != GeomKind::Curve || !c.doc().isVisible(*o)) continue;
          if (const double q = (geom::closestPoint(o->shape, at) - at).length(); q < best) best = q, id = i;
        }
      }
      if (id == kNoObject) throw GeometryError("there is no curve to draw around");
      const Vec3 t = geom::tangentAt(c.doc().get(id)->shape, at).normalized();
      axis = n.cross(t), angle = std::atan2(axis.length(), n.dot(t));
    } else {
      Vec3 dir = c.cplane().xAxis;
      for (const char* key : {"r", "r1", "b"})
        if (a.isPoint(key)) {
          const Vec3 off = a.point(key) - at;
          if (const Vec3 flat = off - n * off.dot(n); flat.length() > 1e-9) dir = flat.normalized();
          break;
        }
      axis = dir, angle = kPi / 2;
    }
    if (axis.length() < 1e-9) return std::nullopt;
    axis = axis.normalized();
    gp_Trsf t;
    t.SetRotation(gp_Ax1(gp_Pnt(at.x, at.y, at.z), gp_Dir(axis.x, axis.y, axis.z)), angle);
    return t;
  };
  std::vector<OptionSpec> ways{OptionSpec::toggle("AroundCurve", false, false)};
  if (upright) ways.push_back(OptionSpec::toggle("Vertical", false, false));
  d.next = [next = d.next, ways](const Answers& a) -> std::optional<InputSpec> {
    auto in = next(a);
    if (in) in->options.insert(in->options.end(), ways.begin(), ways.end());
    return in;
  };
  d.run = [run = d.run, turned](CommandContext& c) {
    const auto t = turned(c);
    const std::size_t before = c.created.size();
    run(c);
    if (!t) return;
    for (std::size_t i = before; i < c.created.size(); ++i) {
      const auto o = c.doc().get(c.created[i]);
      c.doc().replaceShape(c.created[i], o->shape.Moved(TopLoc_Location(*t)), o->names);
    }
  };
  d.preview = [preview = d.preview, turned](CommandContext& c, CommandPreview& out) {
    preview(c, out);
    if (const auto t = turned(c))
      for (auto& sh : out.shapes) sh = sh.Moved(TopLoc_Location(*t));
  };
  r.add(std::move(d));
}

// ---- the round base of circles and round solids -----------------------------------------------

struct Base {
  Plane plane;
  double radius = 0;
};

// Centre and radius (or diameter), the ends of a diameter, or three points around it. With `tilt`,
// the circle may also stand upright (Vertical) or go around a curve (AroundCurve).
Next askBase(const Answers& a, const std::string& centre, const std::string& radius, const std::vector<Opt>& more = {},
             bool tilt = false) {
  auto with = [&](std::vector<Opt> first) {
    first.insert(first.end(), more.begin(), more.end());
    return first;
  };
  if (a.on("2Point")) {
    if (!a.has("p1")) return point("Start of diameter", "p1", more);
    if (!a.has("p2")) return point("End of diameter", "p2", more);
    return std::nullopt;
  }
  if (a.on("3Point")) {
    for (auto [key, prompt] : {std::pair{"p1", "First point on the circle"}, {"p2", "Second point on the circle"}, {"p3", "Third point on the circle"}})
      if (!a.has(key)) return point(prompt, key, more);
    return std::nullopt;
  }
  if (tilt && a.on("FitPoints")) {
    if (a.has("pts")) return std::nullopt;
    InputSpec s = objs("Points to fit the circle to", [](const Object& o) { return o.kind() == GeomKind::Point && !o.annotation; }, 3);
    s.key = "pts";
    return s;
  }
  const bool around = a.on("AroundCurve"), upright = a.on("Vertical");
  if (!a.has("centre")) {
    std::vector<Opt> first;
    if (!around && !upright) {
      first = {Opt::action("2Point"), Opt::action("3Point")};
      if (tilt) first.push_back(Opt::action("Vertical")), first.push_back(Opt::action("AroundCurve")), first.push_back(Opt::action("FitPoints"));
    }
    InputSpec s = point(around ? centre + ", on a curve" : centre, "centre", with(first));
    if (around) s.onPick = [](const Object& o) { return o.kind() == GeomKind::Curve; }, s.rubberBand = false;
    return s;
  }
  if (a.has("r")) return std::nullopt;
  const bool across = a.on("Diameter"), round = a.on("Circumference"), area = a.on("Area");
  const std::string what = across ? "Diameter" : round ? "Circumference" : area ? "Area" : radius;
  const std::vector<Opt> here = across || round || area
                                    ? more
                                    : with({Opt::action("Diameter"), Opt::action("Circumference"), Opt::action("Area")});
  InputSpec s = number(what, "r", "", here);
  if (upright && !area) s = either(what + ": a point, or type it", "r", here);
  s.clickScale = across ? 2 : round ? 2 * kPi : 1;
  return moreThanZero(s, across ? "diameter" : round ? "circumference" : area ? "area" : "radius");
}

// The radius a typed size stands for.
double radiusFrom(const Answers& a, double v) {
  if (a.on("Diameter")) return v / 2;
  if (a.on("Circumference")) return v / (2 * kPi);
  if (a.on("Area")) return std::sqrt(v / kPi);
  return v;
}

Base baseOf(const Answers& a) {
  const Plane& cp = a.cplane;
  if (a.on("FitPoints") && a.has("pts")) {
    std::vector<Vec3> p;
    for (auto id : a.objects("pts")) p.push_back(geom::boundingBox(a.doc.get(id)->shape).center());
    const TopoDS_Shape ring = geom::fitCircle(p, cp.normal()).shape;
    const TopExp_Explorer e(ring, TopAbs_EDGE);
    if (!e.More()) throw GeometryError("no circle fits those points");
    BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
    if (c.GetType() != GeomAbs_Circle) throw GeometryError("those points lie along a line: no circle fits them");
    const gp_Ax2 at = c.Circle().Position();
    Plane pl;
    pl.origin = occ::toVec(at.Location()), pl.xAxis = {at.XDirection().X(), at.XDirection().Y(), at.XDirection().Z()};
    pl.yAxis = {at.YDirection().X(), at.YDirection().Y(), at.YDirection().Z()};
    return {pl, c.Circle().Radius()};
  }
  if (a.on("2Point")) {
    const Vec3 p = a.point("p1"), q = a.point("p2"), d = q - p, mid = (p + q) * 0.5;
    if (std::abs(d.dot(cp.normal())) < 1e-9) return {planeAt(cp, mid), d.length() / 2};
    // Ends at two heights: the circle leans so that both lie on it.
    const Vec3 x = d.normalized();
    Vec3 up = cp.normal() - x * x.dot(cp.normal());
    if (up.length() < 1e-9) up = -cp.yAxis;  // one end above the other: the circle stands up, facing front
    Plane pl;
    pl.origin = mid, pl.xAxis = x, pl.yAxis = up.normalized().cross(x).normalized();
    return {pl, d.length() / 2};
  }
  if (a.on("3Point")) {
    const Vec3 p = a.point("p1"), q = a.point("p2"), s = a.point("p3");
    const Vec3 u = q - p, v = s - p, n = u.cross(v);
    if (n.length() < 1e-9) throw GeometryError("the three points are on one line");
    const Vec3 c = p + (n.cross(u) * v.dot(v) + v.cross(n) * u.dot(u)) * (0.5 / n.dot(n));
    Vec3 up = n.normalized();
    if (up.dot(cp.normal()) < 0) up = -up;
    Plane pl;
    pl.origin = c, pl.xAxis = (p - c).normalized(), pl.yAxis = up.cross(pl.xAxis).normalized();
    return {pl, (p - c).length()};
  }
  const Vec3 c = a.point("centre");
  if (a.on("Vertical")) {
    Plane pl = planeAt(cp, c);
    pl.yAxis = cp.normal();
    double r;
    if (a.isPoint("r")) {
      const Vec3 off = a.point("r") - c;
      if (flat(cp, off).length() > 1e-9) pl.xAxis = along(cp, off);
      r = off.length();
    } else
      r = radiusFrom(a, a.number("r"));
    return {pl, r};
  }
  const double radius = radiusFrom(a, a.number("r"));
  if (!a.on("AroundCurve")) return {planeAt(cp, c), radius};
  ObjectId id = a.pointObject("centre");
  if (id == kNoObject) {   // a typed point: the curve nearest to it
    double best = 1e300;
    for (auto i : a.doc.objectIds()) {
      const auto o = a.doc.get(i);
      if (!o || o->annotation || o->kind() != GeomKind::Curve || !a.doc.isVisible(*o)) continue;
      const double d = (geom::closestPoint(o->shape, c) - c).length();
      if (d < best) best = d, id = i;
    }
  }
  if (id == kNoObject) throw GeometryError("there is no curve to draw around");
  const Vec3 n = geom::tangentAt(a.doc.get(id)->shape, c).normalized();
  Vec3 x = std::abs(n.dot(cp.xAxis)) < 0.9 ? cp.xAxis : cp.yAxis;
  x = (x - n * x.dot(n)).normalized();
  Plane pl;
  pl.origin = c, pl.xAxis = x, pl.yAxis = n.cross(x);
  return {pl, radius};
}

// The height of a round solid, or with Direction the far end of its axis, which may lean any way.
Next askAxis(const Answers& a, std::vector<Opt> options) {
  if (a.on("Direction")) {
    if (!a.has("aim")) return point("End of the axis", "aim", std::move(options));
    return std::nullopt;
  }
  if (a.has("height")) return std::nullopt;
  const Plane base = baseOf(a).plane;
  options.push_back(Opt::action("Direction"));
  return askRise("Height", "height", base.origin, base.normal(), std::move(options));
}

// The height those answers give; with Direction the base is turned square to the axis.
double axisOf(const Answers& a, Base& b) {
  if (!a.on("Direction")) return rise(a, "height", b.plane.origin, b.plane.normal());
  const Vec3 to = a.point("aim") - b.plane.origin;
  const double h = to.length();
  if (h < 1e-9) throw GeometryError("the axis needs a length");
  const Vec3 n = to * (1.0 / h);
  Vec3 x = b.plane.xAxis - n * b.plane.xAxis.dot(n);
  if (x.length() < 1e-9) x = b.plane.yAxis - n * b.plane.yAxis.dot(n);
  b.plane.xAxis = x.normalized();
  b.plane.yAxis = n.cross(b.plane.xAxis);
  return h;
}

// The base circle, shown while the rest of a round solid is still to be given.
std::function<std::optional<TopoDS_Shape>(CommandContext&)> baseCircle(const std::string& until) {
  return [until](CommandContext& c) -> std::optional<TopoDS_Shape> {
    const Answers a = c.a();
    if (a.has(until)) return std::nullopt;
    const Base b = baseOf(a);
    if (b.radius < 1e-9) return std::nullopt;
    return geom::circle(b.plane, b.radius).shape;
  };
}

// A second radius: a click is measured from the middle of the base, not from the click before it.
InputSpec secondRadius(const Answers& a, const std::string& prompt, const std::string& key, const std::string& def, std::vector<Opt> options) {
  InputSpec s = number(prompt, key, def, std::move(options));
  s.from = baseOf(a).plane.origin;
  return s;
}

// The sides of a solid without its flat ends.
NamedShape open(const NamedShape& solid) {
  std::vector<TopoDS_Shape> faces;
  for (TopExp_Explorer e(solid.shape, TopAbs_FACE); e.More(); e.Next())
    if (BRepAdaptor_Surface(TopoDS::Face(e.Current())).GetType() != GeomAbs_Plane) faces.push_back(e.Current());
  TopoDS_Shape out;
  if (faces.size() == 1) out = faces.front();
  else {
    BRep_Builder b;
    TopoDS_Compound all;
    b.MakeCompound(all);
    for (auto& f : faces) b.Add(all, f);
    out = all;
  }
  return {out, nameFresh(out, nextTag("open"))};
}

// ---- rectangles -------------------------------------------------------------------------------

std::vector<Opt> rectangleOptions(bool rounds) {
  std::vector<Opt> o{Opt::action("3Point"), Opt::action("Vertical"), Opt::action("Center"), Opt::action("EdgeMidpoint")};
  if (rounds) o.push_back(Opt::action("Rounded"));
  return o;
}

Next askRectangle(const Answers& a, bool rounds) {
  const std::vector<Opt> later = rounds ? std::vector<Opt>{Opt::action("Rounded")} : std::vector<Opt>{};
  auto corner = [&]() -> Next {
    if (a.on("3Point") || a.on("Vertical") || a.on("EdgeMidpoint")) {
      const bool middle = a.on("EdgeMidpoint");
      if (!a.has("a")) return point(middle ? "Middle of an edge" : "Start of edge", "a", later);
      if (!a.has("b")) return point("End of edge", "b", later);
      if (a.has("size")) return std::nullopt;
      if (a.on("Vertical")) return askRise(a, "Height", "size", a.point("b"), later);
      InputSpec s = either("Width, or a point on the other side", "size", later);
      s.from = a.point("b");
      return s;
    }
    const bool mid = a.on("Center");
    if (!a.has("a")) return point(mid ? "Centre of rectangle" : "First corner", "a", rectangleOptions(rounds));
    if (!a.has("b")) return either(mid ? "Corner, or length" : "Other corner, or length", "b", later);
    if (a.isNumber("b") && !a.has("size")) return number("Width", "size");
    return std::nullopt;
  };
  if (Next s = corner()) return s;
  if (a.on("Rounded") && !a.has("round")) return number("Corner radius", "round", "1");
  return std::nullopt;
}

// The four corners.
std::vector<Vec3> rectangleOf(const Answers& a) {
  const Plane& cp = a.cplane;
  Vec3 p = a.point("a");
  if (a.on("3Point") || a.on("Vertical") || a.on("EdgeMidpoint")) {
    const Vec3 q = a.point("b");
    if (a.on("EdgeMidpoint")) p = p * 2.0 - q;   // the first point was the middle of the edge
    Vec3 side;
    if (a.on("Vertical")) side = cp.normal() * rise(a, "size", q);
    else if (a.isNumber("size")) {
      side = cp.normal().cross(along(cp, q - p)).normalized() * a.number("size");
    } else {
      // The third point says which way the other side goes, up and down too.
      const Vec3 edge = (q - p).normalized(), to = a.point("size") - p;
      side = to - edge * to.dot(edge);
    }
    return {p, q, q + side, p + side};
  }
  double w, h;
  if (a.isNumber("b")) w = a.number("b"), h = a.number("size");
  else {
    const Vec3 d = a.point("b") - p;
    w = d.dot(cp.xAxis), h = d.dot(cp.yAxis);
    if (a.on("Center")) w *= 2, h *= 2;
  }
  const Vec3 o = a.on("Center") ? p - cp.xAxis * (w / 2) - cp.yAxis * (h / 2) : p;
  return {o, o + cp.xAxis * w, o + cp.xAxis * w + cp.yAxis * h, o + cp.yAxis * h};
}

NamedShape outline(const Answers& a) {
  const std::vector<Vec3> c = rectangleOf(a);
  if ((c[1] - c[0]).length() < 1e-9 || (c[3] - c[0]).length() < 1e-9) throw GeometryError("the rectangle needs a length and a width");
  NamedShape s = geom::polyline(c, true);
  if (a.on("Rounded") && a.number("round", 0) > 0) s = geom::filletCurves(s.shape, a.number("round"));
  return s;
}

// ---- lines ------------------------------------------------------------------------------------

Next askLine(const Answers& a) {
  if (a.on("Bisector")) {
    if (!a.has("v")) return point("Corner of the angle", "v");
    if (!a.has("p")) return point("Point on one side", "p");
    if (!a.has("q")) return point("Point on the other side", "q");
    if (a.has("end")) return std::nullopt;
    Vec3 u = along(a.cplane, a.point("p") - a.point("v")) + along(a.cplane, a.point("q") - a.point("v"));
    if (u.length() < 1e-9) u = a.cplane.normal().cross(along(a.cplane, a.point("p") - a.point("v")));
    InputSpec s = either("Length, or end of line", "end");
    s.from = a.point("v"), s.alongLine = std::pair<Vec3, Vec3>{a.point("v"), u.normalized()};
    return s;
  }
  if (a.on("Angled")) {
    if (!a.has("s")) return point("Start of reference line", "s");
    if (!a.has("e")) return point("End of reference line", "e");
    if (!a.has("turn")) return either("Angle from it", "turn");
    if (a.has("end")) return std::nullopt;
    const Vec3 n = a.cplane.normal(), ref = along(a.cplane, a.point("e") - a.point("s"));
    double deg = 0;
    if (a.isNumber("turn")) deg = a.number("turn");
    else {
      const Vec3 v = flat(a.cplane, a.point("turn") - a.point("s"));
      deg = std::atan2(ref.cross(v).dot(n), ref.dot(v)) * 180 / kPi;
    }
    const Vec3 u = ref * std::cos(deg * kPi / 180) + n.cross(ref) * std::sin(deg * kPi / 180);
    InputSpec s = either("Length, or end of line", "end");
    s.from = a.point("s"), s.alongLine = std::pair<Vec3, Vec3>{a.point("s"), u};
    return s;
  }
  if (a.on("FourPoint")) {
    if (!a.has("s")) return point("Start of base line", "s");
    if (!a.has("e")) return point("End of base line", "e");
    if (!a.has("a")) return point("Start of line", "a");
    if (!a.has("end")) return point("End of line", "end");
    return std::nullopt;
  }
  for (const char* from : {"Perpendicular", "Tangent", "Normal", "Extension"})
    if (a.on(from)) {
      const std::string way = from;
      if (!a.has("a")) {
        InputSpec s = point(way == "Normal" ? "Start of line, on a curve or surface" : way == "Extension" ? "Curve to extend, near the end" : "Start of line, on a curve", "a");
        s.onPick = [way](const Object& o) { return o.kind() == GeomKind::Curve || (way == "Normal" && hasFaces(o)); };
        return s;
      }
      if (a.has("end")) return std::nullopt;
      return way == "Perpendicular" || way == "Tangent" ? point("End of line", "end") : either("Length, or end of line", "end");
    }
  const bool both = a.on("BothSides");
  if (!a.has("a")) {
    std::vector<Opt> o{Opt::toggle("BothSides", false, false)};
    if (!both)
      o.insert(o.end(), {Opt::action("Vertical"), Opt::action("Angled"), Opt::action("Bisector"), Opt::action("Perpendicular"),
                         Opt::action("Tangent"), Opt::action("Normal"), Opt::action("FourPoint"), Opt::action("Extension")});
    return point(both ? "Middle of line" : "Start of line", "a", std::move(o));
  }
  if (a.has("end")) return std::nullopt;
  if (a.on("Vertical")) return askRise(a, "Height, or end of line", "end", a.point("a"));
  return point("End of line", "end");
}

// The object clicked for the first point, else the one of the wanted kind nearest to it.
ObjectId pickedOrNearest(CommandContext& c, const Answers& a, const std::function<bool(const Object&)>& wanted) {
  if (const ObjectId id = a.pointObject("a"); id != kNoObject) return id;
  const Vec3 p = a.point("a");
  ObjectId best = kNoObject;
  double d = 1e300;
  for (auto id : c.doc().objectIds()) {
    const auto o = c.doc().get(id);
    if (!o || o->annotation || !c.doc().isVisible(*o) || !wanted(*o)) continue;
    const double e = (geom::closestPoint(o->shape, p) - p).length();
    if (e < d) d = e, best = id;
  }
  if (best == kNoObject) throw GeometryError("there is no curve or surface to draw from");
  return best;
}

TopoDS_Wire curveWire(const TopoDS_Shape& s) {
  if (s.ShapeType() == TopAbs_WIRE) return TopoDS::Wire(s);
  BRepBuilderAPI_MakeWire mk;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) mk.Add(TopoDS::Edge(e.Current()));
  if (!mk.IsDone()) throw GeometryError("that is not one curve");
  return mk.Wire();
}

// The direction a surface faces at the spot nearest p.
Vec3 facing(const TopoDS_Shape& s, const Vec3& p) {
  double best = 1e300;
  Vec3 out;
  for (TopExp_Explorer f(s, TopAbs_FACE); f.More(); f.Next()) {
    const TopoDS_Face face = TopoDS::Face(f.Current());
    BRepExtrema_DistShapeShape d(BRepBuilderAPI_MakeVertex(occ::P(p)).Vertex(), face);
    if (!d.IsDone() || d.Value() >= best) continue;
    const Handle(Geom_Surface) g = BRep_Tool::Surface(face);
    GeomAPI_ProjectPointOnSurf on(d.PointOnShape2(1), g);
    if (!on.NbPoints()) continue;
    double u, v;
    on.LowerDistanceParameters(u, v);
    gp_Pnt q;
    gp_Vec du, dv;
    g->D1(u, v, q, du, dv);
    gp_Vec n = du.Crossed(dv);
    if (n.Magnitude() < 1e-12) continue;
    if (face.Orientation() == TopAbs_REVERSED) n.Reverse();
    best = d.Value(), out = Vec3{n.X(), n.Y(), n.Z()};
  }
  return out;
}

// The place on a curve, near `by`, where the line to `to` stands square to it or touches it.
Vec3 footOn(const TopoDS_Shape& curve, const Vec3& by, const Vec3& to, bool tangent, const Vec3& normal) {
  BRepAdaptor_CompCurve c(curveWire(curve));
  const double a = c.FirstParameter(), b = c.LastParameter();
  auto value = [&](double t) {
    gp_Pnt p;
    gp_Vec d;
    c.D1(t, p, d);
    const Vec3 way = to - occ::toVec(p), dir{d.X(), d.Y(), d.Z()};
    return tangent ? dir.cross(way).dot(normal) / std::max(1e-12, dir.length()) : way.dot(dir) / std::max(1e-12, dir.length());
  };
  std::optional<Vec3> best;
  auto consider = [&](double t) {
    const Vec3 p = occ::toVec(c.Value(t));
    if ((to - p).length() > 1e-9 && (!best || (p - by).length() < (*best - by).length())) best = p;
  };
  const int n = 720;
  double last = value(a);
  for (int i = 1; i <= n; ++i) {
    double lo = a + (b - a) * (i - 1) / n, hi = a + (b - a) * i / n;
    const double v = value(hi);
    if (std::abs(v) < 1e-12) consider(hi);
    else if (last * v < 0) {
      double flo = last;
      for (int k = 0; k < 60; ++k) {
        const double mid = (lo + hi) / 2, f = value(mid);
        if (flo * f <= 0) hi = mid;
        else lo = mid, flo = f;
      }
      consider((lo + hi) / 2);
    }
    last = v;
  }
  if (!best) throw GeometryError(tangent ? "no line from there touches the curve" : "no line from there stands square to the curve");
  return *best;
}

// Lines that start on an object: Perpendicular, Tangent, Normal and Extension.
NamedShape lineFrom(CommandContext& c) {
  const Answers a = c.a();
  const Vec3 up = c.cplane().normal();
  if (a.on("Perpendicular") || a.on("Tangent")) {
    const ObjectId id = pickedOrNearest(c, a, [](const Object& o) { return o.kind() == GeomKind::Curve; });
    const TopoDS_Shape curve = c.doc().get(id)->shape;
    Vec3 n = up;
    if (auto pl = drafting::planeOf(curve, c.cplane())) n = pl->normal();
    const Vec3 end = a.point("end");
    return geom::line(footOn(curve, a.point("a"), end, a.on("Tangent"), n), end);
  }
  const bool extend = a.on("Extension");
  const ObjectId id = pickedOrNearest(c, a, [&](const Object& o) { return o.kind() == GeomKind::Curve || (!extend && hasFaces(o)); });
  const TopoDS_Shape s = c.doc().get(id)->shape;
  Vec3 from, way;
  if (extend) {
    BRepAdaptor_CompCurve cc(curveWire(s));
    gp_Pnt p0, p1;
    gp_Vec d0, d1;
    cc.D1(cc.FirstParameter(), p0, d0);
    cc.D1(cc.LastParameter(), p1, d1);
    const Vec3 near = a.point("a");
    const bool start = (occ::toVec(p0) - near).length() < (occ::toVec(p1) - near).length();
    from = occ::toVec(start ? p0 : p1);
    way = start ? -Vec3{d0.X(), d0.Y(), d0.Z()} : Vec3{d1.X(), d1.Y(), d1.Z()};
  } else {
    from = geom::closestPoint(s, a.point("a"));
    const Object& o = *c.doc().get(id);
    if (o.kind() == GeomKind::Curve) {   // square to the curve, in the construction plane
      BRepAdaptor_CompCurve cc(curveWire(s));
      double at = cc.FirstParameter(), near = 1e300;
      for (int i = 0; i <= 2000; ++i) {
        const double t = cc.FirstParameter() + (cc.LastParameter() - cc.FirstParameter()) * i / 2000.0;
        const double e = (occ::toVec(cc.Value(t)) - from).length();
        if (e < near) near = e, at = t;
      }
      gp_Pnt p;
      gp_Vec d;
      cc.D1(at, p, d);
      way = up.cross(Vec3{d.X(), d.Y(), d.Z()});
    } else {
      way = facing(s, from);
    }
  }
  if (way.length() < 1e-9) throw GeometryError("there is no direction there to draw along");
  way = way.normalized();
  double length = 0;
  if (a.isNumber("end")) length = a.number("end");
  else length = (a.point("end") - from).dot(way);
  if (std::abs(length) < 1e-9) throw GeometryError("the line needs a length");
  return geom::line(from, from + way * length);
}

NamedShape lineOf(const Answers& a) {
  if (a.on("FourPoint")) {   // the base line gives the direction, the other two points how long
    const Vec3 s = a.point("s"), d = (a.point("e") - s).normalized();
    if ((a.point("e") - s).length() < 1e-9) throw GeometryError("the base line needs a length");
    const Vec3 p = s + d * (a.point("a") - s).dot(d), q = s + d * (a.point("end") - s).dot(d);
    return geom::line(p, q);
  }
  if (a.on("Bisector")) {
    const Vec3 v = a.point("v");
    Vec3 u = along(a.cplane, a.point("p") - v) + along(a.cplane, a.point("q") - v);
    if (u.length() < 1e-9) u = a.cplane.normal().cross(along(a.cplane, a.point("p") - v));
    u = u.normalized();
    const double len = a.isNumber("end") ? a.number("end") : (a.point("end") - v).dot(u);
    return geom::line(v, v + u * len);
  }
  if (a.on("Angled")) {
    const Vec3 s = a.point("s"), n = a.cplane.normal(), ref = along(a.cplane, a.point("e") - s);
    double deg = 0;
    if (a.isNumber("turn")) deg = a.number("turn");
    else {
      const Vec3 v = flat(a.cplane, a.point("turn") - s);
      deg = std::atan2(ref.cross(v).dot(n), ref.dot(v)) * 180 / kPi;
    }
    const Vec3 u = ref * std::cos(deg * kPi / 180) + n.cross(ref) * std::sin(deg * kPi / 180);
    const double len = a.isNumber("end") ? a.number("end") : (a.point("end") - s).dot(u);
    return geom::line(s, s + u * len);
  }
  const Vec3 p = a.point("a");
  const Vec3 q = a.on("Vertical") ? p + a.cplane.normal() * rise(a, "end", p) : a.point("end");
  return geom::line(a.on("BothSides") ? p * 2 - q : p, q);
}

// ---- polygons and ellipses --------------------------------------------------------------------

Next askPolygon(const Answers& a) {
  const Opt sides = Opt::number("NumSides", "6").as("Number of sides");   // remembered from one polygon to the next
  if (a.on("Edge")) {
    if (!a.has("a")) return point("Start of a side", "a", {sides});
    if (!a.has("b")) return point("End of the side", "b", {sides, Opt::toggle("Flip", false)});   // Flip: the other side of the edge
  } else {
    if (!a.has("centre"))
      return point("Centre of polygon", "centre", {sides, Opt::toggle("Circumscribed", false), Opt::action("Edge"), Opt::action("Star")});
    if (!a.has("r")) {
      InputSpec s = either("Radius, or a corner", "r",
                           a.on("Star") ? std::vector<Opt>{sides} : std::vector<Opt>{sides, Opt::toggle("Circumscribed", false)});
      s.from = a.point("centre");
      return s;
    }
    if (a.on("Star") && !a.has("r2")) {
      InputSpec s = either("Inner radius", "r2", {sides});
      s.from = a.point("centre");
      // Enter: the radius at which the star's points line up (a five-pointed star's usual look); half for 3 or 4.
      const int n = std::max(3, int(std::lround(a.num("NumSides", 6))));
      const double outer = a.isNumber("r") ? a.number("r") : flat(a.cplane, a.point("r") - a.point("centre")).length();
      s.defaultValue = fmt(n > 4 ? outer * std::cos(2 * kPi / n) / std::cos(kPi / n) : outer / 2, 6);
      s.fixedDefault = true;
      return s;
    }
  }
  return std::nullopt;
}

NamedShape polygonOf(const Answers& a, int sides) {
  const Plane& cp = a.cplane;
  if (sides < 3 || sides > 1000) throw GeometryError("a polygon needs 3 to 1000 sides");
  if (a.on("Edge")) {
    const Vec3 p = a.point("a"), q = a.point("b"), u = q - p;
    const double len = flat(cp, u).length();
    if (len < 1e-9) throw GeometryError("the side needs a length");
    std::vector<Vec3> c{p};
    Vec3 step = flat(cp, u);
    const double turn = (a.on("Flip") ? -2 : 2) * kPi / sides;
    for (int i = 1; i < sides; ++i) {
      c.push_back(c.back() + step);
      step = step * std::cos(turn) + cp.normal().cross(step) * std::sin(turn);
    }
    return geom::polyline(c, true);
  }
  const Vec3 o = a.point("centre");
  double r = a.isNumber("r") ? a.number("r") : flat(cp, a.point("r") - o).length();
  if (r < 1e-9) throw GeometryError("the radius must be more than zero");
  const Vec3 x = a.isNumber("r") ? cp.xAxis : along(cp, a.point("r") - o);
  const Plane pl = planeThrough(cp, o, x);
  double first = 0;
  if (!a.on("Star") && a.on("Circumscribed")) {  // the radius reaches the middle of a side
    r /= std::cos(kPi / sides);
    first = kPi / sides;
  }
  const double inner = !a.on("Star") ? 0 : a.isNumber("r2") ? a.number("r2") : flat(cp, a.point("r2") - o).length();
  if (a.on("Star") && inner < 1e-9) throw GeometryError("the inner radius must be more than zero");
  std::vector<Vec3> c;
  const int n = a.on("Star") ? sides * 2 : sides;
  for (int i = 0; i < n; ++i) {
    const double t = first + 2 * kPi * i / n, rr = a.on("Star") && i % 2 ? inner : r;
    c.push_back(pl.toWorld(rr * std::cos(t), rr * std::sin(t)));
  }
  return geom::polyline(c, true);
}

Next askEllipse(const Answers& a) {
  auto second = [&](const Vec3& centre) -> Next {
    if (a.has("r2")) return std::nullopt;
    InputSpec s = either("Second radius", "r2");
    s.from = centre;
    return s;
  };
  if (a.on("FromFoci")) {
    if (!a.has("a")) return point("First focus", "a");
    if (!a.has("b")) return point("Second focus", "b");
    if (!a.has("on")) return point("Point on the ellipse", "on");
    return std::nullopt;
  }
  if (a.on("Corner")) {
    if (!a.has("a")) return point("First corner", "a");
    if (!a.has("b")) return point("Other corner", "b");
    return std::nullopt;
  }
  if (a.on("Diameter")) {
    if (!a.has("a")) return point("Start of first axis", "a");
    if (!a.has("b")) return point("End of first axis", "b");
    return second((a.point("a") + a.point("b")) * 0.5);
  }
  if (!a.has("centre"))
    return point("Centre of ellipse", "centre",
                 {Opt::action("Diameter"), Opt::action("Corner"), Opt::action("FromFoci"), Opt::toggle("MarkFoci", false, false)});
  if (!a.has("r1")) {
    InputSpec s = either("First radius, or end of first axis", "r1");
    s.from = a.point("centre");
    return s;
  }
  return second(a.point("centre"));
}

// The centre, first axis and the two radii the answers describe.
struct Oval {
  Vec3 centre, x;
  double r1 = 0, r2 = 0;
};

Oval ovalOf(const Answers& a) {
  const Plane& cp = a.cplane;
  // The second radius: typed, or how far the point is from the first axis.
  auto other = [&](const Vec3& c, const Vec3& x) {
    return a.isNumber("r2") ? a.number("r2") : std::abs((a.point("r2") - c).dot(cp.normal().cross(x).normalized()));
  };
  if (a.on("FromFoci")) {
    const Vec3 f = a.point("a"), g = a.point("b"), p = a.point("on"), c = (f + g) * 0.5;
    const double major = ((p - f).length() + (p - g).length()) / 2, half = (g - f).length() / 2;
    if (major <= half + 1e-9) throw GeometryError("the point must be off the line between the foci");
    return {c, along(cp, g - f), major, std::sqrt(major * major - half * half)};
  }
  if (a.on("Corner")) {
    const Vec3 p = a.point("a"), q = a.point("b");
    return {(p + q) * 0.5, cp.xAxis, std::abs((q - p).dot(cp.xAxis)) / 2, std::abs((q - p).dot(cp.yAxis)) / 2};
  }
  if (a.on("Diameter")) {
    const Vec3 p = a.point("a"), q = a.point("b"), c = (p + q) * 0.5, x = along(cp, q - p);
    return {c, x, flat(cp, q - p).length() / 2, other(c, x)};
  }
  const Vec3 c = a.point("centre");
  const Vec3 x = a.isNumber("r1") ? cp.xAxis : along(cp, a.point("r1") - c);
  const double r1 = a.isNumber("r1") ? a.number("r1") : flat(cp, a.point("r1") - c).length();
  return {c, x, r1, other(c, x)};
}

NamedShape ellipseOf(const Answers& a) {
  const Oval o = ovalOf(a);
  return geom::ellipse(planeThrough(a.cplane, o.centre, o.x), o.r1, o.r2);
}

// Ellipsoid: the steps of an ellipse, then the third radius. From two foci it is round about the
// line through them, so there is nothing more to ask.
Next askEllipsoid(const Answers& a) {
  if (Next s = askEllipse(a)) return s;
  if (a.on("FromFoci") || a.has("r3")) return std::nullopt;
  const Oval o = ovalOf(a);
  return askRise(a, "Third radius", "r3", o.centre);
}

// Points at the two foci of the ellipse just drawn (MarkFoci=Yes).
void markFoci(CommandContext& c) {
  const Answers a = c.a();
  if (!a.on("MarkFoci")) return;
  const Oval o = ovalOf(a);
  const Plane pl = planeThrough(a.cplane, o.centre, o.x);
  const double far = std::sqrt(std::abs(o.r1 * o.r1 - o.r2 * o.r2));
  const Vec3 way = o.r1 >= o.r2 ? pl.xAxis : pl.yAxis;
  c.addResult(geom::point(o.centre - way * far));
  c.addResult(geom::point(o.centre + way * far));
}

NamedShape ellipsoidOf(const Answers& a) {
  const Oval o = ovalOf(a);
  const double r3 = a.on("FromFoci") ? o.r2 : std::abs(rise(a, "r3", o.centre));
  if (o.r1 < 1e-9 || o.r2 < 1e-9 || r3 < 1e-9) throw GeometryError("the radii must be more than zero");
  NamedShape s{mdl::ellipsoid(planeThrough(a.cplane, o.centre, o.x), o.r1, o.r2, r3), {}};
  s.names = nameFresh(s.shape, nextTag("ellipsoid"));
  return s;
}

// ---- pyramids: the steps of a polygon, the number of sides and the height -------------------------

Next askPyramid(const Answers& a) {
  const std::vector<Opt> solid{Opt::toggle("Solid", true)};
  if (a.on("Edge")) {
    if (!a.has("a")) return point("Start of a base side", "a", solid);
    if (!a.has("b")) return point("End of the side", "b", solid);
  } else {
    if (!a.has("centre")) {
      std::vector<Opt> o = solid;
      o.insert(o.end(), {Opt::toggle("Circumscribed", false), Opt::action("Edge"), Opt::action("Star")});
      return point("Centre of base", "centre", o);
    }
    if (!a.has("r")) {
      InputSpec s = either("Radius, or a corner", "r", solid);
      s.from = a.point("centre");
      return s;
    }
    if (a.on("Star") && !a.has("r2")) {
      InputSpec s = either("Inner radius", "r2", solid);
      s.from = a.point("centre");
      return s;
    }
  }
  if (!a.has("sides")) return number("Number of sides", "sides", "4", solid);
  if (a.has("height")) return std::nullopt;
  return askRise(a, "Height", "height", a.point(a.on("Edge") ? "a" : "centre"), solid);
}

// The base outline, shown until the height is given.
TopoDS_Shape pyramidBase(const Answers& a) {
  const double n = a.has("sides") ? a.number("sides") : 4;
  return polygonOf(a, int(std::lround(n))).shape;
}

NamedShape pyramidOf(const Answers& a) {
  const Plane& cp = a.cplane;
  const TopoDS_Shape base = pyramidBase(a);
  Vec3 middle{};
  int corners = 0;
  for (TopExp_Explorer v(base, TopAbs_VERTEX, TopAbs_EDGE); v.More(); v.Next()) ++corners;
  TopTools_IndexedMapOfShape vertices;
  TopExp::MapShapes(base, TopAbs_VERTEX, vertices);
  for (int i = 1; i <= vertices.Extent(); ++i) middle = middle + occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(vertices(i))));
  middle = middle * (1.0 / std::max(1, vertices.Extent()));
  const Vec3 from = a.on("Edge") ? a.point("a") : a.point("centre");
  const double h = rise(a, "height", from);
  if (std::abs(h) < 1e-9) throw GeometryError("the pyramid needs a height");
  const bool solid = a.opt("Solid") != "No";
  BRepOffsetAPI_ThruSections loft(solid, true);
  loft.AddWire(TopoDS::Wire(base));
  const Vec3 apex = middle + cp.normal() * h;
  loft.AddVertex(BRepBuilderAPI_MakeVertex(gp_Pnt(apex.x, apex.y, apex.z)).Vertex());
  loft.Build();
  if (!loft.IsDone()) throw GeometryError("the pyramid could not be made");
  NamedShape s{loft.Shape(), {}};
  s.names = nameFresh(s.shape, nextTag("pyramid"));
  return s;
}

// ---- spheres --------------------------------------------------------------------------------------

Next askSphere(const Answers& a) {
  if (a.on("FitPoints")) {
    if (a.has("pts")) return std::nullopt;
    InputSpec s = objs("Points to fit the sphere to", [](const Object& o) { return o.kind() == GeomKind::Point && !o.annotation; }, 4);
    s.key = "pts";
    return s;
  }
  if (a.on("4Point")) {
    for (auto [key, prompt] : {std::pair{"p1", "First point on the sphere"}, {"p2", "Second point"}, {"p3", "Third point"}, {"p4", "Fourth point"}})
      if (!a.has(key)) return point(prompt, key);
    return std::nullopt;
  }
  if (!a.has("centre") && !a.on("2Point") && !a.on("3Point"))
    return point("Centre of sphere", "centre",
                 {Opt::action("2Point"), Opt::action("3Point"), Opt::action("4Point"), Opt::action("FitPoints")});
  return askBase(a, "Centre of sphere", "Radius");
}

// The sphere through the points, or nearest to them: x² + y² + z² + Dx + Ey + Fz + G = 0, by least squares.
NamedShape sphereThrough(const std::vector<Vec3>& p) {
  if (p.size() < 4) throw GeometryError("a sphere needs four points");
  Vec3 mid{};
  for (auto& q : p) mid = mid + q;
  mid = mid * (1.0 / double(p.size()));
  double m[4][5] = {};
  for (auto& q : p) {
    const Vec3 d = q - mid;
    const double row[4] = {d.x, d.y, d.z, 1}, right = -d.dot(d);
    for (int i = 0; i < 4; ++i) {
      for (int j = 0; j < 4; ++j) m[i][j] += row[i] * row[j];
      m[i][4] += row[i] * right;
    }
  }
  double size = 0;
  for (auto& q : p) size = std::max(size, (q - mid).length());
  for (int col = 0; col < 4; ++col) {
    int best = col;
    for (int r = col + 1; r < 4; ++r)
      if (std::abs(m[r][col]) > std::abs(m[best][col])) best = r;
    if (std::abs(m[best][col]) <= 1e-12 * std::max(1.0, std::pow(size, col < 3 ? 2 : 0)))
      throw GeometryError("the points are all on one plane, so many spheres go through them");
    std::swap(m[col], m[best]);
    for (int r = 0; r < 4; ++r) {
      if (r == col) continue;
      const double f = m[r][col] / m[col][col];
      for (int j = col; j < 5; ++j) m[r][j] -= f * m[col][j];
    }
  }
  const double D = m[0][4] / m[0][0], E = m[1][4] / m[1][1], F = m[2][4] / m[2][2], G = m[3][4] / m[3][3];
  const Vec3 c{-D / 2, -E / 2, -F / 2};
  const double rr = c.dot(c) - G;
  if (rr <= 1e-18) throw GeometryError("no sphere goes through these points");
  return geom::sphere(mid + c, std::sqrt(rr));
}

NamedShape sphereOf(CommandContext& c) {
  const Answers a = c.a();
  if (a.on("4Point")) return sphereThrough({a.point("p1"), a.point("p2"), a.point("p3"), a.point("p4")});
  if (a.on("FitPoints")) {
    std::vector<Vec3> p;
    for (auto id : a.objects("pts")) p.push_back(geom::boundingBox(c.doc().get(id)->shape).center());
    return sphereThrough(p);
  }
  const Base b = baseOf(a);
  return geom::sphere(b.plane.origin, b.radius);
}

// ---- boxes --------------------------------------------------------------------------------------

// The other corner as it lies in the base: a corner snapped higher or lower does not lift the base,
// so the height is counted from the base too.
Vec3 baseCorner(const Answers& a) {
  const Vec3 p = a.point("a");
  if (!a.has("b") || !a.isPoint("b")) return p;
  const Vec3 q = a.point("b"), n = a.cplane.normal();
  return q - n * (q - p).dot(n);
}

// Two opposite corners on one level say nothing about the height.
bool levelDiagonal(const Answers& a) { return std::abs((a.point("b") - a.point("a")).dot(a.cplane.normal())) < 1e-9; }

// Height at its prompt, with the width as what Enter means.
InputSpec boxHeight(const Vec3& from, const Vec3& up, std::optional<double> width) {
  InputSpec s = askRise("Height", "height", from, up);
  if (width && std::abs(*width) > 1e-9) s.defaultValue = fmt(std::abs(*width), 9), s.fixedDefault = true;
  return s;
}

// The base of a box: a corner of it and its two sides. `up` is the way the height goes.
struct BoxBase {
  Plane plane;
  Vec3 corner;
  double dx = 0, dy = 0;
};

BoxBase boxBase(const Answers& a) {
  const Plane& cp = a.cplane;
  const Vec3 p = a.point("a");
  if (a.on("Vertical")) {   // the base stands upright on an edge
    const Vec3 x = along(cp, a.point("b") - p);
    Plane pl;
    pl.origin = p, pl.xAxis = x, pl.yAxis = cp.normal();
    return {pl, p, flat(cp, a.point("b") - p).length(), rise(a, "size", a.point("b"))};
  }
  if (a.on("3Point") || a.on("EdgeMidpoint")) {
    const Vec3 end = a.point("b"), start = a.on("EdgeMidpoint") ? p * 2 - end : p;
    const Vec3 x = along(cp, end - start);
    const Plane pl = planeThrough(cp, start, x);
    const double w = a.isNumber("size") ? a.number("size") : (a.point("size") - start).dot(pl.yAxis);
    return {pl, start, flat(cp, end - start).length(), w};
  }
  double dx, dy;
  if (a.isNumber("b")) dx = a.number("b"), dy = a.number("size");
  else {
    const Vec3 d = a.point("b") - p;
    dx = d.dot(cp.xAxis), dy = d.dot(cp.yAxis);
    if (a.on("Center")) dx = 2 * std::abs(dx), dy = 2 * std::abs(dy);
  }
  return {cp, a.on("Center") ? p - cp.xAxis * (dx / 2) - cp.yAxis * (dy / 2) : p, dx, dy};
}

Next askBox(const Answers& a) {
  if (a.on("Diagonal") || a.on("Cube")) {
    if (!a.has("a"))
      return point("First corner", "a", a.on("Cube") ? std::vector<Opt>{} : std::vector<Opt>{Opt::action("Cube")});
    if (!a.has("b"))
      return point("Opposite corner", "b", a.on("Cube") ? std::vector<Opt>{} : std::vector<Opt>{Opt::action("Cube")});
    if (!a.on("Cube") && !a.has("height") && levelDiagonal(a))
      return boxHeight(a.point("b"), a.cplane.normal(), (a.point("b") - a.point("a")).dot(a.cplane.yAxis));
    return std::nullopt;
  }
  if (a.on("3Point") || a.on("Vertical") || a.on("EdgeMidpoint")) {
    const bool mid = a.on("EdgeMidpoint");
    if (!a.has("a")) return point(mid ? "Middle of the first edge" : "Start of edge", "a");
    if (!a.has("b")) return point("End of edge", "b");
    if (!a.has("size")) {
      if (a.on("Vertical")) return askRise(a, "Height of the base", "size", a.point("b"));
      InputSpec s = either("Width, or a point on the other side", "size");
      s.from = a.point("b");
      return s;
    }
  } else {
    const bool mid = a.on("Center");
    if (!a.has("a"))
      return point(mid ? "Centre of base" : "First corner of base", "a",
                   {Opt::action("3Point"), Opt::action("Diagonal"), Opt::action("Center"), Opt::action("Vertical"),
                    Opt::action("EdgeMidpoint"), Opt::action("Cube")});
    if (!a.has("b")) return either(mid ? "Corner of base, or length" : "Other corner of base, or length", "b");
    if (a.isNumber("b") && !a.has("size")) {
      InputSpec s = number("Width", "size");
      if (std::abs(a.number("b")) > 1e-9) s.defaultValue = fmt(std::abs(a.number("b")), 9), s.fixedDefault = true;
      return s;
    }
  }
  if (a.has("height")) return std::nullopt;
  const BoxBase b = boxBase(a);
  const Vec3 from = a.on("Vertical") || a.on("3Point") || a.on("EdgeMidpoint") || !a.isPoint("b") ? a.point("b", a.point("a")) : baseCorner(a);
  return boxHeight(a.on("Vertical") ? a.point("b") : from, a.on("Vertical") ? b.plane.normal() : a.cplane.normal(), b.dy);
}

NamedShape boxOf(const Answers& a) {
  const Plane& cp = a.cplane;
  const Vec3 p = a.point("a");
  if (a.on("Cube")) {
    // Six square faces: the side is the longest way from one corner to the other, going towards it.
    const Vec3 d = a.point("b") - p;
    const double x = d.dot(cp.xAxis), y = d.dot(cp.yAxis), z = levelDiagonal(a) ? 0 : d.dot(cp.normal());
    const double s = std::max({std::abs(x), std::abs(y), std::abs(z)});
    return geom::boxOnPlane(cp, p, x < 0 ? -s : s, y < 0 ? -s : s, z < 0 ? -s : s);
  }
  if (a.on("Diagonal")) {
    const Vec3 d = a.point("b") - p;
    return geom::boxOnPlane(cp, p, d.dot(cp.xAxis), d.dot(cp.yAxis), levelDiagonal(a) ? rise(a, "height", a.point("b")) : d.dot(cp.normal()));
  }
  const BoxBase b = boxBase(a);
  const double h = a.on("Vertical") ? rise(a, "height", a.point("b"), b.plane.normal())
                   : a.on("3Point") || a.on("EdgeMidpoint") ? rise(a, "height", a.point("b")) : rise(a, "height", baseCorner(a));
  return geom::boxOnPlane(b.plane, b.corner, b.dx, b.dy, h);
}

// The base rectangle, shown while the height is still to be given.
std::optional<TopoDS_Shape> boxSketch(CommandContext& c) {
  const Answers a = c.a();
  if (a.has("height") || a.on("Diagonal") || a.on("Cube")) return std::nullopt;
  const BoxBase b = boxBase(a);
  if (std::abs(b.dx) < 1e-9 || std::abs(b.dy) < 1e-9) return std::nullopt;
  const Vec3 x = b.plane.xAxis * b.dx, y = b.plane.yAxis * b.dy;
  return geom::polyline({b.corner, b.corner + x, b.corner + x + y, b.corner + y}, true).shape;
}

// ---- offset -------------------------------------------------------------------------------------

// Where an open curve starts and ends, with the direction it points away at each.
struct Ends {
  Vec3 at[2], out[2];
};
std::optional<Ends> endsOf(const TopoDS_Shape& s) {
  TopoDS_Wire w;
  if (s.ShapeType() == TopAbs_EDGE) w = BRepBuilderAPI_MakeWire(TopoDS::Edge(s)).Wire();
  else if (s.ShapeType() == TopAbs_WIRE) w = TopoDS::Wire(s);
  else return std::nullopt;
  BRepAdaptor_CompCurve c(w);
  Ends e;
  for (int i = 0; i < 2; ++i) {
    gp_Pnt p;
    gp_Vec t;
    c.D1(i ? c.LastParameter() : c.FirstParameter(), p, t);
    if (t.Magnitude() < 1e-12) return std::nullopt;
    e.at[i] = occ::toVec(p);
    const Vec3 d{t.X(), t.Y(), t.Z()};
    e.out[i] = d.normalized() * (i ? 1.0 : -1.0);
  }
  if ((e.at[0] - e.at[1]).length() < 1e-7) return std::nullopt;  // closed
  return e;
}

// Two open curves side by side, closed at both ends by lines or by half circles.
std::optional<NamedShape> capped(const TopoDS_Shape& one, const TopoDS_Shape& two, bool round) {
  const auto a = endsOf(one), b = endsOf(two);
  if (!a || !b) return std::nullopt;
  std::vector<TopoDS_Shape> parts{one, two};
  const bool same = (a->at[0] - b->at[0]).length() <= (a->at[0] - b->at[1]).length();
  for (int i = 0; i < 2; ++i) {
    const Vec3 p = a->at[i], q = b->at[same ? i : 1 - i];
    if ((p - q).length() < 1e-9) continue;
    parts.push_back(round ? geom::arc3pt(p, (p + q) * 0.5 + a->out[i] * ((p - q).length() / 2), q).shape : geom::line(p, q).shape);
  }
  return geom::joinCurves(parts, 1e-5);
}

double away(const TopoDS_Shape& curve, const Vec3& p) { return geom::distance(curve, geom::point(p).shape); }

std::vector<NamedShape> offsetsOf(CommandContext& c) {
  const Answers a = c.a();
  TopoDS_Shape curve = shapeOfRef(c.doc(), a.object("obj"));   // a curve, or an edge of a surface
  if (a.on("SubCrv")) curve = curvePiece(curve, a.point("s1"), a.point("s2"));
  const bool both = a.on("BothSides");
  geom::OffsetStyle style;
  using Corner = geom::OffsetStyle::Corner;
  const std::string corner = a.opt("Corner");
  style.corner = corner == "Round" ? Corner::Round : corner == "Smooth" ? Corner::Smooth
                 : corner == "Chamfer" ? Corner::Chamfer : corner == "None" ? Corner::None : Corner::Sharp;
  style.loose = a.on("Loose");
  style.trim = a.opt("Trim") != "No";
  style.tolerance = std::max(0.0, a.num("Tolerance", 0));
  auto at = [&](double d) { return geom::offsetCurves(curve, d, c.cplane(), style); };
  auto from = [](const std::vector<NamedShape>& s, const Vec3& p) {
    double best = 1e300;
    for (auto& x : s) best = std::min(best, away(x.shape, p));
    return best;
  };
  double distance = a.num("Distance", 1);
  std::vector<NamedShape> one, other;
  if (a.isNumber("side")) {  // a typed distance, as scripts give it: its sign says which side
    distance = a.number("side");
    one = at(distance);
    if (both) other = at(-distance);
  } else {
    const Vec3 p = a.point("side");
    if (a.on("ThroughPoint")) distance = away(curve, p);
    distance = std::abs(distance);
    if (distance < 1e-9) throw GeometryError("the distance must be more than zero");
    if (both) one = at(distance), other = at(-distance);
    else {  // the side the point is on
      std::string why;
      for (double d : {distance, -distance}) try {
          auto s = at(d);
          if (one.empty() || from(s, p) < from(one, p)) one = std::move(s);
        } catch (const std::exception& e) {
          why = e.what();
        }
      if (one.empty()) throw GeometryError(why);
    }
  }
  if (const std::string cap = a.opt("Cap"); cap != "None" && !cap.empty() && one.size() == 1 && other.size() <= 1)
    if (auto joined = capped(both ? one[0].shape : curve, both ? other[0].shape : one[0].shape, cap == "Round")) return {*joined};
  for (auto& s : other) one.push_back(std::move(s));
  return one;
}

// ---- free-form curves: InterpCrv and Curve -----------------------------------------------------

// The prompt for the next point, with what the points so far allow. Null once the curve is finished.
// (AutoClose is the app's: a click back on the start point presses Close.)
Next askCurve(const Answers& a, bool through) {
  if (a.has("pts")) {   // then the tangents asked for, at the ends
    if (through && a.on("StartTangent") && !a.has("st")) {
      InputSpec s = point("Direction the curve leaves its start", "st");
      s.from = a.points("pts").front();
      return s;
    }
    if (through && a.on("EndTangent") && !a.has("et")) {
      InputSpec s = point("Direction the curve goes on from its end", "et");
      s.from = a.points("pts").back();
      return s;
    }
    return std::nullopt;
  }
  const std::vector<Vec3> p = a.has("pending") ? a.points("pending") : std::vector<Vec3>{};
  // Close and Sharp end the curve.
  if (p.size() >= 3 && (a.on("Close") || a.on("Sharp"))) return std::nullopt;
  std::vector<Opt> o;
  if (through) {
    o.push_back(Opt::list("Knots", {"Chord", "Uniform", "SqrtChord"}, "Chord"));
    o.push_back(Opt::number("Degree", "3"));
    o.push_back(Opt::toggle("StartTangent", false, false));
    o.push_back(Opt::toggle("EndTangent", false, false));
  }
  else o.push_back(Opt::number("Degree", "3"));
  o.push_back(Opt::toggle("AutoClose", true));
  o.push_back(Opt::toggle("PersistentClose", false));
  if (p.size() >= 3) o.push_back(Opt::action("Close")), o.push_back(Opt::action("Sharp"));
  if (!p.empty()) o.push_back(Opt::action("Undo"));
  InputSpec s = pts(through ? "Next point" : "Next control point", 2);
  s.key = "pts", s.options = std::move(o), s.rubberBand = false;
  return s;
}

// The points as the curve takes them, and how it closes.
struct Drawn {
  std::vector<Vec3> p;
  bool closed = false, sharp = false;
};
// `hovering`: the preview, where the cursor resting on the start shows the curve closed (AutoClose).
Drawn drawn(const Answers& a, bool hovering) {
  Drawn d;
  for (const Vec3& q : a.points("pts"))  // a second click in the same place adds nothing
    if (d.p.empty() || (q - d.p.back()).length() > 1e-9) d.p.push_back(q);
  d.sharp = a.on("Sharp");
  d.closed = d.sharp || a.on("Close") || a.on("Closed") || a.on("PersistentClose");
  if (hovering && a.on("AutoClose") && d.p.size() >= 4 && (d.p.front() - d.p.back()).length() < 1e-9) d.p.pop_back(), d.closed = true;
  if (d.p.size() < 3) d.closed = d.sharp = false;
  return d;
}

NamedShape interpOf(const Answers& a, bool hovering = false) {
  Drawn d = drawn(a, hovering);
  const std::string k = a.opt("Knots");
  const auto knots = k == "Uniform" ? geom::Knots::Uniform : k == "SqrtChord" ? geom::Knots::SqrtChord : geom::Knots::Chord;
  if (d.sharp) d.p.push_back(d.p.front());  // back to the start with a kink there
  const int degree = std::clamp(int(std::lround(a.num("Degree", 3))), 1, 11);
  std::optional<Vec3> leaving, arriving;
  if (!d.closed && a.isPoint("st")) leaving = a.point("st") - d.p.front();
  if (!d.closed && a.isPoint("et")) arriving = a.point("et") - d.p.back();
  return geom::interpCurve(d.p, d.closed && !d.sharp, knots, d.sharp ? 3 : degree, leaving, arriving);
}

NamedShape controlOf(const Answers& a, bool hovering = false) {
  Drawn d = drawn(a, hovering);
  const int degree = std::clamp(int(std::lround(a.num("Degree", 3))), 1, 11);
  if (d.sharp) d.p.push_back(d.p.front());
  return geom::controlPointCurve(d.p, degree, d.closed && !d.sharp);
}

void registerFreeForm(CommandRegistry& r) {
  for (const bool through : {true, false}) {
    CommandDef d;
    d.name = through ? "InterpCrv" : "Curve", d.aliases = {through ? "Interp" : "Crv"}, d.group = "Curves", d.persona = Persona::All;
    d.help = through ? "Smooth curve through points: Degree, Knots, StartTangent, EndTangent, AutoClose, PersistentClose, Close, Sharp, Undo"
                     : "Control-point NURBS curve: Degree, AutoClose, PersistentClose, Close, Sharp, Undo";
    d.inputs = {pts(through ? "Next point" : "Next control point", 2)};
    d.next = [through](const Answers& a) { return askCurve(a, through); };
    // Typed after the Enter that ends the points, as scripts do: InterpCrv ... Enter Yes, Curve ... Enter 5.
    d.trailingToggle = through ? "Closed" : "Degree";
    d.run = [through](CommandContext& c) { c.addResult(through ? interpOf(c.a()) : controlOf(c.a())); };
    d.preview = [through](CommandContext& c, CommandPreview& out) {
      const std::vector<Vec3> p = c.a().points("pts");
      if (!through)  // the control polygon
        for (std::size_t i = 1; i < p.size(); ++i) out.lines.push_back({p[i - 1], p[i]});
      if (p.size() >= 2) out.shapes.push_back((through ? interpOf(c.a(), true) : controlOf(c.a(), true)).shape);
    };
    add(r, std::move(d));
  }
}

}  // namespace

void registerPrimitiveCommands(CommandRegistry& r) {
  registerFreeForm(r);
  {
    CommandDef d;
    d.name = "Offset", d.aliases = {"O"}, d.group = "Curves", d.persona = Persona::All;
    d.help = "Offset a flat curve: click the side, with Distance, Loose, Corner, Trim, ThroughPoint, Tolerance, BothSides, Cap and OutputLayer (a typed negative distance goes the other way)";
    d.inputs = {obj1("Curve to offset", isCurve), num("Offset distance", "1")};
    d.next = [](const Answers& a) -> Next {
      std::vector<Opt> options{Opt::number("Distance", "1"), Opt::action("ThroughPoint"), Opt::toggle("BothSides", false),
                               Opt::toggle("Loose", false)};
      if (!a.on("Loose")) {  // a loose offset has no corners to fill and no tolerance to keep
        options.push_back(Opt::list("Corner", {"Sharp", "Round", "Smooth", "Chamfer", "None"}, "Sharp"));
        options.push_back(Opt::toggle("Trim", true));
        options.push_back(Opt::number("Tolerance", "0"));
      }
      options.push_back(Opt::list("Cap", {"None", "Flat", "Round"}, "None"));
      options.push_back(Opt::list("OutputLayer", {"Current", "Input"}, "Current"));
      if (!a.has("obj")) {
        InputSpec s = obj1("Curve to offset", isCurve);
        s.key = "obj", s.numberOption = "Distance", s.options = options, s.acceptEdges = true;
        s.options.push_back(Opt::toggle("SubCrv", false, false));
        return s;
      }
      if (a.has("side")) return std::nullopt;
      if (a.on("SubCrv") && !a.has("s1")) return point("Start of the piece to offset", "s1", options);
      if (a.on("SubCrv") && !a.has("s2")) return point("End of the piece to offset", "s2", options);
      const bool through = a.on("ThroughPoint");
      if (through) options.erase(options.begin(), options.begin() + 2);
      InputSpec s = either(through ? "Point to offset through" : "Side to offset", "side", std::move(options));
      s.rubberBand = false;
      if (!through) s.numberOption = "Distance";
      return s;
    };
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      const LayerId layer = c.doc().get(refObject(a.object("obj")))->layer;
      for (auto& s : offsetsOf(c)) {
        const ObjectId id = c.addResult(s);
        if (a.opt("OutputLayer") == "Input") {
          Object o = *c.doc().get(id);
          o.layer = layer;
          c.doc().replace(id, o);
        }
      }
    };
    d.preview = [](CommandContext& c, CommandPreview& out) {
      for (auto& s : offsetsOf(c)) out.shapes.push_back(s.shape);
    };
    add(r, std::move(d));
  }
  command(r, "Line", {"L"}, "Straight line: two points, or BothSides, Vertical, Angled, Bisector, Perpendicular, Tangent, Normal, FourPoint or Extension",
          "Curves", Persona::All, {pt("Start of line"), pt("End of line")}, askLine, [](CommandContext& c) {
            const Answers a = c.a();
            const bool from = a.on("Perpendicular") || a.on("Tangent") || a.on("Normal") || a.on("Extension");
            return std::vector<NamedShape>{from ? lineFrom(c) : lineOf(a)};
          });
  command(r, "Rectangle", {"Rec", "Rect"}, "Rectangle: two corners, or 3Point, Vertical, Center, EdgeMidpoint or Rounded", "Curves", Persona::All,
          {pt("First corner"), pt("Other corner")}, [](const Answers& a) { return askRectangle(a, true); },
          [](CommandContext& c) { return std::vector<NamedShape>{outline(c.a())}; });
  command(r, "Plane", {}, "Rectangular flat surface: two corners, or 3Point, Vertical, Center or EdgeMidpoint", "Surfaces", Persona::Model,
          {pt("First corner"), pt("Other corner")}, [](const Answers& a) { return askRectangle(a, false); }, [](CommandContext& c) {
            const Answers a = c.a();
            const std::vector<Vec3> k = rectangleOf(a);
            if (a.on("3Point") || a.on("Vertical") || a.on("EdgeMidpoint")) return std::vector<NamedShape>{geom::planarSurface({geom::polyline(k, true).shape})};
            const Plane& cp = c.cplane();
            const double w = (k[1] - k[0]).dot(cp.xAxis), h = (k[3] - k[0]).dot(cp.yAxis);
            Plane p = planeAt(cp, k[0] + cp.xAxis * std::min(0.0, w) + cp.yAxis * std::min(0.0, h));
            return std::vector<NamedShape>{geom::planeSurface(p, std::abs(w), std::abs(h))};
          });
  command(r, "Polygon", {"Pol"}, "Regular polygon: by centre (Circumscribed or not), by one Edge, or a Star", "Curves", Persona::All,
          {pt("Centre of polygon"), num("Radius"), num("Number of sides", "6")}, askPolygon,
          [](CommandContext& c) { return std::vector<NamedShape>{polygonOf(c.a(), int(std::lround(c.a().num("NumSides", 6))))}; },
          {}, {Opt::number("NumSides", "6")});
  command(r, "Ellipse", {"El"}, "Ellipse by centre and radii, or by Diameter, Corner or FromFoci", "Curves", Persona::All,
          {pt("Centre of ellipse"), num("First radius"), num("Second radius")}, askEllipse,
          [](CommandContext& c) {
            markFoci(c);
            return std::vector<NamedShape>{ellipseOf(c.a())};
          });
  orientable(r, "Polygon", true);
  orientable(r, "Ellipse", true);
  orientable(r, "Rectangle", false);
  orientable(r, "Plane", false);

  command(r, "Box", {"B"}, "Box: two corners of its base and a height (Enter: as the width), or 3Point, Diagonal, Center, "
          "Vertical, EdgeMidpoint or Cube", "Solids", Persona::Model,
          {pt("First corner of base"), pt("Other corner of base"), num("Height", "")}, askBox,
          [](CommandContext& c) { return std::vector<NamedShape>{boxOf(c.a())}; }, {}, {}, boxSketch);
  command(r, "Sphere", {"Sph"}, "Sphere by centre and radius (or Diameter), through 2Point, 3Point or 4Point, or FitPoints",
          "Solids", Persona::Model, {pt("Centre of sphere"), num("Radius")}, askSphere,
          [](CommandContext& c) { return std::vector<NamedShape>{sphereOf(c)}; });
  command(r, "Ellipsoid", {}, "Ellipsoid by centre and three radii, or by Diameter, Corner or FromFoci", "Solids", Persona::Model,
          {pt("Centre"), num("Radius along x", "20"), num("Radius along y", "10"), num("Radius along z", "5")}, askEllipsoid,
          [](CommandContext& c) {
            markFoci(c);
            return std::vector<NamedShape>{ellipsoidOf(c.a())};
          }, {}, {},
          [](CommandContext& c) -> std::optional<TopoDS_Shape> {
            const Answers a = c.a();
            if (a.on("FromFoci") || a.has("r3")) return std::nullopt;
            return ellipseOf(a).shape;
          });
  command(r, "Pyramid", {}, "Pyramid on a regular polygon base (Circumscribed, Edge, Star); Solid", "Solids", Persona::Model,
          {pt("Centre of base"), num("Radius of base corners", "10"), num("Number of sides", "4"), num("Height", "15")}, askPyramid,
          [](CommandContext& c) { return std::vector<NamedShape>{pyramidOf(c.a())}; }, {}, {},
          [](CommandContext& c) -> std::optional<TopoDS_Shape> {
            const Answers a = c.a();
            if (a.has("height")) return std::nullopt;
            return pyramidBase(a);
          });

  orientable(r, "Ellipsoid", true);
  orientable(r, "Pyramid", true);

  command(r, "Cylinder", {"Cyl"}, "Cylinder on a round base (2Point, 3Point, Diameter); BothSides, Solid, Direction (to a point)", "Solids", Persona::Model,
          {pt("Centre of base"), num("Radius"), num("Height")},
          [](const Answers& a) -> Next {
            const std::vector<Opt> o{Opt::toggle("BothSides", false, false), Opt::toggle("Solid", true)};
            if (Next s = askBase(a, "Centre of base", "Radius", o, true)) return s;
            return askAxis(a, o);
          },
          [](CommandContext& c) {
            const Answers a = c.a();
            Base b = baseOf(a);
            double h = axisOf(a, b);
            if (a.on("BothSides")) b.plane.origin = b.plane.origin - b.plane.normal() * h, h *= 2;
            NamedShape s = geom::cylinder(b.plane, b.radius, h);
            return std::vector<NamedShape>{a.opt("Solid") == "No" ? open(s) : s};
          }, {}, {}, baseCircle("height"));
  command(r, "Cone", {}, "Cone with a point on a round base (2Point, 3Point, Diameter); Solid, Direction (to a point)", "Solids", Persona::Model,
          {pt("Centre of base"), num("Radius"), num("Height")},
          [](const Answers& a) -> Next {
            const std::vector<Opt> o{Opt::toggle("Solid", true)};
            if (Next s = askBase(a, "Centre of base", "Radius", o, true)) return s;
            return askAxis(a, o);
          },
          [](CommandContext& c) {
            const Answers a = c.a();
            Base b = baseOf(a);
            double h = axisOf(a, b);
            if (h < 0) b.plane.yAxis = -b.plane.yAxis, h = -h;  // the point goes down
            NamedShape s = geom::cone(b.plane, b.radius, 0, h);
            return std::vector<NamedShape>{a.opt("Solid") == "No" ? open(s) : s};
          }, {}, {}, baseCircle("height"));
  command(r, "TruncatedCone", {}, "Cone with a flat top on a round base (2Point, 3Point, Diameter); Solid", "Solids", Persona::Model,
          {pt("Centre of base"), num("Base radius", "10"), num("Height", "10"), num("Top radius", "5")},
          [](const Answers& a) -> Next {
            const std::vector<Opt> o{Opt::toggle("Solid", true)};
            if (Next s = askBase(a, "Centre of base", "Base radius", o, true)) return s;
            const Plane base = baseOf(a).plane;
            if (!a.has("height")) return askRise("Height", "height", base.origin, base.normal(), o, "10");
            if (a.has("top")) return std::nullopt;
            std::vector<Opt> here = o;
            if (!a.on("TopDiameter")) here.push_back(Opt::action("TopDiameter"));
            InputSpec s = number(a.on("TopDiameter") ? "Top diameter" : "Top radius", "top", a.on("TopDiameter") ? "10" : "5", here);
            s.from = base.origin + base.normal() * rise(a, "height", base.origin, base.normal());  // measured at the top
            s.clickScale = a.on("TopDiameter") ? 2 : 1;
            return moreThanZero(s, "top radius (Cone makes a point)");
          },
          [](CommandContext& c) {
            const Answers a = c.a();
            Base b = baseOf(a);
            double h = rise(a, "height", b.plane.origin, b.plane.normal());
            const double top = a.on("TopDiameter") ? a.number("top") / 2 : a.number("top");
            if (top <= 0) throw GeometryError("the top radius must be more than zero (use Cone for a point)");
            if (h < 0) b.plane.yAxis = -b.plane.yAxis, h = -h;
            // Two ends of one size are a cylinder, which the kernel will not make as a cone.
            NamedShape s = std::abs(top - b.radius) < 1e-7 ? geom::cylinder(b.plane, b.radius, h) : geom::cone(b.plane, b.radius, top, h);
            return std::vector<NamedShape>{a.opt("Solid") == "No" ? open(s) : s};
          }, {}, {}, baseCircle("top"));
  command(r, "Tube", {}, "Hollow cylinder by two radii, or one and WallThickness (2Point, 3Point, Diameter, Vertical, "
          "AroundCurve); BothSides", "Solids", Persona::Model,
          {pt("Centre of base"), num("Outer radius", "10"), num("Inner radius", "8"), num("Height", "20")},
          [](const Answers& a) -> Next {
            const std::vector<Opt> o{Opt::toggle("BothSides", false, false)};
            if (Next s = askBase(a, "Centre of base", "Outer radius", o, true)) return s;
            const double first = baseOf(a).radius;
            if (a.on("WallThickness")) {
              if (!a.has("wall")) {
                InputSpec s = number("Wall thickness", "wall", "2", o);
                s.check = [first](double v) {
                  return v > 1e-9 && v < first ? std::string() : std::string("The wall must be thinner than the radius and more than zero");
                };
                return s;
              }
            } else if (!a.has("inner")) {
              std::vector<Opt> here = o;
              if (!a.on("SecondDiameter")) here.push_back(Opt::action("SecondDiameter"));
              here.push_back(Opt::action("WallThickness"));
              const bool across = a.on("SecondDiameter");
              InputSpec s = secondRadius(a, across ? "Second diameter" : "Second radius", "inner", across ? "16" : "8", here);
              s.clickScale = across ? 2 : 1;
              s.check = [first, across](double v) {   // inside the first circle or outside it
                const double r = across ? v / 2 : v;
                return r > 1e-9 && std::abs(r - first) > 1e-7 ? std::string() : std::string("The second wall must be a different size from the first");
              };
              return s;
            }
            if (a.has("height")) return std::nullopt;
            {
              const Plane base = baseOf(a).plane;
              return askRise("Height", "height", base.origin, base.normal(), o, "20");
            }
          },
          [](CommandContext& c) {
            const Answers a = c.a();
            Base b = baseOf(a);
            double h = rise(a, "height", b.plane.origin, b.plane.normal());
            const double second = a.on("WallThickness") ? b.radius - a.number("wall")
                                  : a.on("SecondDiameter") ? a.number("inner") / 2 : a.number("inner");
            const double outer = std::max(b.radius, second), inner = std::min(b.radius, second);
            if (inner <= 1e-9 || outer - inner <= 1e-7) throw GeometryError("the two walls need different radii, both more than zero");
            if (a.on("BothSides")) b.plane.origin = b.plane.origin - b.plane.normal() * h, h *= 2;
            return std::vector<NamedShape>{geom::booleanDifference(geom::cylinder(b.plane, outer, h), {geom::cylinder(b.plane, inner, h)})};
          }, {}, {}, baseCircle("height"));
  command(r, "Torus", {}, "Ring torus: a ring (2Point, 3Point, Diameter) and a tube radius", "Solids", Persona::Model,
          {pt("Centre of torus"), num("Ring radius"), num("Tube radius")},
          [](const Answers& a) -> Next {
            if (Next s = askBase(a, "Centre of torus", "Ring radius", {}, true)) return s;
            if (!a.has("tube")) {
              const bool across = a.on("TubeDiameter"), inside = a.on("FixInnerDimension");
              std::vector<Opt> here{Opt::toggle("FixInnerDimension", false, false)};
              if (!across) here.push_back(Opt::action("TubeDiameter"));
              InputSpec s = number(across ? "Tube diameter" : "Tube radius", "tube", "", here);
              s.check = [ring = baseOf(a).radius, across, inside](double v) {
                const double r = across ? v / 2 : v;
                return r > 1e-9 && (inside || r < ring) ? std::string()
                                                        : std::string("The tube radius must be between zero and the ring radius");
              };
              return s;
            }
            return std::nullopt;
          },
          [](CommandContext& c) {
            const Answers a = c.a();
            const Base b = baseOf(a);
            const double tube = a.on("TubeDiameter") ? a.number("tube") / 2 : a.number("tube");
            // With the inner size fixed, the radius given is the hole's, not the middle of the tube.
            return std::vector<NamedShape>{geom::torus(b.plane, a.on("FixInnerDimension") ? b.radius + tube : b.radius, tube)};
          }, {}, {}, baseCircle("tube"));
}

}  // namespace ak
