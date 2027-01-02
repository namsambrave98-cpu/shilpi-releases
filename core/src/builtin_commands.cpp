// The built-in command set. Names follow the habits of NURBS modellers people
// already know (Box, ExtrudeCrv, BooleanDifference, FilletEdge ...) because
// typed commands are muscle memory; the implementation is Akriti's own.
#include <akriti/steel/commands.hpp>
#include <TopLoc_Location.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_MapOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopExp.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepTools.hxx>
#include <GProp_GProps.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <gp_Pln.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <gp_Ax2.hxx>
#include <TopoDS_Compound.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Builder.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRep_Tool.hxx>
#include <TopoDS_Iterator.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <TopTools_HSequenceOfShape.hxx>
#include <akriti/commands.hpp>
#include <akriti/mesh.hpp>
#include <akriti/modelling.hpp>
#include <akriti/subd.hpp>
#include <akriti/clipping.hpp>
#include <akriti/bim.hpp>
#include <akriti/annotation.hpp>
#include <akriti/drafting.hpp>
#include <akriti/nurbs.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/later.hpp>
#include <akriti/sheets.hpp>
#include <akriti/surfaces.hpp>
#include <akriti/materials.hpp>

#include "command_helpers.hpp"
#include "curve_chain.hpp"
#include "xform.hpp"
#include "occt_util.hpp"

#include <filesystem>
#include <Geom_Line.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>
#include <gp_Trsf.hxx>

#include <BRepAdaptor_Curve.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <cmath>
#include <iomanip>
#include <cstdio>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <sstream>

namespace ak {

using namespace cmdutil;


// A mesh cuts as the flat faces it is made of.
static TopoDS_Shape cutterShape(const Object& o) {
  const TopoDS_Shape shape = subd::smoothShape(o);   // a flat look is only a look
  auto m = mesh::of(shape);
  return m ? mesh::toBrep(*m, true) : shape;
}

// Closed curves as they are; open ones joined end to end into outlines.
static std::vector<TopoDS_Shape> closedOutlines(const std::vector<TopoDS_Shape>& curves, double tol) {
  std::vector<TopoDS_Shape> out, open;
  for (auto& s : curves) (Chain(s).closed(1e-6) ? out : open).push_back(s);
  if (open.empty()) return out;
  const TopoDS_Shape joined = geom::joinCurves(open, tol).shape;
  std::vector<TopoDS_Shape> loops;
  if (joined.ShapeType() == TopAbs_COMPOUND)
    for (TopoDS_Iterator it(joined); it.More(); it.Next()) loops.push_back(it.Value());
  else loops.push_back(joined);
  for (auto& w : loops) {
    if (!Chain(w).closed(tol)) throw GeometryError("the curves leave a gap: each must be closed, or meet the next one end to end");
    out.push_back(w);
  }
  return out;
}

namespace {
// Each separate loop or run of a section as a curve of its own.
std::vector<TopoDS_Shape> loopsOf(const TopoDS_Shape& s) {
  Handle(TopTools_HSequenceOfShape) edges = new TopTools_HSequenceOfShape, wires;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) edges->Append(e.Current());
  if (edges->IsEmpty()) return {s};
  ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1e-6, false, wires);
  std::vector<TopoDS_Shape> out;
  for (int i = 1; i <= wires->Length(); ++i) {
    TopExp_Explorer e(wires->Value(i), TopAbs_EDGE);
    const TopoDS_Shape first = e.Current();
    e.Next();
    out.push_back(e.More() ? wires->Value(i) : first);
  }
  return out;
}

// Sections of every object the plane reaches; it fails only when it reaches none.
// A new object with the properties of `src`.
void addBeside(CommandContext& c, const Object& src, const TopoDS_Shape& s, const std::string& tag) {
  Object o = src;
  o.id = kNoObject, o.shape = s, o.names = nameFresh(s, nextTag(tag)), o.history.reset(), o.mapping.reset(), o.faceMaterials.clear();
  c.created.push_back(c.doc().add(std::move(o)));
}

void sectionAll(CommandContext& c, const Plane& p, double only = 0) {   // `only`: no further than this along the plane's x
  int missed = 0;
  std::string why;
  for (auto id : c.objects(0)) {
    try {
      if (const auto o = c.doc().get(id); o && o->kind() == GeomKind::Curve) {   // a curve is only crossed at points
        const Vec3 n = p.normal();
        BRepAlgoAPI_Section cut(o->shape, BRepBuilderAPI_MakeFace(gp_Pln(occ::P(p.origin), gp_Dir(n.x, n.y, n.z))).Face(), true);
        int found = 0;
        if (cut.IsDone())
          for (TopExp_Explorer v(cut.Shape(), TopAbs_VERTEX); v.More(); v.Next()) {
            const Vec3 at = occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(v.Current())));
            if (only > 0 && ((at - p.origin).dot(p.xAxis) < -1e-7 || (at - p.origin).dot(p.xAxis) > only + 1e-7)) continue;
            c.addResult(geom::point(at));
            ++found;
          }
        if (!found) ++missed, why = "the plane does not cross the curve";
        continue;
      }
      for (auto& loop : loopsOf(geom::section(c.doc().get(id)->shape, p).shape)) {
        if (only <= 0) {
          c.addResult({loop, {}});
          continue;
        }
        const double far = 2 * (geom::boundingBox(c.doc().get(id)->shape).diagonal() + (geom::boundingBox(c.doc().get(id)->shape).center() - p.origin).length()) + 1;
        const Vec3 up = p.yAxis, out = p.xAxis.cross(p.yAxis);
        const gp_Ax2 at(occ::P(p.origin - up * far - out * far), occ::D(out), occ::D(p.xAxis));
        BRepAlgoAPI_Common in(loop, BRepPrimAPI_MakeBox(gp_Ax2(at), only, 2 * far, 2 * far).Shape());
        if (in.IsDone())
          for (auto& part : loopsOf(in.Shape())) c.addResult({part, {}});
      }
    } catch (const GeometryError& e) {
      ++missed, why = e.what();
    }
  }
  if (c.created.empty()) throw GeometryError(why.empty() ? "the plane does not cut the objects" : why);
  if (missed) c.print(std::to_string(missed) + (missed == 1 ? " object is" : " objects are") + " not reached by the plane");
}

// A solid pipe with its two flat ends taken off and a half ball sewn on each. Joining whole balls by a
// boolean can fail where the rail bends tightly near an end; this has nothing to intersect.
std::optional<NamedShape> domedPipe(const NamedShape& pipe, const std::vector<std::pair<Vec3, double>>& ends) {
  BRepBuilderAPI_Sewing sew(1e-5);
  std::vector<bool> done(ends.size(), false);
  for (TopExp_Explorer f(pipe.shape, TopAbs_FACE); f.More(); f.Next()) {
    const TopoDS_Face face = TopoDS::Face(f.Current());
    BRepAdaptor_Surface surf(face);
    std::size_t at = ends.size();
    if (surf.GetType() == GeomAbs_Plane) {
      GProp_GProps g;
      BRepGProp::SurfaceProperties(face, g);
      for (std::size_t i = 0; i < ends.size(); ++i)
        if (!done[i] && (occ::toVec(g.CentreOfMass()) - ends[i].first).length() < 0.01 * ends[i].second) at = i;
    }
    if (at == ends.size()) {
      sew.Add(face);
      continue;
    }
    // The dome points away from the pipe, and starts where the end circle starts so the two meet.
    const gp_Pln plane = surf.Plane();
    Vec3 out = occ::toVec(plane.Axis().Direction());
    if (!plane.Position().Direct()) out = -out;
    if (face.Orientation() == TopAbs_REVERSED) out = -out;
    TopExp_Explorer v(face, TopAbs_VERTEX);
    if (!v.More()) return std::nullopt;
    const Vec3 x = occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(v.Current()))) - ends[at].first;
    if (x.length() < 1e-9 || out.length() < 1e-9) return std::nullopt;
    const gp_Ax2 frame(occ::P(ends[at].first), gp_Dir(out.x, out.y, out.z), gp_Dir(x.x, x.y, x.z));
    BRepPrimAPI_MakeSphere half(frame, ends[at].second, 0.0, M_PI / 2);
    for (TopExp_Explorer d(half.Shape(), TopAbs_FACE); d.More(); d.Next())
      if (BRepAdaptor_Surface(TopoDS::Face(d.Current())).GetType() == GeomAbs_Sphere) sew.Add(d.Current());
    done[at] = true;
  }
  if (std::find(done.begin(), done.end(), false) != done.end()) return std::nullopt;
  sew.Perform();
  TopExp_Explorer shell(sew.SewedShape(), TopAbs_SHELL);
  if (!shell.More() || sew.NbFreeEdges() > 0) return std::nullopt;
  TopoDS_Solid solid = BRepBuilderAPI_MakeSolid(TopoDS::Shell(shell.Current())).Solid();
  GProp_GProps v;
  BRepGProp::VolumeProperties(solid, v);
  if (v.Mass() < 0) solid.Reverse();
  if (!BRepCheck_Analyzer(solid).IsValid()) return std::nullopt;
  const TopoDS_Shape result = solid;
  return NamedShape{result, nameFresh(result, nextTag("pipe"))};
}
}  // namespace

// Whether there is a volume inside: a solid, a closed mesh, or faces with no open edge.
static bool enclosesVolume(const TopoDS_Shape& s) {
  if (auto m = mesh::of(s)) return mesh::closed(*m);
  if (TopExp_Explorer(s, TopAbs_SOLID).More()) return true;
  TopTools_MapOfShape once;
  bool any = false;
  for (TopExp_Explorer f(s, TopAbs_FACE); f.More(); f.Next())
    for (TopExp_Explorer e(f.Current(), TopAbs_EDGE); e.More(); e.Next()) {
      if (BRep_Tool::Degenerated(TopoDS::Edge(e.Current()))) continue;
      any = true;
      if (!once.Remove(e.Current())) once.Add(e.Current());
    }
  return any && once.IsEmpty();
}

// The cutters as they are seen looking along `n`: each swept far both ways, so that it cuts what only appears to cross it.
static std::vector<TopoDS_Shape> seenAlong(const std::vector<TopoDS_Shape>& cutters, const TopoDS_Shape& curve, const Vec3& n) {
  std::vector<TopoDS_Shape> out;
  for (auto& t : cutters) {
    TopExp_Explorer face(t, TopAbs_FACE);
    if (face.More()) {
      out.push_back(t);
      continue;
    }
    BBox b = geom::boundingBox(curve);
    b.add(geom::boundingBox(t));
    const double far = b.diagonal() * 2 + 1;
    gp_Trsf down;
    down.SetTranslation(occ::V(n * -far));
    out.push_back(BRepPrimAPI_MakePrism(BRepBuilderAPI_Transform(t, down, true).Shape(), occ::V(n * (2 * far))).Shape());
  }
  return out;
}

namespace {
// DeleteInput and OutputLayer for commands that make new objects from others and did not offer them: the
// same two options, offered at the first prompt, and carried out once the command has run.
void addOutputOptions(CommandRegistry& r) {
  struct Wants {
    const char* name;
    bool remove, layer, group = false;
  };
  for (const Wants& w : {Wants{"Convert", false, true}, {"CurveThroughPolyline", true, true}, {"CurveThroughPt", true, true}, {"FitCrv", true, true},
                         {"DupEdge", false, true, true}, {"DupBorder", false, true, true}, {"DupFaceBorder", false, true}, {"Intersect", false, true, true},
                         {"IntersectTwoSets", false, true}, {"Contour", false, true, true}, {"Section", false, true, true}, {"TweenCurves", false, true},
                         {"ExtrudeCrvToPoint", true, false}, {"ExtrudeSrfToPoint", true, false}, {"ExtractIsocurve", false, true}, {"CSec", false, true}, {"ExtractSrf", false, true},
                         {"Rebuild", false, true}, {"RebuildUV", false, true}, {"FitSrf", false, true}}) {
    const CommandDef* found = r.find(w.name);
    if (!found || found->inputs.empty() || found->inputs[0].kind != InputKind::Objects) continue;
    CommandDef d = *found;
    std::vector<OptionSpec> more;
    if (w.remove) more.push_back(OptionSpec::toggle("DeleteInput", false, false));
    if (w.layer) more.push_back(OptionSpec::list("OutputLayer", {"Current", "Input"}, "Current"));
    if (w.group) more.push_back(OptionSpec::toggle("GroupOutput", false, false));
    for (const auto& o : more)
      if (std::none_of(d.inputs[0].options.begin(), d.inputs[0].options.end(), [&](const OptionSpec& x) { return x.name == o.name; })) d.inputs[0].options.push_back(o);
    if (d.next)
      d.next = [next = d.next, more](const Answers& a) -> std::optional<InputSpec> {
        auto in = next(a);
        if (in && a.doc.state().objects.size() && in->kind == InputKind::Objects)
          for (const auto& o : more)
            if (std::none_of(in->options.begin(), in->options.end(), [&](const OptionSpec& x) { return x.name == o.name; })) in->options.push_back(o);
        return in;
      };
    d.run = [run = d.run, inputs = d.inputs](CommandContext& c) {
      const Answers a = c.a();
      const bool drop = a.on("DeleteInput"), keepLayer = a.opt("OutputLayer") == "Input";
      std::vector<ObjectId> from;
      if (drop || keepLayer)
        for (std::size_t i = 0; i < inputs.size(); ++i)
          if (inputs[i].kind == InputKind::Objects && c.has(i))
            for (auto id : c.objects(i)) from.push_back(refObject(id));
      std::optional<LayerId> layer;
      if (keepLayer && !from.empty())
        if (const auto o = c.doc().get(from.front())) layer = o->layer;
      const std::size_t before = c.created.size();
      run(c);
      const std::set<ObjectId> made(c.created.begin() + std::ptrdiff_t(before), c.created.end());
      if (a.on("GroupOutput") && made.size() > 1) {
        std::set<std::string> used;
        for (auto& [oid, o] : c.doc().state().objects) used.insert(o->groups.begin(), o->groups.end());
        std::string g;
        for (int i = 1; g.empty() || used.count(g); ++i) g = "Group" + std::to_string(i);
        for (auto id : made)
          if (const auto o = c.doc().get(id)) {
            Object in = *o;
            in.groups.push_back(g);
            c.doc().replace(id, in);
          }
      }
      if (layer)
        for (auto id : made)
          if (const auto o = c.doc().get(id)) {
            Object moved = *o;
            moved.layer = *layer;
            c.doc().replace(id, moved);
          }
      if (drop && !made.empty())
        for (auto id : from)
          if (!made.count(id) && c.doc().get(id)) c.doc().remove(id);
    };
    r.add(std::move(d));
  }
}
}  // namespace

void registerBuiltinCommands(CommandRegistry& r) {
  // ---------------------------------------------------------------- curves
  add(r, {"Point", {"Pt"}, "Place a point object", "Curves", Persona::All, {pt("Location of point")},
          [](CommandContext& c) { c.addResult(geom::point(c.point(0))); }});
  {
    CommandDef d;
    d.name = "Polyline", d.aliases = {"PL", "Pline"}, d.group = "Curves", d.persona = Persona::All;
    d.help = "Connected straight segments: Close, Undo, PersistentClose";
    polylineFlow(d, "Next point of polyline");
    d.next = [base = d.next](const Answers& a) {
      auto s = base(a);
      if (s) s->options.insert(s->options.begin(), OptionSpec::toggle("PersistentClose", false));
      return s;
    };
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      std::vector<Vec3> p;
      for (const Vec3& q : a.points("pts"))  // a second click in the same place adds nothing
        if (p.empty() || (q - p.back()).length() > 1e-9) p.push_back(q);
      bool closed = a.on("Close") || a.on("Closed") || a.on("PersistentClose");
      if (p.size() >= 3 && (p.front() - p.back()).length() < 1e-9) {
        p.pop_back();
        closed = true;
      }
      if (p.size() < 2) throw GeometryError("pick at least two different points");
      c.addResult(geom::polyline(p, closed && p.size() >= 3));
    };
    add(r, std::move(d));
  }
  {
    CommandDef d;
    d.name = "Circle", d.aliases = {"C"}, d.group = "Curves", d.persona = Persona::All;
    d.help = "Circle by centre and radius (Diameter, Circumference, Area, Orientation), by 2Point, 3Point, Vertical, "
             "AroundCurve, FitPoints or Tangent (to two curves and a radius, or to three)";
    d.inputs = {pt("Centre of circle"), num("Radius")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      auto point = [](const char* prompt, const char* key) { auto s = pt(prompt); s.key = key; return s; };
      auto onCurve = [&](const char* prompt, const char* key) {
        auto s = point(prompt, key);
        s.onPick = [](const Object& o) { return o.kind() == GeomKind::Curve; };
        s.rubberBand = false;
        return s;
      };
      if (a.on("2Point")) {
        if (!a.has("p1")) return point("Start of diameter", "p1");
        if (!a.has("p2")) return point("End of diameter", "p2");
        return std::nullopt;
      }
      if (a.on("3Point")) {
        if (!a.has("p1")) return point("First point on the circle", "p1");
        if (!a.has("p2")) return point("Second point on the circle", "p2");
        if (!a.has("p3")) return point("Third point on the circle", "p3");
        return std::nullopt;
      }
      if (a.on("FitPoints")) {
        if (a.has("pts")) return std::nullopt;
        InputSpec s = objs("Points to fit the circle to", [](const Object& o) { return o.kind() == GeomKind::Point && !o.annotation; }, 3);
        s.key = "pts";
        return s;
      }
      if (a.on("Tangent")) {
        if (!a.has("t1")) return onCurve("First curve to touch", "t1");
        if (!a.has("t2")) return onCurve("Second curve to touch", "t2");
        if (a.has("t3")) return std::nullopt;
        auto s = onCurve("Radius, or a third curve to touch", "t3");
        s.orNumber = true;
        return s;
      }
      if (!a.has("centre")) {
        auto s = a.on("AroundCurve") ? onCurve("Centre of circle, on a curve", "centre") : point("Centre of circle", "centre");
        if (!a.on("AroundCurve") && !a.on("Vertical"))
          s.options = {OptionSpec::action("2Point"), OptionSpec::action("3Point"), OptionSpec::action("Vertical"),
                       OptionSpec::action("AroundCurve"), OptionSpec::action("FitPoints"), OptionSpec::action("Tangent")};
        return s;
      }
      if (a.on("Orientation") && !a.has("face")) {
        auto s = point("A point the circle faces", "face");
        s.from = a.point("centre");
        return s;
      }
      if (a.has("r")) return std::nullopt;
      const bool across = a.on("Diameter"), round = a.on("Circumference"), area = a.on("Area");
      auto s = num(across ? "Diameter" : round ? "Circumference" : area ? "Area" : "Radius");
      s.key = "r";
      s.clickScale = across ? 2 : round ? 2 * 3.14159265358979323846 : 1;
      if (a.on("Vertical")) s = point("Radius: a point, or type it", "r"), s.orNumber = true;
      if (!across && !round && !area) {
        s.options = {OptionSpec::action("Diameter"), OptionSpec::action("Circumference"), OptionSpec::action("Area")};
        if (!a.on("Vertical") && !a.on("AroundCurve") && !a.on("Orientation")) s.options.push_back(OptionSpec::action("Orientation"));
      }
      return s;
    };
    auto make = [](CommandContext& c) -> NamedShape {
      auto a = c.a();
      const Vec3 up = c.cplane().normal();
      if (a.on("2Point")) {
        const Vec3 p = a.point("p1"), q = a.point("p2"), along = q - p;
        Vec3 n = up;
        if (along.length() > 1e-9) n -= along.normalized() * n.dot(along.normalized());
        if (n.length() < 1e-6) n = c.cplane().xAxis;
        const Vec3 x = along.length() > 1e-9 ? along.normalized() : c.cplane().xAxis;
        Plane pl;
        pl.origin = (p + q) * 0.5, pl.xAxis = x, pl.yAxis = n.normalized().cross(x);
        return geom::circle(pl, along.length() / 2);
      }
      if (a.on("3Point")) return geom::circle3pt(a.point("p1"), a.point("p2"), a.point("p3"));
      if (a.on("FitPoints")) {
        std::vector<Vec3> p;
        for (auto id : a.objects("pts")) p.push_back(geom::boundingBox(c.doc().get(id)->shape).center());
        return geom::fitCircle(p, up);
      }
      if (a.on("Tangent")) {
        std::vector<TopoDS_Shape> curves;
        std::vector<Vec3> at;
        const bool third = a.isPoint("t3");
        for (const char* key : {"t1", "t2", "t3"}) {
          if (std::string(key) == "t3" && !third) break;
          const Vec3 p = a.point(key);
          ObjectId id = a.pointObject(key);
          if (id == kNoObject) {   // a typed point: the curve nearest to it
            double best = 1e300;
            for (auto i : c.doc().objectIds()) {
              const auto o = c.doc().get(i);
              if (!o || o->annotation || o->kind() != GeomKind::Curve || !c.doc().isVisible(*o)) continue;
              const double d = (geom::closestPoint(o->shape, p) - p).length();
              if (d < best) best = d, id = i;
            }
          }
          if (id == kNoObject) throw GeometryError("there is no curve to touch");
          curves.push_back(c.doc().get(id)->shape);
          at.push_back(p);
        }
        return geom::tangentCircle(curves, at, third ? 0 : a.number("t3"), c.cplane());
      }
      const Vec3 centre = a.point("centre");
      Plane pl = planeAt(c.cplane(), centre);
      double radius = 0;
      if (a.on("Vertical") && a.isPoint("r")) {
        Vec3 off = a.point("r") - centre;
        off -= up * off.dot(up);
        radius = off.length();
        if (radius > 1e-9) pl.xAxis = off / radius, pl.yAxis = up;
      } else {
        const double v = a.number("r");
        radius = a.on("Diameter") ? v / 2 : a.on("Circumference") ? v / (2 * 3.14159265358979323846)
                 : a.on("Area") ? std::sqrt(std::max(0.0, v) / 3.14159265358979323846) : v;
        if (a.on("Vertical")) pl.yAxis = up;
      }
      Vec3 face;
      if (a.on("Orientation")) face = a.point("face") - centre;
      if (a.on("AroundCurve")) {
        ObjectId id = a.pointObject("centre");
        double best = 1e300;
        if (id == kNoObject)
          for (auto i : c.doc().objectIds()) {
            const auto o = c.doc().get(i);
            if (!o || o->annotation || o->kind() != GeomKind::Curve || !c.doc().isVisible(*o)) continue;
            const double d = (geom::closestPoint(o->shape, centre) - centre).length();
            if (d < best) best = d, id = i;
          }
        if (id == kNoObject) throw GeometryError("there is no curve to draw around");
        face = geom::tangentAt(c.doc().get(id)->shape, centre);
      }
      if (face.length() > 1e-9) {
        const Vec3 n = face.normalized();
        Vec3 x = std::abs(n.dot(c.cplane().xAxis)) < 0.9 ? c.cplane().xAxis : c.cplane().yAxis;
        x = (x - n * x.dot(n)).normalized();
        pl.xAxis = x, pl.yAxis = n.cross(x);
      }
      return geom::circle(pl, radius);
    };
    d.run = [make](CommandContext& c) { c.addResult(make(c)); };
    d.preview = [make](CommandContext& c, CommandPreview& out) { out.shapes.push_back(make(c).shape); };
    add(r, std::move(d));
  }
  {
    CommandDef d;
    d.name = "Arc", d.aliases = {"A"}, d.group = "Curves", d.persona = Persona::All;
    d.help = "Arc by centre, start and end or angle (Midpoint, Length); StartPoint (start, end, point on arc); "
             "ThroughPoint (start, point on arc, end); Direction (start, direction at the start, end)";
    d.inputs = {pt("Centre of arc"), pt("Start of arc"), pt("End of arc")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      auto point = [](const char* prompt, const char* key) { auto s = pt(prompt); s.key = key; return s; };
      if (a.on("StartPoint")) {
        if (!a.has("start")) return point("Start of arc", "start");
        if (!a.has("end")) return point("End of arc", "end");
        if (!a.has("mid")) return point("Point on arc", "mid");
        return std::nullopt;
      }
      if (a.on("ThroughPoint")) {
        if (!a.has("start")) return point("Start of arc", "start");
        if (!a.has("mid")) return point("Point on arc", "mid");
        if (!a.has("end")) return point("End of arc", "end");
        return std::nullopt;
      }
      if (a.on("Direction")) {
        if (!a.has("start")) return point("Start of arc", "start");
        if (!a.has("way")) return point("Direction at the start", "way");
        if (!a.has("end")) return point("End of arc", "end");
        return std::nullopt;
      }
      if (a.on("Extension")) {
        if (!a.has("from")) {
          auto s = point("Curve to go on from, near the end", "from");
          s.onPick = [](const Object& o) { return o.kind() == GeomKind::Curve; };
          return s;
        }
        if (!a.has("end")) return point("End of arc", "end");
        return std::nullopt;
      }
      if (!a.has("centre")) {
        auto s = point("Centre of arc", "centre");
        s.options = {OptionSpec::action("StartPoint"), OptionSpec::action("ThroughPoint"), OptionSpec::action("Direction"),
                     OptionSpec::action("Extension")};
        OptionSpec was = OptionSpec::action("Center");  // older macros name the way they mean
        was.quiet = true;
        s.options.push_back(was);
        return s;
      }
      const bool middle = a.on("Midpoint");
      if (!middle && !a.has("start")) {
        auto s = point("Start of arc", "start");
        s.options = {OptionSpec::action("Midpoint")};
        return s;
      }
      if (middle && !a.has("middle")) return point("Midpoint of arc", "middle");
      if (a.on("Length")) {
        if (a.has("len")) return std::nullopt;
        InputSpec s = num("Length of arc (negative: the other way round)", "");
        s.key = "len";
        return s;
      }
      if (!a.has("end")) {
        auto s = point(middle ? "End of arc, or type the whole angle" : "End of arc, or type the angle", "end");
        s.orNumber = true;
        s.options = {OptionSpec::action("Length")};
        return s;
      }
      return std::nullopt;
    };
    auto make = [](CommandContext& c) -> NamedShape {
      auto a = c.a();
      if (a.on("Extension")) {   // on from the nearer end, leaving the way the curve was going
        const Vec3 near = a.point("from");
        ObjectId id = a.pointObject("from");
        if (id == kNoObject) {
          double best = 1e300;
          for (auto i : c.doc().objectIds()) {
            const auto o = c.doc().get(i);
            if (!o || o->annotation || o->kind() != GeomKind::Curve || !c.doc().isVisible(*o)) continue;
            const double d = (geom::closestPoint(o->shape, near) - near).length();
            if (d < best) best = d, id = i;
          }
        }
        if (id == kNoObject) throw GeometryError("there is no curve to go on from");
        Vec3 p0, p1, t0, t1;
        mdl::curveEnds(c.doc().get(id)->shape, p0, p1, t0, t1);
        const bool start = (p0 - near).length() < (p1 - near).length();
        const Vec3 from = start ? p0 : p1;
        const Vec3 way = geom::tangentAt(c.doc().get(id)->shape, from);
        // Out of the curve: away from what lies just inside the end.
        const Vec3 inside = geom::closestPoint(c.doc().get(id)->shape, from + way * 1e-3);
        const bool forwards = (inside - (from + way * 1e-3)).length() > 1e-4;
        return geom::arcToward(from, a.point("end"), forwards ? way : -way);
      }
      if (a.on("StartPoint") || a.on("ThroughPoint")) return geom::arc3pt(a.point("start"), a.point("mid"), a.point("end"));
      if (a.on("Direction")) return geom::arcToward(a.point("start"), a.point("end"), a.point("way") - a.point("start"));
      const Vec3 centre = a.point("centre"), n = c.cplane().normal();
      const bool middle = a.on("Midpoint");
      const Vec3 from = a.point(middle ? "middle" : "start");
      double sweep = 0;
      if (a.on("Length")) {
        Vec3 r = from - centre;
        r -= n * r.dot(n);
        if (r.length() < 1e-9) throw GeometryError("the arc needs a radius");
        sweep = a.number("len") / r.length() * 180 / 3.14159265358979323846;
      } else if (a.isNumber("end")) {
        sweep = a.number("end");
      } else {
        Vec3 u = from - centre, v = a.point("end") - centre;
        u -= n * u.dot(n), v -= n * v.dot(n);
        sweep = std::atan2(u.cross(v).dot(n), u.dot(v)) * 180 / 3.14159265358979323846;
        if (middle) sweep = 2 * std::abs(sweep);   // as far the other side of the midpoint
        else if (sweep <= 0) sweep += 360;
      }
      if (!middle) return geom::arcFrom(centre, from, sweep, n);
      // Half the sweep back from the midpoint is where it starts.
      const Vec3 k = n.normalized(), r = from - centre;
      const double back = -sweep / 2 * 3.14159265358979323846 / 180;
      const Vec3 start = centre + r * std::cos(back) + k.cross(r) * std::sin(back) + k * (k.dot(r) * (1 - std::cos(back)));
      return geom::arcFrom(centre, start, sweep, n);
    };
    d.run = [make](CommandContext& c) { c.addResult(make(c)); };
    d.preview = [make](CommandContext& c, CommandPreview& out) { out.shapes.push_back(make(c).shape); };
    add(r, std::move(d));
  }
  add(r, {"FilletCrv", {"FilletCurve"}, "Round every corner of a closed flat curve", "Curves", Persona::All,
          {obj1("Closed curve", isCurve), num("Radius", "1")},
          [](CommandContext& c) {
            auto o = c.doc().get(c.object(0));
            replaceGeometry(c, o->id, geom::filletCurves(o->shape, c.number(1)));
          }});

  // ---------------------------------------------------------------- solids and surfaces
  add(r, {"PlanarSrf", {"PSrf"}, "Flat surface from flat curves that close, each by itself or several end to end; inner curves become holes", "Surfaces",
          Persona::Model, {orEdges(objs("Flat curves that close", isCurve))},
          [](CommandContext& c) {
            std::vector<TopoDS_Shape> s;
            for (auto id : c.objects(0)) s.push_back(named(c.doc(), id).shape);
            // Regions apart from each other are surfaces apart.
            for (auto& face : geom::planarRegions(closedOutlines(s, c.doc().state().absoluteTolerance))) c.addResult({face, nameFresh(face, nextTag("planarsrf"))});
          }});
  {
    CommandDef d;
    d.name = "ExtrudeCrv", d.aliases = {"Extrude", "Ext"}, d.group = "Solids", d.persona = Persona::Model;
    d.help = "Extrude curves straight, square to their own plane (lines and crooked curves along the construction plane normal); Solid=No leaves the ends open";
    auto what = [] { return orEdges(objs("Curves or surfaces to extrude", [](const Object& o) { return notMesh(o) && o.kind() != GeomKind::Solid; })); };
    d.inputs = {what(), num("Extrusion distance", "10")};
    d.trailingToggle = "Solid";
    // Each flat curve goes square to its own plane. The distance is measured from the middle of what is
    // extruded, along the direction of the first.
    auto way = [](const Document& doc, const std::vector<ObjectId>& ids, const Vec3& normal) {
      return ids.empty() ? normal : srf::extrudeDirection(shapeOfRef(doc, ids.front()), normal);
    };
    auto base = [](const Document& doc, const std::vector<ObjectId>& ids) {
      BBox b;
      for (auto id : ids)
        if (auto o = doc.get(refObject(id))) b.add(geom::boundingBox(o->shape));
      return b.valid() ? b.center() : Vec3{};
    };
    d.next = [what, base, way](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("obj")) {
        auto s = what();
        s.key = "obj";
        return s;
      }
      if (a.has("distance")) return std::nullopt;
      auto point = [](const char* prompt, const char* key) { auto s = pt(prompt); s.key = key; return s; };
      if (a.on("Direction")) {
        if (!a.has("d1")) return point("Start of the direction", "d1");
        if (!a.has("d2")) return point("End of the direction", "d2");
      }
      if (a.on("ToBoundary")) {
        if (a.has("bound")) return std::nullopt;
        auto s = objs("Surface to extrude to", hasFaces, 1, false);
        s.key = "bound", s.fresh = true;
        s.options = {OptionSpec::toggle("Solid", true), OptionSpec::toggle("DeleteInput", false)};
        return s;
      }
      if (a.on("SetBasePoint") && !a.has("base")) return point("Base point the distance is measured from", "base");
      auto s = pt("Extrusion distance");
      s.key = "distance", s.orNumber = true, s.defaultValue = "10";
      const Vec3 from = a.has("base") ? a.point("base") : base(a.doc, a.objects("obj"));
      const Vec3 along = a.has("d2") ? (a.point("d2") - a.point("d1")).normalized() : way(a.doc, a.objects("obj"), a.cplane.normal());
      s.from = from, s.alongLine = std::pair<Vec3, Vec3>{from, along};
      s.options = {OptionSpec::toggle("Solid", true), OptionSpec::toggle("BothSides", false, false), OptionSpec::toggle("DeleteInput", false)};
      if (!a.on("Direction")) s.options.push_back(OptionSpec::action("Direction"));
      if (!a.on("SetBasePoint")) s.options.push_back(OptionSpec::action("SetBasePoint"));
      s.options.push_back(OptionSpec::action("ToBoundary"));
      return s;
    };
    auto make = [base, way](CommandContext& c) {
      auto a = c.a();
      const auto ids = a.objects("obj");
      const Vec3 up = c.cplane().normal();
      std::optional<Vec3> given;   // Direction: every curve goes this way
      if (a.has("d2")) {
        const Vec3 v = a.point("d2") - a.point("d1");
        if (v.length() < 1e-9) throw GeometryError("the direction needs two different points");
        given = v.normalized();
      }
      const Vec3 first = given ? *given : way(c.doc(), ids, up);
      const Vec3 origin = a.has("base") ? a.point("base") : base(c.doc(), ids);
      const bool solid = a.opt("Solid") != "No", both = a.on("BothSides");
      if (a.has("bound")) {
        const TopoDS_Shape bound = shapeOfRef(c.doc(), a.objects("bound").at(0));
        std::vector<NamedShape> met;
        for (auto id : ids) {
          const TopoDS_Shape out = srf::extrudeToBoundary(named(c.doc(), id).shape,
                                                          given ? *given : srf::extrudeDirection(shapeOfRef(c.doc(), id), up), bound, solid);
          met.push_back({out, nameFresh(out, nextTag("extrude"))});
        }
        return met;
      }
      const double distance = a.isNumber("distance") ? a.number("distance") : (a.point("distance") - origin).dot(first);
      // Both sides: the profile starts a distance behind where it was drawn.
      auto extruded = [&](const NamedShape& p, const Vec3& n, bool cap) {
        return geom::extrude(both ? geom::move(p, n * -distance) : p, n * (both ? 2 * distance : distance), cap);
      };
      std::vector<NamedShape> made;
      // Closed curves one inside another extrude as one solid with holes (walls from two
      // outlines), when they lie in one plane.
      if (solid && ids.size() > 1) {
        std::vector<TopoDS_Shape> curves;
        for (auto id : ids)
          if (auto o = c.doc().get(id); isEdgeRef(id) || (o && isCurve(*o))) curves.push_back(named(c.doc(), id).shape);
        if (curves.size() == ids.size()) try {
            const std::vector<TopoDS_Shape> faces = geom::planarRegions(curves);
            if (faces.size() < curves.size()) {
              for (auto& f : faces)
                made.push_back(extruded(NamedShape{f, {}}, given ? *given : srf::extrudeDirection(srf::dupFaceBorder(f).front(), up), true));
              return made;
            }
          } catch (const std::exception&) {  // an open or crooked curve: one by one below
          }
      }
      for (auto id : ids)
        made.push_back(extruded(named(c.doc(), id), given ? *given : srf::extrudeDirection(shapeOfRef(c.doc(), id), up), solid));
      return made;
    };
    d.run = [make](CommandContext& c) {
      for (auto& shape : make(c)) c.addResult(shape);
      if (c.a().on("DeleteInput"))
        for (auto id : c.a().objects("obj"))
          if (c.doc().get(id)) c.doc().remove(id);  // a picked edge or face is left alone
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      if (c.a().has("distance") || c.a().has("bound"))
        for (auto& shape : make(c)) out.shapes.push_back(shape.shape);
    };
    add(r, std::move(d));
  }
  add(r, {"ExtrudeAlong", {}, "Extrude objects along a direction given by two points", "Solids", Persona::Model,
          {orEdges(objs("Curves or surfaces to extrude", notMesh)), pt("Start of direction"), pt("End of direction"),
           choice("Solid", {"Yes", "No"}, "Yes")},
          [](CommandContext& c) {
            Vec3 dir = c.point(2) - c.point(1);
            for (auto id : c.objects(0)) c.addResult(geom::extrude(named(c.doc(), id), dir, c.text(3) == "Yes"));
          }});
  {
    CommandDef d;
    d.name = "Revolve", d.aliases = {"Rev"}, d.group = "Solids", d.persona = Persona::Model;
    d.help = "Revolve curves around an axis, by an angle or FullCircle; StartAngle; Enter at the end of the axis: straight up";
    d.inputs = {orEdges(objs("Curves to revolve", notMesh)), pt("Start of axis"), pt("End of axis"), num("Angle", "360")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      auto keyed = [](InputSpec s, const char* key) { s.key = key; return s; };
      if (!a.has("obj")) return keyed(orEdges(objs("Curves to revolve", notMesh)), "obj");
      if (!a.has("a")) return keyed(pt("Start of axis"), "a");
      if (!a.has("b")) {
        InputSpec s = keyed(pt("End of axis (Enter: straight up)"), "b");
        const Vec3 up = a.point("a") + a.cplane.normal();
        s.defaultValue = "w" + fmt(up.x, 9) + "," + fmt(up.y, 9) + "," + fmt(up.z, 9), s.fixedDefault = true;
        return s;
      }
      if (a.on("StartAngle") && !a.has("from")) return keyed(num("Start angle", "0"), "from");
      if (a.has("angle") || a.on("FullCircle")) return std::nullopt;
      InputSpec s = keyed(num("Angle", "360"), "angle");
      s.options = {OptionSpec::action("FullCircle"), OptionSpec::toggle("DeleteInput", false)};
      if (!a.on("StartAngle")) s.options.push_back(OptionSpec::action("StartAngle"));
      return s;
    };
    auto make = [](CommandContext& c) {
      const Answers a = c.a();
      std::vector<NamedShape> out;
      const Vec3 axis = a.point("b") - a.point("a");
      for (auto id : a.objects("obj")) {
        NamedShape profile = named(c.doc(), id);
        if (a.number("from", 0) != 0) profile = geom::rotate(profile, a.point("a"), axis, a.number("from", 0));
        out.push_back(geom::revolve(profile, a.point("a"), axis, a.on("FullCircle") ? 360 : a.number("angle")));
      }
      return out;
    };
    d.run = [make](CommandContext& c) {
      for (auto& s : make(c)) c.addResult(s);
      if (c.a().on("DeleteInput"))
        for (auto id : c.a().objects("obj"))
          if (c.doc().get(id)) c.doc().remove(id);
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      for (auto& s : make(c)) out.shapes.push_back(s.shape);
    };
    add(r, std::move(d));
  }
  {
    CommandDef d;
    d.name = "Pipe", d.group = "Solids", d.persona = Persona::Model;
    d.help = "Round pipe along a curve, by radius or Diameter; EndRadius, WallThickness, Cap=None, Flat or Round";
    d.inputs = {orEdges(objs("Curves for pipe", isCurve)), num("Radius", "1")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("obj")) {
        InputSpec s = orEdges(objs("Curves for pipe", isCurve));
        s.key = "obj";
        return s;
      }
      if (a.has("r")) return std::nullopt;
      const bool across = a.on("Diameter");
      InputSpec s = num(across ? "Diameter" : "Radius", "1");
      s.key = "r", s.clickScale = across ? 2 : 1;
      // EndRadius and WallThickness are in the same terms as the typed radius; 0: none.
      s.options = {OptionSpec::list("Cap", {"None", "Flat", "Round"}, "Flat"), OptionSpec::number("EndRadius", "0"),
                   OptionSpec::number("WallThickness", "0"), OptionSpec::text("Radii", "", false).as("Sizes part way, as 0.5:3,0.8:2")};
      if (!across) s.options.push_back(OptionSpec::action("Diameter"));
      return s;
    };
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      const double half = a.on("Diameter") ? 2 : 1;
      const double radius = a.number("r") / half;
      const double end = std::max(0.0, a.num("EndRadius", 0)) / half;
      const double wall = std::max(0.0, a.num("WallThickness", 0));
      if (wall > 0 && (wall >= radius || (end > 0 && wall >= end))) throw GeometryError("the wall must be thinner than the radius");
      const std::string cap = a.opt("Cap");
      if (wall > 0 && cap == "Round") throw GeometryError("a pipe with a wall has flat ends or none");
      // Sizes part way along, each "place:size" with the place from 0 to 1.
      std::vector<std::pair<double, double>> along;
      {
        std::stringstream all(a.opt("Radii"));
        for (std::string one; std::getline(all, one, ',');) {
          const auto colon = one.find(':');
          double t = 0, r = 0;
          auto read = [](const std::string& text, double& out) {
            std::istringstream in(text);
            in.imbue(std::locale::classic());
            return bool(in >> out) && (in >> std::ws).eof();
          };
          if (colon == std::string::npos || !read(one.substr(0, colon), t) || !read(one.substr(colon + 1), r))
            throw GeometryError("give each size part way as place:size, for example 0.5:3");
          along.push_back({t, r / half});
        }
      }
      if (!along.empty())
        for (const auto& [t, r] : along)
          if (wall > 0 && wall >= r) throw GeometryError("the wall must be thinner than the radius");
      // The wall of a pipe without its two flat ends.
      auto open = [](const NamedShape& pipe) {
        BRep_Builder b;
        TopoDS_Compound wall;
        b.MakeCompound(wall);
        int n = 0;
        for (TopExp_Explorer f(pipe.shape, TopAbs_FACE); f.More(); f.Next())
          if (BRepAdaptor_Surface(TopoDS::Face(f.Current())).GetType() != GeomAbs_Plane) b.Add(wall, f.Current()), ++n;
        TopoDS_Shape out = wall;
        if (n == 1) out = TopoDS_Iterator(wall).Value();
        return NamedShape{out, nameFresh(out, nextTag("pipe"))};
      };
      for (auto id : a.objects("obj")) {
        const NamedShape rail = named(c.doc(), id);
        NamedShape pipe = geom::pipe(rail, radius, end, along);
        TopExp_Explorer solid(pipe.shape, TopAbs_SOLID);
        if (wall > 0) {
          auto thin = along;
          for (auto& [t, r] : thin) r -= wall;
          const NamedShape inner = geom::pipe(rail, radius - wall, end > 0 ? end - wall : 0, thin);
          if (cap == "None") {
            c.addResult(open(pipe));
            c.addResult(open(inner));
            continue;
          }
          pipe = geom::booleanDifference(pipe, {inner});
        } else if (cap == "None" && solid.More()) {
          pipe = open(pipe);
        } else if (cap == "Round" && solid.More()) {
          // A ball at each open end.
          TopoDS_Vertex first, last;
          if (rail.shape.ShapeType() == TopAbs_EDGE) TopExp::Vertices(TopoDS::Edge(rail.shape), first, last);
          else if (rail.shape.ShapeType() == TopAbs_WIRE) TopExp::Vertices(TopoDS::Wire(rail.shape), first, last);
          if (!first.IsNull() && !last.IsNull() && !first.IsSame(last)) {
            if (auto domed = domedPipe(pipe, {{occ::toVec(BRep_Tool::Pnt(first)), radius},
                                              {occ::toVec(BRep_Tool::Pnt(last)), end > 0 ? end : radius}})) {
              pipe = *domed;
            } else {
              pipe = geom::booleanUnion({pipe, geom::sphere(occ::toVec(BRep_Tool::Pnt(first)), radius)});
              pipe = geom::booleanUnion({pipe, geom::sphere(occ::toVec(BRep_Tool::Pnt(last)), end > 0 ? end : radius)});
            }
          }
        }
        c.addResult(pipe);
      }
    };
    d.preview = [](CommandContext& c, CommandPreview& out) {
      const Answers a = c.a();
      const double half = a.on("Diameter") ? 2 : 1;
      for (auto id : a.objects("obj"))
        out.shapes.push_back(geom::pipe(named(c.doc(), id), a.number("r") / half, std::max(0.0, a.num("EndRadius", 0)) / half).shape);
    };
    add(r, std::move(d));
  }

  // ---------------------------------------------------------------- solid editing
  InputSpec unite = objs("Solids to union", hasFaces, 2);
  unite.options = {OptionSpec::toggle("DeleteInput", true, false), OptionSpec::toggle("MergeCoplanarFaces", true, false)};
  add(r, {"BooleanUnion", {"Union", "BU"}, "Join solids into one (DeleteInput=No keeps the originals)", "Solid tools", Persona::Model,
          {unite},
          [](CommandContext& c) {
            std::vector<NamedShape> s;
            auto ids = c.objects(0);
            for (auto id : ids) s.push_back(named(c.doc(), id));
            auto res = geom::booleanUnion(s, c.a().opt("MergeCoplanarFaces") != "No");
            // Solids that nowhere meet come back as they were: say so and leave them apart.
            auto solids = [](const TopoDS_Shape& x) {
              int n = 0;
              for (TopExp_Explorer e(x, TopAbs_SOLID); e.More(); e.Next()) ++n;
              return n;
            };
            int before = 0;
            bool closed = true;
            for (auto& x : s) {
              const int n = solids(x.shape);
              before += n, closed = closed && n > 0;
            }
            if (closed && solids(res.shape) >= before) throw GeometryError("the objects do not meet, so there is nothing to join and nothing was changed");
            const bool keep = c.a().opt("DeleteInput") == "No";
            // Solids that met none of the others stay the objects they were; what did join becomes its own objects.
            std::vector<TopoDS_Shape> joined;
            std::vector<bool> alone(ids.size(), false);
            if (closed && solids(res.shape) > 1) {
              for (TopExp_Explorer e(res.shape, TopAbs_SOLID); e.More(); e.Next()) {
                const TopoDS_Shape piece = e.Current();
                std::size_t i = 0;
                for (; i < ids.size(); ++i)
                  if (!alone[i] && solids(s[i].shape) == 1 && geom::sameExtent(s[i].shape, piece) &&   // the same size, and in the same place
                      (geom::boundingBox(s[i].shape).center() - geom::boundingBox(piece).center()).length() < 1e-6)
                    break;
                if (i < ids.size()) alone[i] = true;
                else joined.push_back(piece);
              }
            }
            std::vector<std::size_t> used;
            for (std::size_t i = 0; i < ids.size(); ++i)
              if (!alone[i]) used.push_back(i);
            auto first = c.doc().get(ids[used.empty() ? 0 : used.front()]);
            Object o = *first;
            o.shape = res.shape;
            o.names = res.names;
            // Several pieces come out as several objects.
            std::vector<Object> extra;
            if (!joined.empty() && (joined.size() > 1 || used.size() < ids.size())) {
              o.shape = joined.front();
              o.names = nameFresh(o.shape, nextTag("union"));
              for (std::size_t i = 1; i < joined.size(); ++i) {
                Object more = *first;
                more.id = kNoObject, more.history.reset(), more.mapping.reset();
                more.shape = joined[i];
                more.names = nameFresh(more.shape, nextTag("union"));
                extra.push_back(std::move(more));
              }
            }
            if (keep) {
              o.id = kNoObject, o.history.reset();
              c.created.push_back(c.doc().add(std::move(o)));
            } else {
              const ObjectId into = first->id;
              for (std::size_t i : used)
                if (ids[i] != into) c.doc().remove(ids[i]);
              c.doc().replace(into, o);
              c.created.push_back(into);
            }
            for (auto& more : extra) c.created.push_back(c.doc().add(std::move(more)));
          }});
  {
    InputSpec del = choice("Delete the cutters", {"Yes", "No"}, "Yes");
    del.options = {OptionSpec::toggle("DeleteInput", true, false)};
    del.byLineOnly = true;   // the Enter after the cutters makes the cut; the option stands beside them
    InputSpec cutters = objs("Objects to subtract with", hasFaces);
    cutters.options = del.options;
    add(r, {"BooleanDifference", {"Difference", "BD", "Subtract"}, "Cut solids away from others (DeleteInput=No keeps the originals)",
            "Solid tools", Persona::Model,
            {objs("Objects to subtract from", hasFaces), cutters, del},
            [](CommandContext& c) {
              auto targets = c.objects(0);
              auto cutters = c.objects(1);
              const bool keep = c.a().opt("DeleteInput") == "No";
              std::vector<NamedShape> tools;
              for (auto id : cutters) tools.push_back(named(c.doc(), id));
              int missed = 0;
              for (auto id : targets) {
                const NamedShape was = named(c.doc(), id);
                auto res = geom::booleanDifference(was, tools);  // throws when nothing would be left
                if (geom::sameExtent(was.shape, res.shape)) {
                  ++missed;
                  continue;
                }
                ObjectId at = id;
                if (keep) {   // the result goes beside the original, which stays
                  Object o = *c.doc().get(id);
                  o.id = kNoObject;
                  at = c.doc().add(o);
                }
                // Parts cut clean apart are separate objects.
                std::vector<TopoDS_Shape> parts;
                int faces = 0, inParts = 0;
                for (TopExp_Explorer f(res.shape, TopAbs_FACE); f.More(); f.Next()) ++faces;
                for (TopExp_Explorer x(res.shape, TopAbs_SOLID); x.More(); x.Next()) {
                  parts.push_back(x.Current());
                  for (TopExp_Explorer f(x.Current(), TopAbs_FACE); f.More(); f.Next()) ++inParts;
                }
                if (parts.size() > 1 && faces == inParts) replaceByPieces(c, at, parts);
                else replaceGeometry(c, at, res), c.created.push_back(at);
              }
              if (c.created.empty()) throw GeometryError("the cutters do not reach the objects, so nothing was changed");
              if (missed) c.print(std::to_string(missed) + (missed == 1 ? " object is" : " objects are") + " not reached by the cutters and stayed as before");
              if ((!c.has(2) || c.text(2) == "Yes") && !keep)
                for (auto id : cutters) c.doc().remove(id);
            }});
  }
  add(r, {"BooleanIntersection", {"Intersection", "BI"}, "Keep only what the first set of solids shares with the second", "Solid tools",
          Persona::Model, {objs("First set of objects", hasFaces), objs("Second set of objects (Enter: the others of the first set)", hasFaces, 0)},
          [](CommandContext& c) {
            auto first = c.objects(0), second = c.objects(1);
            std::erase_if(second, [&](ObjectId i) { return std::find(first.begin(), first.end(), i) != first.end(); });
            if (second.empty()) {   // two or more picked together: the first against the rest
              if (first.size() < 2) throw GeometryError("pick two objects, or two sets of them");
              second.assign(first.begin() + 1, first.end());
              first.resize(1);
            }
            std::vector<NamedShape> tools;
            for (auto id : second) tools.push_back(named(c.doc(), id));
            NamedShape other = tools.size() == 1 ? tools[0] : geom::booleanUnion(tools);
            std::vector<ObjectId> none;
            for (auto id : first) {
              try {
                replaceGeometry(c, id, geom::booleanIntersection(named(c.doc(), id), other));
                c.created.push_back(id);
              } catch (const GeometryError&) {
                if (first.size() == 1) throw;
                none.push_back(id);
              }
            }
            if (c.created.empty()) throw GeometryError("the two sets share nothing, so nothing was changed");
            if (!none.empty()) c.print(std::to_string(none.size()) + " of the first set share nothing with the second and stayed as before");
            for (auto id : second) c.doc().remove(id);
          }});
  add(r, {"Cap", {}, "Fill flat openings to make a closed solid", "Solid tools", Persona::Model,
          {objs("Open surfaces to cap", hasFaces)},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              replaceGeometry(c, id, geom::cap(named(c.doc(), id)));
              c.created.push_back(id);
            }
          }});
  add(r, {"Explode", {"X"}, "Break polysurfaces into faces and polycurves into segments", "General", Persona::All,
          {objs("Objects to explode", notEmpty)},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto src = c.doc().get(id);
              if (src->block) {  // one level: blocks inside stay blocks
                for (auto o : blocks::members(c.doc(), *src, false)) {
                  o.id = kNoObject, o.space = src->space, o.revision = 1;
                  if (o.material == kMaterialByParent) o.material = src->material != kMaterialByParent && materialOf(c.doc(), *src) ? materialOf(c.doc(), *src)->id : "";
                  c.created.push_back(c.doc().add(std::move(o)));
                }
                c.doc().remove(id);
                continue;
              }
              if (src->annotation) {  // lines, arrowheads and plain text; text becomes curves
                if (src->annotation->kind == "Dot") continue;
                for (auto& o : explodedAnnotation(c.doc(), *src)) c.created.push_back(c.doc().add(o));
                c.doc().remove(id);
                continue;
              }
              auto parts = geom::explode(named(c.doc(), id));
              if (parts.size() <= 1) continue;
              for (auto& p : parts) {
                Object o = *src;
                o.id = kNoObject;
                o.shape = p.shape;
                o.names = p.names;
                if (o.drafting) o.drafting->hatch.clear(), o.drafting->fill.reset();
                c.created.push_back(c.doc().add(o));
              }
              c.doc().remove(id);
            }
            if (c.created.empty()) c.print("Nothing to take apart: that is one piece already");
          }});
  InputSpec sectionEnd = pt("End of section line");
  sectionEnd.options = {OptionSpec::toggle("ExtendSection", true)};
  {
    CommandDef d{"Section", {"Contour1"}, "Section curves where a vertical plane through a line cuts objects (Several: a line after line); ExtendSection=No stops at the line's ends",
                 "Drawing", Persona::All,
                 {objs("Objects to section (curves give points)", [](const Object& o) { return cuttable(o) || isCurve(o); }), pt("Start of section line"), sectionEnd},
                 [](CommandContext& c) {
                   const Answers in = c.a();
                   const std::vector<Vec3> ends = in.on("Several") ? in.points("ends") : std::vector<Vec3>{c.point(1), c.point(2)};
                   if (ends.size() < 2 || ends.size() % 2) throw GeometryError("each section line needs two points");
                   for (std::size_t i = 0; i < ends.size(); i += 2) {
                     const Vec3 a = ends[i], b = ends[i + 1];
                     if ((b - a).length() < 1e-9) throw GeometryError("the section line needs two different points");
                     Plane p;
                     p.origin = a;
                     p.xAxis = (b - a).normalized();
                     p.yAxis = c.cplane().normal();
                     sectionAll(c, p, in.opt("ExtendSection") == "No" ? (b - a).length() : 0);
                   }
                 }};
    d.inputs[0].options = {OptionSpec::toggle("Several", false, false), OptionSpec::toggle("ExtendSection", true)};
    d.next = [in = d.inputs](const Answers& a) -> std::optional<InputSpec> {
      for (std::size_t i = 0; i < in.size(); ++i) {
        if (i == 1 && a.on("Several")) {
          if (a.has("ends")) return std::nullopt;
          InputSpec s = pts("Ends of the section lines, two for each", 2);
          s.key = "ends", s.rubberBand = false;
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
  add(r, {"SectionZ", {"Level cut"}, "Plan cut: section curves at a height above the construction plane", "Drawing",
          Persona::All, {objs("Objects to cut (curves give points)", [](const Object& o) { return cuttable(o) || isCurve(o); }), sized(num("Cut height", "1000"))},
          [](CommandContext& c) {
            Plane p = c.cplane();
            p.origin = p.origin + p.normal() * c.number(1);
            sectionAll(c, p);
          }});
  add(r, {"SplitByPlane", {}, "Cut objects into pieces with a vertical plane through a line", "Solid tools",
          Persona::Model, {objs("Objects to split", hasFaces), pt("Start of cut line"), pt("End of cut line")},
          [](CommandContext& c) {
            Vec3 a = c.point(1), b = c.point(2);
            Plane p;
            p.origin = a;
            p.xAxis = (b - a).normalized();
            p.yAxis = c.cplane().normal();
            bool cut = false;
            for (auto id : c.objects(0)) {
              auto res = geom::splitByPlane(named(c.doc(), id), p);
              // Each piece is an object of its own, as with Split.
              std::vector<TopoDS_Shape> parts;
              if (res.shape.ShapeType() == TopAbs_COMPOUND)
                for (TopoDS_Iterator it(res.shape); it.More(); it.Next()) parts.push_back(it.Value());
              else parts.push_back(res.shape);
              if (parts.size() < 2) continue;
              cut = true;
              const Object src = *c.doc().get(id);
              for (std::size_t i = 0; i < parts.size(); ++i) {
                Object o = src;
                o.shape = parts[i];
                o.names = i ? nameFresh(parts[i], nextTag("split")) : res.names;
                o.history.reset();
                if (i == 0) {
                  c.doc().replace(id, o);
                  c.created.push_back(id);
                } else {
                  o.id = kNoObject;
                  c.created.push_back(c.doc().add(o));
                }
              }
            }
            if (!cut) throw GeometryError("the line does not cut through the objects");
          }});

  // ---------------------------------------------------------------- transforms
  add(r, {"Delete", {"Del", "Erase"}, "Delete objects", "General", Persona::All, {objs("Objects to delete")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) c.doc().remove(id);
          }});

  // ---------------------------------------------------------------- drawing and fabrication

  // ---------------------------------------------------------------- drafting
  const Persona draftAll = Persona::All;
  InputSpec part = ptOf("Click a part to remove", trimmable, 1);
  part.options = {OptionSpec::toggle("ExtendCuttingLines", false), OptionSpec::toggle("ApparentIntersections", false, false)};
  CommandDef trimDef{"Trim", {"Tr"}, "Cut curves or surfaces at cutting objects, or at a line you draw (Line), and remove the picked parts", "Drafting", draftAll,
          {objs("Cutting objects"), part},
          [](CommandContext& c) {
            std::map<ObjectId, std::vector<ObjectId>> pieceOf;  // what the objects clicked have been cut into so far
            std::set<ObjectId> cutHere;                         // every piece made in this run
            std::vector<TopoDS_Shape> cutters;
            const Answers a = c.a();
            if (a.on("Line")) cutters.push_back(geom::polyline({a.point("l1"), a.point("l2")}).shape);
            else
              for (auto id : a.objects("0")) cutters.push_back(isSubRef(id) ? shapeOfRef(c.doc(), id) : cutterShape(*c.doc().get(id)));
            const std::vector<Vec3> picks = a.points("1");
            const bool apparent = a.on("ApparentIntersections");
            if (c.a().opt("ExtendCuttingLines") == "Yes") {
              // A straight cutting line goes on both ways past everything it could cut.
              BBox all;
              for (auto id : c.doc().objectIds())
                if (auto o = c.doc().get(id); o && !o->shape.IsNull()) all.add(geom::boundingBox(o->shape));
              const double far = all.diagonal() * 2 + 1;
              for (auto& t : cutters) {
                const Chain k(t);
                if (k.segs.size() != 1 || Handle(Geom_Line)::DownCast(k.segs[0].c).IsNull()) continue;
                const Vec3 a = k.point(0), b = k.point(k.end()), d = (b - a).normalized();
                t = geom::line(a - d * far, b + d * far).shape;
              }
            }
            int uncut = 0, done = 0;
            std::string why;
            for (std::size_t k = 0; k < picks.size(); ++k) {
              const Vec3& p = picks[k];
              ObjectId id = a.pointObject("1", k);
              const ObjectId whole = id;
              if (id == kNoObject) {  // a typed point
                id = nearestCurveOrSurface(c.doc(), p);
              } else if (auto it = pieceOf.find(id); it != pieceOf.end()) {
                // Cut already in this run: the piece of it that was clicked.
                const auto at = geom::point(p).shape;
                double best = 1e300;
                for (auto x : it->second)
                  if (auto o = c.doc().get(x))
                    if (const double d = geom::distance(o->shape, at); d < best) best = d, id = x;
              }
              if (!c.doc().get(id)) throw GeometryError("nothing is left of that object to trim");
              auto cur = c.doc().get(id);
              std::vector<TopoDS_Shape> tools;
              for (std::size_t i = 0; i < cutters.size(); ++i)
                if (!cutters[i].IsSame(cur->shape)) tools.push_back(cutters[i]);
              std::vector<TopoDS_Shape> pieces;
              try {
                pieces = cur->kind() == GeomKind::Curve ? drafting::trimCurve(cur->shape, apparent ? seenAlong(tools, cur->shape, c.cplane().normal()) : tools, p, c.doc().state().absoluteTolerance)
                                                        : srf::trimSurface(cur->shape, tools, c.cplane().normal(), p);
              } catch (const GeometryError& e) {
                if (!cutHere.count(id)) {   // nothing crosses it there: the other picks still count
                  ++uncut, why = e.what();
                  continue;
                }
                // What an earlier click left between two cuts goes whole: both ends of a line, one after the other.
                c.doc().remove(id);
                std::erase(c.created, id);
                ++done;
                continue;
              }
              // A trimmed cutter keeps cutting with its new shape.
              for (auto& t : cutters)
                if (t.IsSame(cur->shape) && !pieces.empty()) t = pieces.front();
              const std::size_t made = c.created.size();
              ++done;
              replaceByPieces(c, id, pieces);
              cutHere.insert(c.created.begin() + std::ptrdiff_t(made), c.created.end());
              if (whole != kNoObject) {
                auto& list = pieceOf[whole];
                if (list.empty()) list.push_back(whole);
                list.insert(list.end(), c.created.begin() + std::ptrdiff_t(made), c.created.end());
              }
            }
            if (uncut && !done) throw GeometryError(why);
            if (uncut) c.print(std::to_string(uncut) + (uncut == 1 ? " pick was" : " picks were") + " not crossed and cut nothing");
          }};
  trimDef.next = [part](const Answers& a) -> std::optional<InputSpec> {
    auto ask = [](InputSpec s, const char* key) {
      s.key = key;
      return s;
    };
    auto lineOption = [&](InputSpec s) {
      s.options.push_back(OptionSpec::toggle("Line", a.on("Line"), false));
      return s;
    };
    if (a.on("Line")) {
      if (!a.has("l1")) return lineOption(ask(pt("Start of the cutting line"), "l1"));
      if (!a.has("l2")) return ask(pt("End of the cutting line"), "l2");
    } else if (!a.has("0")) {
      InputSpec cutting = objs("Cutting objects");
      cutting.acceptEdges = true;   // an edge of a surface cuts as a curve
      return lineOption(ask(cutting, "0"));
    }
    if (!a.has("1")) return ask(part, "1");
    return std::nullopt;
  };
  // What each click so far, and the one under the cursor, would take away.
  trimDef.preview = [](CommandContext& c, CommandPreview& out) {
    const Answers a = c.a();
    std::vector<TopoDS_Shape> cutters;
    if (a.on("Line")) {
      if (!a.has("l2")) return;
      cutters.push_back(geom::polyline({a.point("l1"), a.point("l2")}).shape);
    } else
      for (auto id : a.objects("0")) cutters.push_back(isSubRef(id) ? shapeOfRef(c.doc(), id) : cutterShape(*c.doc().get(id)));
    if (cutters.empty()) return;
    const bool apparent = a.on("ApparentIntersections");
    const std::vector<Vec3> picks = a.points("1");
    for (std::size_t k = 0; k < picks.size(); ++k) {
      ObjectId id = a.pointObject("1", k);
      if (id == kNoObject) id = nearestCurveOrSurface(c.doc(), picks[k]);
      const auto cur = c.doc().get(id);
      if (!cur || cur->kind() != GeomKind::Curve) continue;
      std::vector<TopoDS_Shape> tools;
      for (auto& t : cutters)
        if (!t.IsSame(cur->shape)) tools.push_back(t);
      try {
        const auto pieces = drafting::splitCurve(cur->shape, apparent ? seenAlong(tools, cur->shape, c.cplane().normal()) : tools, c.doc().state().absoluteTolerance);
        const auto at = geom::point(picks[k]).shape;
        std::size_t best = 0;
        double near = 1e300;
        for (std::size_t i = 0; i < pieces.size(); ++i)
          if (const double d = geom::distance(pieces[i], at); d < near) near = d, best = i;
        out.shapes.push_back(pieces[best]);
      } catch (const GeometryError&) {   // nothing crosses it: there is nothing to show
      }
    }
  };
  add(r, std::move(trimDef));
  {
    CommandDef d{"Split", {}, "Cut curves, surfaces or solids into pieces where cutting objects cross them, or curves at picked Points",
                 "Drafting", draftAll, {objs("Objects to split", notEmpty), objs("Cutting objects")},
          [](CommandContext& c) {
            if (c.a().on("Point")) {   // curves cut where they are picked
              int done = 0;
              for (auto id : c.objects(0)) {
                auto cur = c.doc().get(id);
                if (cur->kind() != GeomKind::Curve) continue;
                std::vector<TopoDS_Shape> at;
                for (const Vec3& p : c.points(1)) {
                  const Vec3 q = geom::closestPoint(cur->shape, p);
                  // A point belongs to the curve it lies nearest to among those being split.
                  bool nearest = true;
                  for (auto other : c.objects(0))
                    if (other != id)
                      if (auto o = c.doc().get(other); o && o->kind() == GeomKind::Curve)
                        nearest = nearest && (q - p).length() <= (geom::closestPoint(o->shape, p) - p).length();
                  if (nearest) at.push_back(geom::point(q).shape);
                }
                if (at.empty()) continue;
                try {
                  replaceByPieces(c, id, drafting::splitCurve(cur->shape, at, c.doc().state().absoluteTolerance));
                  ++done;
                } catch (const GeometryError&) {
                }
              }
              if (!done) throw GeometryError("no curve was split: pick points on the curves, away from their ends");
              return;
            }
            const bool shrink = c.a().opt("Shrink") == "Yes";
            auto small = [shrink](std::vector<TopoDS_Shape> pieces) {
              if (shrink)
                for (auto& x : pieces)
                  try {
                    x = srf::shrinkTrimmedSrf(x);
                  } catch (const GeometryError&) {  // a piece that cannot be shrunk stays as it is
                  }
              return pieces;
            };
            if (c.a().on("Isocurve")) {   // surfaces cut along their own lines through the picked points
              const std::string way = c.a().opt("Direction").empty() ? "U" : c.a().opt("Direction");
              const auto ids = c.objects(0);
              std::map<ObjectId, std::vector<Vec3>> at;
              for (const Vec3& p : c.points(1)) {
                ObjectId best = kNoObject;
                double far = 1e300;
                for (auto id : ids) {
                  auto o = c.doc().get(id);
                  if (o->kind() != GeomKind::Surface && o->kind() != GeomKind::PolySurface) continue;
                  if (const double d = (geom::closestPoint(o->shape, p) - p).length(); d < far) far = d, best = id;
                }
                if (best == kNoObject) throw GeometryError("Isocurve splits surfaces");
                at[best].push_back(p);
              }
              for (auto& [id, points] : at) replaceByPieces(c, id, small(srf::splitAtIsocurves(c.doc().get(id)->shape, points, way)));
              return;
            }
            std::vector<TopoDS_Shape> cutters;
            for (auto id : c.objects(1)) cutters.push_back(c.doc().get(id)->shape);
            int uncut = 0, done = 0;
            std::string why;
            for (auto id : c.objects(0)) try {
              auto cur = c.doc().get(id);
              if (auto m = mesh::of(cur->shape)) {
                std::vector<MeshPtr> with;
                for (auto& t : cutters)
                  if (!t.IsSame(cur->shape) && TopExp_Explorer(t, TopAbs_FACE).More())
                    with.push_back(std::make_shared<Mesh>(mesh::fromShape(t, std::clamp(geom::boundingBox(t).diagonal() * 0.001, 1e-4, 20.0), 12, 0, false)));
                if (with.empty()) throw GeometryError("a mesh is split by surfaces and meshes; for curves use SplitMeshWithCurve");
                const auto parts = mesh::split(*m, mesh::joined(with));
                std::vector<TopoDS_Shape> s;
                for (auto& x : parts) s.push_back(mesh::toShape(x));
                if (s.size() > 1) replaceByPieces(c, id, s), ++done;
                continue;
              }
              std::vector<TopoDS_Shape> tools;
              for (const auto& t : cutters)
                if (!t.IsSame(cur->shape)) tools.push_back(mesh::isMesh(t) ? mesh::toBrep(*mesh::of(t), true) : t);
              replaceByPieces(c, id, cur->kind() == GeomKind::Curve
                                         ? drafting::splitCurve(cur->shape,
                                                                c.a().on("ApparentIntersections") ? seenAlong(tools, cur->shape, c.cplane().normal()) : tools,
                                                                c.doc().state().absoluteTolerance)
                                         : small(srf::splitSurface(cur->shape, tools, c.cplane().normal())));
              ++done;
            } catch (const GeometryError& e) {   // one object that is not crossed does not stop the others
              ++uncut, why = e.what();
            }
            if (uncut && !done) throw GeometryError(why);
            if (uncut) c.print(std::to_string(uncut) + (uncut == 1 ? " object was" : " objects were") + " not split and stayed as before");
          }};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("0")) {
        InputSpec s = objs("Objects to split", notEmpty);
        s.key = "0";
        return s;
      }
      if (a.has("1")) return std::nullopt;
      const bool iso = a.on("Isocurve");
      InputSpec s = a.on("Point") ? pts("Points on the curves to split at", 1) : iso ? pts("Points on the surface to split through", 1) : objs("Cutting objects");
      s.key = "1";
      if (iso) s.options = {OptionSpec::list("Direction", {"U", "V", "Both"}, "U"), OptionSpec::toggle("Shrink", false)};
      else if (!a.on("Point")) s.options = {OptionSpec::action("Point"), OptionSpec::action("Isocurve"), OptionSpec::toggle("Shrink", false),
                                            OptionSpec::toggle("ApparentIntersections", false, false)};
      return s;
    };
    add(r, std::move(d));
  }
  // ---------------------------------------------------------------- construction planes
  add(r, {"CPlane3Pt", {"CP3"}, "Construction plane through an origin, an x-axis point and a y-direction point",
          "View", Persona::All, {pt("Origin"), pt("Point on x axis"), pt("Point in the y direction")},
          [](CommandContext& c) { c.setCPlane(drafting::plane3Pt(c.point(0), c.point(1), c.point(2))); }, false});
  add(r, {"CPlaneOrigin", {"CPO"}, "Move the construction plane's origin", "View", Persona::All, {pt("New origin")},
          [](CommandContext& c) {
            Plane p = c.cplane();
            p.origin = c.point(0);
            c.setCPlane(p);
          },
          false});
  add(r, {"CPlaneElevation", {"CPE"}, "Raise or lower the construction plane along its normal", "View", Persona::All,
          {num("Distance along the normal")},
          [](CommandContext& c) {
            Plane p = c.cplane();
            p.origin = p.origin + p.normal() * c.number(0);
            c.setCPlane(p);
          },
          false});
  InputSpec flat = obj1("Flat object, or a face");
  // A click on a face of a solid or a mesh (a steel part is one) takes that face.
  flat.acceptFaces = true, flat.meshPart = InputSpec::MeshPart::Face, flat.orWhole = true;
  add(r, {"CPlaneObject", {"CPObj"}, "Construction plane on a flat curve, face or surface", "View", Persona::All,
          {flat},
          [](CommandContext& c) {
            const ObjectId id = c.object(0);
            const auto whole = c.doc().get(refObject(id));
            const auto m = isFaceRef(id) && whole->kind() == GeomKind::Mesh ? mesh::of(whole->shape) : nullptr;
            TopoDS_Shape flatOne;
            if (m && refEdge(id) <= int(m->f.size())) {  // a mesh face: its corners, as a closed line
              const auto& f = m->f[std::size_t(refEdge(id) - 1)];
              std::vector<Vec3> at;
              for (int i = 0; i < f.size(); ++i) at.push_back(m->v[std::size_t(f[i])]);
              flatOne = geom::polyline(at, true).shape;
            } else {
              flatOne = isSubRef(id) ? shapeOfRef(c.doc(), id) : TopoDS_Shape(whole->shape);
            }
            auto p = drafting::planeOf(flatOne, c.cplane());
            if (!p) throw GeometryError("that object is not flat; click one of its flat faces");
            c.setCPlane(*p);
          },
          false});




  // ---------------------------------------------------------------- surfaces
  {
    auto crv = [](const std::string& prompt, int minCount = 1, bool repeat = true) {
      InputSpec s = objs(prompt, isCurve, minCount, repeat);
      s.acceptEdges = true;
      return s;
    };
    auto srfIn = [](const std::string& prompt, bool repeat = true) {
      return objs(prompt, hasFaces, 1, repeat);
    };
    auto fresh = [](const TopoDS_Shape& sh, const char* tag) { return NamedShape{sh, nameFresh(sh, nextTag(tag))}; };
    auto ownerOf = [](CommandContext& c, ObjectId id) {
      return isEdgeRef(id) ? c.doc().get(refObject(id))->shape.get() : TopoDS_Shape();
    };
    add(r, {"EdgeSrf", {}, "Surface from 2, 3 or 4 edge curves", "Surfaces", Persona::All,
            {crv("Two, three or four edge curves", 2)},
            [fresh](CommandContext& c) { c.addResult(fresh(srf::edgeSrf(c.shapes(0)), "edgesrf")); }});
    InputSpec net = crv("Curves in both directions", 4);
    net.options = {OptionSpec::list("Match", {"Position", "Tangency", "Curvature"}, "Position").as("At surface edges")};
    net.options.back().remember = false;
    add(r, {"NetworkSrf", {}, "Surface through a network of curves in two directions; with Match=Tangency or Curvature the sides on surface edges blend into them",
            "Surfaces", Persona::All, {net},
            [fresh](CommandContext& c) {
              std::string note;
              TopoDS_Shape made = srf::networkSrf(c.shapes(0), &note);
              if (const std::string level = c.a().opt("Match"); level == "Tangency" || level == "Curvature") {
                std::vector<nurbs::EdgeOf> sides;
                for (auto& [edge, face] : surfaceEdgesOf(c.doc(), c.objects(0))) sides.push_back({edge, face});
                int matched = 0;
                nurbs::Continuity worst;
                std::string why;
                made = nurbs::matchNeighbours(made, sides, level == "Curvature" ? nurbs::Match::Curvature : nurbs::Match::Tangency, &matched, &worst, &why);
                if (matched) c.print(std::to_string(matched) + (matched == 1 ? " side" : " sides") + " matched to the surfaces there: " + worst.grade());
                if (sides.empty()) why = "none of the curves is a surface edge";
                if (!why.empty()) c.print("Not matched: " + why);
              }
              c.addResult(fresh(made, "network"));
              if (!note.empty()) c.print(note);
            }});
    {
      InputSpec in = objs("Curves, points and meshes to fit", [](const Object& o) {
        return o.kind() == GeomKind::Curve || o.kind() == GeomKind::Point || o.kind() == GeomKind::Mesh;
      });
      in.acceptEdges = true;
      InputSpec spans = num("Spans", "10");
      spans.options = {OptionSpec::toggle("Tangent", false, false)};
      CommandDef patching{"Patch", {}, "Surface fitted through curves, points and meshes; with Tangent=Yes it leaves the surface edges picked tangent to their faces",
              "Surfaces", Persona::All, {in, spans, choice("Trim", {"Yes", "No"}, "Yes")},
              [fresh](CommandContext& c) {
                std::string note;
                std::vector<std::pair<TopoDS_Shape, TopoDS_Shape>> tangentTo;
                const auto shapes = c.shapes(0);
                if (c.a().on("Tangent")) {
                  tangentTo = surfaceEdgesOf(c.doc(), c.objects(0));
                  if (tangentTo.empty()) note = "Tangent needs surface edges among the curves; none was picked";
                }
                TopoDS_Shape start;
                if (c.a().on("StartingSurface") && c.a().has("start")) start = shapeOfRef(c.doc(), c.a().object("start"));
                c.addResult(fresh(srf::patch(shapes, c.integer(1), c.text(2) == "Yes", &note, tangentTo, start, int(std::lround(c.a().num("Samples", 12)))), "patch"));
                if (!note.empty()) c.print(note);
              }};
      patching.next = [first = in, second = spans](const Answers& a) -> std::optional<InputSpec> {
        const std::vector<OptionSpec> more{OptionSpec::toggle("StartingSurface", false, false), OptionSpec::number("Samples", "12", false)};
        InputSpec s;
        if (!a.has("0")) s = first, s.key = "0";
        else if (!a.has("1")) s = second, s.key = "1";
        else if (!a.has("2")) s = choice("Trim", {"Yes", "No"}, "Yes"), s.key = "2";
        else if (a.on("StartingSurface") && !a.has("start")) {
          s = objs("Surface to start from", [](const Object& o) { return o.kind() == GeomKind::Surface; }, 1, false);
          s.key = "start", s.fresh = true;
        } else
          return std::nullopt;
        s.options.insert(s.options.end(), more.begin(), more.end());
        return s;
      };
      add(r, std::move(patching));
    }
    {
      InputSpec corners = pts("Corner of surface", 3);
      corners.maxCount = 4;
      add(r, {"SrfPt", {}, "Surface from 3 or 4 corner points", "Surfaces", Persona::All, {corners},
              [fresh](CommandContext& c) { c.addResult(fresh(srf::srfPt(c.points(0)), "srfpt")); }});
    }
    {
      CommandDef d;
      d.name = "ExtrudeSrf", d.group = "Surface", d.persona = Persona::All;
      d.help = "Extrude surfaces into solids along the construction plane normal; BothSides, DeleteInput, Direction, SetBasePoint, "
               "Solid=No for the sides alone";
      d.inputs = {srfIn("Surfaces to extrude"), num("Extrusion distance", "100")};
      d.next = [srfIn](const Answers& a) -> std::optional<InputSpec> {
        if (!a.has("obj")) {
          InputSpec s = srfIn("Surfaces to extrude");
          s.key = "obj";
          return s;
        }
        if (a.has("distance")) return std::nullopt;
        auto point = [](const char* prompt, const char* key) { auto s = pt(prompt); s.key = key; return s; };
        if (a.on("Direction")) {
          if (!a.has("d1")) return point("Start of the direction", "d1");
          if (!a.has("d2")) return point("End of the direction", "d2");
        }
        if (a.on("ToBoundary")) {
          if (a.has("bound")) return std::nullopt;
          InputSpec s = objs("Surface to extrude to", hasFaces, 1, false);
          s.key = "bound", s.fresh = true;
          s.options = {OptionSpec::toggle("DeleteInput", false)};
          return s;
        }
        if (a.on("SetBasePoint") && !a.has("base")) return point("Base point the distance is measured from", "base");
        // Shown by a drag along the way from the middle of the surfaces (or the base point), or typed.
        BBox b;
        for (auto id : a.objects("obj")) b.add(geom::boundingBox(shapeOfRef(a.doc, id)));
        const Vec3 from = a.has("base") ? a.point("base") : b.center();
        const Vec3 way = a.has("d2") ? (a.point("d2") - a.point("d1")).normalized() : a.cplane.normal();
        InputSpec s = pt("Extrusion distance", "100");
        s.key = "distance", s.orNumber = true, s.from = from;
        s.alongLine = std::pair<Vec3, Vec3>{from, way};
        s.options = {OptionSpec::toggle("BothSides", false, false), OptionSpec::toggle("DeleteInput", false),
                     OptionSpec::toggle("Solid", true, false)};
        if (!a.on("Direction")) s.options.push_back(OptionSpec::action("Direction"));
        if (!a.on("SetBasePoint")) s.options.push_back(OptionSpec::action("SetBasePoint"));
        s.options.push_back(OptionSpec::action("ToBoundary"));
        return s;
      };
      auto make = [fresh](CommandContext& c) {
        const Answers a = c.a();
        Vec3 n = c.cplane().normal();
        if (a.has("d2")) {
          const Vec3 v = a.point("d2") - a.point("d1");
          if (v.length() < 1e-9) throw GeometryError("the direction needs two different points");
          n = v.normalized();
        }
        if (a.has("bound")) {
          std::vector<NamedShape> met;
          const TopoDS_Shape bound = shapeOfRef(c.doc(), a.objects("bound").at(0));
          for (auto id : a.objects("obj")) met.push_back(fresh(srf::extrudeToBoundary(shapeOfRef(c.doc(), id), n, bound, true), "extrudesrf"));
          return met;
        }
        double h = 0;
        if (a.isNumber("distance")) h = a.number("distance");
        else {
          BBox b;
          for (auto id : a.objects("obj")) b.add(geom::boundingBox(shapeOfRef(c.doc(), id)));
          h = (a.point("distance") - (a.has("base") ? a.point("base") : b.center())).dot(n);
        }
        std::vector<NamedShape> out;
        for (auto id : a.objects("obj")) {
          TopoDS_Shape s = shapeOfRef(c.doc(), id);
          if (a.on("BothSides")) s = geom::move({s, {}}, n * -h).shape;
          const Vec3 by = n * (a.on("BothSides") ? 2 * h : h);
          if (a.opt("Solid") == "No") {   // the walls alone, standing on the border
            const auto border = srf::dupBorder(s);
            if (border.empty()) throw GeometryError("a closed surface has no border to stand walls on");
            for (auto& w : border) out.push_back(fresh(geom::extrude({w, {}}, by, false).shape, "extrudesrf"));
          } else
            out.push_back(fresh(srf::extrudeSrf(s, by), "extrudesrf"));
        }
        return out;
      };
      d.run = [make](CommandContext& c) {
        for (auto& s : make(c)) c.addResult(s);
        if (c.a().on("DeleteInput"))
          for (auto id : c.a().objects("obj"))
            if (c.doc().get(id)) c.doc().remove(id);
      };
      d.preview = [make](CommandContext& c, CommandPreview& out) {
        for (auto& s : make(c)) out.shapes.push_back(s.shape);
      };
      add(r, std::move(d));
    }
    add(r, {"ExtrudeCrvToPoint", {}, "Extrude curves to a single point (cones and pyramids)", "Surfaces", Persona::All,
            {crv("Curves to extrude"), pt("Point to extrude to"), choice("Cap", {"Yes", "No"}, "Yes")},
            [fresh](CommandContext& c) {
              for (auto& s : c.shapes(0))
                c.addResult(fresh(srf::extrudeCrvToPoint(s, c.point(1), c.text(2) == "Yes"), "extrudept"));
            }});
    {
      // Curves (or flat surfaces), then the distance, dragged or typed, then the draft angle.
      auto tapered = [fresh, &r](const char* name, const char* help, const InputSpec& what, bool curves) {
        auto make = [fresh, curves](CommandContext& c, double angle) {
          const Answers a = c.a();
          const Vec3 n = c.cplane().normal();
          double h = 100;   // shown before there is an answer
          if (a.isNumber("1")) h = a.number("1");
          else if (a.has("1")) {
            BBox b;
            for (auto id : a.objects("0")) b.add(geom::boundingBox(shapeOfRef(c.doc(), id)));
            h = (a.point("1") - b.center()).dot(n);
          }
          std::vector<NamedShape> out;
          for (auto id : a.objects("0")) {
            const TopoDS_Shape s = shapeOfRef(c.doc(), id);
            if (!curves) out.push_back(fresh(srf::extrudeSrfTapered(s, n, h, angle), "srftaper"));
            else
              out.push_back(fresh(drafting::isClosed(s) ? srf::extrudeCrvTapered(s, n, h, angle) : srf::extrudeOpenTapered(s, c.cplane(), h, angle), "taper"));
          }
          return out;
        };
        auto angleOf = [curves](const Answers& a) {
          const double v = a.isNumber("2") ? a.number("2") : 5;
          return curves && a.on("FlipAngle") ? -v : v;
        };
        CommandDef d{name, {}, help, "Surfaces", Persona::All, {what, num("Extrusion distance", "100"), num("Draft angle", "5")},
                     [make, angleOf](CommandContext& c) {
                       for (auto& s : make(c, angleOf(c.a()))) c.addResult(s);
                     }};
        d.next = [what, curves](const Answers& a) -> std::optional<InputSpec> {
          InputSpec s;
          if (!a.has("0")) s = what, s.key = "0";
          else if (!a.has("1")) {
            BBox b;
            for (auto id : a.objects("0")) b.add(geom::boundingBox(shapeOfRef(a.doc, id)));
            s = pt("Extrusion distance", "100");
            s.key = "1", s.orNumber = true, s.from = b.center();
            s.alongLine = std::pair<Vec3, Vec3>{b.center(), a.cplane.normal()};
          } else if (!a.has("2")) {
            s = num("Draft angle", "5"), s.key = "2";
            if (curves) s.options = {OptionSpec::toggle("FlipAngle", false, false)};
          } else
            return std::nullopt;
          return s;
        };
        if (curves) d.trailing = {OptionSpec::toggle("FlipAngle", false, false)};   // may be typed after the angle too
        d.preview = [make, angleOf](CommandContext& c, CommandPreview& out) {
          if (!c.a().has("0")) return;
          for (auto& s : make(c, angleOf(c.a()))) out.shapes.push_back(s.shape);
        };
        add(r, std::move(d));
      };
      tapered("ExtrudeCrvTapered", "Extrude flat curves with a draft angle: closed ones narrow, open ones lean to one side", crv("Curves to extrude"), true);
      tapered("ExtrudeSrfTapered", "Extrude flat surfaces with a draft angle", srfIn("Flat surfaces to extrude"), false);
    }
    {
      CommandDef d{"RailRevolve", {}, "Revolve a profile about an axis with a rail setting its size; Enter at the end of the axis: straight up",
                   "Surfaces", Persona::All,
                   {crv("Profile curve", 1, false), crv("Rail curve", 1, false), pt("Start of revolve axis"), pt("End of revolve axis")},
                   [fresh](CommandContext& c) {
                     c.addResult(fresh(srf::railRevolve(c.shapes(0)[0], c.shapes(1)[0], c.point(2), c.point(3)), "railrev"));
                   }};
      d.next = [inputs = d.inputs](const Answers& a) -> std::optional<InputSpec> {
        for (std::size_t i = 0; i < inputs.size(); ++i) {
          const std::string key = std::to_string(i);
          if (a.has(key)) continue;
          InputSpec s = inputs[i];
          s.key = key;
          if (i == 3) {
            const Vec3 up = a.point("2") + a.cplane.normal();
            s.prompt = "End of revolve axis (Enter: straight up)";
            s.defaultValue = "w" + fmt(up.x, 9) + "," + fmt(up.y, 9) + "," + fmt(up.z, 9), s.fixedDefault = true;
          }
          return s;
        }
        return std::nullopt;
      };
      d.preview = [](CommandContext& c, CommandPreview& out) {
        out.shapes.push_back(srf::railRevolve(c.shapes(0)[0], c.shapes(1)[0], c.point(2), c.point(3)));
      };
      add(r, std::move(d));
    }
    {
      InputSpec count = num("Point count", "10");
      count.options = {OptionSpec::number("PointCountV", "0"), OptionSpec::toggle("DeleteInput", true)};
      add(r, {"Rebuild", {}, "Rebuild curves or surfaces with a set point count and degree (PointCountV for the other way; DeleteInput)",
              "Surfaces", Persona::All,
              {objs("Curves or surfaces to rebuild", [](const Object& o) {
                 return o.kind() == GeomKind::Curve || o.kind() == GeomKind::Surface;
               }),
               count, num("Degree", "3")},
              [fresh](CommandContext& c) {
                const int u = c.integer(1), v = int(std::lround(c.a().num("PointCountV", 0)));
                double worst = 0;
                for (auto id : c.objects(0)) {
                  Object o = *c.doc().get(id);
                  const TopoDS_Shape was = o.shape;
                  const bool surface = o.kind() == GeomKind::Surface;
                  o.shape = surface && v > 0 ? srf::rebuildUV(was, u, v, c.integer(2)) : srf::rebuild(was, u, c.integer(2));
                  o.names = nameFresh(o.shape, nextTag("rebuild"));
                  worst = std::max(worst, srf::farthest(was, o.shape));
                  if (c.a().opt("DeleteInput") == "No") {
                    o.id = kNoObject;
                    c.created.push_back(c.doc().add(o));
                  } else {
                    c.doc().replace(id, o);
                    c.created.push_back(id);
                  }
                }
                c.print("Largest deviation " + fmt(worst, 4));
              }});
    }
    InputSpec way = choice("Direction", {"U", "V", "Both"}, "U");
    way.options = {OptionSpec::toggle("ExtractAll", false), OptionSpec::toggle("IgnoreTrims", false)};
    {
      InputSpec surface = srfIn("Surface", false);
      surface.options = {OptionSpec::toggle("Several", false, false)};
      CommandDef d{"ExtractIsocurve", {"Isocurve"}, "Copy the U or V isocurve of a surface through a point; ExtractAll=Yes takes every knot line, Several takes more places",
                   "Surface", Persona::All, {surface, onPicked(pt("Isocurve location")), way},
                   [](CommandContext& c) {
                     const TopoDS_Shape on = c.shapes(0)[0];
                     std::vector<Vec3> at{c.point(1)};
                     if (c.has(3))
                       for (auto& p : c.points(3)) at.push_back(p);
                     for (auto& p : at)
                       for (auto& s : srf::extractIsocurve(on, p, c.text(2), c.a().on("ExtractAll"), c.a().on("IgnoreTrims")))
                         c.addResult({s, {}});
                   }};
      d.next = [in = d.inputs](const Answers& a) -> std::optional<InputSpec> {
        for (std::size_t i = 0; i < in.size(); ++i)
          if (const std::string key = std::to_string(i); !a.has(key)) {
            InputSpec s = in[i];
            s.key = key;
            return s;
          }
        if (a.on("Several") && !a.has("3")) {
          InputSpec s = pts("More isocurve locations (Enter: done)", 0);
          s.key = "3", s.onObject = 0;
          return s;
        }
        return std::nullopt;
      };
      add(r, std::move(d));
    }
    {
      InputSpec in = objs("Edges or objects whose edges to copy", notEmpty);
      in.acceptEdges = true;
      add(r, {"DupEdge", {}, "Copy edges as curves", "Surfaces", Persona::All, {in},
              [](CommandContext& c) {
                for (auto& s : c.shapes(0))
                  for (auto& e : srf::dupEdges(s)) c.addResult({e, {}});
              }});
    }
    add(r, {"DupBorder", {}, "Copy the open border of surfaces and polysurfaces as curves", "Surfaces", Persona::All,
            {objs("Surfaces, polysurfaces or meshes", [](const Object& o) { return hasFaces(o) || o.kind() == GeomKind::Mesh; })},
            [](CommandContext& c) {
              for (auto& s : c.shapes(0))
                if (auto m = mesh::of(s)) {
                  const mesh::Topology t(*m);
                  for (auto& l : mesh::nakedLoops(*m, t)) {
                    std::vector<Vec3> p;
                    for (int v : l) p.push_back(m->v[t.first[v]]);
                    c.addResult(geom::polyline(p, true));
                  }
                } else for (auto& w : srf::dupBorder(s)) c.addResult({w, {}});
            }});
    auto inPlace = [](const char* name, const char* help, std::function<TopoDS_Shape(const TopoDS_Shape&)> op) {
      return CommandDef{name, {}, help, "Surfaces", Persona::All,
                        {objs("Surfaces", [](const Object& o) { return o.kind() == GeomKind::Surface; })},
                        [op](CommandContext& c) {
                          for (auto id : c.objects(0)) {
                            Object o = *c.doc().get(id);
                            o.shape = op(o.shape);
                            o.names = nameFresh(o.shape, nextTag("edit"));
                            c.doc().replace(id, o);
                            c.created.push_back(id);
                          }
                        }};
    };
    {
      InputSpec in = objs("Edge of the trim to remove, or surfaces to untrim wholly",
                          // a picked edge is looked at as a curve of no object
                          [](const Object& o) { return o.kind() == GeomKind::Surface || (o.id == kNoObject && o.kind() == GeomKind::Curve); });
      in.acceptEdges = true;
      in.options = {OptionSpec::toggle("KeepTrimObjects", false, false), OptionSpec::toggle("AllSimilar", false, false)};
      add(r, {"Untrim", {}, "Remove the picked trim of a surface, or all of them (KeepTrimObjects, AllSimilar)", "Surfaces", Persona::All, {in},
              [](CommandContext& c) {
                std::map<ObjectId, std::vector<TopoDS_Shape>> edges;   // picked, per surface
                std::set<ObjectId> whole;
                for (auto id : c.objects(0))
                  if (isSubRef(id)) edges[refObject(id)].push_back(shapeOfRef(c.doc(), id));
                  else whole.insert(id), edges[id];
                const bool keep = c.a().opt("KeepTrimObjects") == "Yes";
                for (auto& [id, picked] : edges) {
                  Object o = *c.doc().get(id);
                  TopoDS_Shape s = o.shape;
                  std::vector<TopoDS_Shape> loops;
                  if (whole.count(id)) {
                    if (keep)
                      for (TopExp_Explorer w(s, TopAbs_WIRE); w.More(); w.Next()) loops.push_back(w.Current());
                    s = srf::untrim(s);
                  } else
                    for (auto& e : picked) {
                      auto [next, loop] = srf::untrimLoop(s, e);
                      if (loop.IsNull()) continue;   // that loop went with an edge picked before
                      s = next;
                      loops.push_back(loop);
                      if (c.a().opt("AllSimilar") != "Yes") continue;
                      // The other holes of the same length and number of edges go too.
                      auto measure = [](const TopoDS_Shape& w) {
                        GProp_GProps g;
                        BRepGProp::LinearProperties(w, g);
                        int n = 0;
                        for (TopExp_Explorer ed(w, TopAbs_EDGE); ed.More(); ed.Next()) ++n;
                        return std::pair{g.Mass(), n};
                      };
                      const auto [length, count] = measure(loop);
                      for (bool more = true; more;) {
                        more = false;
                        for (TopExp_Explorer f(s, TopAbs_FACE); f.More() && !more; f.Next()) {
                          const TopoDS_Wire outer = BRepTools::OuterWire(TopoDS::Face(f.Current()));
                          for (TopExp_Explorer w(f.Current(), TopAbs_WIRE); w.More() && !more; w.Next()) {
                            if (w.Current().IsSame(outer)) continue;
                            const auto [other, edgesOfIt] = measure(w.Current());
                            if (edgesOfIt != count || std::abs(other - length) > 1e-3 * length) continue;
                            TopExp_Explorer first(w.Current(), TopAbs_EDGE);
                            auto [after, gone] = srf::untrimLoop(s, first.Current());
                            if (gone.IsNull()) continue;
                            s = after, loops.push_back(gone), more = true;
                          }
                        }
                      }
                    }
                  o.shape = s;
                  o.names = nameFresh(o.shape, nextTag("edit"));
                  c.doc().replace(id, o);
                  c.created.push_back(id);
                  if (keep)
                    for (auto& w : loops) c.addResult({w, {}});
                }
              }});
    }
    add(r, inPlace("ShrinkTrimmedSrf", "Shrink a trimmed surface's underlying surface to its trims", srf::shrinkTrimmedSrf));
    {
      auto f = inPlace("Flip", "Reverse the normal direction of surfaces (or the side a clipping plane cuts)", srf::flip);
      f.inputs[0].filter = [](const Object& o) { return hasFaces(o) || o.kind() == GeomKind::Mesh || clip::isClippingPlane(o); };
      f.run = [](CommandContext& c) {
        for (auto id : c.objects(0)) {
          Object o = *c.doc().get(id);
          if (clip::isClippingPlane(o)) {
            o.shape = o.shape.Reversed();
          } else if (auto m = mesh::of(o.shape)) {
            o.shape = mesh::toShape(mesh::flipped(*m));
          } else {
            o.shape = srf::flip(o.shape);
            o.names = nameFresh(o.shape, nextTag("edit"));
          }
          c.doc().replace(id, o);
          c.created.push_back(id);
        }
      };
      add(r, f);
    }
    InputSpec length = num("Extension length", "50");
    length.options = {OptionSpec::list("Type", {"Smooth", "Line"}, "Smooth"), OptionSpec::toggle("Merge", true)};
    add(r, {"ExtendSrf", {}, "Lengthen a surface past the edge nearest a point: Type=Smooth or Line; Merge=No adds the new part on its own", "Surface",
            Persona::All, {ptOf("Click a surface near the edge to extend", surfaceToPick), length},
            [](CommandContext& c) {
              ObjectId best = c.pointObject(0);
              if (best == kNoObject) best = nearestSurface(c.doc(), c.point(0));
              Object o = *c.doc().get(best);
              const bool merge = c.a().opt("Merge") != "No";
              TopoDS_Shape added;
              const TopoDS_Shape whole = srf::extendSrf(o.shape, c.point(0), c.number(1), c.a().opt("Type") != "Line", merge ? nullptr : &added);
              if (!merge) {
                addBeside(c, o, added, "extend");
                return;
              }
              o.shape = whole;
              o.names = nameFresh(o.shape, nextTag("extend"));
              c.doc().replace(best, o);
              c.created.push_back(best);
            }});
    // ---- second surface set
    {
      InputSpec faces = objs("Faces to extract", hasFaces);
      faces.acceptFaces = true, faces.fresh = true;
      faces.options = {OptionSpec::toggle("Copy", false, false)};
      add(r, {"ExtractSrf", {}, "Separate faces from a polysurface or solid", "Surfaces", Persona::All, {faces},
              [](CommandContext& c) {
                std::map<ObjectId, std::vector<TopoDS_Shape>> byObject;
                for (auto id : c.objects(0)) {
                  if (!isFaceRef(id)) throw GeometryError("pick faces (click a face, or type #object.fN)");
                  byObject[refObject(id)].push_back(shapeOfRef(c.doc(), id));
                }
                for (auto& [id, fs] : byObject) {
                  Object src = *c.doc().get(id);
                  auto [rest, out] = srf::extractFaces(src.shape, fs);
                  if (c.a().on("Copy")) {
                  } else if (rest.IsNull()) c.doc().remove(id);
                  else {
                    Object o = src;
                    o.shape = rest;
                    o.names = nameFresh(rest, nextTag("extract"));
                    c.doc().replace(id, o);
                  }
                  for (auto& f : out) {
                    Object o = src;
                    o.id = kNoObject;
                    o.shape = f;
                    o.names = nameFresh(f, nextTag("face"));
                    c.created.push_back(c.doc().add(o));
                  }
                }
              }});
    }
    {
      InputSpec faces = objs("Faces or surfaces", hasFaces);
      faces.acceptFaces = true;
      add(r, {"DupFaceBorder", {}, "Copy the borders of faces as curves", "Surfaces", Persona::All, {faces},
              [](CommandContext& c) {
                for (auto& s : c.shapes(0))
                  for (TopExp_Explorer f(s, TopAbs_FACE); f.More(); f.Next())
                    for (auto& w : srf::dupFaceBorder(f.Current())) c.addResult({w, {}});
              }});
    }
    add(r, {"ExtrudeSrfToPoint", {}, "Extrude a surface to a point (a closed pyramid or cone)", "Surfaces",
            Persona::All, {srfIn("Surfaces to extrude"), pt("Point to extrude to")},
            [fresh](CommandContext& c) {
              for (auto& s : c.shapes(0)) c.addResult(fresh(srf::extrudeSrfToPoint(s, c.point(1)), "srftopt"));
            }});
    {
      auto along = [fresh](const char* name, const char* help, InputSpec what) {
        return CommandDef{name, {}, help, "Surfaces", Persona::All, {what, [] {
                                                                       InputSpec p = objs("Path curve", isCurve, 1, false);
                                                                       p.acceptEdges = true;
                                                                       return p;
                                                                     }()},
                          [fresh](CommandContext& c) {
                            auto path = c.shapes(1)[0];
                            for (auto& s : c.shapes(0)) c.addResult(fresh(srf::extrudeAlongCurve(s, path), "along"));
                          }};
      };
      add(r, along("ExtrudeSrfAlongCrv", "Extrude surfaces along a path curve into solids", srfIn("Surfaces to extrude")));
      add(r, along("ExtrudeCrvAlongCrv", "Extrude curves along a path curve", crv("Curves to extrude")));
    }
    add(r, {"Intersect", {}, "Curves and points where objects meet", "Surfaces", Persona::All,
            {objs("Objects to intersect", notEmpty, 2)},
            [](CommandContext& c) {
              const auto in = c.shapes(0);
              if (std::none_of(in.begin(), in.end(), [](const TopoDS_Shape& s) { return mesh::isMesh(s); })) {
                for (auto& s : srf::intersect(in, c.doc().state().absoluteTolerance)) c.addResult({s, {}});
                return;
              }
              std::vector<Mesh> m;
              for (auto& s : in) {
                if (auto have = mesh::of(s)) m.push_back(*have);
                else if (TopExp_Explorer(s, TopAbs_FACE).More())
                  m.push_back(mesh::fromShape(s, std::clamp(geom::boundingBox(s).diagonal() * 0.001, 1e-4, 20.0), 12, 0, false));
                else throw GeometryError("a mesh is intersected with meshes and surfaces; curves and points are not supported there yet");
              }
              for (std::size_t i = 0; i < m.size(); ++i)
                for (std::size_t j = i + 1; j < m.size(); ++j)
                  for (auto& line : mesh::meet(m[i], m[j])) {
                    auto pts = line;
                    const bool closed = pts.size() > 3 && (pts.front() - pts.back()).length() < 1e-9;
                    if (closed) pts.pop_back();
                    if (pts.size() > 1) c.addResult(geom::polyline(pts, closed));
                  }
              if (c.created.empty()) c.resultMessage = "They do not cross";
            }});
    add(r, {"IntersectTwoSets", {}, "Curves and points where objects of one set meet the other", "Surfaces",
            Persona::All, {objs("First set of objects", notEmpty), objs("Second set of objects", notEmpty)},
            [](CommandContext& c) {
              for (auto& s : srf::intersectTwoSets(c.shapes(0), c.shapes(1), c.doc().state().absoluteTolerance)) c.addResult({s, {}});
            }});
    {
      // Project and Pull: curves and points onto surfaces (and, for Project, meshes).
      auto putOn = [](CommandContext& c, bool pull) {
        const Answers a = c.a();
        const bool loose = a.on("Loose"), drop = a.on("DeleteInput");
        const std::string where = a.opt("OutputLayer");
        Vec3 dir = c.cplane().normal();
        if (!pull && a.on("Direction")) {
          dir = a.point("to") - a.point("from");
          if (dir.length() < 1e-9) throw GeometryError("the direction needs two different points");
          dir = dir.normalized();
        }
        std::vector<std::pair<ObjectId, TopoDS_Shape>> targets;
        for (auto id : c.objects(1)) {
          const TopoDS_Shape s = shapeOfRef(c.doc(), id);
          targets.push_back({refObject(id), mesh::isMesh(s) ? mesh::toBrep(*mesh::of(s), true) : s});
        }
        int missed = 0;
        std::string why = "nothing meets these objects";
        std::vector<ObjectId> used;
        for (auto id : c.objects(0)) {
          const auto source = c.doc().get(refObject(id));
          const LayerId layer = source->layer;
          const bool point = !isSubRef(id) && source->kind() == GeomKind::Point;
          const TopoDS_Shape shape = point ? source->shape.get() : named(c.doc(), id).shape;
          bool made = false;
          for (auto& [on, target] : targets) {
            std::vector<TopoDS_Shape> out;
            try {
              auto landed = [&](const Vec3& p) {
                if (pull) return geom::closestPoint(target, p);
                const auto hits = srf::alongLine({target}, p, dir);
                if (hits.empty()) throw GeometryError("part of it misses the surface along the construction plane normal");
                return hits.front();
              };
              if (point) {
                const Vec3 p = geom::boundingBox(shape).center();
                if (pull) out.push_back(geom::point(geom::closestPoint(target, p)).shape);
                else
                  for (auto& q : srf::alongLine({target}, p, dir)) out.push_back(geom::point(q).shape);
              } else if (loose) out.push_back(srf::movedPoles(shape, landed));
              else out = pull ? srf::pull({shape}, target) : srf::project({shape}, {target}, dir);
            } catch (const GeometryError& e) {
              why = e.what();
              continue;
            }
            for (auto& s : out) {
              const ObjectId added = c.addResult({s, {}});
              made = true;
              if (where == "Input" || where == "TargetObject") {
                Object o = *c.doc().get(added);
                o.layer = where == "Input" ? layer : c.doc().get(on)->layer;
                c.doc().replace(added, o);
              }
            }
          }
          if (!made) ++missed;
          else if (!isSubRef(id)) used.push_back(id);
        }
        if (c.created.empty()) throw GeometryError(why);
        if (missed) c.print(std::to_string(missed) + (missed == 1 ? " object does" : " objects do") + " not reach the target and made nothing");
        if (drop)
          for (auto id : used)
            if (c.doc().get(id)) c.doc().remove(id);
      };
      const auto options = std::vector<OptionSpec>{OptionSpec::toggle("Loose", false, false), OptionSpec::toggle("DeleteInput", false, false),
                                                   OptionSpec::list("OutputLayer", {"Current", "Input", "TargetObject"}, "Current")};
      auto what = [&](const std::string& prompt) {
        InputSpec s = objs(prompt, [](const Object& o) { return o.kind() == GeomKind::Curve || (o.kind() == GeomKind::Point && !o.annotation); });
        s.acceptEdges = true;
        return s;
      };
      InputSpec onto = objs("Surfaces or meshes to project onto", [](const Object& o) { return hasFaces(o) || o.kind() == GeomKind::Mesh; });
      onto.options = options;
      {
        InputSpec first = what("Curves and points to project");
        onto.options.push_back(OptionSpec::toggle("Direction", false, false));
        CommandDef d{"Project", {}, "Project curves and points onto surfaces or meshes along the construction plane normal, or two points (Direction); Loose, DeleteInput, OutputLayer",
                     "Surfaces", Persona::All, {first, onto}, [putOn](CommandContext& c) { putOn(c, false); }};
        // The two points of Direction are asked for last, so the objects keep their places.
        d.next = [in = d.inputs](const Answers& a) -> std::optional<InputSpec> {
          for (std::size_t i = 0; i < in.size(); ++i)
            if (const std::string key = std::to_string(i); !a.has(key)) {
              InputSpec s = in[i];
              s.key = key;
              return s;
            }
          if (a.on("Direction"))
            for (const auto& [prompt, key] : {std::pair{"Start of the direction", "from"}, std::pair{"End of the direction", "to"}})
              if (!a.has(key)) {
                InputSpec s = pt(prompt);
                s.key = key, s.options = in[1].options;
                return s;
              }
          return std::nullopt;
        };
        add(r, std::move(d));
      }
      InputSpec target = srfIn("Surface or mesh to pull onto", false);
      target.filter = [](const Object& o) { return hasFaces(o) || o.kind() == GeomKind::Mesh; };
      target.options = options;
      add(r, {"Pull", {}, "Pull curves and points onto a surface along its normals (Loose, DeleteInput, OutputLayer)", "Surfaces", Persona::All,
              {what("Curves and points to pull"), target}, [putOn](CommandContext& c) { putOn(c, true); }});
    }
    for (bool chamfer : {false, true}) {
      add(r, {chamfer ? "ChamferSrf" : "FilletSrf", {},
              chamfer ? "Bevel between two crossing surfaces, trimming them back; SecondDistance gives the second surface its own" : "Round between two crossing surfaces, trimming them back",
              "Surfaces", Persona::All,
              {ptOf("First surface, on the side to keep", surfaceToPick), ptOf("Second surface, on the side to keep", surfaceToPick),
               [chamfer] {
                 InputSpec size = num(chamfer ? "Chamfer distance" : "Radius", "5");
                 size.options = {OptionSpec::toggle("Trim", true), OptionSpec::toggle("Join", false, false)};
                 if (chamfer) size.options.push_back(OptionSpec::number("SecondDistance", "0", false));   // 0: the same on both
                 return size;
               }()},
              [chamfer](CommandContext& c) {
                auto under = [&](std::size_t i) {
                  ObjectId id = c.pointObject(i);
                  if (id != kNoObject) return id;
                  // A typed point: the nearest face, whether its own surface or one of a polysurface or solid.
                  const TopoDS_Shape at = geom::point(c.point(i)).shape;
                  double least = 1e300;
                  for (auto other : c.doc().objectIds()) {
                    const auto o = c.doc().get(other);
                    if (!o || !c.doc().isVisible(*o) || (o->kind() != GeomKind::Surface && o->kind() != GeomKind::PolySurface && o->kind() != GeomKind::Solid)) continue;
                    for (TopExp_Explorer f(o->shape, TopAbs_FACE); f.More(); f.Next())
                      if (const double d = geom::distance(f.Current(), at); d < least) least = d, id = other;
                  }
                  if (id == kNoObject) throw GeometryError("no surface near that point");
                  return id;
                };
                ObjectId ia = under(0), ib = under(1);
                // A face of a polysurface or solid comes away as a surface of its own, and that is what is rounded.
                auto ownFace = [&](ObjectId& id, const Vec3& at) {
                  const Object whole = *c.doc().get(id);
                  TopTools_IndexedMapOfShape faces;
                  TopExp::MapShapes(whole.shape, TopAbs_FACE, faces);
                  if (faces.Extent() < 2) return;
                  const TopoDS_Vertex v = BRepBuilderAPI_MakeVertex(gp_Pnt(at.x, at.y, at.z));
                  int best = 1;
                  double least = 1e300;
                  for (int i = 1; i <= faces.Extent(); ++i) {
                    BRepExtrema_DistShapeShape d(v, faces(i));
                    if (d.IsDone() && d.Value() < least) least = d.Value(), best = i;
                  }
                  auto [rest, out] = srf::extractFaces(whole.shape, {faces(best)});
                  Object o = whole;
                  o.shape = rest;
                  o.names = nameFresh(rest, nextTag("rest"));
                  c.doc().replace(id, o);
                  o.id = kNoObject, o.shape = out.front(), o.names = nameFresh(out.front(), nextTag("face")), o.history.reset();
                  id = c.doc().add(std::move(o));
                };
                if (ia == ib) {
                  const auto before = c.doc().get(ia)->shape;
                  ownFace(ia, c.point(0));
                  ownFace(ib, c.point(1));
                  if (c.doc().get(ia)->shape.IsSame(before) || ia == ib) throw GeometryError("pick two different surfaces");
                } else {
                  ownFace(ia, c.point(0));
                  ownFace(ib, c.point(1));
                }
                auto res = srf::filletSrf(c.doc().get(ia)->shape, c.point(0), c.doc().get(ib)->shape, c.point(1),
                                          c.number(2), chamfer, c.a().num("SecondDistance", 0));
                if (c.a().on("Join") && c.a().opt("Trim") != "No") {   // the two sides and the blend as one, in the first's place
                  std::vector<TopoDS_Shape> parts{res.a};
                  parts.insert(parts.end(), res.blend.begin(), res.blend.end());
                  parts.push_back(res.b);
                  Object o = *c.doc().get(ia);
                  o.shape = nurbs::joinSurfaces(parts, std::max(c.doc().state().absoluteTolerance, 1e-4), false);
                  o.names = nameFresh(o.shape, nextTag("filleted"));
                  c.doc().replace(ia, o);
                  c.doc().remove(ib);
                  c.created.push_back(ia);
                  return;
                }
                for (auto [id, sh] : {std::pair{ia, res.a}, std::pair{ib, res.b}}) {
                  if (c.a().opt("Trim") == "No") break;   // the blend alone
                  Object o = *c.doc().get(id);
                  o.shape = sh;
                  o.names = nameFresh(sh, nextTag("filleted"));
                  c.doc().replace(id, o);
                }
                for (auto& f : res.blend) c.addResult({f, nameFresh(f, nextTag(chamfer ? "chamfer" : "fillet"))});
              }});
    }
    // Shown and run by the app (control points need a viewport); here they only explain themselves.
    add(r, {"PointsOn", {}, "Show control points of the selected curves and surfaces (F10)", "Surfaces", Persona::All, {},
            [](CommandContext&) { throw GeometryError("PointsOn works in the app's viewports"); }});
    add(r, {"PointsOff", {}, "Hide control points (F11)", "Surfaces", Persona::All, {},
            [](CommandContext&) { throw GeometryError("PointsOff works in the app's viewports"); }});
    registerMaterialCommands(r);
    registerMappingCommands(r);
    for (auto [n, h] : {std::pair{"Zebra", "Zebra stripe analysis in shaded views (Vertical, Thin, Thick or a number of stripes)"}, std::pair{"ZebraOff", "Turn zebra stripes off"},
                        std::pair{"EMap", "Environment map analysis in shaded views"}, std::pair{"EMapOff", "Turn the environment map off"},
                        std::pair{"SetDisplayMode", "Wireframe, Shaded or Rendered for the active view"},
                        std::pair{"CurvatureGraph", "Curvature comb on the selected curves"},
                        std::pair{"CurvatureGraphOff", "Hide curvature combs"},
                        std::pair{"DraftAngleAnalysis", "Colour faces by their draft angle to the construction plane (give the angles, or Direction=X)"},
                        std::pair{"CurvatureAnalysis", "Colour surfaces by curvature (give the radius to show red)"},
                        std::pair{"CurvatureAnalysisOff", "Turn curvature colours off"},
                        std::pair{"DraftAngleAnalysisOff", "Turn draft angle colours off"},
                        std::pair{"ShowEdges", "Show naked (open) edges of surfaces and polysurfaces"},
                        std::pair{"ShowEdgesOff", "Hide naked edges"}})
      add(r, {n, {}, h, "Analysis", Persona::All, {}, [](CommandContext&) { throw GeometryError("this works in the app's viewports"); }});
    add(r, {"Fin", {}, "A strip standing out from a surface along a curve on it", "Surfaces", Persona::All,
            {crv("Curve on the surface", 1, false), srfIn("Surface", false), num("Height", "20")},
            [fresh](CommandContext& c) { c.addResult(fresh(srf::fin(c.shapes(0)[0], c.shapes(1)[0], c.number(2)), "fin")); }});
    {
      InputSpec along = crv("Curve", 1, false);
      along.options = {OptionSpec::toggle("BothSides", false, false)};
      InputSpec wide = pt("Offset distance, or a point to go through");
      wide.orNumber = true, wide.defaultValue = "20", wide.rubberBand = false;
      along.key = "0", wide.key = "1";
      CommandDef strip{"Ribbon", {}, "A flat strip from a curve and its offset: a distance, or a point it goes through (BothSides for one each way)", "Surfaces",
                       Persona::All, {along, wide},
                       [fresh](CommandContext& c) {
                         const Answers a = c.a();
                         const TopoDS_Shape curve = c.shapes(0)[0];
                         const Vec3 up = c.cplane().normal();
                         double d = a.isNumber("1") ? a.number("1") : 0;
                         if (a.isPoint("1")) {   // through the point, on the side the point is
                           const Vec3 p = a.point("1");
                           Vec3 off = p - geom::closestPoint(curve, p);
                           off = off - up * off.dot(up);
                           const double size = off.length();
                           if (size < 1e-9) throw GeometryError("the point has to be beside the curve");
                           const TopoDS_Shape at = geom::point(p - up * (p - geom::closestPoint(curve, p)).dot(up)).shape;
                           const double one = geom::distance(srf::ribbon(curve, up, size), at), other = geom::distance(srf::ribbon(curve, up, -size), at);
                           d = one <= other ? size : -size;
                         }
                         c.addResult(fresh(srf::ribbon(curve, up, d), "ribbon"));
                         if (a.on("BothSides")) c.addResult(fresh(srf::ribbon(curve, up, -d), "ribbon"));
                       }};
      strip.next = [in = strip.inputs](const Answers& a) -> std::optional<InputSpec> {
        for (auto& s : in)
          if (!a.has(s.key)) return s;
        return std::nullopt;
      };
      add(r, std::move(strip));
    }
    {
      InputSpec on = onPicked(pts("Points on the surface", 2));
      on.options = {OptionSpec::toggle("Closed", false, false)};
      CommandDef d{"InterpCrvOnSrf", {}, "A smooth curve through points, lying on a surface (Closed)", "Surfaces", Persona::All,
                   {srfIn("Surface", false), on}, [](CommandContext& c) {
                     c.addResult({srf::interpCrvOnSrf(c.shapes(0)[0], c.points(1), c.a().on("Closed")), {}});
                   }};
      d.preview = [](CommandContext& c, CommandPreview& out) {
        std::vector<Vec3> p;
        for (const Vec3& q : c.points(1))   // the cursor resting on the last point adds nothing
          if (p.empty() || (q - p.back()).length() > 1e-9) p.push_back(q);
        if (p.size() >= 2) out.shapes.push_back(srf::interpCrvOnSrf(c.shapes(0)[0], p, c.a().on("Closed") && p.size() >= 3));
      };
      add(r, std::move(d));
    }
    InputSpec unrolled = srfIn("Surfaces to unroll");
    unrolled.options = {OptionSpec::toggle("Explode", false), OptionSpec::toggle("Labels", false), OptionSpec::toggle("Curves", false, false)};
    unrolled.key = "0";
    CommandDef unroll{"UnrollSrf", {"Unroll", "UnrollSrfUV"}, "Lay surfaces that unroll without stretching (flat, cylinder, cone, straight lofts) flat on the XY plane, beside them; "
            "faces stay joined unless Explode=Yes; Labels=Yes puts the same number on each edge and on its flat copy",
            "Surfaces", Persona::All, {unrolled},
            [](CommandContext& c) {
              // Curves and points on the surfaces, sampled; each edge of a curve by itself, so that its corners stay.
              std::vector<srf::UnrollCarry> carried;
              if (c.a().on("Curves"))
                for (auto id : c.a().objects("carry")) {
                  const auto o = c.doc().get(id);
                  if (!o || o->shape.IsNull()) continue;
                  if (o->kind() == GeomKind::Point) {
                    carried.push_back({{geom::centroid(o->shape)}, {}});
                    continue;
                  }
                  for (TopExp_Explorer e(o->shape, TopAbs_EDGE); e.More(); e.Next()) {
                    const BRepAdaptor_Curve curve(TopoDS::Edge(e.Current()));
                    srf::UnrollCarry k;
                    for (int i = 0; i <= 200; ++i) k.along.push_back(occ::toVec(curve.Value(curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * i / 200)));
                    carried.push_back(std::move(k));
                  }
                }
              std::size_t lost = 0;
              std::vector<bool> found_any(carried.size(), false);
              int skipped = 0;
              double was = 0, now = 0;   // areas, to say when the flat piece is not the same size
              const bool labelled = c.a().on("Labels");
              auto dot = [&](const Vec3& at, int number) {
                Annotation n;
                n.kind = "Dot", n.points = {at}, n.plane = Plane::worldXY(), n.text = std::to_string(number);
                n.plane.origin = at;
                n.style = c.doc().state().annotationStyle;
                annotation::resolve(c.doc(), n);
                annotation::override_(n, "TextHeight", "14");
                Object o;
                o.shape = drafting::build(n);
                o.annotation = n;
                c.created.push_back(c.doc().add(std::move(o)));
              };
              for (auto& s : c.shapes(0)) {
                // Every face that unrolls exactly, laid in a row to the right of the original, on the ground.
                auto bb = geom::boundingBox(s, true);
                double x = bb.max.x + 20;
                auto layDown = [&](const TopoDS_Shape& f) {
                  auto fb = geom::boundingBox(f, true);
                  const Vec3 by{x - fb.min.x, bb.min.y - fb.min.y, -fb.min.z};
                  c.addResult({geom::move({f, {}}, by).shape, {}});
                  x += fb.size().x + 20;
                  return by;
                };
                // Labels: the edges of this object, numbered as they are met.
                TopTools_IndexedMapOfShape edges;
                TopExp::MapShapes(s, TopAbs_EDGE, edges);
                std::set<int> onModel;
                auto mark = [&](const std::vector<srf::UnrollLabel>& found, int piece, const Vec3& by) {
                  std::set<std::tuple<int, long long, long long>> placed;   // a joined edge is met from both its faces
                  for (auto& l : found) {
                    if (l.piece != piece) continue;
                    const int number = edges.FindIndex(l.edge);
                    if (onModel.insert(number).second) dot(l.model, number);
                    const Vec3 at = l.flat + by;
                    if (placed.insert({number, std::llround(at.x * 1e3), std::llround(at.y * 1e3)}).second) dot(at, number);
                  }
                };
                // The carried curves as they lie on one flat piece.
                auto draw = [&](int piece, const Vec3& by) {
                  for (std::size_t i = 0; i < carried.size(); ++i)
                    for (auto& [on, run] : carried[i].flat) {
                      if (on != piece || run.empty()) continue;
                      found_any[i] = true;
                      std::vector<Vec3> at;
                      for (auto& p : run)
                        if (at.empty() || (p + by - at.back()).length() > 1e-7) at.push_back(p + by);
                      if (carried[i].along.size() == 1) {
                        c.addResult(geom::point(at.front()));
                        continue;
                      }
                      if (at.size() < 2) continue;
                      const Vec3 chord = at.back() - at.front();
                      double off = 0;
                      for (auto& p : at)
                        if (chord.length() > 1e-9) off = std::max(off, (p - at.front()).cross(chord).length() / chord.length());
                      if (chord.length() > 1e-9 && off < 1e-5) c.addResult(geom::line(at.front(), at.back()));
                      else {
                        const bool closed = at.size() > 3 && (at.front() - at.back()).length() < 1e-6;
                        if (closed) at.pop_back();
                        c.addResult(geom::interpCurve(at, closed));
                      }
                    }
                };
                TopTools_IndexedMapOfShape count;
                TopExp::MapShapes(s, TopAbs_FACE, count);
                if (count.Extent() > 1 && c.a().opt("Explode") != "Yes") {
                  try {
                    int missed = 0;
                    std::vector<srf::UnrollLabel> found;
                    const auto pieces = srf::unrollJoined(s, &missed, labelled ? &found : nullptr, carried.empty() ? nullptr : &carried);
                    skipped += missed;
                    double whole = 0;
                    for (std::size_t i = 0; i < pieces.size(); ++i) {
                      whole += geom::area(pieces[i]);
                      const Vec3 by = layDown(pieces[i]);
                      mark(found, int(i), by), draw(int(i), by);
                    }
                    if (!missed) was += geom::area(s), now += whole;
                  } catch (const GeometryError&) {
                    skipped += count.Extent();
                  }
                  continue;
                }
                for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
                  TopoDS_Shape f;
                  std::vector<srf::UnrollLabel> found;
                  try {
                    f = labelled || !carried.empty() ? srf::unrollJoined(e.Current(), nullptr, &found, &carried).front() : srf::unrollSrf(e.Current());
                  } catch (const GeometryError&) {
                    ++skipped;
                    continue;
                  }
                  was += geom::area(e.Current()), now += geom::area(f);
                  const Vec3 by = layDown(f);
                  mark(found, 0, by), draw(0, by);
                }
              }
              lost = std::size_t(std::count(found_any.begin(), found_any.end(), false));
              if (lost) c.print(std::to_string(lost) + (lost == 1 ? " curve or point does" : " curves or points do") + " not lie on a face that unrolls, and stayed behind");
              if (was > 0 && std::abs(now - was) > 1e-3 * was) {
                char line[120];
                std::snprintf(line, sizeof line, "The flat pieces are %.2f%% %s in area than the surface", std::abs(now - was) / was * 100, now > was ? "larger" : "smaller");
                c.print(line);
              }
              if (skipped) c.print(std::to_string(skipped) + " face(s) could not be unrolled (only flat, cylindrical and conical faces unroll exactly)");
              if (c.created.empty()) throw GeometryError("nothing here unrolls exactly (only flat, cylindrical and conical faces do)");
            }};
    unroll.next = [unrolled](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("0")) return unrolled;
      if (a.on("Curves") && !a.has("carry")) {
        InputSpec s = objs("Curves and points on the surfaces", [](const Object& o) { return o.kind() == GeomKind::Curve || o.kind() == GeomKind::Point; });
        s.key = "carry", s.fresh = true;
        return s;
      }
      return std::nullopt;
    };
    add(r, std::move(unroll));
    auto replaceEach = [](CommandContext& c, std::size_t input, std::function<TopoDS_Shape(const TopoDS_Shape&)> op,
                          const char* tag) {
      for (auto id : c.objects(input)) {
        Object o = *c.doc().get(id);
        o.shape = op(o.shape);
        o.names = nameFresh(o.shape, nextTag(tag));
        c.doc().replace(id, o);
        c.created.push_back(id);
      }
    };
    {
      InputSpec in = srfIn("Surfaces or polysurfaces");
      in.options = {OptionSpec::toggle("KeepTrimObjects", false, false)};
      add(r, {"UntrimAll", {}, "Remove every trim from every face of surfaces and polysurfaces (KeepTrimObjects)", "Surfaces",
              Persona::All, {in},
              [replaceEach](CommandContext& c) {
                std::vector<TopoDS_Shape> loops;
                if (c.a().opt("KeepTrimObjects") == "Yes")
                  for (auto id : c.objects(0))
                    for (TopExp_Explorer w(c.doc().get(id)->shape, TopAbs_WIRE); w.More(); w.Next()) loops.push_back(w.Current());
                replaceEach(c, 0, srf::untrimAll, "untrim");
                for (auto& w : loops) c.addResult({w, {}});
              }});
    }
    InputSpec degree = num("Degree", "3");
    degree.options = {OptionSpec::toggle("DeleteInput", true)};
    add(r, {"RebuildUV", {}, "Rebuild a surface with its own point count in each direction; DeleteInput=No keeps the old one", "Surfaces", Persona::All,
            {objs("Surfaces", [](const Object& o) { return o.kind() == GeomKind::Surface; }), num("U point count", "10"),
             num("V point count", "10"), degree},
            [replaceEach](CommandContext& c) {
              int u = c.integer(1), v = c.integer(2), d = c.integer(3);
              if (c.a().opt("DeleteInput") != "No") {
                replaceEach(c, 0, [=](const TopoDS_Shape& s) { return srf::rebuildUV(s, u, v, d); }, "rebuild");
                return;
              }
              for (auto id : c.objects(0)) {
                const Object src = *c.doc().get(id);
                addBeside(c, src, srf::rebuildUV(src.shape, u, v, d), "rebuild");
              }
            }});
    add(r, {"MergeAllEdges", {}, "Merge every run of edges that meet smoothly, so polysurfaces have fewer edges", "Surfaces",
            Persona::All, {srfIn("Polysurfaces")},
            [replaceEach](CommandContext& c) { replaceEach(c, 0, srf::mergeAllEdges, "merged"); }});
    add(r, {"RebuildEdges", {}, "Rebuild edge curves from the trims, to repair badly made models", "Surfaces",
            Persona::All, {srfIn("Surfaces or polysurfaces")},
            [replaceEach](CommandContext& c) { replaceEach(c, 0, srf::rebuildEdges, "edges"); }});
    add(r, {"CreateUVCrv", {}, "Lay a surface's trim curves flat on the XY plane in its (u, v) space", "Surfaces",
            Persona::All, {srfIn("Surface", false)},
            [](CommandContext& c) {
              for (auto& w : srf::createUVCrv(c.shapes(0)[0])) c.addResult({w, {}});
            }});
    add(r, {"EvaluateUVPt", {}, "Report the (u, v) parameters of a point on a surface", "Surfaces", Persona::All,
            {srfIn("Surface", false), onPicked(pt("Point on the surface"))},
            [](CommandContext& c) {
              auto [u, v] = srf::evaluateUV(c.shapes(0)[0], c.point(1));
              char buf[96];
              std::snprintf(buf, sizeof buf, "u = %.6g, v = %.6g", u, v);
              c.print(buf);
            }});
    add(r, {"SrfPtGrid", {}, "A surface through a grid of points, given row by row", "Surfaces", Persona::All,
            {num("Number of rows", "3"), pts("Points, row by row", 4)},
            [fresh](CommandContext& c) { c.addResult(fresh(srf::srfPtGrid(c.points(1), c.integer(0)), "ptgrid")); }});
    add(r, {"Heightfield", {}, "A surface from an image's brightness (white is high)", "Surfaces", Persona::All,
            {text("Image file", ""), pt("Corner"), sized(num("Width", "1000")), sized(num("Depth", "1000")),
             sized(num("Height for white", "100")), num("Samples each way", "50")},
            [fresh](CommandContext& c) {
              std::string path = c.text(0);
              if (path.size() > 1 && path.front() == '"' && path.back() == '"') path = path.substr(1, path.size() - 2);
              int n = c.integer(5);
              Plane on = c.cplane();
              on.origin = c.point(1);
              c.addResult(fresh(srf::heightfield(path, on, c.number(2), c.number(3), c.number(4), n, n), "height"));
            }});
    add(r, {"SrfControlPtGrid", {}, "A surface whose control points are a grid of points, given row by row", "Surfaces",
            Persona::All, {num("Number of rows", "3"), num("Degree", "3"), pts("Control points, row by row", 4)},
            [fresh](CommandContext& c) {
              c.addResult(fresh(srf::srfControlPtGrid(c.points(2), c.integer(0), c.integer(1)), "ctrlgrid"));
            }});
    add(r, {"Reparameterize", {}, "Set the parameter range (domain) of curves and surfaces", "Surfaces", Persona::All,
            {objs("Curves or surfaces", notMesh), choice("Domain", {"Automatic", "Unit", "Custom"}, "Automatic"),
             num("U start", "0"), num("U end", "1"), num("V start", "0"), num("V end", "1")},
            [](CommandContext& c) {
              std::string how = c.text(1);
              for (auto id : c.objects(0)) {
                Object o = *c.doc().get(id);
                double u0 = 0, u1 = 1, v0 = 0, v1 = 1;
                if (how == "Automatic") u1 = srf::naturalLength(o.shape, false), v1 = srf::naturalLength(o.shape, true);
                if (how == "Custom") u0 = c.number(2), u1 = c.number(3), v0 = c.number(4), v1 = c.number(5);
                o.shape = srf::reparameterize(o.shape, u0, u1, v0, v1);
                c.doc().replace(id, o);
                c.created.push_back(id);
                c.print("#" + std::to_string(id) + ": u " + fmt(u0) + " to " + fmt(u1) +
                        (TopExp_Explorer(o.shape, TopAbs_FACE).More() ? ", v " + fmt(v0) + " to " + fmt(v1) : ""));
              }
            }});
    add(r, {"ApplyCrv", {"ApplyCurves"}, "Wrap curves drawn on the XY plane onto a surface, reading x and y as its (u, v)", "Surfaces",
            Persona::All, {crv("Curves to apply"), srfIn("Surface", false)},
            [fresh](CommandContext& c) {
              auto s = c.shapes(1)[0];
              for (auto& cv : c.shapes(0)) c.addResult(fresh(srf::applyCrv(cv, s), "applycrv"));
            }});
    add(r, {"CurveThroughSrfControlPt", {}, "Interpolated curve through one row of a surface's control points",
            "Surfaces", Persona::All, {srfIn("Surface", false), pt("Control point in the row"), choice("Direction", {"U", "V"}, "U")},
            [fresh](CommandContext& c) {
              c.addResult(fresh(srf::curveThroughSrfControlPt(c.shapes(0)[0], c.point(1), c.text(2) == "V"), "ctrlrow"));
            }});
    add(r, {"ShrinkTrimmedSrfToEdge", {}, "Cut a trimmed surface's underlying surface down to its trim edges", "Surfaces",
            Persona::All, {srfIn("Trimmed surfaces")},
            [replaceEach](CommandContext& c) { replaceEach(c, 0, srf::shrinkTrimmedSrfToEdge, "shrink"); }});
    {
      InputSpec face1 = objs("Face to split", hasFaces, 1, false);
      face1.acceptFaces = true, face1.fresh = true;
      CommandDef sf{"SplitFace", {}, "Split one face of a polysurface with curves seen along the construction plane normal, "
                    "or pulled onto it first (Pull), or with Isocurve along the face's own lines through picked points", "Surfaces", Persona::All, {face1, crv("Cutting curves")},
                    [](CommandContext& c) {
                      ObjectId ref = c.object(0);
                      if (!isFaceRef(ref)) throw GeometryError("pick a face (click it, or type #object.fN)");
                      ObjectId id = refObject(ref);
                      Object o = *c.doc().get(id);
                      if (c.a().on("Isocurve")) {
                        const std::string way = c.a().opt("Direction").empty() ? "U" : c.a().opt("Direction");
                        o.shape = srf::splitFaceAtIsocurves(o.shape, shapeOfRef(c.doc(), ref), c.points(1), way);
                      } else {
                        const TopoDS_Shape face = shapeOfRef(c.doc(), ref);
                        std::vector<TopoDS_Shape> cutters;
                        if (c.a().on("Draw")) {
                          std::vector<Vec3> at = c.points(1);
                          const bool closed = at.size() > 2 && (at.front() - at.back()).length() < 1e-6;
                          if (closed) at.pop_back();
                          if (at.size() < 2) throw GeometryError("draw the cut with two points or more");
                          cutters.push_back(geom::polyline(at, closed).shape);
                        } else
                          cutters = c.shapes(1);
                        if (c.a().on("Pull")) cutters = srf::pull(cutters, face);   // onto the face first, square to it
                        // Curves that lie on a flat face cut it where they are, so that a side wall can be split too.
                        Vec3 along = c.cplane().normal();
                        const BRepAdaptor_Surface under(TopoDS::Face(face));
                        if (under.GetType() == GeomAbs_Plane) {
                          const gp_Pln pl = under.Plane();
                          bool on = true;
                          for (auto& curve : cutters)
                            for (TopExp_Explorer e(curve, TopAbs_EDGE); e.More(); e.Next()) {
                              const BRepAdaptor_Curve k(TopoDS::Edge(e.Current()));
                              for (int i = 0; i <= 8; ++i)
                                on = on && pl.Distance(k.Value(k.FirstParameter() + (k.LastParameter() - k.FirstParameter()) * i / 8)) < 1e-5;
                            }
                          if (on) along = occ::toVec(pl.Axis().Direction());
                        }
                        o.shape = srf::splitFace(o.shape, face, cutters, along);
                      }
                      o.names = nameFresh(o.shape, nextTag("splitface"));
                      c.doc().replace(id, o);
                      c.created.push_back(id);
                    }};
      sf.next = [face1, cutters = crv("Cutting curves")](const Answers& a) -> std::optional<InputSpec> {
        if (!a.has("0")) {
          InputSpec s = face1;
          s.key = "0";
          return s;
        }
        if (a.has("1")) return std::nullopt;
        InputSpec s = a.on("Isocurve") ? pts("Points on the face to split through", 1) : a.on("Draw") ? pts("Points of the cut on the face", 2) : cutters;
        s.key = "1";
        if (a.on("Isocurve")) s.options = {OptionSpec::list("Direction", {"U", "V", "Both"}, "U")};
        else s.options = {OptionSpec::action("Isocurve"), OptionSpec::toggle("Draw", a.on("Draw"), false), OptionSpec::toggle("Pull", a.on("Pull"), false)};
        return s;
      };
      add(r, std::move(sf));
      InputSpec edge1 = objs("Edge to split", notEmpty, 1, false);
      edge1.acceptEdges = true;
      add(r, {"SplitEdge", {}, "Split an edge in two at a point", "Surfaces", Persona::All,
              {edge1, onPicked(pt("Point on the edge"))},
              [](CommandContext& c) {
                ObjectId ref = c.object(0);
                if (!isEdgeRef(ref)) throw GeometryError("pick an edge (click it, or type #object.eN)");
                ObjectId id = refObject(ref);
                Object o = *c.doc().get(id);
                o.shape = srf::splitEdge(o.shape, shapeOfRef(c.doc(), ref), c.point(1));
                o.names = nameFresh(o.shape, nextTag("splitedge"));
                c.doc().replace(id, o);
                c.created.push_back(id);
              }});
    }
    {
      InputSpec edge = srfIn("Edge to merge, or a polysurface for all its edges", false);
      edge.acceptEdges = true;
      add(r, {"MergeEdge", {}, "Merge an edge with those that run smoothly on from it", "Surfaces", Persona::All, {edge},
              [](CommandContext& c) {
                const ObjectId ref = c.object(0), id = refObject(ref);
                Object o = *c.doc().get(id);
                o.shape = isEdgeRef(ref) ? srf::mergeEdge(o.shape, shapeOfRef(c.doc(), ref)) : srf::mergeEdge(o.shape);
                o.names = nameFresh(o.shape, nextTag("mergeedge"));
                c.doc().replace(id, o);
                c.created.push_back(id);
              }});
    }
    InputSpec fineness = num("Samples each way", "40");
    fineness.options = {OptionSpec::number("SamplesV", "0", false), OptionSpec::number("Spacing", "0", false),
                        OptionSpec::list("Objects", {"Visible", "Selected"}, "Visible")};
    add(r, {"Drape", {}, "Lay a surface over the objects below a rectangle, like a sheet dropped on them (SamplesV, Spacing, Objects=Selected)", "Surfaces",
            Persona::All, {pt("First corner"), pt("Other corner"), fineness},
            [fresh](CommandContext& c) {
              const bool picked = c.a().opt("Objects") == "Selected";
              const auto& chosen = c.doc().selection();
              std::vector<TopoDS_Shape> targets;
              for (auto id : c.doc().objectIds())
                if (auto o = c.doc().get(id); o && c.doc().isVisible(*o) && TopExp_Explorer(o->shape, TopAbs_FACE).More() &&
                                              (!picked || std::find(chosen.begin(), chosen.end(), id) != chosen.end()))
                  targets.push_back(o->shape);
              int nu = c.integer(2), nv = c.a().num("SamplesV", 0) > 0 ? int(std::lround(c.a().num("SamplesV", 0))) : nu;
              // Spacing: the counts follow from the size of the rectangle on the construction plane.
              if (const double gap = c.a().num("Spacing", 0); gap > 0) {
                const Vec3 across = c.point(1) - c.point(0);
                const Plane cp = c.cplane();
                nu = int(std::clamp(std::ceil(std::abs(across.dot(cp.xAxis)) / gap) + 1, 2.0, 300.0));
                nv = int(std::clamp(std::ceil(std::abs(across.dot(cp.yAxis)) / gap) + 1, 2.0, 300.0));
              }
              c.addResult(fresh(srf::drape(targets, c.point(0), c.point(1), c.cplane().normal() * -1.0, nu, nv), "drape"));
            }});
    InputSpec fitTolerance = sized(num("Fitting tolerance", "0.01"));
    fitTolerance.options = {OptionSpec::toggle("DeleteInput", true)};
    add(r, {"FitSrf", {}, "Refit surfaces with fewer control points within a tolerance; DeleteInput=No keeps the old ones", "Surfaces",
            Persona::All,
            {objs("Single surfaces", [](const Object& o) { return o.kind() == GeomKind::Surface; }), num("Degree", "3"), fitTolerance},
            [replaceEach](CommandContext& c) {
              int d = c.integer(1);
              double t = c.number(2);
              if (c.a().opt("DeleteInput") != "No") {
                replaceEach(c, 0, [=](const TopoDS_Shape& s) { return srf::fitSrf(s, d, t); }, "fit");
                return;
              }
              for (auto id : c.objects(0)) {
                const Object src = *c.doc().get(id);
                addBeside(c, src, srf::fitSrf(src.shape, d, t), "fit");
              }
            }});
    InputSpec over = srfIn("Surface, or one face", false);
    over.acceptFaces = true;
    add(r, {"ArraySrf", {}, "Copies of objects in rows and columns over a surface or one face of a solid, following its normal", "Surfaces",
            Persona::All, {objs("Objects to array"), pt("Base point"), over, num("Number in U", "4"),
             num("Number in V", "3")},
            [](CommandContext& c) {
              Plane cp = c.cplane();
              gp_Ax3 from(occ::P(c.point(1)), occ::D(cp.normal()), occ::D(cp.xAxis));
              for (auto& fr : srf::frameGrid(c.shapes(2)[0], c.integer(3), c.integer(4))) {
                gp_Ax3 to(occ::P(fr.origin), occ::D(fr.normal), occ::D(fr.xAxis));
                gp_Trsf t;
                t.SetDisplacement(from, to);
                for (auto id : c.objects(0))
                  c.created.push_back(applyTransform(c, id, geom::transform(named(c.doc(), id), t), trsfMap(t), "arraysrf"));
              }
            }});
    // ---- sixth set
    add(r, {"Silhouette", {}, "Outline curves of objects as seen in the view", "Surfaces",
            Persona::All, {srfIn("Objects")},
            [fresh](CommandContext& c) {
              int n = 0;
              for (auto& s : c.shapes(0))
                for (auto& cv : srf::silhouette(s, towardViewer(c) * -1.0)) c.addResult(fresh(cv, "silhouette")), ++n;
              c.print(std::to_string(n) + " outline curve" + (n == 1 ? "" : "s"));
            }});
    add(r, {"DraftCurve", {"DraftAngleCurve"}, "Curves where surfaces turn through a draft angle to the construction plane (0: the parting line)", "Surfaces",
            Persona::All, {srfIn("Objects"), num("Draft angle (degrees)", "0")},
            [fresh](CommandContext& c) {
              int n = 0;
              std::string why;
              for (auto& s : c.shapes(0)) try {
                  for (auto& cv : srf::draftCurves(s, c.cplane().normal(), c.number(1))) c.addResult(fresh(cv, "draft")), ++n;
                } catch (const GeometryError& e) {
                  why = e.what();
                }
              if (!n) throw GeometryError(why);
              c.print(std::to_string(n) + " draft curve" + (n == 1 ? "" : "s"));
            }});
    add(r, {"ConnectSrf", {}, "Extend or trim two surfaces so they meet", "Surfaces", Persona::All,
            {srfIn("First surface", false), onPicked(pt("Point near its edge to extend")), srfIn("Second surface", false),
             onPicked(pt("Point near its edge to extend"), 2)},
            [](CommandContext& c) {
              TopoDS_Shape bOut;
              auto aOut = srf::connectSrf(c.shapes(0)[0], c.point(1), c.shapes(2)[0], c.point(3), bOut);
              for (auto [idx, sh] : {std::pair{0, aOut}, std::pair{2, bOut}}) {
                ObjectId id = c.object(std::size_t(idx));
                if (idx == 2 && id == c.object(0)) break;  // two faces of one object: done above
                Object o = *c.doc().get(id);
                if (srf::openEdges(sh) > srf::openEdges(o.shape))
                  c.print("#" + std::to_string(id) + ": the changed face no longer meets its neighbours everywhere; no face was removed");
                o.shape = sh;
                o.names = nameFresh(sh, nextTag("connect"));
                c.doc().replace(id, o);
                c.created.push_back(id);
              }
            }});
    add(r, {"DevLoft", {}, "A developable (unrollable) surface between two rails", "Surfaces", Persona::All,
            {crv("First rail", 1, false), crv("Second rail", 1, false), num("Number of rulings", "24")},
            [fresh](CommandContext& c) {
              std::string note;
              c.addResult(fresh(srf::devLoft(c.shapes(0)[0], c.shapes(1)[0], c.integer(2), &note), "devloft"));
              if (!note.empty()) c.resultMessage = note;
            }});
    add(r, {"FitCurveToSurface", {}, "Fit curves onto a surface so they lie on it", "Surfaces", Persona::All,
            {crv("Curves"), srfIn("Surface", false)},
            [fresh](CommandContext& c) {
              for (auto& cv : c.shapes(0)) c.addResult(fresh(srf::fitCurveToSurface(cv, c.shapes(1)[0]), "fitcrv"));
            }});
    {
      InputSpec edge1 = objs("Surface edge", notEmpty, 1, false);
      edge1.acceptEdges = true;
      add(r, {"SetSurfaceTangent", {}, "Set the direction a surface leaves one of its untrimmed edges", "Surfaces",
              Persona::All, {edge1, pt("Start of tangent direction"), pt("End of tangent direction")},
              [](CommandContext& c) {
                ObjectId ref = c.object(0);
                if (!isEdgeRef(ref)) throw GeometryError("pick a surface edge (click it, or type #object.eN)");
                ObjectId id = refObject(ref);
                Object o = *c.doc().get(id);
                const int open = srf::openEdges(o.shape);
                o.shape = srf::setSurfaceTangent(o.shape, shapeOfRef(c.doc(), ref), c.point(2) - c.point(1));
                if (srf::openEdges(o.shape) > open)
                  c.print("The changed face no longer meets its neighbours everywhere; no face was removed");
                o.names = nameFresh(o.shape, nextTag("tangent"));
                c.doc().replace(id, o);
                c.created.push_back(id);
              }});
    }
    for (bool relax : {true, false})
      add(r, {relax ? "Squish" : "Smash", {},
              relax ? "Flatten a doubly curved surface, keeping its lengths as close as possible"
                    : "Flatten a surface quickly by laying out its (u, v) lengths",
              "Surfaces", Persona::All, {srfIn("Surface", false)},
              [fresh, relax](CommandContext& c) {
                auto res = srf::flatten(c.shapes(0)[0], relax);
                // Beside what was laid flat before, not on top of it.
                BBox laid;
                for (auto id : c.doc().objectIds())
                  if (const auto o = c.doc().get(id); o && o->userText.count("Flattened by")) laid.add(geom::boundingBox(o->shape));
                if (laid.valid()) {
                  const BBox mine = geom::boundingBox(res.flat);
                  gp_Trsf aside;
                  aside.SetTranslation(gp_Vec(laid.max.x - mine.min.x + 0.1 * std::max(mine.size().x, 1.0), 0, 0));
                  res.flat = res.flat.Moved(TopLoc_Location(aside));
                }
                const ObjectId made = c.addResult(fresh(res.flat, relax ? "squish" : "smash"));
                Object o = *c.doc().get(made);  // SquishBack and SquishInfo find the surface again by this
                o.userText["Flattened from"] = std::to_string(refObject(c.object(0))), o.userText["Flattened by"] = relax ? "Squish" : "Smash";
                c.doc().replace(made, o);
                c.print("Laid flat on the world XY plane at the origin; lengths change by up to " +
                        fmt(res.worstStretch * 100, 2) + "%");
              }});
    add(r, {"FlattenSrf", {}, "Flat outline curves of a developable surface, laid at the world origin", "Surfaces",
            Persona::All, {srfIn("Surface", false)},
            [fresh](CommandContext& c) {
              auto res = srf::flatten(c.shapes(0)[0], true);
              for (auto& e : res.outline) c.addResult(fresh(e, "flatten"));
              if (res.worstStretch > 0.01)
                c.print("This surface is not developable: lengths change by up to " + fmt(res.worstStretch * 100, 2) +
                        "%. Squish shows the same layout as a surface.");
            }});
    add(r, {"FilletSrfCrv", {}, "Fillet surface between a surface and a curve: tangent to the surface, through the curve",
            "Surfaces", Persona::All, {srfIn("Surface", false), crv("Curve", 1, false), num("Radius", "10")},
            [fresh](CommandContext& c) {
              c.addResult(fresh(srf::filletSrfCrv(c.shapes(0)[0], c.shapes(1)[0], c.number(2)), "filletcrv"));
            }});
    add(r, {"FilletSrfToRail", {}, "Fillet that leaves the first surface along a rail curve and meets the second",
            "Surfaces", Persona::All, {crv("Rail curve on the first surface", 1, false), srfIn("First surface", false),
             srfIn("Second surface", false)},
            [fresh](CommandContext& c) {
              c.addResult(fresh(srf::filletSrfToRail(c.shapes(0)[0], c.shapes(1)[0], c.shapes(2)[0]), "filletrail"));
            }});
    {
      InputSpec edge1 = objs("Trimmed edge", notEmpty, 1, false);
      edge1.acceptEdges = true;
      add(r, {"RefitTrim", {}, "Rebuild a surface so a trim edge that crosses it becomes an untrimmed edge", "Surfaces",
              Persona::All, {edge1},
              [](CommandContext& c) {
                ObjectId ref = c.object(0);
                if (!isEdgeRef(ref)) throw GeometryError("pick a trimmed edge (click it, or type #object.eN)");
                ObjectId id = refObject(ref);
                Object o = *c.doc().get(id);
                double dev = 0;
                o.shape = srf::refitTrim(o.shape, shapeOfRef(c.doc(), ref), dev);
                o.names = nameFresh(o.shape, nextTag("refit"));
                c.doc().replace(id, o);
                c.created.push_back(id);
                c.print("Largest distance between the old and new edge: " + fmt(dev, 4) + " " + unitName(c.doc().state().units));
              }});
      InputSpec edge2 = objs("Edge", notEmpty, 1, false);
      edge2.acceptEdges = true;
      add(r, {"ReplaceEdge", {}, "Remove an edge's trim and trim again from its 3D curve (repairs bad trims)",
              "Surfaces", Persona::All, {edge2},
              [](CommandContext& c) {
                ObjectId ref = c.object(0);
                if (!isEdgeRef(ref)) throw GeometryError("pick an edge (click it, or type #object.eN)");
                ObjectId id = refObject(ref);
                Object o = *c.doc().get(id);
                o.shape = srf::replaceEdge(o.shape, shapeOfRef(c.doc(), ref));
                c.doc().replace(id, o);
                c.created.push_back(id);
              }});
    }
    // ---- space warps
    InputSpec endDistance = measuring(num("End distance", "0.5"), InputSpec::Measure::OffAxis);
    endDistance.options = {OptionSpec::toggle("Flat", false, false), OptionSpec::toggle("Infinite", false, false), OptionSpec::toggle("Rigid", false, false)};
    add(r, {"Taper", {}, "Narrow or widen objects along an axis (Flat: only in the construction plane; Infinite)", "Transform", Persona::All,
            {objs("Objects to taper"), pt("Start of taper axis"), pt("End of taper axis"),
             measuring(num("Start distance", "1"), InputSpec::Measure::OffAxis),
             endDistance, choice("Copy", {"No", "Yes"}, "No")},
            [](CommandContext& c) {
              if (c.number(3) <= 0) throw GeometryError("the start distance must be more than zero");
              // Flat: the thickness out of the construction plane stays; round an upright axis, the y size does.
              Vec3 flat{};
              if (c.a().on("Flat")) {
                flat = c.cplane().normal();
                if (flat.cross(c.point(2) - c.point(1)).length() < 1e-6 * (c.point(2) - c.point(1)).length()) flat = c.cplane().yAxis;
              }
              warpOrCarry(c, c.objects(0), srf::taperWarp(c.point(1), c.point(2), c.number(4) / c.number(3), flat, c.a().on("Infinite")),
                          c.text(5) == "Yes", c.a().on("Rigid"), "taper");
            }});
    InputSpec apart = num("Distance between contours", "10");
    apart.options = {OptionSpec::toggle("Range", false, false)};
    add(r, {"Contour", {}, "Section curves through objects at even spacing (curves give points); Range=Yes stops at the two points given", "Surfaces", Persona::All,
            {objs("Objects to contour"), pt("Contour plane base point"), pt("Direction perpendicular to the planes"), apart},
            [](CommandContext& c) {
              // An object that no plane crosses does not stop the others.
              int missed = 0;
              std::string why;
              for (auto& s : c.shapes(0)) {
                try {
                  const Vec3 way = (c.point(2) - c.point(1)).normalized();
                  const double reach = (c.point(2) - c.point(1)).length();
                  const bool ranged = c.a().on("Range");
                  for (auto& sec : srf::contour(s, c.point(1), c.point(2) - c.point(1), c.number(3))) {
                    if (ranged) {   // each section lies in one plane, square to the direction
                      const double t = (geom::boundingBox(sec).center() - c.point(1)).dot(way);
                      if (t < -1e-6 || t > reach + 1e-6) continue;
                    }
                    for (auto& loop : loopsOf(sec)) c.addResult({loop, {}});
                  }
                } catch (const GeometryError& e) {
                  ++missed, why = e.what();
                }
              }
              if (c.created.empty()) throw GeometryError(why);
              if (missed) c.print(std::to_string(missed) + (missed == 1 ? " object has no contours" : " objects have no contours"));
            }});
  }

  // ---------------------------------------------------------------- BIM elements and levels
  add(r, {"AddLevel", {"NewLevel"}, "Add or move a building level (storey) at an elevation", "BIM", Persona::All,
          {text("Level name", "First floor"), sized(num("Elevation", "3000"))},
          [](CommandContext& c) {
            bim::setLevel(c.doc(), c.text(0), c.number(1));
            bim::setCurrentLevel(c.doc(), c.text(0));
          }});
  add(r, {"CurrentLevel", {"SetLevel"}, "Choose the level new walls, slabs and columns go on", "BIM", Persona::All,
          {text("Level name", "Ground floor")},
          [](CommandContext& c) { bim::setCurrentLevel(c.doc(), c.text(0)); }});
  auto bimResult = [](CommandContext& c, const NamedShape& s, const std::string& cls, const std::string& name) {
    ObjectId id = c.addResult(s, name);
    Object o = *c.doc().get(id);
    BimComponent b;
    b.ifcClass = cls;
    b.level = bim::currentLevel(c.doc());
    o.bim = b;
    c.doc().replace(id, o);
    return id;
  };
  add(r, {"Wall", {}, "Wall along points: thickness centred on the line, from the current level up", "BIM", Persona::All,
          {pts("Next point along the wall", 2), sized(num("Thickness", "230")), sized(num("Height", "3000"))},
          [bimResult](CommandContext& c) {
            auto p = c.points(0);
            double t = c.number(1), h = c.number(2);
            if (t <= 0 || h <= 0) throw GeometryError("thickness and height must be positive");
            double z0 = bim::elevationOf(c.doc(), bim::currentLevel(c.doc()));
            Vec3 up = c.cplane().normal();
            std::vector<Vec3> at;
            for (auto& q : p)
              if (at.empty() || (q + up * z0 - at.back()).length() > 1e-9) at.push_back(q + up * z0);
            if (at.size() < 2) throw GeometryError("the wall needs two different points");
            const bool closed = at.size() > 3 && (at.front() - at.back()).length() < 1e-6;
            // Both faces of the wall are the line offset by half the thickness, so every corner is
            // mitred whatever its angle, also where a closed run of walls meets itself.
            NamedShape wall;
            try {
              Plane pl = c.cplane();
              pl.origin = at[0];
              const TopoDS_Shape line = geom::polyline(at, false).shape;
              const TopoDS_Shape l = geom::offsetCurve(line, t / 2, pl).shape, m = geom::offsetCurve(line, -t / 2, pl).shape;
              TopoDS_Shape plan;
              if (closed) plan = geom::planarSurface({l, m}).shape;
              else {
                auto endsOf = [](const TopoDS_Shape& w) {
                  TopTools_IndexedDataMapOfShapeListOfShape used;
                  TopExp::MapShapesAndAncestors(w, TopAbs_VERTEX, TopAbs_EDGE, used);
                  std::vector<Vec3> ends;
                  for (int i = 1; i <= used.Extent(); ++i)
                    if (used(i).Extent() == 1) {
                      const gp_Pnt q = BRep_Tool::Pnt(TopoDS::Vertex(used.FindKey(i)));
                      ends.push_back({q.X(), q.Y(), q.Z()});
                    }
                  if (ends.size() != 2) throw GeometryError("no ends");
                  return ends;
                };
                const std::vector<Vec3> x = endsOf(l), y = endsOf(m);
                const bool across = (x[0] - y[0]).length() > (x[0] - y[1]).length();
                plan = geom::planarSurface({geom::joinCurves({l, geom::line(x[1], y[across ? 0 : 1]).shape, m,
                                                              geom::line(y[across ? 1 : 0], x[0]).shape}, 1e-3).shape}).shape;
              }
              wall = geom::extrude({plan, {}}, up * h, true);
              if (!geom::isValid(wall.shape) || geom::volume(wall.shape) <= 0) throw GeometryError("no wall");
            } catch (const std::exception&) {
              throw GeometryError("these points do not make a wall that thick; try fewer points or a thinner wall");
            }
            bimResult(c, wall, "IfcWall", "Wall");
          }});
  add(r, {"Slab", {"Floor"}, "Slab from a closed curve, going down from the current level", "BIM", Persona::All,
          {obj1("Closed outline", isClosedCurveObj), sized(num("Thickness", "150"))},
          [bimResult](CommandContext& c) {
            double z0 = bim::elevationOf(c.doc(), bim::currentLevel(c.doc()));
            auto face = geom::planarSurface({c.doc().get(c.object(0))->shape});
            BBox b = geom::boundingBox(face.shape);
            Vec3 lift{0, 0, z0 - b.min.z};
            auto placed = geom::move(face, lift);
            bimResult(c, geom::extrude(placed, {0, 0, -c.number(1)}, true), "IfcSlab", "Slab");
          }});
  add(r, {"Column", {}, "Rectangular column centred on a point, from the current level up", "BIM", Persona::All,
          {pt("Centre of column"), sized(num("Width", "300")), sized(num("Depth", "300")), sized(num("Height", "3000"))},
          [bimResult](CommandContext& c) {
            double z0 = bim::elevationOf(c.doc(), bim::currentLevel(c.doc()));
            double w = c.number(1), d = c.number(2), h = c.number(3);
            Vec3 p = c.point(0);
            bimResult(c, geom::box({p.x - w / 2, p.y - d / 2, p.z + z0}, {p.x + w / 2, p.y + d / 2, p.z + z0 + h}), "IfcColumn",
                      "Column");
          }});
  add(r, {"ExportIFC", {"IFC"}, "Write the model as an IFC4 file for other BIM software", "BIM", Persona::All,
          {text("IFC file name", "model.ifc")},
          [](CommandContext& c) {
            std::vector<ObjectId> ids(c.doc().selection().begin(), c.doc().selection().end());
            const std::string path = c.text(0);
            c.resultMessage = later::write(c.doc(), "Writing " + std::filesystem::path(path).filename().string(), [path, ids](const Document& d) {
              bim::IfcReport rep;
              later::whole(path, [&](const std::string& part) { rep = bim::exportIfc(d, part, ids); });
              return "Wrote " + path + ": " + std::to_string(rep.elements) + " elements on " + std::to_string(rep.storeys) + " storeys";
            });
          },
          false});

  // ---------------------------------------------------------------- sheets
  {
    InputSpec paper = choice("Paper size", sheets::paperNames(), "A3");
    InputSpec views = choice("Views", {"Standard", "Top", "Front", "Right", "Left", "Back", "Iso"}, "Standard");
    InputSpec proj = choice("Projection", {"First", "Third"}, "First");
    add(r, {"Sheet", {"NewSheet"}, "New drawing sheet with views of the selection (or everything) and a title block",
            "Drawing", Persona::All, {paper, views, proj},
            [](CommandContext& c) {
              auto all = sheets::load(c.doc());
              sheets::Sheet s;
              s.name = "Sheet " + std::to_string(all.size() + 1);
              s.paper = c.text(0);
              s.projection = c.text(2);
              std::vector<ObjectId> ids(c.doc().selection().begin(), c.doc().selection().end());
              sheets::layout(s, c.doc(), ids, c.text(1));
              all.push_back(s);
              Transaction tx(c.doc(), "Sheet");
              sheets::save(c.doc(), all);
              // The date of a drawing is the day it was made, not the day it is printed.
              if (sheets::titleValue(c.doc(), "Date").empty()) sheets::setTitleValue(c.doc(), "Date", sheets::dateToday());
              std::string scales;
              for (auto& v : s.views) scales += (scales.empty() ? "" : ", ") + v.direction + " 1:" + fmt(v.scale);
              c.resultMessage = s.name + " (" + s.paper + "): " + scales;
            }});
  }
  {
    InputSpec fieldIn = choice("Title block field", sheets::titleFields(), "Title");
    add(r, {"TitleBlock", {"Title"}, "Fill in a title block field for every drawing sheet and layout", "Drawing", Persona::All,
            {fieldIn, text("Value")},
            [](CommandContext& c) {
              sheets::setTitleValue(c.doc(), c.text(0), c.text(1));
              layouts::refreshTexts(c.doc());
            }});
  }
  add(r, {"DeleteSheet", {}, "Remove a drawing sheet by its number", "Drawing", Persona::All, {num("Sheet number", "1")},
          [](CommandContext& c) {
            auto all = sheets::load(c.doc());
            int i = c.integer(0);
            if (i < 1 || i > int(all.size())) throw GeometryError("there is no sheet " + std::to_string(i));
            all.erase(all.begin() + (i - 1));
            sheets::save(c.doc(), all);
          }});
  add(r, {"ExportPDF", {"PDF"}, "Write every drawing sheet to a PDF file", "Drawing", Persona::All,
          {text("PDF file name", "drawing.pdf")},
          [](CommandContext& c) {
            const auto all = sheets::load(c.doc());
            if (!all.empty()) {
              sheets::exportPdf(c.doc(), all, c.text(0));
              c.resultMessage = "Wrote " + std::to_string(all.size()) + (all.size() == 1 ? " drawing sheet to " : " drawing sheets to ") + c.text(0);
              if (!c.doc().state().layouts.empty()) c.resultMessage += ". Layouts print with Print or -Print";
            } else if (const auto n = c.doc().state().layouts.size(); n > 0) {
              const std::string note = layouts::exportPdf(c.doc(), {}, c.text(0));
              c.resultMessage = "There are no drawing sheets; wrote " + std::to_string(n) + (n == 1 ? " layout to " : " layouts to ") + c.text(0) + (note.empty() ? "" : "\n" + note);
            } else {
              sheets::exportPdfQuick(c.doc(), c.text(0));
              c.resultMessage = "There are no drawing sheets or layouts; wrote the Top view to " + c.text(0);
            }
          },
          false});

  add(r, {"FlatProfile", {"Flatten", "LayFlat"}, "Copy the largest flat face of each object onto the world XY plane",
          "Fabrication", Persona::Draft, {objs("Objects to lay flat", hasFaces)},
          [](CommandContext& c) {
            double x = 0;
            BBox all = c.doc().boundingBox();
            if (all.valid()) x = all.max.x + 20;
            for (auto id : c.objects(0)) {
              auto prof = geom::flatProfile(c.doc().get(id)->shape);
              BBox b = geom::boundingBox(prof.shape);
              auto placed = geom::move(prof, Vec3{x - b.min.x, -b.min.y, 0});
              c.addResult(placed);
              x += b.size().x + 10;
            }
          }});

  // ---------------------------------------------------------------- analysis
  // One line per object, and the sum when there are several. `measure` throws where it has no answer.
  auto analysis = [&](const char* name, std::vector<std::string> aliases, const char* help,
                      std::function<std::string(const TopoDS_Shape&)> f) {
    add(r, {name, aliases, help, "Analysis", Persona::All, {objs("Objects to measure")},
            [f, name](CommandContext& c) {
              std::ostringstream os;
              for (auto id : c.objects(0)) os << "#" << id << ": " << f(c.doc().get(id)->shape) << "\n";
              c.resultMessage = os.str();
              if (!c.resultMessage.empty()) c.resultMessage.pop_back();
            },
            false});
  };
  auto total = [&](const char* name, std::vector<std::string> aliases, const char* help, const char* unit,
                   std::function<double(const TopoDS_Shape&)> f) {
    InputSpec what = objs("Objects to measure");
    const std::string command = name;
    if (command == "Length") {
      what = objs("Curves or edges to measure", notEmpty);
      what.acceptEdges = true;   // a click on an edge measures that edge, not the whole object
      what.options = {OptionSpec::list("Units", {"File", "mm", "cm", "m", "in", "ft"}, "File"), OptionSpec::action("Part")};
    }
    CommandDef d{name, aliases, help, "Analysis", Persona::All, {what},
            [f, command, power = std::string(unit)](CommandContext& c) {
              const LengthUnit file = c.doc().state().units;
              const auto other = unitFromName(c.a().opt("Units"));   // Length only
              const double scale = other ? unitToMm(file) / unitToMm(*other) : 1;
              const std::string unit = unitName(other ? *other : file) + power;
              std::ostringstream os;
              double sum = 0;
              const bool part = command == "Length" && c.a().on("Part");   // between two points of one curve
              const auto ids = part ? c.a().objects("obj") : c.objects(0);
              if (part) {
                if (ids.size() != 1) throw GeometryError("Part measures one curve at a time");
                const TopoDS_Shape curve = shapeOfRef(c.doc(), ids[0]);
                // Also a mesh and a sphere have edges, some of them without a length to go along.
                if (curve.IsNull() || TopExp_Explorer(curve, TopAbs_FACE).More() || !TopExp_Explorer(curve, TopAbs_EDGE).More())
                  throw GeometryError("Part measures along a curve or an edge: pick one of those");
                const Vec3 p = geom::closestPoint(curve, c.a().point("p1")), q = geom::closestPoint(curve, c.a().point("p2"));
                if ((p - q).length() < 1e-9) throw GeometryError("pick two different places on the curve");
                double best = 1e300, length = 0;
                for (auto& piece : drafting::splitCurve(curve, {geom::point(p).shape, geom::point(q).shape})) {
                  // The piece that runs from one place to the other has its ends on both.
                  Vec3 s0, s1, t0, t1;
                  mdl::curveEnds(piece, s0, s1, t0, t1);
                  const double off = std::min((s0 - p).length() + (s1 - q).length(), (s0 - q).length() + (s1 - p).length());
                  if (off < best) best = off, length = geom::length(piece);
                }
                c.resultMessage = "#" + std::to_string(refObject(ids[0])) + " between the two points: " + fmt(length * scale) + " " + unit;
                return;
              }
              for (auto id : ids) {
                const auto o = c.doc().get(refObject(id));
                if (!isSubRef(id) && command == "Volume" && o->kind() == GeomKind::Curve)
                  throw GeometryError("#" + std::to_string(id) + " is a curve, which has no volume");
                // A flat-shown SubD measures smooth.
                const double v = f(isSubRef(id) ? shapeOfRef(c.doc(), id) : subd::smoothShape(*o)) * scale;
                sum += v;
                os << "#" << refObject(id) << (isEdgeRef(id) ? " edge " + std::to_string(refEdge(id)) : std::string()) << ": " << fmt(v) << " " << unit;
                if (command == "Volume" && !enclosesVolume(subd::smoothShape(*o))) os << " (open: this is not a true volume)";
                os << "\n";
              }
              if (ids.size() > 1) os << "Total " << fmt(sum) << " " << unit << "\n";
              c.resultMessage = os.str();
              if (!c.resultMessage.empty()) c.resultMessage.pop_back();
            },
            false};
    if (command == "Length")
      d.next = [what](const Answers& a) -> std::optional<InputSpec> {
        if (!a.has("obj")) {
          InputSpec s = what;
          s.key = "obj";
          return s;
        }
        if (!a.on("Part")) return std::nullopt;
        auto point = [](const char* prompt, const char* key) { auto s = pt(prompt); s.key = key; return s; };
        if (!a.has("p1")) return point("Start of the part", "p1");
        if (!a.has("p2")) return point("End of the part", "p2");
        return std::nullopt;
      };
    add(r, std::move(d));
  };
  total("Volume", {"Vol"}, "Volume of closed solids", "³", [](const TopoDS_Shape& s) { return geom::volume(s); });
  // A closed flat curve has the area it goes round.
  total("Area", {}, "Area of surfaces, solids and closed flat curves", "²", [](const TopoDS_Shape& s) {
    if (TopExp_Explorer(s, TopAbs_FACE).More() || mesh::of(s)) return geom::area(s);
    try {
      return geom::area(geom::planarSurface({s}).shape);
    } catch (const std::exception&) {
      throw GeometryError("Area needs surfaces, solids or closed flat curves");
    }
  });
  total("Length", {"Len"}, "Length of curves or edges", "", [](const TopoDS_Shape& s) { return geom::length(s); });
  InputSpec boxed = objs("Objects to measure");
  boxed.options = {OptionSpec::list("CoordinateSystem", {"World", "CPlane"}, "World"), OptionSpec::toggle("Cumulative", true, false), OptionSpec::list("Output", {"Solid", "Curves"}, "Solid")};
  add(r, {"BoundingBox", {"BBox"}, "Make the box around objects and give its size (CoordinateSystem=CPlane; Cumulative=No makes one for each)", "Analysis", Persona::All, {boxed},
          [](CommandContext& c) {
            const Plane cp = c.a().opt("CoordinateSystem") == "CPlane" ? c.cplane() : Plane::worldXY();
            // Measured in the plane's own directions: the shape is brought to the world, then the box taken back.
            gp_Trsf home;
            home.SetTransformation(gp_Ax3(gp_Pnt(cp.origin.x, cp.origin.y, cp.origin.z), gp_Dir(cp.normal().x, cp.normal().y, cp.normal().z), gp_Dir(cp.xAxis.x, cp.xAxis.y, cp.xAxis.z)));
            const bool each = c.a().opt("Cumulative") == "No";
            std::vector<std::vector<ObjectId>> sets;
            if (each)
              for (auto id : c.objects(0)) sets.push_back({id});
            else sets.push_back(c.objects(0));
            for (const auto& set : sets) {
            BBox all;
            for (auto id : set) all.add(geom::boundingBox(c.doc().get(id)->shape.Moved(TopLoc_Location(home)), true));  // moved, not rebuilt: meshes too
            if (!all.valid()) throw GeometryError("there is nothing to measure");
            const Vec3 z = all.size();
            auto flat = [](double v) { return v < 1e-6; };
            const int thin = int(flat(z.x)) + int(flat(z.y)) + int(flat(z.z));
            auto out = [&](const Vec3& p) { return cp.toWorld(p.x, p.y, p.z); };
            if (thin == 0 && c.a().opt("Output") == "Curves") {
              for (auto& e : srf::dupEdges(geom::boxOnPlane(cp, out(all.min), z.x, z.y, z.z).shape)) c.addResult({e, {}});
            } else if (thin == 0) c.addResult(geom::boxOnPlane(cp, out(all.min), z.x, z.y, z.z));
            else if (thin == 1) {
              const Vec3 a = all.min, b = all.max;
              const Vec3 u = flat(z.x) ? Vec3{a.x, b.y, a.z} : Vec3{b.x, a.y, a.z};
              const Vec3 v = flat(z.z) ? Vec3{a.x, b.y, a.z} : Vec3{a.x, a.y, b.z};
              c.addResult({geom::joinCurves({geom::line(out(a), out(u)).shape, geom::line(out(u), out(b)).shape, geom::line(out(b), out(v)).shape, geom::line(out(v), out(a)).shape}, 1e-6).shape, {}});
            }
            c.resultMessage = "Box " + fmt(z.x) + " × " + fmt(z.y) + " × " + fmt(z.z) + " " + unitName(c.doc().state().units);
            if (each) c.print(c.resultMessage);
            }
          }});
  add(r, {"What", {"Info"}, "Describe objects: what each is, with its length, area or volume and its size", "Analysis", Persona::All, {objs("Objects")},
          [](CommandContext& c) {
            const std::string unit = unitName(c.doc().state().units);
            std::string out;
            for (auto id : c.objects(0)) {
              const TopoDS_Shape s = shapeOfRef(c.doc(), id);
              if (!out.empty()) out += "\n";
              out += "#" + std::to_string(refObject(id)) + ": " + geom::describe(s);
              if (s.IsNull() || mesh::of(s)) continue;
              TopExp_Explorer solid(s, TopAbs_SOLID), face(s, TopAbs_FACE), edge(s, TopAbs_EDGE);
              if (solid.More()) out += "; volume " + fmt(geom::volume(s), 3) + " cubic " + unit + ", area " + fmt(geom::area(s), 3) + " square " + unit;
              else if (face.More()) out += "; area " + fmt(geom::area(s), 3) + " square " + unit;
              else if (edge.More()) out += "; length " + fmt(geom::length(s), 3) + " " + unit;
              else continue;
              const Vec3 size = geom::boundingBox(s).size();
              out += "; " + fmt(size.x, 3) + " by " + fmt(size.y, 3) + " by " + fmt(size.z, 3) + " " + unit;
            }
            c.resultMessage = out;
          },
          false});
  {
    InputSpec second = pt("Second point");
    second.options = {OptionSpec::list("Units", {"File", "mm", "cm", "m", "in", "ft"}, "File")};
    add(r, {"Distance", {"Dist"}, "Distance and angles between two points, in the file's unit or another (Units)", "Analysis", Persona::All,
            {pt("First point"), second},
            [](CommandContext& c) {
              const Vec3 d = c.point(1) - c.point(0);
              const LengthUnit file = c.doc().state().units;
              const auto other = unitFromName(c.a().opt("Units"));
              const LengthUnit unit = other ? *other : file;
              const double k = unitToMm(file) / unitToMm(unit);
              auto num = [&](double v) { return fmt(v * k, unit == file ? 3 : 4); };
              const Plane& cp = c.cplane();
              const double u = d.dot(cp.xAxis), v = d.dot(cp.yAxis), w = d.dot(cp.normal());
              c.resultMessage = "Distance " + num(d.length()) + " " + unitName(unit) + " (dx " + num(d.x) + ", dy " + num(d.y) + ", dz " + num(d.z) + ")";
              if ((cp.xAxis - Vec3{1, 0, 0}).length() > 1e-9 || (cp.yAxis - Vec3{0, 1, 0}).length() > 1e-9)
                c.resultMessage += "; on the construction plane " + num(u) + ", " + num(v) + ", " + num(w);
              if (d.length() > 1e-9)
                c.resultMessage += "; angle " + fmt(std::atan2(v, u) * 180 / kPi, 2) + " degrees in the plane, " +
                                   fmt(std::atan2(w, std::hypot(u, v)) * 180 / kPi, 2) + " above it";
            },
            false});
  }
  add(r, {"FaceNames", {}, "List the persistent face names of an object", "Analysis", Persona::All,
          {obj1("Object")},
          [](CommandContext& c) {
            auto o = c.doc().get(c.object(0));
            std::ostringstream os;
            for (std::size_t i = 0; i < o->names.faces.size(); ++i) os << "F" << i + 1 << " = " << o->names.faces[i] << "\n";
            c.resultMessage = os.str();
          },
          false});

  // ---------------------------------------------------------------- document
  add(r, {"Undo", {"U"}, "Undo the last change", "General", Persona::All, {},
          [](CommandContext& c) {
            std::string l = c.doc().undoLabel();
            c.resultMessage = c.doc().undo() ? "Undid " + l : "Nothing to undo";
          },
          false});
  add(r, {"Redo", {}, "Redo the last undone change", "General", Persona::All, {},
          [](CommandContext& c) {
            std::string l = c.doc().redoLabel();
            c.resultMessage = c.doc().redo() ? "Redid " + l : "Nothing to redo";
          },
          false});
  add(r, {"SelAll", {}, "Select every visible object", "General", Persona::All, {},
          [](CommandContext& c) {
            std::vector<ObjectId> ids;
            for (auto id : c.doc().objectIds())
              if (c.doc().isSelectable(*c.doc().get(id))) ids.push_back(id);
            c.doc().selectOnly(ids);
          },
          false});
  add(r, {"SelNone", {}, "Clear the selection", "General", Persona::All, {},
          [](CommandContext& c) { c.doc().clearSelection(); }, false});
  add(r, {"Layer", {"La"}, "Make a layer current, creating it if needed", "General", Persona::All,
          {text("Layer name"), text("Colour as #rrggbb", "#000000")},
          [](CommandContext& c) {
            LayerId id = c.doc().addLayer(c.text(0), Color::fromHex(c.text(1)));
            c.doc().setCurrentLayer(id);
          }});
  CommandDef change{"ChangeLayer", {}, "Move objects to a layer, named or that of another object (FromObject)", "General", Persona::All,
          {objs("Objects to move to a layer"), text("Layer name")},
          [](CommandContext& c) {
            // A new layer gets a clear colour of its own; the default light grey vanishes on the grey viewport.
            static const Color palette[] = {{200, 40, 40}, {30, 110, 200}, {30, 150, 60}, {200, 120, 20},
                                            {130, 60, 170}, {20, 150, 150}, {160, 100, 60}, {200, 50, 140}};
            const Answers a = c.a();
            LayerId lid;
            if (a.on("FromObject"))
              lid = c.doc().get(refObject(a.object("like")))->layer;
            else {
              const std::string wanted = a.text("layer");
              const Layer* found = c.doc().layerByName(wanted);
              lid = found ? found->id : c.doc().addLayer(wanted, palette[c.doc().state().layers.size() % 8]);
              if (!found) c.resultMessage = "There was no layer called " + wanted + ", so a new one was made (Undo takes it back)";
            }
            for (auto id : a.objects("objs")) {
              Object o = *c.doc().get(id);
              o.layer = lid;
              c.doc().replace(id, o);
            }
          }};
  change.next = [](const Answers& a) -> std::optional<InputSpec> {
    if (!a.has("objs")) {
      InputSpec s = objs("Objects to move to a layer");
      s.key = "objs";
      return s;
    }
    if (a.on("FromObject")) {
      if (a.has("like")) return std::nullopt;
      InputSpec s = obj1("Object on the layer");
      s.key = "like";
      return s;
    }
    if (a.has("layer")) return std::nullopt;
    InputSpec s = text("Layer name");
    s.key = "layer", s.options = {OptionSpec::action("FromObject")};
    return s;
  };
  add(r, std::move(change));
  add(r, {"SetName", {"Name"}, "Name an object", "General", Persona::All, {obj1("Object to name"), text("Name")},
          [](CommandContext& c) {
            Object o = *c.doc().get(c.object(0));
            o.name = c.text(1);
            c.doc().replace(o.id, o);
          }});
  add(r, {"SetUserText", {"UserText"}, "Attach a key and value to objects (for schedules and product links)", "General",
          Persona::All, {objs("Objects"), text("Key"), text("Value")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(id);
              o.userText[c.text(1)] = c.text(2);
              c.doc().replace(id, o);
            }
          }});

  // ---------------------------------------------------------------- BIM (semantic data; authoring comes later)
  add(r, {"IfcClass", {"BimType"}, "Give objects an IFC building element class", "BIM", Persona::Bim,
          {objs("Objects to classify"),
           choice("IFC class",
                  bim::ifcClasses(),
                  "IfcBuildingElementProxy")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(id);
              BimComponent b = o.bim.value_or(BimComponent{});
              b.ifcClass = c.text(1);
              o.bim = b;
              c.doc().replace(id, o);
            }
          }});
  add(r, {"Level", {"Storey"}, "Put objects on a building level", "BIM", Persona::Bim,
          {objs("Objects"), text("Level name", "Ground floor")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(id);
              BimComponent b = o.bim.value_or(BimComponent{});
              b.level = c.text(1);
              o.bim = b;
              c.doc().replace(id, o);
            }
          }});
  add(r, {"Material", {}, "Set the material of objects", "BIM", Persona::All, {objs("Objects"), text("Material", "Teak")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(id);
              BimComponent b = o.bim.value_or(BimComponent{});
              b.material = c.text(1);
              o.bim = b;
              c.doc().replace(id, o);
            }
          }});
  add(r, {"Schedule", {"BOQ"}, "Quantity schedule by class, level and material", "BIM", Persona::All, {},
          [](CommandContext& c) {
            struct Row { int count = 0; double volume = 0, area = 0; };
            std::map<std::string, Row> rows;
            for (auto id : c.doc().objectIds()) {
              auto o = c.doc().get(id);
              std::string key = o->bim ? o->bim->ifcClass + " | " + (o->bim->level.empty() ? "-" : o->bim->level) +
                                             " | " + (o->bim->material.empty() ? "-" : o->bim->material)
                                       : std::string("(unclassified) | - | -");
              auto& r = rows[key];
              r.count++;
              if (o->kind() == GeomKind::Solid) r.volume += geom::volume(o->shape);
              if (o->kind() != GeomKind::Curve && o->kind() != GeomKind::Point) r.area += geom::area(o->shape);
            }
            std::ostringstream os;
            os << "Class | Level | Material | Count | Volume m³ | Area m²\n";
            for (auto& [k, v] : rows)
              {
                const double m = unitToMm(c.doc().state().units) / 1000;  // metres in one unit
                os << k << " | " << v.count << " | " << fmt(v.volume * m * m * m, 4) << " | " << fmt(v.area * m * m, 3) << "\n";
              }
            c.resultMessage = os.str();
          },
          false});
  registerModellingCommands(r);
  registerSelectionCommands(r);
  registerEverydayCommands(r);
  registerCleanupCommands(r);
  registerVisibilityCommands(r);
  registerHoleCommands(r);
  registerClippingCommands(r);
  registerHistoryCommands(r);
  registerNurbsCommands(r);
  registerNurbsEditCommands(r);
  registerMeshCommands(r);
  registerSculptCommands(r);
  registerMeshEditCommands(r);
  registerLayerCommands(r);
  registerLayoutCommands(r);
  registerTransformCommands(r);
  registerArrayCommands(r);
  registerAnnotationCommands(r);
  registerHatchCommands(r);
  registerMake2DCommands(r);
  registerBlockCommands(r);
  registerCurveCommands(r);
  registerDocumentCommands(r);
  registerObjectCommands(r);
  registerSolidEditCommands(r);
  registerCageCommands(r);
  registerPositionCommands(r);
  registerMeshWrapCommands(r);
  registerReverseCommands(r);
  registerLightCommands(r);
  registerAnimationCommands(r);
  registerSubDCommands(r);
  registerMoreCommands(r);
  registerShapingCommands(r);
  registerPrimitiveCommands(r);
  registerReviewCommands(r);
  registerCPlaneCommands(r);
  steel::registerSteelCommands(r);
  addOutputOptions(r);
}

}  // namespace ak
