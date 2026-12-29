// Transform commands: Move, Copy, Rotate, Rotate3D, the Scale family, Mirror, Shear, the
// Orient family, RemapCPlane, Align, Distribute, SetPt, ProjectToCPlane, SoftMove, BoxEdit,
// Stretch, Maelstrom and Splop. Prompts, option names and what they do follow McNeel's public
// command help; the workings are Akriti's own. Every one previews while the cursor moves.
#include <akriti/surfaces.hpp>
#include <akriti/modelling.hpp>

#include "xform.hpp"

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <Geom_Curve.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS_Face.hxx>

#include <algorithm>
#include <numeric>

namespace ak {

using namespace cmdutil;
using xf::Map;
using xf::Placement;
using xf::keyed;
using Opt = OptionSpec;
using Next = std::optional<InputSpec>;

namespace {

InputSpec opt(InputSpec s) {  // Enter goes on without an answer
  s.minCount = 0;
  return s;
}
InputSpec orNumber(InputSpec s) {
  s.orNumber = true;
  return s;
}

struct Transform {
  std::string name;
  std::vector<std::string> aliases;
  std::string help;
  std::vector<InputSpec> usual;                                   // the plain path, for help and tools
  std::function<Next(const Answers&)> next;                       // after the objects
  std::function<std::vector<Placement>(const Answers&)> where;    // throws while answers are missing
  std::string tag = "copy";
  std::function<void(const Answers&, CommandPreview&)> extra = {};
  std::function<bool(const Answers&)> copies = [](const Answers& a) { return a.on("Copy"); };
  std::string prompt = "Select objects";
  std::function<void(const Answers&, CommandContext&)> after = {};
};

void addTransform(CommandRegistry& r, Transform t) {
  CommandDef d;
  d.name = t.name;
  d.aliases = t.aliases;
  d.help = t.help;
  d.group = "Transform";
  auto first = [prompt = t.prompt] {
    InputSpec s = xf::objects(prompt);
    s.takesParts = true;
    return s;
  };
  d.inputs = {first()};
  for (auto& s : t.usual) d.inputs.push_back(s);
  d.next = [t, first](const Answers& a) -> Next {
    if (!a.has("obj")) return first();
    return t.next(a);
  };
  d.run = [t](CommandContext& c) {
    auto a = c.a();
    auto at = t.where(a);
    xf::run(c, a.objects("obj"), at, t.copies(a), t.tag.c_str());
    if (t.after) t.after(a, c);
  };
  d.preview = [t](CommandContext& c, CommandPreview& out) {
    auto a = c.a();
    if (!a.has("obj")) return;
    if (t.extra) t.extra(a, out);
    xf::show(c, out, a.objects("obj"), t.where(a), t.copies(a));
  };
  add(r, std::move(d));
}

Vec3 base(const Answers& a, const std::string& key = "base") {
  return a.isPoint(key) ? a.point(key) : xf::boxOf(a.doc, a.objects("obj")).center();
}

// What was used last, offered again: the scale factor, the centre and the axis.
std::map<std::string, double> gLastNumber;
std::optional<Vec3> gLastCentre;
std::optional<std::pair<Vec3, Vec3>> gLastAxis;
std::string lastNumber(const std::string& what, double otherwise) {
  auto it = gLastNumber.find(what);
  return fmt(it == gLastNumber.end() ? otherwise : it->second, 6);
}

// ---- factors and angles by number or by two points ----------------------------------

Next askFactor(const Answers& a, const std::string& prompt, const std::string& key, double def) {
  if (!a.has(key)) {
    auto s = orNumber(keyed(pt(prompt + ", or first reference point", lastNumber(key == "factor" ? "scale" : "one", def)), key));
    s.from = base(a);
    return s;
  }
  if (a.isPoint(key) && !a.has(key + "2")) {
    auto s = orNumber(keyed(pt("Second reference point, or the new length"), key + "2"));
    s.from = base(a);
    return s;
  }
  return std::nullopt;
}
double factorAnswer(const Answers& a, const std::string& key, const std::function<double(const Vec3&)>& measure) {
  if (a.isNumber(key)) return a.number(key);
  Vec3 o = base(a);
  double d1 = measure(a.point(key) - o);
  if (std::abs(d1) < 1e-9) throw GeometryError("the first reference point must be away from the origin");
  double d2 = a.isNumber(key + "2") ? a.number(key + "2") * (d1 < 0 ? -1 : 1) : measure(a.point(key + "2") - o);
  return d2 / d1;
}

Next askAngle(const Answers& a, const std::string& prompt, const Vec3& from) {
  if (!a.has("angle")) {
    auto s = orNumber(keyed(pt(prompt + ", or first reference point", lastNumber("angle", 90)), "angle"));
    s.from = from;
    return s;
  }
  if (a.isPoint("angle") && !a.has("angle2")) {
    auto s = orNumber(keyed(pt("Second reference point"), "angle2"));
    s.from = from;
    return s;
  }
  return std::nullopt;
}
double angleAnswer(const Answers& a, const Plane& p) {
  if (a.isNumber("angle")) return a.number("angle");
  if (a.isNumber("angle2")) return a.number("angle2");
  return xf::angleOn(p, a.point("angle") - p.origin, a.point("angle2") - p.origin);
}

// ---- curves and surfaces as targets --------------------------------------------------

bool curveLike(const Object& o) { return o.kind() == GeomKind::Curve; }
InputSpec curveInput(const std::string& prompt) {
  InputSpec s = obj1(prompt, curveLike);
  s.acceptEdges = true;
  return s;
}
InputSpec surfaceInput(const std::string& prompt) {
  InputSpec s = obj1(prompt, hasFaces);
  s.acceptFaces = true;
  return s;
}
// Tangent of a curve at its point nearest p.
Vec3 tangentAt(const TopoDS_Shape& curve, const Vec3& p) {
  double best = 1e300;
  Vec3 out;
  for (TopExp_Explorer e(curve, TopAbs_EDGE); e.More(); e.Next()) {
    const TopoDS_Edge& ed = TopoDS::Edge(e.Current());
    double f, l;
    Handle(Geom_Curve) g = BRep_Tool::Curve(ed, f, l);
    if (g.IsNull()) continue;
    double t = f, d = 1e300;
    GeomAPI_ProjectPointOnCurve pr(occ::P(p), g, f, l);
    if (pr.NbPoints() > 0) t = pr.LowerDistanceParameter(), d = pr.LowerDistance();
    for (double q : {f, l})
      if (double dd = g->Value(q).Distance(occ::P(p)); dd < d) d = dd, t = q;
    if (d >= best) continue;
    gp_Pnt pp;
    gp_Vec v;
    g->D1(t, pp, v);
    if (v.Magnitude() < 1e-12) continue;
    best = d;
    out = occ::toVec(v).normalized();
    if (ed.Orientation() == TopAbs_REVERSED) out = -out;
  }
  if (out.length() < 0.5) throw GeometryError("the curve has no direction there");
  return out;
}
Vec3 sideways(const Vec3& t, const Vec3& up) {  // up without its part along t
  Vec3 u = up - t * up.dot(t);
  if (u.length() < 1e-9) u = std::abs(t.z) < 0.9 ? Vec3{0, 0, 1} - t * t.z : Vec3{1, 0, 0} - t * t.x;
  return u.normalized();
}

// Wrap a frame onto a surface: x and y run along the surface from the target, z along its normal.
srf::Warp wrapOnSurface(const TopoDS_Shape& surface, const Vec3& target, const Vec3& o, const Vec3& X, const Vec3& Y,
                        const Vec3& Z, double turnDeg, const Vec3& size, bool flip) {
  // The nearest face, evaluated directly: distances along the surface follow its own derivatives.
  double bestD = 1e300;
  TopoDS_Face face;
  auto pv = geom::point(target).shape;
  for (TopExp_Explorer e(surface, TopAbs_FACE); e.More(); e.Next())
    if (double d = geom::distance(e.Current(), pv); d < bestD) bestD = d, face = TopoDS::Face(e.Current());
  if (face.IsNull()) throw GeometryError("pick a surface");
  TopoDS_Shape fs = face;
  double r = turnDeg * kPi / 180;
  // Walk from the target in steps along the surface: each step re-reads the frame, so the wrap follows the bend.
  return [fs, target, o, X, Y, Z, r, size, flip](const Vec3& p) {
    Vec3 d = p - o;
    double x = d.dot(X) * size.x, y = d.dot(Y) * size.y, z = d.dot(Z) * size.z;
    double xr = x * std::cos(r) - y * std::sin(r), yr = x * std::sin(r) + y * std::cos(r);
    auto f = srf::frameAt(fs, target);
    Vec3 dir0 = f.xAxis * xr + f.yAxis * yr;
    double len = dir0.length();
    Vec3 at = f.origin, n = f.normal, t = len > 0 ? dir0 / len : f.xAxis;
    const int steps = len > 1e-9 ? 12 : 0;
    for (int i = 0; i < steps; ++i) {
      Vec3 q = at + t * (len / steps);
      auto g = srf::frameAt(fs, q);
      Vec3 moved = g.origin - at;
      at = g.origin;
      n = g.normal;
      Vec3 nt = t - n * t.dot(n);
      t = nt.length() > 1e-9 ? nt.normalized() : moved.normalized();
    }
    return at + n * (flip ? -z : z);
  };
}

}  // namespace

void warpObjects(CommandContext& c, const std::vector<ObjectId>& ids, const srf::Warp& w, bool copy, const char* tag) {
  xf::Regroup regroup(c.doc());
  for (auto id : ids) {
    auto src = c.doc().get(id);
    if (!src) continue;
    Object o = *src;
    if (o.annotation) {
      Annotation a = *o.annotation;
      for (auto& p : a.points) p = w(p);
      if (a.textAt) a.textAt = w(*a.textAt);
      a.plane.origin = w(a.plane.origin);
      o.shape = drafting::build(a);
      o.annotation = a;
    } else if (hatching::isHatch(o)) {
      hatching::map(c.doc(), o, [&](const TopoDS_Shape& s) { return srf::deform(s, w); }, w);
    } else if (o.kind() == GeomKind::Point) {
      o.shape = geom::point(w(geom::boundingBox(o.shape).center())).shape;
    } else {
      const bool solid = TopExp_Explorer(o.shape, TopAbs_SOLID).More();
      o.shape = srf::deform(o.shape, w);
      if (solid && !TopExp_Explorer(o.shape, TopAbs_SOLID).More())
        c.print("#" + std::to_string(id) + " no longer closes after bending: it is now surfaces, not a solid");
      o.names = nameFresh(o.shape, nextTag(tag));
    }
    if (copy) {
      o.id = kNoObject;
      ObjectId n = c.doc().add(o);
      regroup(n);
      c.created.push_back(n);
    } else {
      c.doc().replace(id, o);
      c.created.push_back(id);
    }
  }
}

namespace {

double falloff(double distance, double radius) {  // 1 at the middle, 0 at the radius, smooth at both
  if (radius <= 0 || distance >= radius) return 0;
  double t = distance / radius;
  return 1 - t * t * (3 - 2 * t);
}

}  // namespace

void registerTransformCommands(CommandRegistry& r) {
  // ---------------------------------------------------------------- Move
  addTransform(r, {
      "Move", {"M"}, "Move objects from one point to another", {pt("Point to move from"), pt("Point to move to")},
      [](const Answers& a) -> Next {
        if (a.on("Normal")) {
          if (!a.has("target")) {
            InputSpec s = obj1("Curve or surface to move along the normal of", [](const Object& o) { return isCurve(o) || hasFaces(o); });
            s.acceptEdges = s.acceptFaces = true;
            return keyed(s, "target");
          }
          auto shape = shapeOfRef(a.doc, a.object("target"));
          if (!a.has("base")) {
            auto s = keyed(pt("Point on it to move from"), "base");
            s.onShape = shape;
            return s;
          }
          if (!a.has("to")) {
            auto s = keyed(pt("Distance, or point to move to"), "to");
            Vec3 p = a.point("base");
            bool face = TopExp_Explorer(shape, TopAbs_FACE).More();
            s.alongLine = {p, face ? srf::frameAt(shape, p).normal : a.cplane.normal().cross(tangentAt(shape, p)).normalized()};
            if (s.alongLine->second.length() < 0.5) s.alongLine->second = a.cplane.normal();
            return s;
          }
          return std::nullopt;
        }
        if (!a.has("base")) return opt(keyed(pt("Point to move from (Enter: centre of the objects)"), "base", {Opt::toggle("Vertical", false), Opt::action("Normal")}));
        if (!a.has("to")) {
          auto s = keyed(pt("Point to move to"), "to", {Opt::toggle("Vertical", false)});
          s.from = base(a);
          if (a.on("Vertical")) s.alongLine = {base(a), a.cplane.normal()};
          return s;
        }
        return std::nullopt;
      },
      [](const Answers& a) { return std::vector<Placement>{{Map::move(a.point("to") - base(a))}}; }});

  // ---------------------------------------------------------------- Copy
  addTransform(r, {
      "Copy", {"Co", "CP"}, "Copy objects from one point to others", {pt("Point to copy from"), pt("Point to copy to")},
      [](const Answers& a) -> Next {
        if (a.on("InPlace")) return std::nullopt;
        if (!a.has("base"))
          return opt(keyed(pt("Point to copy from (Enter: centre of the objects)"), "base", {Opt::toggle("Vertical", false), Opt::action("InPlace")}));
        if (a.has("to")) return std::nullopt;
        auto s = keyed(pts("Point to copy to", 1), "to",
                       {Opt::toggle("Vertical", false), Opt::toggle("FromLastPoint", false), Opt::toggle("UseLastDistance", false),
                        Opt::toggle("UseLastDirection", false), Opt::action("Undo")});
        auto done = a.points("pending");
        Vec3 b = base(a), last = b, before = b;
        const bool chain = a.on("FromLastPoint");
        if (!done.empty()) {
          last = done.back();
          before = done.size() > 1 && chain ? done[done.size() - 2] : b;
        }
        Vec3 from = chain ? last : b;
        s.from = from;
        if (a.on("Vertical")) s.alongLine = {from, a.cplane.normal()};
        if (!done.empty() && (a.on("UseLastDistance") || a.on("UseLastDirection"))) {
          Vec3 step = last - before;
          bool dist = a.on("UseLastDistance"), dir = a.on("UseLastDirection");
          s.adjust = [from, step, dist, dir](const Vec3& p) {
            Vec3 v = p - from;
            if (dir) v = step.normalized() * (dist ? step.length() : std::max(0.0, v.dot(step.normalized())));
            else if (v.length() > 1e-9) v = v.normalized() * step.length();
            else v = step;
            return from + v;
          };
        }
        return s;
      },
      [](const Answers& a) {
        std::vector<Placement> out;
        if (a.on("InPlace")) return std::vector<Placement>{{Map{}}};
        for (auto& p : a.points("to")) out.push_back({Map::move(p - base(a))});
        return out;
      },
      "copy", {}, [](const Answers&) { return true; }});

  // ---------------------------------------------------------------- Rotate
  addTransform(r, {
      "Rotate", {"Ro"}, "Rotate objects about a centre on the construction plane", {pt("Centre of rotation"), num("Angle in degrees", "90")},
      [](const Answers& a) -> Next {
        const bool last = a.on("UseLastCenter") && gLastCentre;
        if (!a.has("base") && !last) {
          std::vector<Opt> o{xf::copyOption()};
          if (gLastCentre) o.push_back(Opt::action("UseLastCenter"));
          return keyed(pt("Centre of rotation"), "base", o);
        }
        auto s = askAngle(a, "Angle", last && !a.has("base") ? *gLastCentre : a.point("base"));
        if (s) s->options = {xf::copyOption()};
        return s;
      },
      [](const Answers& a) {
        Plane p = a.cplane;
        p.origin = a.has("base") || !gLastCentre ? a.point("base") : *gLastCentre;  // neither yet: not ready
        return std::vector<Placement>{{Map::rotate(p.origin, p.normal(), angleAnswer(a, p))}};
      },
      "rotate",
      [](const Answers& a, CommandPreview& out) {
        if (!a.has("angle2")) return;
        Plane p = a.cplane;
        p.origin = a.has("base") || !gLastCentre ? a.point("base") : *gLastCentre;  // neither yet: not ready
        out.lines.push_back({p.origin, a.point("angle")});
        out.label = xf::degrees(angleAnswer(a, p));
      },
      [](const Answers& a) { return a.on("Copy"); }, "Select objects to rotate",
      [](const Answers& a, CommandContext&) {
        if (a.has("base")) gLastCentre = a.point("base");
        if (a.isNumber("angle")) gLastNumber["angle"] = a.number("angle");
      }});

  // ---------------------------------------------------------------- Rotate3D
  auto axisOf = [](const Answers& a) -> std::pair<Vec3, Vec3> {
    if (a.on("UseLastAxis") && gLastAxis) return {a.has("axis1") ? a.point("axis1") : gLastAxis->first, gLastAxis->second};
    if (a.has("srf")) {
      Vec3 p = a.point("axis1");
      return {p, srf::frameAt(shapeOfRef(a.doc, a.object("srf")), p).normal};
    }
    Vec3 d = a.point("axis2") - a.point("axis1");
    if (d.length() < 1e-9) throw GeometryError("the axis needs two different points");
    return {a.point("axis1"), d.normalized()};
  };
  auto planeAbout = [](const std::pair<Vec3, Vec3>& ax) {
    Plane p;
    p.origin = ax.first;
    p.xAxis = sideways(ax.second, std::abs(ax.second.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0});
    p.yAxis = ax.second.cross(p.xAxis).normalized();
    return p;
  };
  addTransform(r, {
      "Rotate3D", {}, "Rotate objects about any axis in space",
      {pt("Start of rotation axis"), pt("End of rotation axis"), num("Angle in degrees", "90")},
      [axisOf](const Answers& a) -> Next {
        const bool last = a.on("UseLastAxis") && gLastAxis;
        if (a.on("SurfaceNormal") && !last) {
          if (!a.has("srf")) return keyed(surfaceInput("Surface to take the axis from"), "srf");
          if (!a.has("axis1")) {
            auto s = keyed(pt("Point on the surface"), "axis1");
            s.onShape = shapeOfRef(a.doc, a.object("srf"));
            return s;
          }
        } else if (!last) {
          if (!a.has("axis1")) {
            std::vector<Opt> o{xf::copyOption(), Opt::action("SurfaceNormal")};
            if (gLastAxis) o.push_back(Opt::action("UseLastAxis"));
            return keyed(pt("Start of rotation axis"), "axis1", o);
          }
          if (!a.has("axis2")) return keyed(pt("End of rotation axis"), "axis2", {xf::copyOption()});
        }
        auto s = askAngle(a, "Angle", axisOf(a).first);
        if (s) s->options = {xf::copyOption()};
        return s;
      },
      [axisOf, planeAbout](const Answers& a) {
        auto ax = axisOf(a);
        return std::vector<Placement>{{Map::rotate(ax.first, ax.second, angleAnswer(a, planeAbout(ax)))}};
      },
      "rotate3d",
      [axisOf, planeAbout](const Answers& a, CommandPreview& out) {
        if (!a.has("axis2") && !a.has("srf")) return;
        auto ax = axisOf(a);
        double s = std::max(1.0, xf::boxOf(a.doc, a.objects("obj")).diagonal());
        out.lines.push_back({ax.first - ax.second * s, ax.first + ax.second * s});
        if (a.has("angle2")) out.label = xf::degrees(angleAnswer(a, planeAbout(ax)));
      },
      [](const Answers& a) { return a.on("Copy"); }, "Select objects to rotate",
      [axisOf](const Answers& a, CommandContext&) {
        gLastAxis = axisOf(a);
        if (a.isNumber("angle")) gLastNumber["angle"] = a.number("angle");
      }});

  // ---------------------------------------------------------------- the Scale family
  auto scaleOptions = [](std::vector<Opt> more = {}) {
    std::vector<Opt> o{xf::copyOption(), Opt::toggle("Rigid", false)};
    o.insert(o.end(), more.begin(), more.end());
    return o;
  };
  auto askBase = [scaleOptions](const Answers& a, std::vector<Opt> more = {}) -> Next {
    if (a.has("base")) return std::nullopt;
    return opt(keyed(pt("Base point (Enter: centre of the objects)"), "base", scaleOptions(std::move(more))));
  };
  auto rememberFactor = [](const Answers& a, CommandContext&) {
    if (a.isNumber("factor")) gLastNumber["scale"] = a.number("factor");
  };
  auto label = [](CommandPreview& out, double f) { out.label = "x " + fmt(f, 4); };
  const std::vector<InputSpec> scaleUsual{pt("Base point"), num("Scale factor", "1")};

  auto uniform = [](const Answers& a) { return factorAnswer(a, "factor", [](const Vec3& v) { return v.length(); }); };
  addTransform(r, {
      "Scale", {"Sc", "Scale3D"}, "Scale objects equally in all three directions", scaleUsual,
      [askBase, scaleOptions](const Answers& a) -> Next {
        if (auto s = askBase(a)) return s;
        auto s = askFactor(a, "Scale factor", "factor", 1);
        if (s) s->options = scaleOptions();
        return s;
      },
      [uniform](const Answers& a) {
        double f = uniform(a);
        return std::vector<Placement>{{Map::scale(Plane{}, base(a), f, f, f), a.on("Rigid")}};
      },
      "scale", [uniform, label](const Answers& a, CommandPreview& out) { if (a.has("factor2")) label(out, uniform(a)); },
      [](const Answers& a) { return a.on("Copy"); }, "Select objects to scale", rememberFactor});

  auto planar = [](const Answers& a) {
    Plane p = a.cplane;
    return factorAnswer(a, "factor", [p](const Vec3& v) { return xf::alongPlane(p, v).length(); });
  };
  addTransform(r, {
      "Scale2D", {}, "Scale objects in the construction plane's x and y, not in its height", scaleUsual,
      [askBase, scaleOptions](const Answers& a) -> Next {
        if (auto s = askBase(a)) return s;
        auto s = askFactor(a, "Scale factor", "factor", 1);
        if (s) s->options = scaleOptions();
        return s;
      },
      [planar](const Answers& a) {
        double f = planar(a);
        return std::vector<Placement>{{Map::scale(a.cplane, base(a), f, f, 1), a.on("Rigid")}};
      },
      "scale", [planar, label](const Answers& a, CommandPreview& out) { if (a.has("factor2")) label(out, planar(a)); },
      [](const Answers& a) { return a.on("Copy"); }, "Select objects to scale", rememberFactor});

  // One direction: from two reference points, or a factor and then a direction.
  auto direction = [](const Answers& a) {
    Vec3 d = a.isPoint("factor") ? a.point("factor") - base(a) : a.isPoint("dir") ? a.point("dir") - base(a) : a.cplane.xAxis;
    if (d.length() < 1e-9) throw GeometryError("pick a direction away from the base point");
    return d.normalized();
  };
  auto along = [direction](const Answers& a) {
    if (a.isPoint("factor") && !a.has("factor2")) throw GeometryError("second reference point needed");
    Vec3 d = direction(a);
    return factorAnswer(a, "factor", [d](const Vec3& v) { return v.dot(d); });
  };
  auto axes1D = [](const Vec3& d) {
    Plane p;
    p.xAxis = d;
    p.yAxis = sideways(d, std::abs(d.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{0, 1, 0});
    return p;
  };
  addTransform(r, {
      "Scale1D", {}, "Scale objects in one direction, any direction; a factor of 0 flattens them", scaleUsual,
      [askBase, scaleOptions](const Answers& a) -> Next {
        if (auto s = askBase(a)) return s;
        if (auto s = askFactor(a, "Scale factor", "factor", 1)) {
          s->options = scaleOptions();
          // After the first reference point the cursor rides the line it gave, as in Rhino.
          if (a.isPoint("factor") && (a.point("factor") - base(a)).length() > 1e-9)
            s->alongLine = {base(a), (a.point("factor") - base(a)).normalized()};
          return s;
        }
        if (a.isNumber("factor") && !a.has("dir")) {
          auto s = opt(keyed(pt("Scale direction (Enter: construction plane x)"), "dir", scaleOptions()));
          s.from = base(a);
          return s;
        }
        return std::nullopt;
      },
      [direction, along, axes1D](const Answers& a) {
        return std::vector<Placement>{{Map::scale(axes1D(direction(a)), base(a), along(a), 1, 1), a.on("Rigid")}};
      },
      "scale", [along, label](const Answers& a, CommandPreview& out) { if (a.has("factor2")) label(out, along(a)); },
      [](const Answers& a) { return a.on("Copy"); }, "Select objects to scale", rememberFactor});

  auto nuPlane = [](const Answers& a) { return a.on("WorldCoordinates") ? Plane::worldXY() : a.cplane; };
  auto nuFactors = [nuPlane](const Answers& a) {
    Plane p = nuPlane(a);
    auto f = [&](const char* k, const Vec3& ax) {
      if (!a.has(k)) return 1.0;
      if (a.isPoint(k) && !a.has(std::string(k) + "2")) return 1.0;
      return factorAnswer(a, k, [ax](const Vec3& v) { return v.dot(ax); });
    };
    return Vec3{f("fx", p.xAxis), f("fy", p.yAxis), f("fz", p.normal())};
  };
  addTransform(r, {
      "ScaleNU", {}, "Scale objects by different factors in x, y and z",
      {pt("Origin point"), num("X scale factor", "1"), num("Y scale factor", "1"), num("Z scale factor", "1")},
      [askBase, scaleOptions](const Answers& a) -> Next {
        Opt world = Opt::toggle("WorldCoordinates", false);
        if (auto s = askBase(a, {world})) return s;
        const char* names[3] = {"X", "Y", "Z"};
        const char* keys[3] = {"fx", "fy", "fz"};
        for (int i = 0; i < 3; ++i)
          if (auto s = askFactor(a, std::string(names[i]) + " scale factor", keys[i], 1)) {
            if (!a.has(keys[i])) s->defaultValue = "1";
            s->options = scaleOptions({world});
            // Each factor is measured along its own axis, so the cursor rides that axis.
            const Plane p = a.on("WorldCoordinates") ? Plane::worldXY() : a.cplane;
            s->alongLine = {base(a), i == 0 ? p.xAxis : i == 1 ? p.yAxis : p.normal()};
            return s;
          }
        return std::nullopt;
      },
      [nuPlane, nuFactors](const Answers& a) {
        Vec3 f = nuFactors(a);
        return std::vector<Placement>{{Map::scale(nuPlane(a), base(a), f.x, f.y, f.z), a.on("Rigid")}};
      },
      "scale", {}, [](const Answers& a) { return a.on("Copy"); }, "Select objects to scale"});

  auto byPlane = [](const Answers& a) {
    Plane p = xf::planeAnswer(a);
    Vec3 o = base(a), d1 = a.point("ref1") - o, d2 = a.point("ref2") - o;
    auto ratio = [&](const Vec3& ax) {
      double q = d1.dot(ax);
      return std::abs(q) < 1e-9 ? 1.0 : d2.dot(ax) / q;
    };
    return Vec3{ratio(p.xAxis), ratio(p.yAxis), 1};
  };
  addTransform(r, {
      "ScaleByPlane", {}, "Scale objects by different amounts along the two directions of a plane",
      {pt("Origin point"), pt("First reference point"), pt("Second reference point")},
      [scaleOptions](const Answers& a) -> Next {
        if (auto s = xf::askPlane(a)) return s;
        auto o = scaleOptions({xf::planeOption()});
        if (!a.has("base")) return opt(keyed(pt("Origin point (Enter: centre of the objects)"), "base", o));
        for (auto [k, p] : {std::pair{"ref1", "First reference point"}, std::pair{"ref2", "Second reference point"}})
          if (!a.has(k)) {
            auto s = keyed(pt(p), k, scaleOptions());
            s.from = base(a);
            return s;
          }
        return std::nullopt;
      },
      [byPlane](const Answers& a) {
        Vec3 f = byPlane(a);
        return std::vector<Placement>{{Map::scale(xf::planeAnswer(a), base(a), f.x, f.y, 1), a.on("Rigid")}};
      },
      "scale",
      [byPlane](const Answers& a, CommandPreview& out) {
        if (!a.has("ref2")) return;
        Vec3 f = byPlane(a);
        out.label = "x " + fmt(f.x, 3) + ", " + fmt(f.y, 3);
      },
      [](const Answers& a) { return a.on("Copy"); }, "Select objects to scale"});

  addTransform(r, {
      "ScalePositions", {}, "Spread objects out or draw them together without changing their size", scaleUsual,
      [](const Answers& a) -> Next {
        std::vector<Opt> o{xf::copyOption(), Opt::list("Mode", {"1D", "2D", "3D"}, "3D")};
        if (!a.has("base")) return opt(keyed(pt("Origin point (Enter: centre of the objects)"), "base", o));
        if (auto s = askFactor(a, "Scale factor", "factor", 1)) {
          s->options = o;
          return s;
        }
        if (a.isNumber("factor") && a.opt("Mode") == "1D" && !a.has("dir")) {
          auto s = opt(keyed(pt("Scale direction (Enter: construction plane x)"), "dir"));
          s.from = base(a);
          return s;
        }
        return std::nullopt;
      },
      [direction, along, axes1D, planar, uniform](const Answers& a) {
        std::string m = a.opt("Mode");
        if (m == "1D") return std::vector<Placement>{{Map::scale(axes1D(direction(a)), base(a), along(a), 1, 1), true}};
        double f = m == "2D" ? planar(a) : uniform(a);
        return std::vector<Placement>{{Map::scale(m == "2D" ? a.cplane : Plane{}, base(a), f, f, m == "2D" ? 1 : f), true}};
      },
      "scale", {}, [](const Answers& a) { return a.on("Copy"); }, "Select objects to move apart or together", rememberFactor});

  // ---------------------------------------------------------------- Mirror
  auto mirrorMap = [](const Answers& a) {
    const Plane& c = a.startCPlane;
    if (a.on("XAxis")) return Map::mirror(c.origin, c.yAxis);
    if (a.on("YAxis")) return Map::mirror(c.origin, c.xAxis);
    if (a.on("ZAxis")) return Map::mirror(c.origin, c.normal());
    if (a.has("plane")) {
      auto p = drafting::planeOf(shapeOfRef(a.doc, a.object("plane")), a.cplane);
      if (!p) throw GeometryError("the mirror object must be flat");
      return Map::mirror(p->origin, p->normal());
    }
    if (a.on("3Point")) {
      Vec3 n = (a.point("p2") - a.point("p1")).cross(a.point("p3") - a.point("p1"));
      if (n.length() < 1e-9) throw GeometryError("the three points must not lie in a line");
      return Map::mirror(a.point("p1"), n);
    }
    Vec3 n = (a.point("p2") - a.point("p1")).cross(a.cplane.normal());
    if (n.length() < 1e-9) throw GeometryError("the mirror line needs two different points");
    return Map::mirror(a.point("p1"), n);
  };
  addTransform(r, {
      "Mirror", {"Mi"}, "Mirror objects across a line, an axis, three points or a flat object",
      {pt("Start of mirror plane"), pt("End of mirror plane")},
      [](const Answers& a) -> Next {
        if (a.on("XAxis") || a.on("YAxis") || a.on("ZAxis")) return std::nullopt;
        if (a.on("Object")) {
          if (!a.has("plane")) {
            InputSpec s = obj1("Flat surface or face to mirror across", hasFaces);
            s.acceptFaces = true;
            return keyed(s, "plane", {xf::copyOption(true)});
          }
          return std::nullopt;
        }
        if (!a.has("p1"))
          return keyed(pt("Start of mirror plane"), "p1",
                       {xf::copyOption(true), Opt::action("3Point"), Opt::action("XAxis"), Opt::action("YAxis"),
                        Opt::action("ZAxis"), Opt::action("Object")});
        if (!a.has("p2")) return keyed(pt(a.on("3Point") ? "Second point of mirror plane" : "End of mirror plane"), "p2", {xf::copyOption(true)});
        if (a.on("3Point") && !a.has("p3")) return keyed(pt("Third point of mirror plane"), "p3", {xf::copyOption(true)});
        return std::nullopt;
      },
      [mirrorMap](const Answers& a) { return std::vector<Placement>{{mirrorMap(a)}}; }, "mirror",
      [](const Answers& a, CommandPreview& out) { if (a.has("p2")) out.lines.push_back({a.point("p1"), a.point("p2")}); },
      [](const Answers& a) { return a.on("Copy"); }, "Select objects to mirror"});

  // ---------------------------------------------------------------- Shear
  auto shearAngle = [](const Answers& a) {
    if (a.isNumber("angle")) return a.number("angle");
    return xf::angleOn(a.cplane, a.point("ref") - base(a), a.point("angle") - base(a));
  };
  addTransform(r, {
      "Shear", {}, "Slant objects: the reference line tips over by an angle and the objects lean with it",
      {pt("Origin point"), pt("Reference point"), num("Shear angle in degrees", "15")},
      [scaleOptions](const Answers& a) -> Next {
        if (!a.has("base")) return keyed(pt("Origin point (stays where it is)"), "base", scaleOptions());
        if (!a.has("ref")) {
          auto s = keyed(pt("Reference point"), "ref", scaleOptions());
          s.from = a.point("base");
          return s;
        }
        if (!a.has("angle")) {
          auto s = orNumber(keyed(pt("Shear angle"), "angle", scaleOptions()));
          s.from = a.point("base");
          return s;
        }
        return std::nullopt;
      },
      [shearAngle](const Answers& a) {
        Vec3 u = xf::alongPlane(a.cplane, a.point("ref") - a.point("base"));
        if (u.length() < 1e-9) throw GeometryError("the reference point must be away from the origin");
        double ang = shearAngle(a);
        if (std::abs(ang) > 89.9) throw GeometryError("the shear angle must be less than 90 degrees");
        // The reference line tips towards the angle: its points slide square to it.
        Vec3 slide = a.cplane.normal().cross(u.normalized());
        return std::vector<Placement>{{Map::shear(a.point("base"), u, slide, std::tan(ang * kPi / 180)), a.on("Rigid")}};
      },
      "shear",
      [shearAngle](const Answers& a, CommandPreview& out) {
        if (a.has("ref")) out.lines.push_back({a.point("base"), a.point("ref")});
        if (a.has("angle")) out.label = xf::degrees(shearAngle(a));
      },
      [](const Answers& a) { return a.on("Copy"); }, "Select objects to shear"});

  // ---------------------------------------------------------------- Orient, Orient3Pt
  addTransform(r, {
      "Orient", {}, "Move, turn and scale objects so two reference points land on two target points",
      {pt("First reference point"), pt("Second reference point"), pt("First target point"), pt("Second target point")},
      [](const Answers& a) -> Next {
        std::vector<Opt> o{xf::copyOption(), Opt::list("Scale", {"No", "1D", "3D"}, "No")};
        if (!a.has("r1")) return keyed(pt("First reference point"), "r1", o);
        if (!a.has("r2")) return keyed(pt("Second reference point"), "r2", o);
        if (!a.has("t1")) {
          auto s = keyed(pt("First target point"), "t1", o);
          s.from = a.point("r1");
          return s;
        }
        if (!a.has("t2")) return keyed(pt("Second target point"), "t2", o);
        return std::nullopt;
      },
      [](const Answers& a) {
        Vec3 r1 = a.point("r1"), r2 = a.point("r2"), t1 = a.point("t1");
        if (!a.has("t2")) return std::vector<Placement>{{Map::move(t1 - r1)}};
        Vec3 t2 = a.point("t2");
        Map m = Map::of(mdl::orient2(r1, r2, t1, t2, a.opt("Scale") == "3D"));
        if (a.opt("Scale") == "1D") {
          Vec3 d = (t2 - t1).normalized();
          Plane p;
          p.xAxis = d, p.yAxis = sideways(d, std::abs(d.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{0, 1, 0});
          m = m.then(Map::scale(p, t1, (t2 - t1).length() / (r2 - r1).length(), 1, 1));
        }
        return std::vector<Placement>{{m}};
      },
      "orient", {}, [](const Answers& a) { return a.on("Copy"); }, "Select objects to orient"});
  addTransform(r, {
      "Orient3Pt", {}, "Move and turn objects so three reference points land on three target points",
      {pt("First reference point"), pt("Second reference point"), pt("Third reference point"), pt("First target point"),
       pt("Second target point"), pt("Third target point")},
      [](const Answers& a) -> Next {
        std::vector<Opt> o{xf::copyOption(), Opt::toggle("Scale", false)};
        const char* keys[6] = {"r1", "r2", "r3", "t1", "t2", "t3"};
        const char* prompts[6] = {"First reference point", "Second reference point", "Third reference point",
                                  "First target point", "Second target point", "Third target point"};
        for (int i = 0; i < 6; ++i)
          if (!a.has(keys[i])) {
            auto s = keyed(pt(prompts[i]), keys[i], o);
            if (i == 3) s.from = a.point("r1");
            return s;
          }
        return std::nullopt;
      },
      [](const Answers& a) {
        Vec3 r1 = a.point("r1"), t1 = a.point("t1");
        if (!a.has("t2")) return std::vector<Placement>{{Map::move(t1 - r1)}};
        double k = a.on("Scale") ? (a.point("t2") - t1).length() / (a.point("r2") - r1).length() : 1;
        Map scale = Map::scale(Plane{}, r1, k, k, k);
        if (!a.has("t3")) return std::vector<Placement>{{scale.then(Map::of(mdl::orient2(r1, a.point("r2"), t1, a.point("t2"), false)))}};
        return std::vector<Placement>{{scale.then(Map::of(mdl::orient3(r1, a.point("r2"), a.point("r3"), t1, a.point("t2"), a.point("t3"))))}};
      },
      "orient3", {}, [](const Answers& a) { return a.on("Copy"); }, "Select objects to orient"});

  // ---------------------------------------------------------------- OrientOnCrv
  addTransform(r, {
      "OrientOnCrv", {}, "Move or copy objects onto a curve, turned to follow it",
      {pt("Base point"), curveInput("Curve to orient on"), pt("Point on the curve")},
      [](const Answers& a) -> Next {
        if (a.on("OnCurve") && !a.has("crv")) return keyed(curveInput("Curve the objects are on"), "crv");
        if (!a.has("base")) {
          auto s = keyed(pt("Base point"), "base", {Opt::action("OnCurve"), xf::copyOption()});
          if (a.on("OnCurve")) s.onShape = shapeOfRef(a.doc, a.object("crv")), s.options = {xf::copyOption()};
          return s;
        }
        if (!a.has("crv")) return keyed(curveInput("Curve to orient on"), "crv");
        if (a.has("to")) return std::nullopt;
        std::vector<Opt> o{xf::copyOption(), Opt::toggle("Flip", false)};
        if (!a.on("OnCurve")) o.push_back(Opt::toggle("Perpendicular", false)), o.push_back(Opt::toggle("XFlip", false)), o.push_back(Opt::toggle("YFlip", false));
        o.push_back(Opt::number("Rotate", "0", false));
        auto s = keyed(a.on("Copy") ? pts("Points on the curve", 1) : pt("Point on the curve"), "to", o);
        s.onShape = shapeOfRef(a.doc, a.object("crv"));
        s.rubberBand = false;
        return s;
      },
      [](const Answers& a) {
        auto crv = shapeOfRef(a.doc, a.object("crv"));
        const Plane& cp = a.startCPlane;
        Vec3 b = a.point("base"), up = cp.normal();
        std::vector<Placement> out;
        for (auto& p : a.points("to")) {
          Vec3 t = tangentAt(crv, p);
          Vec3 fx, fy, fz;  // the frame the objects have now
          if (a.on("OnCurve")) {
            fx = tangentAt(crv, b);
            fz = sideways(fx, up);
            fy = fz.cross(fx);
          } else {
            fx = cp.xAxis, fy = cp.yAxis, fz = up;
          }
          if (a.on("Flip")) t = -t;
          Vec3 x = t, z = sideways(t, up), y = z.cross(x);
          if (a.on("Perpendicular")) z = t, y = sideways(t, up), x = y.cross(z);  // the plane stands square to the curve
          if (a.on("XFlip")) x = -x, z = -z;
          if (a.on("YFlip")) y = -y, z = -z;
          Map m = Map::frames(b, fx, fy, fz, p, x, y, z);
          if (double turn = a.num("Rotate"); std::abs(turn) > 1e-9) m = m.then(Map::rotate(p, a.on("Perpendicular") ? z : t, turn));
          out.push_back({m});
        }
        return out;
      },
      "orientcrv", {}, [](const Answers& a) { return a.on("Copy"); }, "Select objects to orient"});

  // ---------------------------------------------------------------- OrientCrvToEdge
  {
    CommandDef d;
    d.name = "OrientCrvToEdge";
    d.help = "Copy a curve onto a surface edge so that it leaves the surface squarely from the edge";
    d.group = "Transform";
    InputSpec curve = obj1("Curve to orient", curveLike), edge = obj1("Surface edge", [](const Object& o) { return isCurve(o) || hasFaces(o); }), at = pts("Points on the edge", 1);
    edge.acceptEdges = true;
    d.inputs = {curve, edge, at};
    d.next = [=](const Answers& a) -> Next {
      if (!a.has("obj")) return keyed(curve, "obj");
      if (!a.has("edge")) return keyed(edge, "edge");
      if (a.has("to")) return std::nullopt;
      auto s = keyed(a.on("Copy") || a.opt("Copy").empty() ? at : pt("Point on the edge"), "to",
                     {xf::copyOption(true), Opt::toggle("FlipSurface", false), Opt::toggle("ReverseCurve", false)});
      s.onShape = shapeOfRef(a.doc, a.object("edge"));
      s.rubberBand = false;
      return s;
    };
    auto where = [](const Answers& a) {
      ObjectId ref = a.object("edge");
      if (!isEdgeRef(ref)) throw GeometryError("pick an edge of a surface");
      auto whole = a.doc.get(refObject(ref))->shape;
      auto edgeShape = shapeOfRef(a.doc, ref);
      TopTools_IndexedDataMapOfShapeListOfShape faces;
      TopExp::MapShapesAndAncestors(whole, TopAbs_EDGE, TopAbs_FACE, faces);
      if (!faces.Contains(edgeShape) || faces.FindFromKey(edgeShape).IsEmpty()) throw GeometryError("that edge has no surface beside it");
      TopoDS_Shape face = faces.FindFromKey(edgeShape).First();
      Vec3 s0, s1, t0, t1;
      mdl::curveEnds(a.doc.get(refObject(a.object("obj")))->shape, s0, s1, t0, t1);
      // The end that was clicked goes on the edge.
      const auto end = a.pickedEnd("obj");
      const bool rev = a.on("ReverseCurve") != (end && (*end - s1).length() < (*end - s0).length());
      Vec3 start = rev ? s1 : s0, dir = rev ? -t1 : t0;
      auto pl = drafting::planeOf(a.doc.get(refObject(a.object("obj")))->shape, a.cplane);
      Vec3 side = sideways(dir, pl ? pl->normal() : a.cplane.normal());
      const double step = std::max(1e-3, xf::boxOf(a.doc, refObject(ref)).diagonal() * 1e-4);
      // Along the edge, and in the surface square to it, away from the surface.
      auto frameAt = [&](const Vec3& p) {
        const Vec3 t = tangentAt(edgeShape, p);
        Vec3 off = srf::frameAt(face, p).normal.cross(t).normalized();
        if (geom::distance(face, geom::point(p + off * step).shape) < step * 0.5) off = -off;
        return std::pair{t, off};
      };
      // A curve that already stands on the edge keeps the angle it has to it.
      const bool there = geom::distance(edgeShape, geom::point(start).shape) <= std::max(1e-6, a.doc.state().absoluteTolerance);
      std::vector<Placement> out;
      for (auto& p : a.points("to")) {
        auto [t, off] = frameAt(p);
        if (a.on("FlipSurface")) off = -off;
        if (there) {
          const auto [t0e, off0] = frameAt(start);
          out.push_back({Map::frames(start, off0, t0e, off0.cross(t0e), p, off, t, off.cross(t))});
        } else
          out.push_back({Map::frames(start, dir, side, dir.cross(side), p, off, t, off.cross(t))});
      }
      return out;
    };
    d.run = [where](CommandContext& c) {
      auto a = c.a();
      xf::run(c, a.objects("obj"), where(a), a.on("Copy"), "orientedge");
    };
    d.preview = [where](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      xf::show(c, out, a.objects("obj"), where(a));
    };
    add(r, d);
  }

  // ---------------------------------------------------------------- OrientOnSrf, Splop
  auto onSrfNext = [](const Answers& a) -> Next {
    if (a.on("OnSurface") && !a.has("srf")) return keyed(surfaceInput("Surface the objects are on"), "srf");
    if (!a.has("base")) {
      auto s = keyed(pt("Base point"), "base", {Opt::action("OnSurface")});
      if (a.has("srf")) s.onShape = shapeOfRef(a.doc, a.object("srf")), s.options.clear();
      return s;
    }
    if (!a.has("ref")) return opt(keyed(pt("Reference point for direction (Enter: construction plane x)"), "ref"));
    if (!a.has("srf")) return keyed(surfaceInput("Surface to orient on"), "srf");
    if (a.has("to")) return std::nullopt;
    std::vector<Opt> o{xf::copyOption(true), Opt::toggle("Flip", false), Opt::toggle("Rigid", true),
                       Opt::number("Rotation", "0", false), Opt::list("Scale", {"Uniform", "XYZ"}, "Uniform")};
    if (a.opt("Scale") == "XYZ") o.push_back(Opt::number("XScale", "1", false)), o.push_back(Opt::number("YScale", "1", false)), o.push_back(Opt::number("ZScale", "1", false));
    else o.push_back(Opt::number("ScaleBy", "1", false));
    if (a.opt("Rigid") == "No") o.push_back(Opt::toggle("ConstrainNormal", false));
    auto s = keyed(a.on("Copy") || a.opt("Copy").empty() ? pts("Points on the surface", 1) : pt("Point on the surface"), "to", o);
    s.onShape = shapeOfRef(a.doc, a.object("srf"));
    s.rubberBand = false;
    return s;
  };
  struct SrfFrames {
    Vec3 o, x, y, z, size;
    double turn;
  };
  auto srfFrames = [](const Answers& a) {
    SrfFrames f;
    f.o = a.point("base");
    f.z = a.startCPlane.normal();
    if (a.on("OnSurface")) f.z = srf::frameAt(shapeOfRef(a.doc, a.object("srf")), f.o).normal;
    Vec3 x = a.isPoint("ref") ? a.point("ref") - f.o : a.startCPlane.xAxis;
    f.x = sideways(f.z, x);
    f.y = f.z.cross(f.x);
    double k = a.num("ScaleBy", 1);
    f.size = a.opt("Scale") == "XYZ" ? Vec3{a.num("XScale", 1), a.num("YScale", 1), a.num("ZScale", 1)} : Vec3{k, k, k};
    f.turn = a.num("Rotation");
    return f;
  };
  auto srfPlacement = [srfFrames](const Answers& a, const Vec3& p) {
    auto f = srfFrames(a);
    auto g = srf::frameAt(shapeOfRef(a.doc, a.object("srf")), p);
    Vec3 n = a.on("ConstrainNormal") && a.opt("Rigid") == "No" ? a.cplane.normal() : g.normal;
    if (a.on("Flip")) n = -n;
    Vec3 x = sideways(n, g.xAxis), y = n.cross(x);
    Map m = Map::frames(f.o, f.x, f.y, f.z, g.origin, x * f.size.x, y * f.size.y, n * f.size.z);
    return std::abs(f.turn) > 1e-9 ? m.then(Map::rotate(g.origin, n, f.turn)) : m;
  };
  {
    CommandDef d;
    d.name = "OrientOnSrf";
    d.help = "Move or copy objects onto a surface, standing on its normal; Rigid=No bends them to follow it";
    d.group = "Transform";
    d.inputs = {xf::objects("Select objects to orient"), pt("Base point"), pt("Reference point for direction"),
                surfaceInput("Surface to orient on"), pts("Points on the surface", 1)};
    d.next = [onSrfNext](const Answers& a) -> Next {
      if (!a.has("obj")) return xf::objects("Select objects to orient");
      return onSrfNext(a);
    };
    d.run = [=](CommandContext& c) {
      auto a = c.a();
      auto to = a.points("to");
      if (a.opt("Rigid") != "No" || a.on("ConstrainNormal")) {
        std::vector<Placement> at;
        for (auto& p : to) at.push_back({srfPlacement(a, p)});
        xf::run(c, a.objects("obj"), at, a.on("Copy"), "orientsrf");
        return;
      }
      auto f = srfFrames(a);
      auto s = shapeOfRef(a.doc, a.object("srf"));
      for (auto& p : to)
        warpObjects(c, a.objects("obj"), wrapOnSurface(s, p, f.o, f.x, f.y, f.z, f.turn, f.size, a.on("Flip")), a.on("Copy"), "orientsrf");
    };
    d.preview = [=](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (!a.has("srf") || !a.has("to")) return;
      if (a.opt("Rigid") != "No" || a.on("ConstrainNormal")) {
        std::vector<Placement> at;
        for (auto& p : a.points("to")) at.push_back({srfPlacement(a, p)});
        return xf::show(c, out, a.objects("obj"), at);
      }
      auto f = srfFrames(a);
      auto s = shapeOfRef(a.doc, a.object("srf"));
      for (auto& p : a.points("to")) {
        auto w = wrapOnSurface(s, p, f.o, f.x, f.y, f.z, f.turn, f.size, a.on("Flip"));
        for (auto id : a.objects("obj")) out.moved.push_back({id, w});
      }
    };
    add(r, d);
  }
  {
    CommandDef d;
    d.name = "Splop";
    d.help = "Wrap copies of objects onto a surface, sized by a sphere round them and a sphere on the surface";
    d.group = "Transform";
    d.inputs = {xf::objects("Select objects to wrap"), pt("Centre of the reference sphere"), pt("Radius of the reference sphere"),
                surfaceInput("Surface to wrap onto"), pt("Point on the surface"), pt("Radius on the surface")};
    d.next = [](const Answers& a) -> Next {
      std::vector<Opt> o{xf::copyOption(true), Opt::toggle("Rigid", false), Opt::toggle("Flip", false)};
      if (!a.has("obj")) return xf::objects("Select objects to wrap");
      if (!a.has("base")) return keyed(pt("Centre of the reference sphere"), "base");
      if (!a.has("ref")) return orNumber(keyed(pt("Radius of the reference sphere"), "ref"));
      if (!a.has("srf")) return keyed(surfaceInput("Surface to wrap onto"), "srf");
      if (!a.has("to")) {
        auto s = keyed(pt("Point on the surface"), "to", o);
        s.onShape = shapeOfRef(a.doc, a.object("srf"));
        s.rubberBand = false;
        return s;
      }
      if (!a.has("size")) return orNumber(keyed(pt("Radius on the surface, or drag the size and direction"), "size", o));
      return std::nullopt;
    };
    auto setup = [](const Answers& a, SrfFrames& f, TopoDS_Shape& s) {
      s = shapeOfRef(a.doc, a.object("srf"));
      f.o = a.point("base");
      f.z = a.startCPlane.normal();
      Vec3 x = a.isPoint("ref") ? a.point("ref") - f.o : a.startCPlane.xAxis;
      double r0 = a.isPoint("ref") ? x.length() : a.number("ref");
      f.x = sideways(f.z, x);
      f.y = f.z.cross(f.x);
      auto g = srf::frameAt(s, a.point("to"));
      double r1 = a.isNumber("size") ? a.number("size") : a.isPoint("size") ? (a.point("size") - g.origin).length() : r0;
      if (r0 < 1e-9 || r1 < 1e-9) throw GeometryError("the spheres need a radius");
      f.size = Vec3{1, 1, 1} * (r1 / r0);
      f.turn = 0;
      if (a.isPoint("size")) {
        Vec3 v = a.point("size") - g.origin;
        f.turn = std::atan2(v.dot(g.yAxis), v.dot(g.xAxis)) * 180 / kPi;
      }
    };
    auto rigidMap = [](const Answers& a, const SrfFrames& f, const TopoDS_Shape& s) {
      auto g = srf::frameAt(s, a.point("to"));
      Vec3 n = a.on("Flip") ? -g.normal : g.normal, x = sideways(n, g.xAxis);
      return Map::frames(f.o, f.x, f.y, f.z, g.origin, x * f.size.x, n.cross(x) * f.size.y, n * f.size.z)
          .then(Map::rotate(g.origin, n, f.turn));
    };
    d.run = [=](CommandContext& c) {
      auto a = c.a();
      SrfFrames f;
      TopoDS_Shape s;
      setup(a, f, s);
      if (a.on("Rigid")) return xf::run(c, a.objects("obj"), {{rigidMap(a, f, s)}}, a.on("Copy"), "splop");
      warpObjects(c, a.objects("obj"), wrapOnSurface(s, a.point("to"), f.o, f.x, f.y, f.z, f.turn, f.size, a.on("Flip")), a.on("Copy"), "splop");
    };
    d.preview = [=](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (!a.has("to")) return;
      SrfFrames f;
      TopoDS_Shape s;
      setup(a, f, s);
      if (a.on("Rigid")) return xf::show(c, out, a.objects("obj"), {{rigidMap(a, f, s)}});
      auto w = wrapOnSurface(s, a.point("to"), f.o, f.x, f.y, f.z, f.turn, f.size, a.on("Flip"));
      for (auto id : a.objects("obj")) out.moved.push_back({id, w});
    };
    add(r, d);
  }

  // ---------------------------------------------------------------- RemapCPlane
  auto namedPlane = [](const std::string& v) -> Plane {
    if (v == "Bottom") return {{0, 0, 0}, {1, 0, 0}, {0, -1, 0}};
    if (v == "Front") return Plane::worldXZ();
    if (v == "Back") return {{0, 0, 0}, {-1, 0, 0}, {0, 0, 1}};
    if (v == "Right") return Plane::worldYZ();
    if (v == "Left") return {{0, 0, 0}, {0, -1, 0}, {0, 0, 1}};
    return Plane::worldXY();
  };
  addTransform(r, {
      "RemapCPlane", {}, "Turn objects from one view's construction plane to another's", {pt("Click in the view to remap to")},
      [](const Answers& a) -> Next {
        const std::vector<std::string> planes{"Click", "Top", "Bottom", "Front", "Back", "Left", "Right"};
        if (a.opt("CPlane") != "Click" && !a.opt("CPlane").empty()) return std::nullopt;
        if (!a.has("click")) return keyed(pt("Click in the view to remap to"), "click", {xf::copyOption(), Opt::list("CPlane", planes, "Click")});
        return std::nullopt;
      },
      [namedPlane](const Answers& a) {
        bool named = a.opt("CPlane") != "Click" && !a.opt("CPlane").empty();
        return std::vector<Placement>{{Map::planes(a.startCPlane, named ? namedPlane(a.opt("CPlane")) : a.cplane)}};
      },
      "remap", {}, [](const Answers& a) { return a.on("Copy"); }, "Select objects to remap"});

  // ---------------------------------------------------------------- Align
  {
    const std::vector<std::string> modes{"Left", "Right", "Top", "Bottom", "HorizCenter", "VertCenter", "Concentric",
                                         "ToCurve", "ToLine", "ToPlane", "ToFitPlane", "3Points"};
    CommandDef d;
    d.name = "Align";
    d.help = "Line objects up by their edges or centres, or onto a curve, a line or a plane";
    d.group = "Transform";
    d.inputs = {xf::objects("Select objects to align"), choice("Alignment", modes, "Left"), pt("Alignment point")};
    auto to = Opt::list("AlignTo", {"CPlane", "World"}, "CPlane");
    d.next = [=](const Answers& a) -> Next {
      if (!a.has("obj")) return xf::objects("Select objects to align");
      if (!a.has("mode")) return keyed(choice("Alignment", modes, "Left"), "mode", {to});
      std::string m = a.text("mode");
      if (m == "ToFitPlane") return std::nullopt;
      if (m == "ToCurve") {
        if (!a.has("crv")) return keyed(curveInput("Curve to align to"), "crv");
        return std::nullopt;
      }
      int points = m == "ToLine" || m == "ToPlane" ? 2 : m == "3Points" ? 3 : 0;
      const char* names[3] = {"First point", "Second point", "Third point"};
      const char* keys[3] = {"p1", "p2", "p3"};
      for (int i = 0; i < points; ++i)
        if (!a.has(keys[i])) return keyed(pt(std::string(names[i]) + (m == "ToLine" ? " of the line" : " of the plane")), keys[i]);
      if (points == 0 && !a.has("at")) {
        auto s = opt(keyed(pt("Alignment point (Enter: line up with the box round everything)"), "at", {to}));
        s.rubberBand = false;
        return s;
      }
      return std::nullopt;
    };
    // What each unit moves by.
    auto shifts = [](const Answers& a) {
      auto un = xf::units(a.doc, a.objects("obj"));
      Plane cp = a.opt("AlignTo") == "World" ? Plane::worldXY() : a.cplane;
      gp_Trsf toLocal;
      toLocal.SetTransformation(occ::Ax3(cp));
      Map local = Map::of(toLocal);
      std::vector<BBox> boxes;
      std::vector<Vec3> centres;
      BBox all;
      for (auto& u : un) {
        BBox b;
        for (auto id : u) b.add(geom::boundingBox(a.doc.get(id)->shape.Moved(TopLoc_Location(toLocal)), true));
        boxes.push_back(b);
        all.add(b);
        centres.push_back(cp.toWorld(b.center().x, b.center().y, b.center().z));
      }
      std::string m = a.text("mode");
      std::vector<Vec3> d(un.size());
      std::function<Vec3(const Vec3&)> onto;
      if (m == "ToCurve") {
        auto s = shapeOfRef(a.doc, a.object("crv"));
        onto = [s](const Vec3& p) { return geom::closestPoint(s, p); };
      } else if (m == "ToLine") {
        Vec3 o = a.point("p1"), u = (a.point("p2") - o).normalized();
        if (u.length() < 0.5) throw GeometryError("the line needs two different points");
        onto = [o, u](const Vec3& p) { return o + u * (p - o).dot(u); };
      } else if (m == "ToPlane" || m == "3Points" || m == "ToFitPlane") {
        Vec3 o, n;
        if (m == "ToFitPlane") {
          if (centres.size() < 4) throw GeometryError("fitting a plane needs at least four objects");
          for (auto& p : centres) o += p;
          o = o / double(centres.size());
          // The direction the centres vary least in, by repeated projection on their scatter matrix.
          double s[3][3] = {};
          for (auto& p : centres) {
            double q[3] = {p.x - o.x, p.y - o.y, p.z - o.z};
            for (int i = 0; i < 3; ++i)
              for (int j = 0; j < 3; ++j) s[i][j] += q[i] * q[j];
          }
          double tr = s[0][0] + s[1][1] + s[2][2];
          Vec3 v{0.31, 0.53, 0.79};
          for (int k = 0; k < 500; ++k) {  // power iteration on (trace I - S)
            Vec3 w{tr * v.x - (s[0][0] * v.x + s[0][1] * v.y + s[0][2] * v.z),
                   tr * v.y - (s[1][0] * v.x + s[1][1] * v.y + s[1][2] * v.z),
                   tr * v.z - (s[2][0] * v.x + s[2][1] * v.y + s[2][2] * v.z)};
            if (w.length() < 1e-30) break;
            v = w.normalized();
          }
          n = v;
        } else {
          o = a.point("p1");
          n = m == "ToPlane" ? (a.point("p2") - o).cross(cp.normal()) : (a.point("p2") - o).cross(a.point("p3") - o);
          if (n.length() < 1e-9) throw GeometryError("those points do not make a plane");
          n = n.normalized();
        }
        onto = [o, n](const Vec3& p) { return p - n * (p - o).dot(n); };
      }
      if (onto) {
        for (std::size_t i = 0; i < un.size(); ++i) d[i] = onto(centres[i]) - centres[i];
        return std::pair{un, d};
      }
      Vec3 at;
      bool picked = a.isPoint("at");
      if (picked) at = local(a.point("at"));
      for (std::size_t i = 0; i < un.size(); ++i) {
        const BBox& b = boxes[i];
        double dx = 0, dy = 0;
        if (m == "Left") dx = (picked ? at.x : all.min.x) - b.min.x;
        else if (m == "Right") dx = (picked ? at.x : all.max.x) - b.max.x;
        else if (m == "Bottom") dy = (picked ? at.y : all.min.y) - b.min.y;
        else if (m == "Top") dy = (picked ? at.y : all.max.y) - b.max.y;
        if (m == "HorizCenter" || m == "Concentric") dx = (picked ? at.x : all.center().x) - b.center().x;
        if (m == "VertCenter" || m == "Concentric") dy = (picked ? at.y : all.center().y) - b.center().y;
        d[i] = cp.xAxis * dx + cp.yAxis * dy;
      }
      return std::pair{un, d};
    };
    d.run = [shifts](CommandContext& c) {
      auto [un, d] = shifts(c.a());
      for (std::size_t i = 0; i < un.size(); ++i)
        for (auto id : un[i]) c.created.push_back(d[i].length() < 1e-12 ? id : xf::place(c, id, Map::move(d[i])));
    };
    d.preview = [shifts](CommandContext& c, CommandPreview& out) {
      auto [un, d] = shifts(c.a());
      for (std::size_t i = 0; i < un.size(); ++i) xf::show(c, out, un[i], {{Map::move(d[i])}});
    };
    add(r, d);
  }

  // ---------------------------------------------------------------- Distribute
  {
    CommandDef d;
    d.name = "Distribute";
    d.help = "Space three or more objects evenly between the outer two, or a set distance apart";
    d.group = "Transform";
    d.inputs = {xf::objects("Select three or more objects", 3), pt("Direction to space them along")};
    d.next = [](const Answers& a) -> Next {
      if (!a.has("obj")) return xf::objects("Select three or more objects", 3);
      if (a.has("dir") || a.on("XAxis") || a.on("YAxis") || a.on("ZAxis")) return std::nullopt;
      std::vector<Opt> o{Opt::action("XAxis"), Opt::action("YAxis"), Opt::action("ZAxis"), Opt::list("Mode", {"Gap", "Center"}, "Gap"),
                         Opt::list("Spacing", {"Automatic", "Distance"}, "Automatic")};
      if (a.opt("Spacing") == "Distance") o.push_back(Opt::number("Distance", "10"));
      auto s = keyed(pt("Direction to space them along"), "dir", o);
      s.from = xf::boxOf(a.doc, a.objects("obj")).center();
      Plane cp = a.cplane;
      cp.origin = *s.from;
      s.adjust = [cp](const Vec3& p) { return cp.origin + xf::alongPlane(cp, p - cp.origin); };
      return s;
    };
    auto shifts = [](const Answers& a) {
      auto un = xf::units(a.doc, a.objects("obj"));
      if (un.size() < 3) throw GeometryError("pick at least three objects or groups");
      Vec3 u = a.on("XAxis")   ? a.cplane.xAxis
               : a.on("YAxis") ? a.cplane.yAxis
               : a.on("ZAxis") ? a.cplane.normal()
                               : (a.point("dir") - xf::boxOf(a.doc, a.objects("obj")).center()).normalized();
      if (u.length() < 0.5) throw GeometryError("pick a direction");
      struct Span { std::size_t i; double lo, hi; double mid() const { return (lo + hi) / 2; } };
      std::vector<Span> sp;
      // The extent of each unit along u, measured on a box turned that way.
      Plane axis;
      axis.xAxis = u, axis.yAxis = sideways(u, std::abs(u.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{0, 1, 0});
      gp_Trsf toLocal;
      toLocal.SetTransformation(occ::Ax3(axis));
      for (std::size_t i = 0; i < un.size(); ++i) {
        BBox b;
        for (auto id : un[i]) b.add(geom::boundingBox(a.doc.get(id)->shape.Moved(TopLoc_Location(toLocal)), true));
        sp.push_back({i, b.min.x, b.max.x});
      }
      std::sort(sp.begin(), sp.end(), [](const Span& p, const Span& q) { return p.mid() < q.mid(); });
      const bool gap = a.opt("Mode") != "Center", fixed = a.opt("Spacing") == "Distance";
      const std::size_t n = sp.size();
      double step = a.num("Distance", 10);
      if (!fixed) {
        if (gap) {
          double inner = sp.back().lo - sp.front().hi;
          for (std::size_t k = 1; k + 1 < n; ++k) inner -= sp[k].hi - sp[k].lo;
          step = inner / double(n - 1);
        } else {
          step = (sp.back().mid() - sp.front().mid()) / double(n - 1);
        }
      }
      std::vector<Vec3> d(un.size());
      double at = gap ? sp.front().hi : sp.front().mid();
      for (std::size_t k = 1; k < n; ++k) {
        double want = at + step, move = want - (gap ? sp[k].lo : sp[k].mid());
        d[sp[k].i] = u * move;
        at = gap ? sp[k].hi + move : want;
      }
      return std::pair{un, d};
    };
    d.run = [shifts](CommandContext& c) {
      auto [un, d] = shifts(c.a());
      for (std::size_t i = 0; i < un.size(); ++i)
        for (auto id : un[i]) c.created.push_back(d[i].length() < 1e-12 ? id : xf::place(c, id, Map::move(d[i])));
    };
    d.preview = [shifts](CommandContext& c, CommandPreview& out) {
      auto [un, d] = shifts(c.a());
      for (std::size_t i = 0; i < un.size(); ++i) xf::show(c, out, un[i], {{Map::move(d[i])}});
    };
    add(r, d);
  }

  // ---------------------------------------------------------------- SetPt
  {
    CommandDef d;
    d.name = "SetPt";
    d.aliases = {"SetPoints"};
    d.help = "Line objects up on a point in X, Y and/or Z. Curves and single surfaces flatten onto it, others move by their centre";
    d.group = "Transform";
    d.inputs = {[] {
                  InputSpec s = xf::objects("Select objects");
                  s.takesParts = true;
                  return s;
                }(),
                pt("Location for the points")};
    d.next = [first = d.inputs.front()](const Answers& a) -> Next {
      if (!a.has("obj")) return first;
      if (a.has("at")) return std::nullopt;
      auto s = keyed(pt("Location for the points"), "at",
                     {Opt::toggle("X", false), Opt::toggle("Y", false), Opt::toggle("Z", true),
                      Opt::list("AlignTo", {"World", "CPlane"}, "World"), xf::copyOption()});
      s.rubberBand = false;
      s.window = true;
      return s;
    };
    auto mapFor = [](const Answers& a, ObjectId id) {
      bool x = a.on("X"), y = a.on("Y"), z = a.on("Z");
      if (!x && !y && !z) throw GeometryError("tick at least one of X, Y and Z");
      Plane p = a.opt("AlignTo") == "CPlane" ? a.cplane : Plane::worldXY();
      Vec3 at = a.point("at");
      auto o = a.doc.get(id);
      GeomKind k = o->kind();
      if (!o->annotation && (k == GeomKind::Curve || k == GeomKind::Surface || k == GeomKind::Point) && !(x && y && z))
        return Map::scale(p, at, x ? 0 : 1, y ? 0 : 1, z ? 0 : 1);
      Vec3 from = xf::boxOf(a.doc, id).center(), v = at - from, m;
      if (x) m += p.xAxis * v.dot(p.xAxis);
      if (y) m += p.yAxis * v.dot(p.yAxis);
      if (z) m += p.normal() * v.dot(p.normal());
      return Map::move(m);
    };
    d.run = [mapFor](CommandContext& c) {
      auto a = c.a();
      bool copy = a.on("Copy");
      xf::Regroup regroup(c.doc());
      std::vector<ObjectId> parts;   // picked points and faces: each goes onto the place by itself
      for (auto ref : a.objects("obj")) {
        if (isSubRef(ref)) {
          parts.push_back(ref);
          continue;
        }
        ObjectId id = ref;
        ObjectId n = xf::place(c, id, mapFor(a, id), copy ? "setpt" : nullptr);
        if (copy) regroup(n);
        c.created.push_back(n);
      }
      if (!parts.empty()) {
        const bool x = a.on("X"), y = a.on("Y"), z = a.on("Z");
        if (!x && !y && !z) throw GeometryError("tick at least one of X, Y and Z");
        const Plane p = a.opt("AlignTo") == "CPlane" ? a.cplane : Plane::worldXY();
        xf::run(c, parts, {{Map::scale(p, a.point("at"), x ? 0 : 1, y ? 0 : 1, z ? 0 : 1)}}, copy, "setpt");
      }
    };
    d.preview = [mapFor](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      for (auto id : a.objects("obj"))
        if (!isSubRef(id)) xf::show(c, out, {id}, {{mapFor(a, id)}});
    };
    add(r, d);
  }

  // ---------------------------------------------------------------- ProjectToCPlane
  {
    CommandDef d;
    d.name = "ProjectToCPlane";
    d.help = "Flatten objects onto the construction plane";
    d.group = "Transform";
    InputSpec keep = choice("Delete the input objects?", {"Yes", "No"}, "Yes");
    d.inputs = {xf::objects("Select objects to project"), keep};
    d.next = [keep](const Answers& a) -> Next {
      if (!a.has("obj")) return xf::objects("Select objects to project");
      if (!a.has("delete")) return keyed(keep, "delete");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      auto a = c.a();
      Map flat = Map::scale(c.cplane(), c.cplane().origin, 1, 1, 0);
      for (auto id : a.objects("obj")) {
        auto o = c.doc().get(id);
        Object n = *o;
        if (o->annotation) {
          Annotation an = *o->annotation;
          for (auto& p : an.points) p = flat(p);
          if (an.textAt) an.textAt = flat(*an.textAt);
          Plane cp = c.cplane();
          cp.origin = flat(an.plane.origin);
          an.plane = cp;
          n.shape = drafting::build(an);
          n.annotation = an;
        } else if (hatching::isHatch(*o)) {
          hatching::map(c.doc(), n, [&](const TopoDS_Shape& s) { return xf::apply(s, flat); }, [&](const Vec3& p) { return flat(p); });
        } else if (o->block || o->kind() == GeomKind::Solid || o->kind() == GeomKind::PolySurface) {
          n.block.reset();   // a block cannot stay one use of its block and be flat: it comes out as loose lines
          n.shape = geom::flattenToPlane(o->shape, c.cplane()).shape;  // a solid leaves its edges
          n.names = {};
        } else {
          n.shape = xf::apply(o->shape, flat);
          n.names = nameFresh(n.shape, nextTag("project"));
        }
        if (a.text("delete") == "Yes") {
          c.doc().replace(id, n);
          c.created.push_back(id);
        } else {
          n.id = kNoObject;
          c.created.push_back(c.doc().add(n));
        }
      }
    };
    d.preview = [](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      xf::show(c, out, a.objects("obj"), {{Map::scale(c.cplane(), c.cplane().origin, 1, 1, 0)}});
    };
    add(r, d);
  }

  // ---------------------------------------------------------------- SoftMove
  {
    CommandDef d;
    d.name = "SoftMove";
    d.help = "Move objects with a falloff: those near the point, curve or surface move most";
    d.group = "Transform";
    d.inputs = {xf::objects("Select objects"), pt("Point to move from"), num("Radius of influence", "100"), pt("Point to move to")};
    d.next = [](const Answers& a) -> Next {
      std::vector<Opt> o{xf::copyOption(), Opt::toggle("Vertical", false)};
      if (!a.has("obj")) return xf::objects("Select objects");
      std::string about = a.opt("About");
      if (about == "Curves" && !a.has("ref")) return keyed(curveInput("Curve the movement falls off from"), "ref");
      if (about == "Surfaces" && !a.has("ref")) return keyed(surfaceInput("Surface the movement falls off from"), "ref");
      if (!a.has("base"))
        return keyed(pt("Point to move from"), "base", {xf::copyOption(), Opt::toggle("Vertical", false), Opt::list("About", {"Point", "Curves", "Surfaces"}, "Point")});
      if (!a.has("radius")) return orNumber(keyed(pt("Radius of influence"), "radius", o));
      if (!a.has("to")) {
        auto s = keyed(pt("Point to move to"), "to", o);
        s.from = a.point("base");
        if (a.on("Vertical")) s.alongLine = {a.point("base"), a.cplane.normal()};
        return s;
      }
      return std::nullopt;
    };
    auto mapFor = [](const Answers& a, ObjectId id) {
      double r = a.isNumber("radius") ? a.number("radius") : (a.point("radius") - a.point("base")).length();
      Vec3 c = xf::boxOf(a.doc, id).center();
      double dist = a.has("ref") ? geom::distance(shapeOfRef(a.doc, a.object("ref")), geom::point(c).shape) : (c - a.point("base")).length();
      return Map::move((a.point("to") - a.point("base")) * falloff(dist, r));
    };
    d.run = [mapFor](CommandContext& c) {
      auto a = c.a();
      for (auto id : a.objects("obj")) c.created.push_back(xf::place(c, id, mapFor(a, id), a.on("Copy") ? "softmove" : nullptr));
    };
    d.preview = [mapFor](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (!a.has("to")) return;
      for (auto id : a.objects("obj")) xf::show(c, out, {id}, {{mapFor(a, id)}});
    };
    add(r, d);
  }

  // ---------------------------------------------------------------- BoxEdit
  {
    CommandDef d;
    d.name = "BoxEdit";
    d.help = "Set the size, scale, position and rotation of objects by numbers";
    d.group = "Transform";
    d.inputs = {xf::objects("Select objects to edit")};
    auto frame = [](const Answers& a) { return a.opt("Coordinates") == "World" ? Plane::worldXY() : a.startCPlane; };
    auto localBox = [](const Answers& a, const Plane& p, const std::vector<ObjectId>& ids) {
      gp_Trsf t;
      t.SetTransformation(occ::Ax3(p));
      BBox b;
      for (auto id : ids) b.add(geom::boundingBox(a.doc.get(id)->shape.Moved(TopLoc_Location(t)), true));
      return b;
    };
    d.next = [=](const Answers& a) -> Next {
      if (!a.has("obj")) return xf::objects("Select objects to edit");
      if (a.has("accept")) return std::nullopt;
      Plane p = frame(a);
      BBox b = localBox(a, p, a.objects("obj"));
      auto n = [](const char* k, double v, const char* l) { return Opt::number(k, fmt(v, 6), false).as(l); };
      const bool each = a.on("Individually");
      std::vector<Opt> o{Opt::list("Coordinates", {"World", "CPlane"}, "World")};
      if (!each) {
        o.push_back(n("SizeX", b.size().x, "Size X")), o.push_back(n("SizeY", b.size().y, "Size Y")), o.push_back(n("SizeZ", b.size().z, "Size Z"));
        o.push_back(n("PositionX", b.center().x, "Position X")), o.push_back(n("PositionY", b.center().y, "Position Y")), o.push_back(n("PositionZ", b.center().z, "Position Z"));
      }
      o.push_back(n("ScaleX", 1, "Scale X")), o.push_back(n("ScaleY", 1, "Scale Y")), o.push_back(n("ScaleZ", 1, "Scale Z"));
      o.push_back(n("RotateX", 0, "Rotate about X")), o.push_back(n("RotateY", 0, "Rotate about Y")), o.push_back(n("RotateZ", 0, "Rotate about Z"));
      for (auto k : {"PivotX", "PivotY", "PivotZ"}) o.push_back(Opt::list(k, {"Min", "Cen", "Max"}, "Cen").as(std::string("Pivot ") + k[5]));
      o.push_back(Opt::toggle("Individually", false).as("Each object by itself"));
      o.push_back(xf::copyOption().as("Copy objects"));
      auto s = xf::accept(o, "Set the values, then press Enter to apply");
      s.window = true;
      return s;
    };
    auto maps = [=](const Answers& a) {
      Plane p = frame(a);
      std::vector<std::pair<std::vector<ObjectId>, Map>> out;
      std::vector<std::vector<ObjectId>> sets;
      if (a.on("Individually")) sets = xf::units(a.doc, a.objects("obj"));
      else sets = {a.objects("obj")};
      for (auto& ids : sets) {
        BBox b = localBox(a, p, ids);
        auto pick = [&](const char* k, double lo, double hi) {
          std::string v = a.opt(k);
          return v == "Min" ? lo : v == "Max" ? hi : (lo + hi) / 2;
        };
        Vec3 pivotL{pick("PivotX", b.min.x, b.max.x), pick("PivotY", b.min.y, b.max.y), pick("PivotZ", b.min.z, b.max.z)};
        Vec3 pivot = p.toWorld(pivotL.x, pivotL.y, pivotL.z);
        Vec3 f{a.num("ScaleX", 1), a.num("ScaleY", 1), a.num("ScaleZ", 1)}, d;
        if (!a.on("Individually")) {
          auto size = [&](const char* k, double now, double& s) {
            double want = a.num(k, now);
            if (now > 1e-9 && std::abs(want - now) > 1e-5) s *= want / now;
          };
          size("SizeX", b.size().x, f.x), size("SizeY", b.size().y, f.y), size("SizeZ", b.size().z, f.z);
          auto pos = [&](const char* k, double now) {
            double want = a.num(k, now);
            return std::abs(want - now) > 1e-5 ? want - now : 0.0;
          };
          d = p.xAxis * pos("PositionX", b.center().x) + p.yAxis * pos("PositionY", b.center().y) + p.normal() * pos("PositionZ", b.center().z);
        }
        Map m = Map::scale(p, pivot, f.x, f.y, f.z);
        m = m.then(Map::rotate(pivot, p.xAxis, a.num("RotateX"))).then(Map::rotate(pivot, p.yAxis, a.num("RotateY"))).then(Map::rotate(pivot, p.normal(), a.num("RotateZ")));
        out.push_back({ids, m.then(Map::move(d))});
      }
      return out;
    };
    d.run = [maps](CommandContext& c) {
      auto a = c.a();
      for (auto& [ids, m] : maps(a)) xf::run(c, ids, {{m}}, a.on("Copy"), "boxedit");
    };
    d.preview = [maps](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (!a.has("obj")) return;
      for (auto& [ids, m] : maps(a))
        if (!m.identity()) xf::show(c, out, ids, {{m}});
    };
    add(r, d);
  }

  // ---------------------------------------------------------------- Stretch, Maelstrom
  auto warpCommand = [&r](const char* name, const char* help, std::vector<InputSpec> usual, std::function<Next(const Answers&)> next,
                          std::function<srf::Warp(const Answers&)> warp) {
    CommandDef d;
    d.name = name;
    d.help = help;
    d.group = "Transform";
    d.inputs = {xf::objects("Select objects")};
    for (auto& s : usual) d.inputs.push_back(s);
    d.next = [next](const Answers& a) -> Next {
      if (!a.has("obj")) return xf::objects("Select objects");
      return next(a);
    };
    std::string tag = name;
    d.run = [warp, tag](CommandContext& c) {
      auto a = c.a();
      warpOrCarry(c, a.objects("obj"), warp(a), a.on("Copy"), a.on("Rigid"), tag.c_str());
    };
    d.preview = [warp](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      showWarpOrCarry(c, out, a.objects("obj"), warp(a), a.on("Rigid"));
    };
    add(r, d);
  };
  warpCommand(
      "Stretch", "Lengthen the part of objects between two points; the rest keeps its shape (Length=Yes: type its new length)",
      {pt("Start of stretch axis"), pt("End of stretch axis"), num("Stretch factor", "1")},
      [](const Answers& a) -> Next {
        if (!a.has("p1")) return keyed(pt("Start of stretch axis"), "p1", {xf::copyOption(), Opt::toggle("Rigid", false)});
        if (!a.has("p2")) return keyed(pt("End of stretch axis"), "p2", {xf::copyOption()});
        if (!a.has("to")) {
          auto s = orNumber(keyed(pt("Stretch factor, or point to stretch to"), "to", {xf::copyOption(), Opt::toggle("Length", false)}));
          s.from = a.point("p2");
          return s;
        }
        return std::nullopt;
      },
      [](const Answers& a) -> srf::Warp {
        Vec3 o = a.point("p1"), u = a.point("p2") - o;
        double len = u.length();
        if (len < 1e-9) throw GeometryError("the axis needs two different points");
        u = u / len;
        // Length=Yes: the number typed is how long the part between the two points becomes.
        double k = a.isNumber("to") ? a.number("to") / (a.on("Length") ? len : 1) : (a.point("to") - o).dot(u) / len;
        return [=](const Vec3& p) {
          double t = (p - o).dot(u);
          double nt = t <= 0 ? t : t >= len ? t + len * (k - 1) : t * k;
          return p + u * (nt - t);
        };
      });
  warpCommand(
      "Maelstrom", "Swirl objects in a spiral about a centre",
      {pt("Centre"), num("First radius", "0"), num("Second radius", "100"), num("Twist angle", "90")},
      [](const Answers& a) -> Next {
        if (!a.has("p1")) return keyed(pt("Centre"), "p1", {xf::copyOption(), Opt::toggle("Rigid", false)});
        for (auto [k, p] : {std::pair{"r1", "First radius"}, std::pair{"r2", "Second radius"}})
          if (!a.has(k)) {
            auto s = orNumber(keyed(pt(p), k));
            s.from = a.point("p1");
            return s;
          }
        if (!a.has("angle")) {
          auto s = orNumber(keyed(pt("Twist angle", "90"), "angle"));
          s.from = a.point("p1");
          return s;
        }
        return std::nullopt;
      },
      [](const Answers& a) -> srf::Warp {
        Plane p = a.cplane;
        p.origin = a.point("p1");
        auto rad = [&](const char* k) { return a.isNumber(k) ? a.number(k) : xf::alongPlane(p, a.point(k) - p.origin).length(); };
        double r1 = rad("r1"), r2 = rad("r2");
        if (std::abs(r1 - r2) < 1e-9) throw GeometryError("the two radii must differ");
        double ang = (a.isNumber("angle") ? a.number("angle") : xf::angleOn(p, p.xAxis, a.point("angle") - p.origin)) * kPi / 180;
        return [=](const Vec3& q) {
          Vec3 d = q - p.origin;
          double x = d.dot(p.xAxis), y = d.dot(p.yAxis), h = d.dot(p.normal());
          double t = std::clamp((std::hypot(x, y) - r1) / (r2 - r1), 0.0, 1.0);
          double c = std::cos(ang * t), s = std::sin(ang * t);
          return p.toWorld(x * c - y * s, x * s + y * c, h);
        };
      });

  add(r, {"RememberCopyOptions", {}, "Keep Copy=Yes or Copy=No from one use of a command to the next", "Transform", Persona::All,
          {choice("Remember the Copy option", {"Yes", "No", "Toggle"}, "Toggle")},
          [](CommandContext& c) {
            xf::setRememberCopy(c.text(0) == "Toggle" ? !xf::rememberCopy() : c.text(0) == "Yes");
            c.resultMessage = std::string("The Copy option is ") + (xf::rememberCopy() ? "remembered" : "not remembered") + " between commands";
          },
          false});
}

}  // namespace ak
