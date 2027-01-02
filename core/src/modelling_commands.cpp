// Commands for the modelling set: curves (Helix, Spiral, Catenary, conics, blends,
// Divide ...), transforms (Orient, Orient3Pt, Rotate3D, Scale2D, ScaleNU, Align,
// ArrayCrv) and solids (Ellipsoid, Pyramid, CreateSolid, BooleanSplit, MoveFace,
// BlendEdge ...). The geometry lives in modelling.cpp.
#include <akriti/commands.hpp>
#include <akriti/drafting.hpp>
#include <akriti/modelling.hpp>
#include <akriti/nurbs.hpp>
#include <akriti/surfaces.hpp>

#include "command_helpers.hpp"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepGProp.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <Geom_Curve.hxx>
#include <TopExp_Explorer.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <Geom_Surface.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRep_Builder.hxx>
#include <map>
#include <TopoDS_Compound.hxx>

namespace ak {

using namespace cmdutil;

namespace {

NamedShape freshShape(const TopoDS_Shape& s, const char* tag) { return {s, nameFresh(s, nextTag(tag))}; }

bool isSurfaceLike(const Object& o) { return hasFaces(o); }

drafting::PointMap matrixMap(const Vec3& c, const double m[3][3]) {
  double mm[3][3];
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) mm[i][j] = m[i][j];
  return [c, mm](const Vec3& p) {
    Vec3 d = p - c;
    return c + Vec3{mm[0][0] * d.x + mm[0][1] * d.y + mm[0][2] * d.z, mm[1][0] * d.x + mm[1][1] * d.y + mm[1][2] * d.z,
                    mm[2][0] * d.x + mm[2][1] * d.y + mm[2][2] * d.z};
  };
}

void scaleOnPlane(CommandContext& c, const std::vector<ObjectId>& ids, const Plane& pl, const Vec3& origin, double fx,
                  double fy, double fz) {
  double m[3][3];
  mdl::planeScaleMatrix(pl, fx, fy, fz, m);
  for (auto id : ids) {
    NamedShape ns = named(c.doc(), id);
    NamedShape res{mdl::affine(ns.shape, origin, m), ns.names};
    c.created.push_back(applyTransform(c, id, res, matrixMap(origin, m)));
  }
}

void transformAll(CommandContext& c, const std::vector<ObjectId>& ids, const gp_Trsf& t, const char* copyTag = nullptr) {
  for (auto id : ids) c.created.push_back(applyTransform(c, id, geom::transform(named(c.doc(), id), t), trsfMap(t), copyTag));
}

InputSpec curveIn(const std::string& prompt, bool repeat = false) {
  InputSpec s = objs(prompt, isCurve, 1, repeat);
  s.acceptEdges = true;
  return s;
}

}  // namespace

namespace {

// The names of an object's faces after one face of it moved by `distance`: each face of the result
// takes the name of the old face whose surface it lies on, the moved one looked for where it went.
FaceNames namesAfterMove(const Object& was, const TopoDS_Shape& now, const TopoDS_Shape& moved, double distance) {
  TopTools_IndexedMapOfShape before, after;
  TopExp::MapShapes(was.shape, TopAbs_FACE, before);
  TopExp::MapShapes(now, TopAbs_FACE, after);
  FaceNames out = nameFresh(now, nextTag("moveface"));
  if (before.Extent() != int(was.names.faces.size()) || after.Extent() != int(out.faces.size())) return out;
  auto middle = [](const TopoDS_Shape& f) {
    GProp_GProps g;
    BRepGProp::SurfaceProperties(f, g);
    return g.CentreOfMass();
  };
  std::vector<TopoDS_Face> old;
  int movedAt = -1;
  for (int i = 1; i <= before.Extent(); ++i) {
    TopoDS_Face f = TopoDS::Face(before(i));
    if (f.IsSame(moved)) {
      movedAt = i - 1;
      BRepGProp_Face at(f);
      double u0, u1, v0, v1;
      BRepTools::UVBounds(f, u0, u1, v0, v1);
      gp_Pnt p;
      gp_Vec n;
      at.Normal((u0 + u1) / 2, (v0 + v1) / 2, p, n);
      if (n.Magnitude() > 1e-12) {
        gp_Trsf t;
        t.SetTranslation(n.Normalized() * distance);
        f = TopoDS::Face(BRepBuilderAPI_Transform(f, t, true).Shape());
      }
    }
    old.push_back(f);
  }
  std::vector<bool> taken(old.size(), false), named(out.faces.size(), false);
  std::map<std::size_t, int> pieces;
  for (int j = 1; j <= after.Extent(); ++j) {
    const TopoDS_Face f = TopoDS::Face(after(j));
    const Handle(Geom_Surface) surface = BRep_Tool::Surface(f);
    if (surface.IsNull()) continue;
    double u0, u1, v0, v1;
    BRepTools::UVBounds(f, u0, u1, v0, v1);
    const gp_Pnt on = surface->Value((u0 + u1) / 2, (v0 + v1) / 2), centre = middle(f);
    std::size_t best = old.size();
    double nearest = 1e300;
    for (std::size_t i = 0; i < old.size(); ++i) {
      GeomAPI_ProjectPointOnSurf foot(on, BRep_Tool::Surface(old[i]));
      if (foot.NbPoints() == 0 || foot.LowerDistance() > 1e-5) continue;
      const double d = middle(old[i]).Distance(centre);
      if (d < nearest) nearest = d, best = i;
    }
    if (best == old.size()) continue;
    const int k = pieces[best]++;
    out.faces[std::size_t(j - 1)] = was.names.faces[best] + (k ? "/" + std::to_string(k) : std::string());
    taken[best] = true, named[std::size_t(j - 1)] = true;
  }
  // A curved face that grew lies on no old surface: where it is the only one, it is the moved one.
  if (movedAt >= 0 && !taken[std::size_t(movedAt)] && std::count(named.begin(), named.end(), false) == 1)
    out.faces[std::size_t(std::find(named.begin(), named.end(), false) - named.begin())] = was.names.faces[std::size_t(movedAt)];
  return out;
}

// The half of a curve that runs from the point nearest `vertex` towards `end`.
TopoDS_Shape halfFrom(const TopoDS_Shape& s, const Vec3& vertex, const Vec3& end) {
  double first = 0, last = 0;
  const Handle(Geom_Curve) curve = BRep_Tool::Curve(TopoDS::Edge(TopExp_Explorer(s, TopAbs_EDGE).Current()), first, last);
  const GeomAPI_ProjectPointOnCurve nearest(gp_Pnt(vertex.x, vertex.y, vertex.z), curve, first, last);
  if (nearest.NbPoints() == 0) return s;
  const double mid = nearest.LowerDistanceParameter();
  auto from = [&](double t) {
    const gp_Pnt p = curve->Value(t);
    return (Vec3{p.X(), p.Y(), p.Z()} - end).length();
  };
  return from(last) < from(first) ? BRepBuilderAPI_MakeEdge(curve, mid, last).Edge() : BRepBuilderAPI_MakeEdge(curve, first, mid).Edge();
}

// Spiral as asked: Pitch (0: by the number of turns) and ReverseTwist.
TopoDS_Shape spiralOf(CommandContext& c) {
  const Answers a = c.a();
  if (a.on("AroundCurve")) {
    const TopoDS_Shape path = c.doc().get(a.object("path"))->shape;
    const double half = a.on("Diameter") ? 0.5 : 1, pitch = a.num("Pitch", 0);
    return mdl::coil(path, a.number("2") * half, a.number("3") * half, pitch > 0 ? geom::length(path) / pitch : a.number("4"), a.on("ReverseTwist"));
  }
  const double pitch = a.num("Pitch", 0), length = (c.point(1) - c.point(0)).length();
  if (pitch > 0 && length < 1e-9) throw GeometryError("a flat spiral has no pitch; give it turns (Pitch=0)");
  const double half = a.on("Diameter") ? 0.5 : 1;   // the two sizes are given across
  return mdl::spiral(c.point(0), c.point(1), c.number(2) * half, c.number(3) * half, pitch > 0 ? length / pitch : c.number(4), c.cplane().normal(),
                     c.cplane().xAxis, a.on("ReverseTwist"));
}

// Points along a curve each the same straight distance from the one before.
std::vector<Vec3> divideChord(const TopoDS_Shape& s, double chord) {
  if (chord <= 1e-9) throw GeometryError("the length must be more than zero");
  const std::vector<Vec3> fine = mdl::divideCount(s, 4000);   // close enough together to step between
  std::vector<Vec3> out{fine.front()};
  for (std::size_t i = 1; i < fine.size(); ++i)
    while ((fine[i] - out.back()).length() >= chord - 1e-9) {
      // Where between the last two the distance from the last mark is reached.
      double lo = 0, hi = 1;
      for (int k = 0; k < 50; ++k) {
        const double mid = (lo + hi) / 2;
        ((fine[i - 1] + (fine[i] - fine[i - 1]) * mid - out.back()).length() < chord ? lo : hi) = mid;
      }
      out.push_back(fine[i - 1] + (fine[i] - fine[i - 1]) * hi);
      if (out.size() > 100000) throw GeometryError("that makes too many points; use a longer length");
    }
  return out;
}

}  // namespace

void registerModellingCommands(CommandRegistry& r) {
  // ---------------------------------------------------------------- curves
  {
    CommandDef d{"Points", {}, "Place several point objects, one per click. Esc keeps those placed", "Curves", Persona::All, {pts("Location of point", 1)},
                 [](CommandContext& c) {
                   for (auto& p : c.points(0)) c.addResult(geom::point(p));
                 }};
    d.keepsOnCancel = true;
    add(r, std::move(d));
  }
  {
    CommandDef d;
    d.name = "Lines", d.group = "Curves", d.persona = Persona::All;
    d.help = "Separate straight lines, each starting where the last ended: Close, Undo. Esc keeps what is drawn";
    polylineFlow(d, "Next point");
    d.trailingToggle = "Closed";
    d.keepsOnCancel = true;
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      std::vector<Vec3> p = a.has("pts") ? a.points("pts") : std::vector<Vec3>{};
      if ((a.on("Close") || a.on("Closed")) && p.size() >= 3) p.push_back(p.front());
      // A second click in the same place adds nothing.
      for (std::size_t i = 1; i < p.size(); ++i)
        if ((p[i] - p[i - 1]).length() > 1e-6) c.addResult(geom::line(p[i - 1], p[i]));
      if (c.created.empty()) throw GeometryError("pick at least two different points");
    };
    add(r, std::move(d));
  }
  {
    CommandDef d;
    d.name = "Helix", d.group = "Curves", d.persona = Persona::All;
    d.help = "Helix by axis and radius (click where it starts): Vertical, AroundCurve, Diameter, Turns or Pitch, Twist";
    d.inputs = {pt("Start of axis"), pt("End of axis"), num("Radius", "10")};
    d.trailing = {OptionSpec::number("Turns", "10"), OptionSpec::list("Twist", {"Right", "Left"}, "Right")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      auto point = [](const char* prompt, const char* key) { auto s = pt(prompt); s.key = key; return s; };
      if (a.on("AroundCurve")) {
        if (!a.has("path")) {
          InputSpec s = obj1("Curve to wind round", [](const Object& o) { return o.kind() == GeomKind::Curve; });
          s.key = "path", s.fresh = true;
          return s;
        }
        if (a.has("r")) return std::nullopt;
        auto s = num("Radius", "10");
        s.key = "r";
        s.options = {OptionSpec::toggle("Diameter", false), OptionSpec::list("Mode", {"Turns", "Pitch"}, "Turns"),
                     OptionSpec::number("Turns", "10"), OptionSpec::number("Pitch", "10"), OptionSpec::list("Twist", {"Right", "Left"}, "Right")};
        return s;
      }
      if (!a.has("a")) {
        auto s = point("Start of axis", "a");
        s.options = {OptionSpec::toggle("Vertical", false, false), OptionSpec::action("AroundCurve")};
        return s;
      }
      if (!a.has("b")) {
        auto s = point(a.on("Vertical") ? "Height of the helix" : "End of axis", "b");
        s.orNumber = a.on("Vertical");
        return s;
      }
      if (a.has("r")) return std::nullopt;
      auto s = point("Radius and start point, or type the radius", "r");
      s.orNumber = true;
      s.defaultValue = "10";
      s.from = a.point("a");
      s.options = {OptionSpec::toggle("Diameter", false), OptionSpec::list("Mode", {"Turns", "Pitch"}, "Turns"),
                   OptionSpec::number("Turns", "10"), OptionSpec::number("Pitch", "10"), OptionSpec::list("Twist", {"Right", "Left"}, "Right")};
      return s;
    };
    auto make = [](CommandContext& c) -> NamedShape {
      const Answers a = c.a();
      if (a.on("AroundCurve")) {
        const TopoDS_Shape path = c.doc().get(a.object("path"))->shape;
        const double radius = a.number("r") * (a.on("Diameter") ? 0.5 : 1);
        const double turns = a.opt("Mode") == "Pitch" ? geom::length(path) / std::max(1e-9, a.num("Pitch", 10)) : a.num("Turns", 10);
        return freshShape(mdl::coil(path, radius, radius, turns, a.opt("Twist") == "Left"), "helix");
      }
      const Vec3 from = a.point("a"), up = c.cplane().normal();
      Vec3 to;
      if (a.isNumber("b")) to = from + up * a.number("b");
      else to = a.on("Vertical") ? from + up * (a.point("b") - from).dot(up) : a.point("b");
      const Vec3 axis = to - from;
      if (axis.length() < 1e-9) throw GeometryError("the helix axis needs a length");
      Vec3 start = c.cplane().xAxis;
      double radius = 10;
      if (a.isNumber("r")) radius = a.number("r") * (a.on("Diameter") ? 0.5 : 1);
      else {
        const Vec3 k = axis.normalized();
        Vec3 off = a.point("r") - from;
        off -= k * off.dot(k);
        radius = off.length();
        start = off;
      }
      const double turns = a.opt("Mode") == "Pitch" ? axis.length() / std::max(1e-9, a.num("Pitch", 10)) : a.num("Turns", 10);
      return freshShape(mdl::helix(from, to, radius, turns, a.opt("Twist") == "Left", start), "helix");
    };
    d.run = [make](CommandContext& c) { c.addResult(make(c)); };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      if (c.a().has("r")) out.shapes.push_back(make(c).shape);
    };
    add(r, std::move(d));
  }
  {
    CommandDef d{"Spiral", {}, "Spiral from one radius to another along an axis (a zero-length axis makes a flat one), or AroundCurve",
          "Curves", Persona::All,
          {pt("Start of axis"), pt("End of axis (same point for a flat spiral)"), num("First radius", "10"),
           num("Second radius", "20"), num("Turns", "5")},
          [](CommandContext& c) { c.addResult(freshShape(spiralOf(c), "spiral")); }};
    d.inputs[0].options = {OptionSpec::toggle("ReverseTwist", false, false), OptionSpec::number("Pitch", "0", false), OptionSpec::toggle("Diameter", false, false)};
    for (std::size_t i = 1; i < d.inputs.size(); ++i) d.inputs[i].options = d.inputs[0].options;
    d.next = [in = d.inputs](const Answers& a) -> std::optional<InputSpec> {
      auto keyed = [&](std::size_t i) {
        InputSpec s = in[i];
        s.key = std::to_string(i);
        return s;
      };
      if (a.on("AroundCurve")) {
        if (!a.has("path")) {
          InputSpec s = obj1("Curve to wind round", [](const Object& o) { return o.kind() == GeomKind::Curve; });
          s.key = "path", s.fresh = true, s.options = in[0].options;
          return s;
        }
      } else if (!a.has("0")) {
        InputSpec s = keyed(0);
        s.options.push_back(OptionSpec::action("AroundCurve"));
        return s;
      } else if (!a.has("1"))
        return keyed(1);
      for (std::size_t i = 2; i < in.size(); ++i)
        if (!a.has(std::to_string(i))) return keyed(i);
      return std::nullopt;
    };
    d.preview = [](CommandContext& c, CommandPreview& out) { out.shapes.push_back(spiralOf(c)); };
    d.previewFillsRest = true;
    add(r, std::move(d));
  }
  {
    CommandDef d;
    d.name = "Catenary", d.group = "Curves", d.persona = Persona::All;
    d.help = "Hanging chain between two points, by how far it sags, its Length, or a point it goes ThroughPoint";
    d.inputs = {pt("Start of catenary"), pt("End of catenary"), num("Sag below the lower end", "10")};
    d.next = [in = d.inputs](const Answers& a) -> std::optional<InputSpec> {
      auto keyed = [](InputSpec s, const char* key) { s.key = key; return s; };
      if (!a.has("a")) return keyed(in[0], "a");
      if (!a.has("b")) return keyed(in[1], "b");
      if (a.on("ThroughPoint")) {
        if (!a.has("through")) return keyed(pt("Point the chain goes through"), "through");
      } else if (a.on("Length")) {
        if (!a.has("length")) return keyed(num("Length of the chain"), "length");
      } else if (!a.has("sag")) {
        InputSpec s = keyed(in[2], "sag");
        s.options = {OptionSpec::action("Length"), OptionSpec::action("ThroughPoint")};
        return s;
      }
      return std::nullopt;
    };
    auto make = [](CommandContext& c) {
      const Answers a = c.a();
      const Vec3 p = a.point("a"), q = a.point("b"), up = c.cplane().normal();
      const double sag = a.on("ThroughPoint") ? mdl::catenarySagThrough(p, q, a.point("through"), up)
                         : a.on("Length")     ? mdl::catenarySagForLength(p, q, a.number("length"), up)
                                              : a.number("sag");
      return mdl::catenary(p, q, sag, up);
    };
    d.run = [make](CommandContext& c) { c.addResult(freshShape(make(c), "catenary")); };
    d.preview = [make](CommandContext& c, CommandPreview& out) { out.shapes.push_back(make(c)); };
    add(r, std::move(d));
  }
  {
    CommandDef d{"Parabola", {}, "Parabola by vertex, focus and how far it runs out", "Curves", Persona::All,
          {pt("Vertex"), pt("Focus"), pt("End of parabola")},
          [](CommandContext& c) {
            const Answers a = c.a();
            TopoDS_Shape s = mdl::parabola(c.point(0), c.point(1), c.point(2), c.cplane().normal());
            if (a.on("Half")) s = halfFrom(s, c.point(0), c.point(2));
            c.addResult(freshShape(s, "parabola"));
            if (a.on("MarkFocus")) c.addResult(geom::point(c.point(1)));
          }};
    d.inputs[0].options = {OptionSpec::toggle("Half", false, false), OptionSpec::toggle("MarkFocus", false, false)};
    d.inputs[1].options = d.inputs[2].options = d.inputs[0].options;
    d.preview = [](CommandContext& c, CommandPreview& out) {
      TopoDS_Shape s = mdl::parabola(c.point(0), c.point(1), c.point(2), c.cplane().normal());
      if (c.a().on("Half")) s = halfFrom(s, c.point(0), c.point(2));
      out.shapes.push_back(s);
    };
    add(r, std::move(d));
  }
  {
    CommandDef d;
    d.name = "Hyperbola", d.group = "Curves", d.persona = Persona::All;
    d.help = "One branch of a hyperbola by centre, focus and end; Vertex (centre, vertex, end), FromVertex (vertex, focus, end), "
             "FromFoci (both foci, end)";
    d.inputs = {pt("Centre"), pt("Focus"), pt("End of hyperbola")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      auto point = [](const char* prompt, const char* key) { auto s = pt(prompt); s.key = key; return s; };
      const bool vertex = a.on("FromVertex"), foci = a.on("FromFoci");
      if (!a.has("p")) {
        auto s = point(vertex ? "Vertex" : foci ? "First focus" : "Centre", "p");
        if (!vertex && !foci && !a.on("Vertex"))
          s.options = {OptionSpec::action("Vertex"), OptionSpec::action("FromVertex"), OptionSpec::action("FromFoci")};
        s.options.push_back(OptionSpec::toggle("BothBranches", false, false));
        s.options.push_back(OptionSpec::toggle("MarkFoci", false, false));
        s.options.push_back(OptionSpec::toggle("ShowAsymptotes", false, false));
        return s;
      }
      if (!a.has("q")) return point(vertex ? "Focus" : foci ? "Second focus" : a.on("Vertex") ? "Vertex" : "Focus", "q");
      if (!a.has("end")) return point("End of hyperbola", "end");
      return std::nullopt;
    };
    auto make = [](CommandContext& c) -> std::vector<NamedShape> {
      const Answers a = c.a();
      const Vec3 p = a.point("p"), q = a.point("q"), end = a.point("end"), n = c.cplane().normal();
      Vec3 centre = p, vertex = q;
      if (a.on("FromFoci")) {   // the difference of the distances to the foci is twice the half-axis
        centre = (p + q) * 0.5;
        const double d1 = (end - p).length(), d2 = (end - q).length(), half = std::abs(d1 - d2) / 2;
        const Vec3 to = (d1 < d2 ? p : q) - centre;
        if (half < 1e-9 || half >= to.length() - 1e-9) throw GeometryError("no hyperbola with those foci goes through that point");
        vertex = centre + to.normalized() * half;
      } else if (a.on("FromVertex")) {
        const double k = (q - p).length();
        if (k < 1e-9) throw GeometryError("the focus must be away from the vertex");
        const Vec3 e = (q - p) / k, rel = end - p;
        const double u = rel.dot(e), y = (rel - e * u).length();   // u: how far past the vertex, towards the focus
        const double A = y * y - 4 * k * u, B = -2 * k * u * (u + k), C = -u * u * k * k;
        const double disc = B * B - 4 * A * C;
        if (u <= 0 || A <= 1e-12 || disc < 0) throw GeometryError("no hyperbola with that vertex and focus goes through that point");
        const double half = (-B + std::sqrt(disc)) / (2 * A);
        vertex = p, centre = p - e * half;
      } else if (!a.on("Vertex")) {   // centre and focus: the half-axis follows from the end
        const double f = (q - p).length();
        if (f < 1e-9) throw GeometryError("the focus must be away from the centre");
        const Vec3 e = (q - p) / f, rel = end - p;
        const double x = rel.dot(e), y = (rel - e * x).length(), S = f * f + x * x + y * y;
        const double half = std::sqrt(std::max(0.0, (S - std::sqrt(std::max(0.0, S * S - 4 * x * x * f * f))) / 2));
        if (x <= 0 || half < 1e-9 || half >= f - 1e-9) throw GeometryError("no hyperbola with that focus goes through that point");
        vertex = p + e * half;
      }
      std::vector<NamedShape> made{freshShape(mdl::hyperbola(centre, vertex, end, n), "hyperbola")};
      const Vec3 axis = (vertex - centre).normalized(), rel = end - centre;
      const double half = (vertex - centre).length(), x = rel.dot(axis), y = (rel - axis * x).length();
      if (a.on("BothBranches")) {   // the other branch is this one seen in a mirror through the centre
        gp_Trsf mirror;
        mirror.SetMirror(gp_Ax2(gp_Pnt(centre.x, centre.y, centre.z), gp_Dir(axis.x, axis.y, axis.z)));
        made.push_back(freshShape(BRepBuilderAPI_Transform(made[0].shape, mirror, true).Shape(), "hyperbola"));
      }
      if (a.on("ShowAsymptotes")) {   // the two lines through the centre that the branches close on
        const double other = y / std::sinh(std::acosh(x / half));
        const Vec3 side = (rel - axis * rel.dot(axis)).normalized();
        for (double turn : {1.0, -1.0}) {
          const Vec3 run = (axis * half + side * (turn * other)) * (x / half);
          made.push_back(geom::line(centre - run, centre + run));
        }
      }
      if (a.on("MarkFoci")) {
        const double other = y / std::sinh(std::acosh(x / half)), far = std::hypot(half, other);
        made.push_back(geom::point(centre - axis * far));
        made.push_back(geom::point(centre + axis * far));
      }
      return made;
    };
    d.run = [make](CommandContext& c) {
      for (auto& s : make(c)) c.addResult(std::move(s));
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      for (auto& s : make(c)) out.shapes.push_back(s.shape);
    };
    add(r, std::move(d));
  }
  {
    CommandDef d;
    d.name = "Conic", d.group = "Curves", d.persona = Persona::All;
    d.help = "Conic by start, end, apex (where the end tangents meet) and a point it passes through or rho (0.5: a parabola); "
             "Apex gives start, apex, end";
    d.inputs = {pt("Start of conic"), pt("End of conic"), pt("Apex"), num("Rho", "0.5")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      auto point = [](const char* prompt, const char* key) { auto s = pt(prompt); s.key = key; return s; };
      const bool apexFirst = a.on("Apex");
      if (!a.has("s")) {
        auto s = point("Start of conic", "s");
        if (!apexFirst) s.options = {OptionSpec::action("Apex")};
        return s;
      }
      if (!apexFirst && !a.has("e")) {
        auto s = point("End of conic", "e");
        s.options = {OptionSpec::action("Apex")};
        return s;
      }
      if (!a.has("apex")) return point("Apex (where the end tangents meet)", "apex");
      if (!a.has("e")) return point("End of conic", "e");
      if (a.has("rho")) return std::nullopt;
      auto s = point("Point the curve passes through, or type rho", "rho");
      s.orNumber = true;
      s.defaultValue = "0.5";
      s.rubberBand = false;
      return s;
    };
    auto make = [](CommandContext& c) -> NamedShape {
      const Answers a = c.a();
      const Vec3 s = a.point("s"), e = a.point("e"), apex = a.point("apex");
      double rho = 0.5;
      if (a.isNumber("rho")) rho = a.number("rho");
      else if (a.isPoint("rho")) {   // where the point sits in the triangle of start, apex and end
        const Vec3 u = apex - s, v = e - s, w = a.point("rho") - s;
        const double uu = u.dot(u), uv = u.dot(v), vv = v.dot(v), wu = w.dot(u), wv = w.dot(v), det = uu * vv - uv * uv;
        if (det < 1e-12) throw GeometryError("the apex must be off the line from start to end");
        const double l1 = (wu * vv - wv * uv) / det, l2 = (wv * uu - wu * uv) / det, l0 = 1 - l1 - l2;
        if (l0 <= 1e-9 || l1 <= 1e-9 || l2 <= 1e-9) throw GeometryError("pick a point inside the triangle of start, apex and end");
        const double weight = l1 / (2 * std::sqrt(l0 * l2));
        rho = weight / (1 + weight);
      }
      return freshShape(mdl::conic(s, apex, e, rho), "conic");
    };
    d.run = [make](CommandContext& c) { c.addResult(make(c)); };
    d.preview = [make](CommandContext& c, CommandPreview& out) { out.shapes.push_back(make(c).shape); };
    add(r, std::move(d));
  }
  InputSpec blendTo = curveIn("Second curve (near the end to join)");
  blendTo.options = {OptionSpec::number("Ratio", "1"), OptionSpec::toggle("Join", false)};
  add(r, {"ArcBlend", {}, "Two arcs that join two curves at the ends you click, tangent to both; Ratio shares the length, Join=Yes makes one curve", "Curves", Persona::All,
          {curveIn("First curve (near the end to join)"), blendTo},
          [](CommandContext& c) {
            const auto a = c.pickedEnd(0), b = c.pickedEnd(1);
            const TopoDS_Shape arcs = mdl::arcBlend(c.shapes(0)[0], c.shapes(1)[0], a ? &*a : nullptr, b ? &*b : nullptr, c.a().num("Ratio", 1));
            if (c.a().opt("Join") != "Yes") {
              c.addResult(freshShape(arcs, "arcblend"));
              return;
            }
            const ObjectId first = refObject(c.object(0)), second = refObject(c.object(1));
            const auto whole = geom::joinCurves({c.doc().get(first)->shape, arcs, c.doc().get(second)->shape}, c.doc().state().absoluteTolerance);
            Object o = *c.doc().get(first);
            o.shape = whole.shape, o.names = whole.names;
            c.doc().replace(first, o);
            if (second != first) c.doc().remove(second);
            c.created.push_back(first);
          }});
  InputSpec bulge = num("Bulge", "1");
  bulge.options = {OptionSpec::list("SecondEnd", {"Same", "Position", "Tangency", "Curvature", "G3"}, "Same"), OptionSpec::toggle("Join", false)};
  add(r, {"BlendCrv", {"Blend"}, "Curve that joins two curves smoothly, at the ends you click; SecondEnd sets the other end's continuity, Join=Yes makes one curve", "Curves",
          Persona::All,
          {curveIn("First curve (near the end to join)"), curveIn("Second curve (near the end to join)"),
           choice("Continuity", {"Curvature", "Tangency", "Position", "G3"}, "Curvature"), bulge},
          [](CommandContext& c) {
            const auto a = c.pickedEnd(0), b = c.pickedEnd(1);
            auto level = [](const std::string& s) { return s == "Position" ? 0 : s == "Tangency" ? 1 : s == "G3" ? 3 : 2; };
            const std::string other = c.a().opt("SecondEnd");
            const int first = level(c.text(2)), second = other.empty() || other == "Same" ? first : level(other);
            const TopoDS_Shape made = mdl::blendCrv(c.shapes(0)[0], c.shapes(1)[0], first, second, c.number(3), a ? &*a : nullptr, b ? &*b : nullptr);
            if (c.a().opt("Join") != "Yes") {
              c.addResult(freshShape(made, "blendcrv"));
              return;
            }
            const ObjectId one = refObject(c.object(0)), two = refObject(c.object(1));
            const auto whole = geom::joinCurves({c.doc().get(one)->shape, made, c.doc().get(two)->shape}, c.doc().state().absoluteTolerance);
            Object o = *c.doc().get(one);
            o.shape = whole.shape, o.names = whole.names;
            c.doc().replace(one, o);
            if (two != one) c.doc().remove(two);
            c.created.push_back(one);
          }});
  InputSpec method = choice("Method", {"Line", "MoveEnd"}, "Line");
  method.options = {OptionSpec::number("Tolerance", "0", false).as("Close only gaps this small (0: any gap)")};
  add(r, {"CloseCrv", {}, "Close open curves with a straight segment, or by moving the end to the start", "Curves",
          Persona::All, {objs("Open curves to close", isCurve), method},
          [](CommandContext& c) {
            // One that is closed already does not stop the others.
            int closed = 0, wide = 0;
            const double within = c.a().num("Tolerance", 0);
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              Vec3 a, b, ta, tb;
              mdl::curveEnds(o->shape, a, b, ta, tb);
              if ((a - b).length() <= 1e-7) {
                ++closed;
                continue;
              }
              if (within > 0 && (a - b).length() > within) {
                ++wide;
                continue;
              }
              c.doc().replaceShape(id, mdl::closeCrv(o->shape, c.text(1) == "MoveEnd"), {});
              c.created.push_back(id);
            }
            if (c.created.empty() && wide) throw GeometryError("the gap is wider than the tolerance");
            if (c.created.empty()) throw GeometryError(closed == 1 ? "the curve is already closed" : "the curves are already closed");
            if (wide) c.print(std::to_string(wide) + (wide == 1 ? " curve has a wider gap and was left open" : " curves have wider gaps and were left open"));
            if (closed) c.print(std::to_string(closed) + (closed == 1 ? " curve was" : " curves were") + " closed already");
          }});
  {
    CommandDef d;
    d.name = "Divide", d.group = "Curves", d.persona = Persona::All;
    d.help = "Mark points that split curves into equal lengths, by number of segments or by Length: Split, MarkEnds, GroupOutput";
    d.inputs = {objs("Curves to divide", isCurve), num("Number of segments", "10")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("obj")) {
        InputSpec s = objs("Curves to divide", isCurve);
        s.key = "obj";
        return s;
      }
      if (a.has("n")) return std::nullopt;
      const bool length = a.on("Length");
      InputSpec s = num(length ? "Length of segments" : "Number of segments", length ? "" : "10");
      s.key = "n";
      OptionSpec number = OptionSpec::action("Number");
      number.quiet = !length;
      if (!length) s.options.push_back(OptionSpec::action("Length"));
      s.options.push_back(number);
      s.options.push_back(OptionSpec::toggle("Split", false, false));
      s.options.push_back(OptionSpec::toggle("MarkEnds", true));
      s.options.push_back(OptionSpec::toggle("GroupOutput", false));
      if (length) {
        s.options.push_back(OptionSpec::toggle("Reverse", false, false).as("Measure from the other end"));
        s.options.push_back(OptionSpec::toggle("Chord", false, false).as("Equal straight distances"));
      }
      return s;
    };
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      int group = 0;
      for (auto id : a.objects("obj")) {
        const TopoDS_Shape s = shapeOfRef(c.doc(), id);
        auto p = a.on("Length") ? mdl::divideLength(s, a.number("n")) : mdl::divideCount(s, int(std::lround(a.number("n"))));
        // Measured from the other end: the same points on the curve turned round.
        if (a.on("Length") && a.on("Reverse")) p = mdl::divideLength(mdl::reverseCurve(s), a.number("n"));
        if (a.on("Length") && a.on("Chord")) p = divideChord(a.on("Reverse") ? mdl::reverseCurve(s) : s, a.number("n"));
        std::vector<ObjectId> made;
        if (a.on("Split")) {
          if (isSubRef(id)) throw GeometryError("Split works on whole curves; DupEdge the edge first");
          std::vector<TopoDS_Shape> at;
          for (auto& q : p) at.push_back(geom::point(q).shape);
          const LayerId layer = c.doc().get(id)->layer;
          for (auto& piece : drafting::splitCurve(s, at)) {
            Object o = *c.doc().get(id);
            o.id = kNoObject, o.shape = piece, o.layer = layer, o.history.reset();
            o.names = nameFresh(o.shape, nextTag("divide"));
            made.push_back(c.doc().add(std::move(o)));
          }
          c.doc().remove(id);
        } else {
          if (!a.on("MarkEnds")) {  // the two ends of an open curve are not marked
            Vec3 first, last, t0, t1;
            mdl::curveEnds(s, first, last, t0, t1);
            std::erase_if(p, [&](const Vec3& q) {
              return (first - last).length() > 1e-7 && ((q - first).length() < 1e-7 || (q - last).length() < 1e-7);
            });
          }
          for (auto& q : p) made.push_back(c.addResult(geom::point(q)));
        }
        if (a.on("GroupOutput") && made.size() > 1) {
          std::set<std::string> used;
          for (auto& [i, x] : c.doc().state().objects) used.insert(x->groups.begin(), x->groups.end());
          std::string name;
          for (++group; name.empty() || used.count(name); ++group) name = "Group" + std::to_string(group);
          for (auto m : made) {
            Object o = *c.doc().get(m);
            o.groups.push_back(name);
            c.doc().replace(m, o);
          }
        }
        if (a.on("Split")) c.created.insert(c.created.end(), made.begin(), made.end());
      }
    };
    add(r, std::move(d));
  }
  InputSpec toFit = objs("Curves to fit", isCurve);
  toFit.options = {OptionSpec::number("AngleTolerance", "0", false).as("Keep corners sharper than (degrees; 0: none)")};
  add(r, {"FitCrv", {}, "Rebuild curves as one smooth curve of a set degree within a tolerance (AngleTolerance: keep sharp corners)", "Curves", Persona::All,
          {toFit, num("Degree", "3"), num("Tolerance", "0.01"),
           choice("Delete input", {"Yes", "No"}, "Yes")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              int poles = 0;
              // A tolerance of 0 is the file's own.
              const double within = c.number(2) > 0 ? c.number(2) : c.doc().state().absoluteTolerance;
              const double kink = c.a().num("AngleTolerance", 0);
              const TopoDS_Shape in = c.doc().get(id)->shape;
              auto res = kink > 0 ? mdl::fitCrvKeeping(in, c.integer(1), within, kink, &poles) : mdl::fitCrv(in, c.integer(1), within, &poles);
              if (c.text(3) == "Yes") {
                c.doc().replaceShape(id, res, {});
                c.created.push_back(id);
              } else {
                c.addResult(freshShape(res, "fitcrv"));
              }
              c.print("Fitted with " + std::to_string(poles) + " control points");
            }
          }});
  InputSpec across = num("Distance (negative: other side)", "5");
  across.options = {OptionSpec::toggle("Flip", false, false), OptionSpec::number("Number", "1", false), OptionSpec::action("ThroughPoint")};
  {
    CommandDef d{"OffsetCrvOnSrf", {}, "Offset a curve that lies on a surface, across the surface (ThroughPoint; Flip: the other side; Number: several, each as far again)",
                 "Curves", Persona::All, {curveIn("Curve on the surface"), objs("Surface", isSurfaceLike, 1, false), across},
                 [](CommandContext& c) {
                   const int copies = std::clamp(int(std::lround(c.a().num("Number", 1))), 1, 1000);
                   double d = 0;
                   if (c.a().on("ThroughPoint")) {
                     // How far across the surface the point is, and on which side: the offset is moved until it passes through.
                     const Vec3 p = c.a().point("p");
                     const TopoDS_Vertex v = BRepBuilderAPI_MakeVertex(occ::P(p));
                     auto away = [&](const TopoDS_Shape& s) {
                       BRepExtrema_DistShapeShape meet(v, s);
                       return meet.IsDone() ? meet.Value() : 1e300;
                     };
                     const double reach = away(c.shapes(0)[0]), close = std::max(1e-6, c.doc().state().absoluteTolerance);
                     if (reach <= close) throw GeometryError("that point is on the curve");
                     double left = 1e300;
                     for (const double side : {1.0, -1.0}) {
                       try {
                         double at = side * reach;
                         for (int i = 0; i < 12; ++i) {
                           const double miss = away(mdl::offsetCrvOnSrf(c.shapes(0)[0], c.shapes(1)[0], at));
                           if (miss < left) left = miss, d = at;
                           if (miss <= close) break;
                           at += side * miss;   // the straight distance is never more than the way over the surface
                         }
                       } catch (const std::exception&) {
                       }
                       if (left <= close) break;
                     }
                     if (left > std::max(10 * close, 0.01 * reach)) throw GeometryError("no offset on the surface passes through that point");
                   } else
                     d = c.a().on("Flip") ? -c.number(2) : c.number(2);
                   for (int i = 1; i <= copies; ++i)
                     c.addResult(freshShape(mdl::offsetCrvOnSrf(c.shapes(0)[0], c.shapes(1)[0], d * i), "offsetonsrf"));
                 }};
    d.next = [in = d.inputs](const Answers& a) -> std::optional<InputSpec> {
      for (std::size_t i = 0; i < in.size(); ++i) {
        if (i == 2 && a.on("ThroughPoint")) {
          if (a.has("p")) return std::nullopt;
          InputSpec s = pt("Point to offset through");
          s.key = "p", s.rubberBand = false;
          s.options = {OptionSpec::number("Number", "1", false)};
          return s;
        }
        if (a.has(std::to_string(i))) continue;
        InputSpec s = in[i];
        s.key = std::to_string(i);
        return s;
      }
      return std::nullopt;
    };
    add(r, std::move(d));
  }
  InputSpec flipIt = choice("Flip", {"Yes", "No"}, "No");
  flipIt.options = {OptionSpec::toggle("ReverseU", false, false), OptionSpec::toggle("ReverseV", false, false), OptionSpec::toggle("SwapUV", false, false)};
  add(r, {"Dir", {}, "Show which way curves run and which way surfaces face, and flip them; ReverseU, ReverseV and SwapUV turn a surface's directions",
          "Analyze", Persona::All, {objs("Curves or surfaces"), flipIt},
          [](CommandContext& c) {
            bool flip = c.text(1) == "Yes";
            const bool ru = c.a().on("ReverseU"), rv = c.a().on("ReverseV"), swap = c.a().on("SwapUV");
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              if ((ru || rv || swap) && o->kind() == GeomKind::Surface && !o->block) {
                c.doc().replaceShape(id, nurbs::redirect(o->shape, ru, rv, swap), {});
                c.created.push_back(id);
                c.print("#" + std::to_string(id) + ": surface directions changed");
                o = c.doc().get(id);
                if (!flip) continue;
              }
              if (o->kind() == GeomKind::Curve) {
                TopoDS_Shape s = flip ? mdl::reverseCurve(o->shape) : o->shape.get();
                Vec3 a, b, ta, tb;
                mdl::curveEnds(s, a, b, ta, tb);
                if (flip) {
                  c.doc().replaceShape(id, s, {});
                  c.created.push_back(id);
                }
                c.print("#" + std::to_string(id) + " runs from " + fmt(a.x) + "," + fmt(a.y) + "," + fmt(a.z) + " to " +
                        fmt(b.x) + "," + fmt(b.y) + "," + fmt(b.z) + (flip ? " (flipped)" : ""));
              } else if (o->kind() == GeomKind::Mesh) {
                c.print("#" + std::to_string(id) + ": Dir does not show meshes; Flip turns a mesh's faces the other way");
              } else if (o->block) {
                c.print("#" + std::to_string(id) + ": Dir does not work on a block; BlockEdit or Explode it first");
              } else if (o->kind() == GeomKind::Surface || o->kind() == GeomKind::PolySurface) {
                if (flip) {
                  c.doc().replaceShape(id, o->shape.Reversed(), o->names);
                  c.created.push_back(id);
                  c.print("#" + std::to_string(id) + ": surface normals flipped");
                } else {
                  c.print("#" + std::to_string(id) + ": use Flip Yes to turn its normals round");
                }
              } else if (o->kind() == GeomKind::Solid) {
                c.print("#" + std::to_string(id) + " is closed: its normals always point outwards");
              }
            }
          }});
  add(r, {"MatchCrvDir", {}, "Make curves run the same way as a reference curve", "Curves", Persona::All,
          {obj1("Reference curve", isCurve), objs("Curves to change", isCurve)},
          [](CommandContext& c) {
            auto ref = c.doc().get(c.object(0))->shape;
            int n = 0;
            for (auto id : c.objects(1)) {
              if (id == c.object(0)) continue;
              auto o = c.doc().get(id);
              if (!mdl::sameDirection(o->shape, ref)) {
                c.doc().replaceShape(id, mdl::reverseCurve(o->shape), {});
                c.created.push_back(id);
                ++n;
              }
            }
            c.print(std::to_string(n) + " curve" + (n == 1 ? "" : "s") + " reversed");
          }});

  // ---------------------------------------------------------------- transforms
  {
    CommandDef d{"Angle", {}, "Measure the angle between two lines given by points, or two straight curves or edges (TwoObjects=Yes)", "Analyze", Persona::All,
                 {pt("Start of first line"), pt("End of first line"), pt("Start of second line"), pt("End of second line")},
                 [](CommandContext& c) {
                   Vec3 a, b;
                   if (c.a().on("TwoObjects")) {
                     auto along = [&](const char* key) {
                       Vec3 p, q, s, t;
                       mdl::curveEnds(shapeOfRef(c.doc(), c.a().object(key)), p, q, s, t);
                       return q - p;
                     };
                     a = along("one"), b = along("two");
                   } else
                     a = c.point(1) - c.point(0), b = c.point(3) - c.point(2);
                   if (a.length() < 1e-12 || b.length() < 1e-12) throw GeometryError("each line needs two different points");
                   double ang = std::atan2(a.cross(b).length(), a.dot(b)) * 180.0 / kPi;
                   c.resultMessage = "Angle = " + fmt(ang, 4) + " degrees (" + fmt(180 - ang, 4) + " the other way)";
                 },
                 false};
    d.next = [inputs = d.inputs](const Answers& a) -> std::optional<InputSpec> {
      if (a.on("TwoObjects")) {
        for (auto [key, prompt] : {std::pair{"one", "First line or straight edge"}, {"two", "Second line or straight edge"}})
          if (!a.has(key)) {
            InputSpec s = obj1(prompt, isCurve);
            s.key = key, s.acceptEdges = true;
            return s;
          }
        return std::nullopt;
      }
      for (std::size_t i = 0; i < inputs.size(); ++i) {
        const std::string key = std::to_string(i);
        if (a.has(key)) continue;
        InputSpec s = inputs[i];
        s.key = key;
        if (i == 0) s.options = {OptionSpec::toggle("TwoObjects", false, false)};
        return s;
      }
      return std::nullopt;
    };
    add(r, std::move(d));
  }

  // ---------------------------------------------------------------- solids
  add(r, {"CreateSolid", {}, "Make closed solids from surfaces that meet or cross and enclose a space", "Solids",
          Persona::Model, {objs("Surfaces and polysurfaces", isSurfaceLike), choice("Delete input", {"Yes", "No"}, "Yes")},
          [](CommandContext& c) {
            std::vector<TopoDS_Shape> in;
            for (auto id : c.objects(0)) in.push_back(c.doc().get(id)->shape);
            auto solids = mdl::createSolid(in);
            for (auto& s : solids) c.addResult(freshShape(s, "createsolid"));
            if (c.text(1) == "Yes")
              for (auto id : c.objects(0)) c.doc().remove(id);
            c.print(std::to_string(solids.size()) + " solid" + (solids.size() == 1 ? "" : "s") + " made");
          }});
  add(r, {"Boolean2Objects", {}, "Boolean of two objects, choosing which result to keep", "Solids", Persona::Model,
          {obj1("First object", hasFaces), obj1("Second object", hasFaces),
           choice("Result", {"Union", "FirstMinusSecond", "SecondMinusFirst", "Intersection", "InverseIntersection"}, "Union")},
          [](CommandContext& c) {
            NamedShape a = named(c.doc(), c.object(0)), b = named(c.doc(), c.object(1));
            std::string m = c.text(2);
            if (m == "InverseIntersection") {   // what is in one but not in both
              if (geom::sameExtent(a.shape, geom::booleanDifference(a, {b}).shape)) throw GeometryError("the objects do not overlap, so nothing was changed");
              for (const NamedShape& part : {geom::booleanDifference(a, {b}), geom::booleanDifference(b, {a})})
                if (TopExp_Explorer(part.shape, TopAbs_FACE).More()) c.addResult(part);
              c.doc().remove(c.object(0));
              c.doc().remove(c.object(1));
              return;
            }
            NamedShape res = m == "Union"              ? geom::booleanUnion({a, b})
                             : m == "FirstMinusSecond" ? geom::booleanDifference(a, {b})
                             : m == "SecondMinusFirst" ? geom::booleanDifference(b, {a})
                                                       : geom::booleanIntersection(a, b);
            if (m == "FirstMinusSecond" || m == "SecondMinusFirst") {
              if (geom::sameExtent(m == "FirstMinusSecond" ? a.shape : b.shape, res.shape)) throw GeometryError("the objects do not overlap, so nothing was changed");
            }
            c.addResult(res);
            c.doc().remove(c.object(0));
            c.doc().remove(c.object(1));
          }});
  // Where the cut does not go all the way round: the loose ends of the lines in which the objects meet.
  auto whereItStops = [](const TopoDS_Shape& solid, const std::vector<TopoDS_Shape>& tools) {
    std::string out;
    try {
      std::vector<Vec3> ends;
      for (auto& tool : tools)
        for (auto& line : srf::intersect({solid, tool})) {
          Vec3 a, b, ta, tb;
          mdl::curveEnds(line, a, b, ta, tb);
          if ((a - b).length() > 1e-4) ends.push_back(a), ends.push_back(b);
        }
      int shown = 0;
      for (std::size_t i = 0; i < ends.size() && shown < 3; ++i) {
        int near = 0;
        for (auto& q : ends) near += (q - ends[i]).length() < 1e-3 ? 1 : 0;
        if (near > 1) continue;
        char at[96];
        std::snprintf(at, sizeof at, "%s (%.4g, %.4g, %.4g)", shown ? " and" : ". The cut stops at", ends[i].x, ends[i].y, ends[i].z);
        out += at, ++shown;
      }
      if (ends.empty()) out = ". The objects do not cross";
    } catch (const std::exception&) {  // where it stops cannot be said
    }
    return out;
  };
  add(r, {"BooleanSplit", {}, "Split solids into the parts inside and outside other objects", "Solids", Persona::Model,
          {objs("Solids to split", hasFaces), objs("Cutting objects", hasFaces), choice("Delete cutting objects", {"No", "Yes"}, "No")},
          [whereItStops](CommandContext& c) {
            std::vector<TopoDS_Shape> tools;
            for (auto id : c.objects(1)) tools.push_back(c.doc().get(id)->shape);
            int missed = 0;
            std::string why;
            for (auto id : c.objects(0)) {
              std::vector<TopoDS_Shape> keep;
              try {
                keep = mdl::booleanSplit(c.doc().get(id)->shape, tools);
              } catch (const GeometryError& e) {  // the others may still be crossed
                ++missed, why = e.what();
                why += whereItStops(c.doc().get(id)->shape, tools);
                continue;
              }
              auto src = c.doc().get(id);
              for (std::size_t i = 0; i < keep.size(); ++i) {
                Object o = *src;
                o.shape = keep[i];
                o.names = nameFresh(keep[i], nextTag("bsplit"));
                if (i == 0) {
                  c.doc().replace(id, o);
                  c.created.push_back(id);
                } else {
                  o.id = kNoObject;
                  c.created.push_back(c.doc().add(o));
                }
              }
            }
            if (c.created.empty()) throw GeometryError(why);  // nothing is changed
            if (missed) c.print(std::to_string(missed) + (missed == 1 ? " object was left as it is: " : " objects were left as they are: ") + why);
            if (c.text(2) == "Yes")
              for (auto id : c.objects(1)) c.doc().remove(id);
          }});
  {
    CommandDef d;
    d.name = "CurveBoolean", d.group = "Curves", d.persona = Persona::All;
    d.help = "Click the areas between crossing flat curves and their outlines are drawn; the curves stay unless DeleteInput says otherwise";
    d.inputs = {objs("Curves", isCurve), pts("Click inside a region to take or leave it", 1)};
    auto options = [] {
      return std::vector<OptionSpec>{OptionSpec::action("AllRegions"), OptionSpec::toggle("CombineRegions", true),
                                     OptionSpec::list("DeleteInput", {"None", "All", "Used"}, "None"),
                                     OptionSpec::list("Output", {"Curves", "Surfaces"}, "Curves"), OptionSpec::toggle("SimplifyCurves", false)};
    };
    d.next = [options](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("obj")) {
        auto s = objs("Curves", isCurve);
        s.key = "obj";
        return s;
      }
      if (a.has("picks") || a.on("AllRegions")) return std::nullopt;
      auto s = pts("Click inside a region to take or leave it", 1);
      s.key = "picks", s.rubberBand = false;
      s.options = options();
      return s;
    };
    auto make = [](CommandContext& c, const std::vector<Vec3>& picks, std::vector<bool>* used) {
      auto a = c.a();
      std::vector<TopoDS_Shape> curves;
      for (auto id : a.objects("obj")) curves.push_back(c.doc().get(id)->shape);
      return mdl::curveBoolean(curves, picks, a.opt("CombineRegions") != "No", c.cplane(), a.on("AllRegions"), used);
    };
    d.run = [make](CommandContext& c) {
      auto a = c.a();
      auto out = make(c, a.has("picks") ? a.points("picks") : std::vector<Vec3>{}, nullptr);
      const std::string take = a.opt("DeleteInput");
      const auto ids = a.objects("obj");
      std::vector<std::optional<std::vector<TopoDS_Shape>>> left(ids.size());
      if (take == "Used") {  // worked out before anything changes
        std::vector<TopoDS_Shape> curves;
        for (auto id : ids) curves.push_back(c.doc().get(id)->shape);
        left = mdl::curveLeftovers(curves, out);
      }
      if (a.opt("Output") == "Surfaces")
        for (auto& face : geom::planarRegions(out)) c.addResult(freshShape(face, "crvbool"));
      else
        for (auto& w : out)
          c.addResult(freshShape(a.on("SimplifyCurves") ? simplifiedCurve(w, c.doc().state().absoluteTolerance) : w, "crvbool"));
      for (std::size_t i = 0; i < ids.size(); ++i) {
        if (take == "All" || (left[i] && left[i]->empty())) {
          c.doc().remove(ids[i]);
        } else if (left[i]) {  // only the part that became the result goes
          Object o = *c.doc().get(ids[i]);
          o.history.reset(), o.names = {};
          o.shape = left[i]->front();
          c.doc().replace(ids[i], o);
          for (std::size_t k = 1; k < left[i]->size(); ++k) {
            o.id = kNoObject, o.shape = (*left[i])[k];
            c.doc().add(o);
          }
        }
      }
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (!a.has("obj")) return;
      // The regions taken so far; the cursor's point counts as the next click.
      const auto picks = a.has("picks") ? a.points("picks") : a.points("pending");
      if (picks.empty()) return;
      try {
        for (auto& w : make(c, picks, nullptr)) out.shapes.push_back(w);
      } catch (const std::exception&) {  // the cursor is outside every region
      }
    };
    add(r, std::move(d));
  }
  {
    InputSpec face = objs("Face to move", notEmpty, 1, false);
    face.acceptFaces = true, face.fresh = true;
    InputSpec distance = num("Distance (negative: inwards)", "5");
    distance.alongFace = 0;
    distance.options = {OptionSpec::action("Points")};
    face.options = {OptionSpec::toggle("Several", false, false)};
    // The distance typed, or how far one picked point is from another, square to the face.
    auto moved = [](CommandContext& c, const Object& o, const TopoDS_Shape& face) {
      const Answers a = c.a();
      double d;
      if (a.on("Points")) {
        double u0, u1, v0, v1;
        BRepTools::UVBounds(TopoDS::Face(face), u0, u1, v0, v1);
        BRepGProp_Face at(TopoDS::Face(face));
        gp_Pnt p;
        gp_Vec n;
        at.Normal((u0 + u1) / 2, (v0 + v1) / 2, p, n);
        if (n.Magnitude() < 1e-12) throw GeometryError("that face has no direction to move along");
        n.Normalize();
        d = (a.point("to") - a.point("from")).dot(Vec3{n.X(), n.Y(), n.Z()});
        if (std::abs(d) < 1e-9) throw GeometryError("the two points are no distance apart square to the face");
      } else
        d = c.number(1);
      return std::pair{mdl::moveFace(o.shape, face, d), d};
    };
    CommandDef mf{"MoveFace", {}, "Move a face of a solid along its normal (a distance, or from and to Points); the faces around it follow",
                  "Solids", Persona::Model, {face, distance}, [moved](CommandContext& c) {
                    ObjectId ref = c.object(0);
                    if (!isFaceRef(ref)) throw GeometryError("pick a face (click it, or type #object.fN)");
                    if (c.objects(0).size() > 1) {   // each face along its own normal, by the same distance
                      // A face is found again, after the ones before it have moved, by its middle and normal.
                      auto middle = [](const TopoDS_Shape& f) {
                        double u0, u1, v0, v1;
                        BRepTools::UVBounds(TopoDS::Face(f), u0, u1, v0, v1);
                        BRepGProp_Face at(TopoDS::Face(f));
                        gp_Pnt p;
                        gp_Vec n;
                        at.Normal((u0 + u1) / 2, (v0 + v1) / 2, p, n);
                        return std::pair{p, n.Magnitude() > 1e-12 ? n.Normalized() : n};
                      };
                      std::map<ObjectId, std::vector<std::pair<gp_Pnt, gp_Vec>>> faces;
                      for (auto one : c.objects(0)) {
                        if (!isFaceRef(one)) throw GeometryError("pick faces (click them, or type #object.fN)");
                        faces[refObject(one)].push_back(middle(shapeOfRef(c.doc(), one)));
                      }
                      for (auto& [id, list] : faces) {
                        Object o = *c.doc().get(id);
                        for (auto& [p, n] : list) {
                          TopoDS_Shape found;
                          double best = 1e300;
                          for (TopExp_Explorer f(o.shape, TopAbs_FACE); f.More(); f.Next()) {
                            if (middle(f.Current()).second.Dot(n) < 0.999) continue;
                            BRepExtrema_DistShapeShape d(BRepBuilderAPI_MakeVertex(p), f.Current());
                            if (d.IsDone() && d.Value() < best) best = d.Value(), found = f.Current();
                          }
                          if (found.IsNull()) throw GeometryError("one of the faces was lost when another moved; move them one at a time");
                          const Object before = o;
                          const auto [shape, by] = moved(c, o, found);
                          o.shape = shape;
                          o.names = namesAfterMove(before, o.shape, found, by);
                        }
                        c.doc().replace(id, o);
                        c.created.push_back(id);
                      }
                      return;
                    }
                    ObjectId id = refObject(ref);
                    Object o = *c.doc().get(id);
                    const Object before = o;
                    const TopoDS_Shape picked = shapeOfRef(c.doc(), ref);
                    const auto [shape, d] = moved(c, o, picked);
                    o.shape = shape;
                    o.names = namesAfterMove(before, o.shape, picked, d);
                    c.doc().replace(id, o);
                    c.created.push_back(id);
                  }};
    mf.next = [face, distance](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("0")) {
        InputSpec s = face;
        s.key = "0";
        if (a.on("Several")) s.repeat = true, s.prompt = "Faces to move";
        return s;
      }
      if (a.on("Points")) {
        auto point = [](const char* prompt, const char* key) { InputSpec s = pt(prompt); s.key = key; return s; };
        if (!a.has("from")) return point("Point to move from", "from");
        if (!a.has("to")) return point("Point to move to", "to");
        return std::nullopt;
      }
      if (a.has("1")) return std::nullopt;
      InputSpec s = distance;
      s.key = "1";
      return s;
    };
    mf.preview = [moved](CommandContext& c, CommandPreview& out) {
      const ObjectId ref = c.object(0);
      if (!isFaceRef(ref)) return;
      out.shapes.push_back(moved(c, *c.doc().get(refObject(ref)), shapeOfRef(c.doc(), ref)).first);
    };
    add(r, std::move(mf));
    InputSpec edges = objs("Edges to blend", notEmpty, 1, true);
    edges.acceptEdges = true;
    add(r, {"BlendEdge", {}, "Round edges with a curvature-continuous blend (smoother than FilletEdge)", "Solids",
            Persona::Model, {edges, num("Radius", "2")},
            [](CommandContext& c) {
              std::map<ObjectId, std::vector<TopoDS_Shape>> byObject;
              for (auto ref : c.objects(0)) {
                if (!isEdgeRef(ref)) throw GeometryError("pick edges (click them, or type #object.eN)");
                byObject[refObject(ref)].push_back(shapeOfRef(c.doc(), ref));
              }
              for (auto& [id, es] : byObject) {
                Object o = *c.doc().get(id);
                int smooth = 0, total = 0;
                o.shape = mdl::blendEdge(o.shape, es, c.number(1), &smooth, &total);
                o.names = nameFresh(o.shape, nextTag("blendedge"));
                c.doc().replace(id, o);
                c.created.push_back(id);
                if (smooth < total)
                  c.print(std::to_string(total - smooth) + " of " + std::to_string(total) +
                          " blends stayed round: they meet other blends or curved end faces");
              }
            }});
  }
}

}  // namespace ak
