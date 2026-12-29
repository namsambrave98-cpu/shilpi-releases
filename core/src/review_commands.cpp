// Commands that show what they would make and let every option be changed before Enter accepts it:
// Loft, Sweep1, Sweep2, Flow, FlowAlongSrf, Twist, Bend and OffsetSrf.
#include <akriti/nurbs.hpp>
#include <akriti/surfaces.hpp>
#include <akriti/modelling.hpp>

#include "xform.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Face.hxx>
#include <Geom_Surface.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <BRep_Tool.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepLib.hxx>
#include <BRep_Builder.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <TopTools_HSequenceOfShape.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>

#include <algorithm>

namespace ak {

using namespace cmdutil;
using xf::keyed;
using Opt = OptionSpec;
using Next = std::optional<InputSpec>;

namespace {

double toleranceOf(const Document& d) { return std::clamp(d.state().absoluteTolerance, 1e-5, 1.0); }
bool drawnClosed(const TopoDS_Shape& s) { return TopExp_Explorer(s, TopAbs_EDGE).More() && drafting::isClosed(s); }
// Loft and the sweeps can take their curves as drawn, rebuilt or refitted.
void sectionExtras(std::vector<Opt>& o, const Answers& a) {
  if (a.opt("Sections") == "Rebuild") o.push_back(Opt::number("Points", "10").as("Control points"));
  if (a.opt("Sections") == "Refit") o.push_back(Opt::number("Tolerance", "0.01"));
}
// How far a point is from a surface, positive on the side its normals point to.
double sideDistance(const TopoDS_Shape& s, const Vec3& at) {
  BRepExtrema_DistShapeShape near(s, BRepBuilderAPI_MakeVertex(gp_Pnt(at.x, at.y, at.z)).Vertex());
  if (!near.IsDone() || near.Value() < 1e-9) throw GeometryError("pick a point away from the surface");
  const gp_Pnt on = near.PointOnShape1(1);
  for (TopExp_Explorer f(s, TopAbs_FACE); f.More(); f.Next()) {
    const TopoDS_Face face = TopoDS::Face(f.Current());
    Handle(Geom_Surface) g = BRep_Tool::Surface(face);
    GeomAPI_ProjectPointOnSurf foot(on, g);
    if (!foot.NbPoints() || foot.LowerDistance() > 1e-6) continue;
    double u, v;
    foot.LowerDistanceParameters(u, v);
    gp_Pnt p;
    gp_Vec du, dv;
    g->D1(u, v, p, du, dv);
    gp_Vec n = du.Crossed(dv);
    if (face.Orientation() == TopAbs_REVERSED) n.Reverse();
    const gp_Vec out(on, gp_Pnt(at.x, at.y, at.z));
    return out.Dot(n) < 0 ? -near.Value() : near.Value();
  }
  return near.Value();
}
TopoDS_Shape prepared(const TopoDS_Shape& x, const Answers& a) {
  if (a.opt("Sections") == "Rebuild") {
    const int n = int(std::lround(a.num("Points", 10)));
    if (n < 4 || n > 1000) throw GeometryError("rebuild with 4 to 1000 control points");
    return srf::rebuild(x, n, 3);
  }
  if (a.opt("Sections") == "Refit") return mdl::fitCrv(x, 3, a.num("Tolerance", 0.01));
  return x;
}

// The curves picked that are edges of surfaces, each with its face: what a result can be matched to.
std::vector<nurbs::EdgeOf> surfaceEdges(const Document& doc, const std::vector<ObjectId>& ids) {
  std::vector<nurbs::EdgeOf> out;
  for (auto& [edge, face] : surfaceEdgesOf(doc, ids)) out.push_back({edge, face});
  return out;
}
// Offered when some of the curves are surface edges; asked for each time.
void matchOption(std::vector<Opt>& o, bool edges) {
  if (!edges) return;
  Opt m = Opt::list("Match", {"Position", "Tangency", "Curvature"}, "Position").as("At surface edges");
  m.remember = false;
  o.push_back(m);
}
TopoDS_Shape matchedToEdges(CommandContext& c, const TopoDS_Shape& made, const std::vector<ObjectId>& ids) {
  const std::string level = c.a().opt("Match");
  if (level != "Tangency" && level != "Curvature") return made;
  int matched = 0;
  nurbs::Continuity worst;
  std::string why;
  const TopoDS_Shape out = nurbs::matchNeighbours(made, surfaceEdges(c.doc(), ids), level == "Curvature" ? nurbs::Match::Curvature : nurbs::Match::Tangency,
                                                  &matched, &worst, &why);
  if (matched)
    c.print(std::to_string(matched) + (matched == 1 ? " side" : " sides") + " matched to the surfaces there: " + worst.grade());
  if (!why.empty()) c.print("Not matched: " + why);
  return out;
}

InputSpec curves(const std::string& prompt, int minCount, bool repeat, bool edges = true) {
  InputSpec s = objs(prompt, isCurve, minCount, repeat);
  s.acceptEdges = edges;
  return s;
}
// The usual way of these commands: objects, more objects, then the options with the result in sight.
struct Ask {
  const char* key;
  InputSpec spec;
};
std::function<Next(const Answers&)> reviewed(std::vector<Ask> asks, std::function<std::vector<Opt>(const Answers&)> options, std::vector<std::string> words,
                                             const char* prompt) {
  return [=](const Answers& a) -> Next {
    for (std::size_t i = 0; i < asks.size(); ++i)
      if (!a.has(asks[i].key)) return keyed(asks[i].spec, asks[i].key, i == 0 ? options(a) : std::vector<Opt>{});
    if (a.has("accept")) return std::nullopt;
    return xf::review(options(a), words, prompt);
  };
}

// Surfaces with no open edge left are a solid.
TopoDS_Shape solidIfClosed(const TopoDS_Shape& s) {
  if (TopExp_Explorer(s, TopAbs_SOLID).More() || nurbs::countEdges(s).naked > 0) return s;
  BRep_Builder b;
  TopoDS_Shell shell;
  b.MakeShell(shell);
  for (TopExp_Explorer f(s, TopAbs_FACE); f.More(); f.Next()) b.Add(shell, f.Current());
  shell.Closed(true);
  BRepBuilderAPI_MakeSolid mk(shell);
  if (!mk.IsDone()) return s;
  TopoDS_Solid solid = mk.Solid();
  return BRepLib::OrientClosedSolid(solid) ? TopoDS_Shape(solid) : s;
}
TopoDS_Shape capped(const TopoDS_Shape& s) {
  // A flat face on every loop of open edges.
  Handle(TopTools_HSequenceOfShape) open = new TopTools_HSequenceOfShape, loops;
  for (auto& e : nurbs::edgesOf(s, nurbs::EdgeKind::Naked)) open->Append(e);
  if (open->IsEmpty()) return s;  // no open ends to cap (OpenCASCADE gives back no list of loops then)
  ShapeAnalysis_FreeBounds::ConnectEdgesToWires(open, 1e-4, false, loops);
  std::vector<TopoDS_Shape> parts{s};
  for (int i = 1; i <= loops->Length(); ++i) {
    BRepBuilderAPI_MakeFace f(TopoDS::Wire(loops->Value(i)), true);
    if (!f.IsDone()) throw GeometryError("the ends are not flat, so they cannot be capped");
    parts.push_back(f.Face());
  }
  TopoDS_Shape r = nurbs::joinSurfaces(parts, 1e-4, false);
  if (!TopExp_Explorer(r, TopAbs_SOLID).More()) throw GeometryError("the ends could not be capped");
  if (geom::volume(r) < 0) r.Reverse();
  return r;
}

// Lines over curved faces, since the edges alone say little about the shape between them.
void drawAcross(const TopoDS_Shape& s, CommandPreview& out) {
  int faces = 0;
  for (TopExp_Explorer f(s, TopAbs_FACE); f.More() && ++faces <= 200; f.Next()) {
    const BRepAdaptor_Surface g(TopoDS::Face(f.Current()));
    if (g.GetType() == GeomAbs_Plane) continue;
    const double u0 = g.FirstUParameter(), u1 = g.LastUParameter(), v0 = g.FirstVParameter(), v1 = g.LastVParameter();
    constexpr int kSteps = 32;
    for (int way = 0; way < 2; ++way)
      for (int i = 1; i < 4; ++i) {
        Vec3 last;
        for (int k = 0; k <= kSteps; ++k) {
          const double x = i / 4.0, y = double(k) / kSteps;
          const Vec3 p = occ::toVec(way ? g.Value(u0 + (u1 - u0) * y, v0 + (v1 - v0) * x) : g.Value(u0 + (u1 - u0) * x, v0 + (v1 - v0) * y));
          if (k) out.lines.push_back({last, p});
          last = p;
        }
      }
  }
}

void addMaker(CommandRegistry& r, CommandDef d, std::function<TopoDS_Shape(CommandContext&)> make, const char* tag) {
  d.group = "Surfaces";
  d.run = [make, tag](CommandContext& c) {
    const TopoDS_Shape s = make(c);
    c.addResult({s, nameFresh(s, nextTag(tag))});
  };
  d.preview = [make](CommandContext& c, CommandPreview& out) {
    if (!c.a().has("obj")) return;
    const TopoDS_Shape s = make(c);
    out.shapes.push_back(s);
    drawAcross(s, out);
  };
  add(r, std::move(d));
}

// ---- objects through a warp
// The rigid motion nearest to what a warp does about a point.
xf::Map rigidAt(const srf::Warp& w, const Vec3& at, double size) {
  const double h = std::max(size, 1e-3) * 1e-4;
  auto slope = [&](const Vec3& d) { return (w(at + d * h) - w(at - d * h)) / (2 * h); };
  Vec3 x = slope({1, 0, 0}).normalized();
  Vec3 y = slope({0, 1, 0});
  y = y - x * y.dot(x);
  if (x.length() < 0.5 || y.length() < 1e-6) throw GeometryError("an object cannot be carried there without bending");
  y = y.normalized();
  return xf::Map::frames(at, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, w(at), x, y, x.cross(y));
}
std::vector<std::pair<std::vector<ObjectId>, xf::Map>> rigidly(const Document& doc, const std::vector<ObjectId>& ids, const srf::Warp& w) {
  std::vector<std::pair<std::vector<ObjectId>, xf::Map>> r;
  for (auto& unit : xf::units(doc, ids)) {
    const BBox b = xf::boxOf(doc, unit);
    r.push_back({unit, rigidAt(w, b.center(), b.diagonal())});
  }
  return r;
}

}  // namespace
namespace {
// Blocks cannot be bent: like Rhino, they are carried along as they are.
std::pair<std::vector<ObjectId>, std::vector<ObjectId>> blocksApart(const Document& doc, const std::vector<ObjectId>& ids) {
  std::pair<std::vector<ObjectId>, std::vector<ObjectId>> out;
  for (auto id : ids) {
    const auto o = doc.get(refObject(id));
    (o && o->block ? out.first : out.second).push_back(id);
  }
  return out;
}
}  // namespace
void warpOrCarry(CommandContext& c, const std::vector<ObjectId>& ids, const srf::Warp& w, bool copy, bool carried, const char* tag) {
  if (!carried) {
    const auto [blocks, rest] = blocksApart(c.doc(), ids);
    for (auto& [unit, m] : rigidly(c.doc(), blocks, w)) xf::run(c, unit, {{m}}, copy, tag);
    if (!rest.empty()) warpObjects(c, rest, w, copy, tag);
    return;
  }
  for (auto& [unit, m] : rigidly(c.doc(), ids, w)) xf::run(c, unit, {{m}}, copy, tag);
}
void showWarpOrCarry(CommandContext& c, CommandPreview& out, const std::vector<ObjectId>& ids, const srf::Warp& w, bool carried) {
  if (carried)
    for (auto& [unit, m] : rigidly(c.doc(), ids, w)) xf::show(c, out, unit, {{m}});
  else {
    const auto [blocks, rest] = blocksApart(c.doc(), ids);
    for (auto& [unit, m] : rigidly(c.doc(), blocks, w)) xf::show(c, out, unit, {{m}});
    for (auto id : rest) out.moved.push_back({id, w});
  }
}
namespace {
using WarpOf = std::function<srf::Warp(const Answers&)>;
void addWarp(CommandRegistry& r, CommandDef d, WarpOf warp) {
  const std::string tag = d.name;
  d.run = [warp, tag](CommandContext& c) {
    const Answers a = c.a();
    warpOrCarry(c, a.objects("obj"), warp(a), a.on("Copy"), a.on("Rigid"), tag.c_str());
  };
  d.preview = [warp](CommandContext& c, CommandPreview& out) {
    const Answers a = c.a();
    showWarpOrCarry(c, out, a.objects("obj"), warp(a), a.on("Rigid"));
  };
  add(r, std::move(d));
}
Opt rigid() { return Opt::toggle("Rigid", false).as("Move objects without bending them"); }

// A figure given at a prompt of its own that can still be changed while the result is in sight.
double settled(const Answers& a, const char* option, double given) { return a.opt(option).empty() ? given : a.num(option, given); }

// Degrees from a typed number, or from two directions shown square to an axis.
std::optional<double> turnFrom(const Answers& a, const Vec3& centre, const Vec3& axis) {
  if (a.isNumber("angle")) return a.number("angle");
  if (!a.isPoint("angle") || !a.isPoint("angle2")) return std::nullopt;
  const Vec3 n = axis.normalized();
  Vec3 x = a.point("angle") - centre;
  x = x - n * x.dot(n);
  if (x.length() < 1e-9) throw GeometryError("show the first direction beside the axis, not on it");
  Plane p;
  p.origin = centre, p.xAxis = x.normalized(), p.yAxis = n.cross(p.xAxis);
  Vec3 y = a.point("angle2") - centre;
  y = y - n * y.dot(n);
  if (y.length() < 1e-9) throw GeometryError("show the second direction beside the axis, not on it");
  return std::atan2(y.dot(p.yAxis), y.dot(p.xAxis)) * 180 / kPi;
}

}  // namespace

void registerReviewCommands(CommandRegistry& r) {
  // ---------------------------------------------------------------- Loft
  {
    CommandDef d;
    d.name = "Loft", d.persona = Persona::Model;
    d.help = "Surface over curves in the order picked: Style Normal, Loose, Tight, Straight or Uniform; Closed comes back to the first curve, CapEnds fills flat ends";
    const std::vector<std::string> styles{"Normal", "Loose", "Tight", "Straight", "Uniform"};
    InputSpec in = objs("Curves to loft, in order", [](const Object& o) { return isCurve(o) || o.kind() == GeomKind::Point; }, 2);
    in.acceptEdges = true;
    d.inputs = {in, choice("Cap the ends", {"Yes", "No"}, "No"), choice("Style", styles, "Normal")};
    d.next = reviewed({{"obj", in}},
                      [styles](const Answers& a) {
                        Opt style = Opt::list("Style", styles, "Normal");
                        style.sameAs = {{"Smooth", "Normal"}};  // what it was called before
                        std::vector<Opt> o{style, Opt::toggle("Closed", false, false).as("Closed, back to the first curve"), Opt::toggle("CapEnds", false, false).as("Cap flat ends"),
                                           Opt::list("Sections", {"AsDrawn", "Rebuild", "Refit"}, "AsDrawn").as("Curves"),
                                           Opt::list("Seams", {"Automatic", "AsDrawn"}, "Automatic").as("Seams and directions"),
                                           Opt::number("FlipCurve", "0").as("Turn round curve number")};
                        sectionExtras(o, a);
                        matchOption(o, a.has("obj") && !surfaceEdges(a.doc, a.objects("obj")).empty());
                        return o;
                      },
                      {"CapEnds", "Style"}, "Choose how the loft runs, then press Enter");
    addMaker(r, std::move(d), [](CommandContext& c) {
      const Answers a = c.a();
      std::vector<TopoDS_Shape> s;
      bool open = false;
      for (auto id : a.objects("obj")) {
        TopoDS_Shape x = shapeOfRef(c.doc(), id);
        if (TopExp_Explorer(x, TopAbs_EDGE).More()) {
          open = open || !drawnClosed(x);
          x = prepared(x, a);
        }
        s.push_back(x);
      }
      nurbs::LoftOptions o;
      const std::string w = a.opt("Style");
      using S = nurbs::LoftStyle;
      o.style = w == "Loose" ? S::Loose : w == "Tight" ? S::Tight : w == "Straight" ? S::Straight : w == "Uniform" ? S::Uniform : S::Normal;
      o.closed = a.on("Closed");
      o.asDrawn = a.opt("Seams") == "AsDrawn";
      o.flip = int(std::lround(a.num("FlipCurve", 0)));
      const bool cap = a.on("CapEnds") && !o.closed;
      if (cap && open) throw GeometryError("only lofts of closed curves have ends to cap");
      const TopoDS_Shape made = solidIfClosed(matchedToEdges(c, nurbs::loftSurface(s, o, toleranceOf(c.doc())), a.objects("obj")));
      return cap && !TopExp_Explorer(made, TopAbs_SOLID).More() ? capped(made) : made;
    }, "loft");
  }

  // ---------------------------------------------------------------- Sweep1
  {
    CommandDef d;
    d.name = "Sweep1", d.persona = Persona::Model;
    d.help = "Surface from one or more cross sections carried along a rail; Frame=Freeform turns with the rail, Frame=Roadlike keeps the sections upright "
             "on the construction plane, Point=Yes brings the surface to a point at one end of the rail";
    InputSpec sections = objs("Cross-section curves", [](const Object& o) { return isCurve(o) || o.kind() == GeomKind::Surface; });
    sections.acceptEdges = true;
    d.inputs = {curves("Rail", 1, false), sections, choice("Cap the ends", {"Yes", "No"}, "Yes")};
    const auto rest = reviewed({{"rail", curves("Rail", 1, false)}, {"obj", sections}},
                      [](const Answers& a) {
                        std::vector<Opt> o{Opt::list("Frame", {"Freeform", "Roadlike"}, "Freeform").as("Sections"), Opt::toggle("CapEnds", true).as("Cap flat ends"),
                                           Opt::list("Seams", {"Automatic", "AsDrawn"}, "Automatic").as("Seams and directions"),
                                           Opt::list("Sections", {"AsDrawn", "Rebuild", "Refit"}, "AsDrawn").as("Curves")};
                        sectionExtras(o, a);
                        if (a.has("rail") && a.objects("obj").size() > 1 && drawnClosed(shapeOfRef(a.doc, a.object("rail")))) o.push_back(Opt::toggle("Closed", false).as("Closed, back to the first section"));
                        o.push_back(Opt::toggle("Point", false, false).as("End at a point"));
                        if (a.has("rail") && !surfaceEdges(a.doc, a.objects("rail")).empty()) o.push_back(Opt::toggle("AlignWithSurface", false, false).as("Keep the angle to the rail's surface"));
                        if (a.has("rail") && a.has("obj")) {
                          auto ids = a.objects("obj");
                          ids.push_back(a.object("rail"));
                          matchOption(o, !surfaceEdges(a.doc, ids).empty());
                        }
                        return o;
                      },
                      {"CapEnds"}, "Choose how the sections travel, then press Enter");
    d.next = [rest](const Answers& a) -> Next {
      if (a.on("Point") && a.has("obj") && !a.has("tip")) return keyed(pt("Point the surface comes to, near one end of the rail"), "tip");
      Next in = rest(a);
      if (in && in->key == "rail") {   // the rail may be a run of several curves or edges
        if (a.on("ChainEdges")) {
          auto options = in->options;
          *in = curves("Rail pieces that meet end to end, then press Enter", 1, true);
          in->key = "rail", in->options = options;
        }
        in->options.push_back(Opt::toggle("ChainEdges", false, false).as("A rail of several pieces"));
      }
      return in;
    };
    addMaker(r, std::move(d), [](CommandContext& c) {
      const Answers a = c.a();
      TopoDS_Shape rail = shapeOfRef(c.doc(), a.object("rail"));
      if (a.objects("rail").size() > 1) {
        std::vector<TopoDS_Shape> pieces;
        for (auto id : a.objects("rail")) pieces.push_back(shapeOfRef(c.doc(), id));
        const auto run = geom::joinCurves(pieces, std::max(c.doc().state().absoluteTolerance, 1e-4));
        int edges = 0, wires = 0;
        for (TopExp_Explorer w(run.shape, TopAbs_WIRE); w.More(); w.Next()) ++wires;
        for (TopExp_Explorer e(run.shape, TopAbs_EDGE, TopAbs_WIRE); e.More(); e.Next()) ++edges;
        if (wires + edges != 1) throw GeometryError("the rail pieces have to meet end to end");
        rail = run.shape;
      }
      std::vector<TopoDS_Shape> s;
      bool closed = true;
      for (auto id : a.objects("obj")) {
        s.push_back(shapeOfRef(c.doc(), id));
        if (!TopExp_Explorer(s.back(), TopAbs_FACE).More()) s.back() = prepared(s.back(), a);
        if (TopExp_Explorer(s.back(), TopAbs_FACE).More()) {
          if (a.objects("obj").size() > 1) throw GeometryError("sweep one surface, or any number of curves");
          if (a.on("Point")) throw GeometryError("a surface section cannot come to a point");
          return geom::sweep1({rail, {}}, {s.back(), {}}, a.on("CapEnds")).shape;
        }
        closed = closed && drawnClosed(s.back());
      }
      nurbs::SweepOptions o;
      o.roadlike = a.opt("Frame") == "Roadlike", o.up = a.cplane.normal(), o.closed = a.on("Closed");
      o.asDrawn = a.opt("Seams") == "AsDrawn";
      if (a.on("Point") && a.isPoint("tip")) o.tips = {a.point("tip")};
      if (a.on("AlignWithSurface"))
        for (auto id : a.objects("rail")) {
          if (!isEdgeRef(id)) continue;
          const auto owner = c.doc().get(refObject(id));
          const TopoDS_Shape edge = shapeOfRef(c.doc(), id);
          for (TopExp_Explorer f(owner->shape, TopAbs_FACE); f.More(); f.Next()) {
            bool has = false;
            for (TopExp_Explorer e(f.Current(), TopAbs_EDGE); e.More(); e.Next()) has = has || e.Current().IsSame(edge);
            if (has) {
              o.align.push_back(f.Current());
              break;
            }
          }
        }
      std::vector<ObjectId> picked = a.objects("obj");
      picked.push_back(a.object("rail"));
      TopoDS_Shape made = matchedToEdges(c, nurbs::sweepOneRail(rail, s, o, toleranceOf(c.doc())), picked);
      if (!closed) return made;
      made = solidIfClosed(made);
      if (a.on("CapEnds") && !TopExp_Explorer(made, TopAbs_SOLID).More()) try {
          return capped(made);
        } catch (const GeometryError&) {
          c.print("The ends are not flat, so the sweep stays open");
        }
      return made;
    }, "sweep");
  }

  // ---------------------------------------------------------------- Sweep2
  {
    CommandDef d;
    d.name = "Sweep2", d.persona = Persona::All;
    d.help = "Surface from cross sections swept along two rails";
    const InputSpec first = curves("First rail", 1, false), second = curves("Second rail", 1, false), sections = curves("Cross-section curves", 1, true);
    d.inputs = {first, second, sections, choice("Maintain height", {"No", "Yes"}, "No")};
    d.next = reviewed({{"rail", first}, {"rail2", second}, {"obj", sections}},
                      [](const Answers& a) {
                        std::vector<Opt> o{Opt::toggle("MaintainHeight", false).as("Keep the height of the sections"),
                                           Opt::list("Sections", {"AsDrawn", "Rebuild", "Refit"}, "AsDrawn").as("Curves")};
                        sectionExtras(o, a);
                        if (a.has("rail") && a.has("rail2") && a.has("obj")) {
                          auto ids = a.objects("obj");
                          ids.push_back(a.object("rail")), ids.push_back(a.object("rail2"));
                          matchOption(o, !surfaceEdges(a.doc, ids).empty());
                        }
                        return o;
                      },
                      {"MaintainHeight"},
                      "Look the sweep over, then press Enter");
    addMaker(r, std::move(d), [](CommandContext& c) {
      const Answers a = c.a();
      std::vector<TopoDS_Shape> s;
      for (auto id : a.objects("obj")) s.push_back(prepared(shapeOfRef(c.doc(), id), a));
      std::vector<ObjectId> picked = a.objects("obj");
      picked.push_back(a.object("rail")), picked.push_back(a.object("rail2"));
      // A section that does not reach a rail is moved onto it: say how far, so that a slip is seen.
      double moved = 0;
      const TopoDS_Shape one = shapeOfRef(c.doc(), a.object("rail")), two = shapeOfRef(c.doc(), a.object("rail2"));
      for (auto& section : s) {
        const Chain k(section);
        if (k.closed()) continue;
        for (const Vec3& end : {k.point(0), k.point(k.end())}) {
          const auto at = geom::point(end).shape;
          moved = std::max(moved, std::min(geom::distance(one, at), geom::distance(two, at)));
        }
      }
      if (moved > std::max(1e-3, c.doc().state().absoluteTolerance))
        c.print("Section ends did not reach the rails and were moved onto them, by up to " + fmt(moved, 3) + " " + unitName(c.doc().state().units));
      return matchedToEdges(c, srf::sweep2(shapeOfRef(c.doc(), a.object("rail")), shapeOfRef(c.doc(), a.object("rail2")), s, a.on("MaintainHeight")), picked);
    }, "sweep2");
  }

  // ---------------------------------------------------------------- Flow
  {
    CommandDef d;
    d.name = "Flow", d.group = "Transform", d.persona = Persona::All;
    d.help = "Carry objects from a base curve to a target curve. Pick both near the ends that belong together, or use Line to give "
             "each as two points; Stretch=No keeps true lengths, Rigid=Yes moves objects without bending them";
    const InputSpec base = curves("Base curve, near one end", 1, false), target = curves("Target curve, near the matching end", 1, false);
    d.inputs = {objs("Objects to flow"), base, target, choice("Copy", {"No", "Yes"}, "Yes")};
    d.next = [base, target](const Answers& a) -> Next {
      const std::vector<Opt> how{xf::copyOption(true), Opt::toggle("Stretch", false).as("Stretch to the target's length"), rigid(),
                                 Opt::toggle("Reverse", false, false).as("Run the target the other way"),
                                 Opt::list("Up", {"CPlane", "X", "Y", "Z"}, "CPlane").as("Which way stays up")};
      const Opt line = Opt::toggle("Line", false, false).as("Give the two curves as lines");
      if (!a.has("obj")) return keyed(objs("Objects to flow"), "obj", how);
      if (a.on("Line")) {
        if (!a.has("b1")) return keyed(pt("Start of the base line"), "b1", {line});
        if (!a.has("b2")) return keyed(pt("End of the base line"), "b2");
        if (!a.has("t1")) return keyed(pt("Start of the target line"), "t1");
        if (!a.has("t2")) return keyed(pt("End of the target line"), "t2");
      } else {
        if (!a.has("base")) return keyed(base, "base", {line});
        if (!a.has("target")) return keyed(target, "target");
      }
      if (a.has("accept")) return std::nullopt;
      return xf::review(how, {"Copy"}, "Choose how the objects flow, then press Enter");
    };
    addWarp(r, std::move(d), [](const Answers& a) {
      TopoDS_Shape from, to;
      srf::FlowOptions o;
      o.stretch = a.on("Stretch");
      if (a.on("Line")) {
        from = geom::polyline({a.point("b1"), a.point("b2")}).shape;
        to = geom::polyline({a.point("t1"), a.point("t2")}).shape;
      } else {
        const ObjectId b = a.object("base"), t = a.object("target");
        from = shapeOfRef(a.doc, b), to = shapeOfRef(a.doc, t);
        if (const auto p = a.picked(b)) o.baseFromEnd = srf::nearEnd(from, *p);
        if (const auto p = a.picked(t)) o.targetFromEnd = srf::nearEnd(to, *p);
      }
      if (a.on("Reverse")) o.targetFromEnd = !o.targetFromEnd;
      const std::string up = a.opt("Up");
      return srf::flowWarp(from, to, up == "X" ? Vec3{1, 0, 0} : up == "Y" ? Vec3{0, 1, 0} : up == "Z" ? Vec3{0, 0, 1} : a.cplane.normal(), o);
    });
  }

  // ---------------------------------------------------------------- FlowAlongSrf
  {
    CommandDef d;
    d.name = "FlowAlongSrf", d.group = "Surfaces", d.persona = Persona::All;
    d.help = "Carry objects from one surface onto another, keeping their place and height on it; Plane=Yes draws a flat base by two corners";
    InputSpec base = objs("Base surface", hasFaces, 1, false), target = objs("Target surface", hasFaces, 1, false);
    base.acceptFaces = target.acceptFaces = true;
    d.inputs = {objs("Objects to flow"), base, target, choice("Copy", {"No", "Yes"}, "No")};
    d.next = [base, target](const Answers& a) -> Next {
      const std::vector<Opt> how{xf::copyOption(false), rigid(), Opt::toggle("ReverseU", false, false).as("Turn round in U"),
                                 Opt::toggle("ReverseV", false, false).as("Turn round in V"), Opt::toggle("SwapUV", false, false).as("Exchange U and V"),
                                 Opt::toggle("OtherSide", false, false).as("On the other side"),
                                 Opt::toggle("ConstrainNormal", false, false).as("Heights square to the construction plane")};
      const Opt flat = Opt::toggle("Plane", false, false).as("Draw a flat base");
      if (!a.has("obj")) return keyed(objs("Objects to flow"), "obj", how);
      if (a.on("Plane")) {
        if (!a.has("c1")) return keyed(pt("First corner of the flat base"), "c1", {flat});
        if (!a.has("c2")) return keyed(pt("Opposite corner of the flat base"), "c2");
      } else if (!a.has("base")) {
        return keyed(base, "base", {flat});
      }
      if (!a.has("target")) return keyed(target, "target");
      if (a.has("accept")) return std::nullopt;
      return xf::review(how, {"Copy"}, "Choose how the objects lie on the target, then press Enter");
    };
    addWarp(r, std::move(d), [](const Answers& a) {
      srf::SrfFlowOptions o;
      o.reverseU = a.on("ReverseU"), o.reverseV = a.on("ReverseV"), o.swap = a.on("SwapUV"), o.otherSide = a.on("OtherSide");
      if (a.on("ConstrainNormal")) o.upright = a.cplane.normal();
      TopoDS_Shape from;
      std::optional<std::pair<int, int>> corner;   // the base corner picked
      if (a.on("Plane")) {   // a rectangle on the construction plane, from its lower left round
        const Vec3 p = a.point("c1"), d = a.point("c2") - p, x = a.cplane.xAxis, y = a.cplane.yAxis;
        corner = std::pair{d.dot(x) < 0 ? 1 : 0, d.dot(y) < 0 ? 1 : 0};
        const double w = d.dot(x), h = d.dot(y);
        if (std::abs(w) < 1e-9 || std::abs(h) < 1e-9) throw GeometryError("the flat base needs a width and a height");
        const Vec3 low = p + x * std::min(w, 0.0) + y * std::min(h, 0.0);
        from = srf::srfPt({low, low + x * std::abs(w), low + x * std::abs(w) + y * std::abs(h), low + y * std::abs(h)});
      } else {
        from = shapeOfRef(a.doc, a.object("base"));
        if (const auto p = a.picked(a.object("base"))) corner = srf::cornerNear(from, *p);
      }
      const TopoDS_Shape to = shapeOfRef(a.doc, a.object("target"));
      // The corner clicked on the base goes to the corner clicked on the target; the toggles turn from there.
      if (const auto p = a.picked(a.object("target")); p && corner) {
        const auto t = srf::cornerNear(to, *p);
        auto [i, j] = *corner;
        if (o.swap) std::swap(i, j);
        o.reverseU = o.reverseU != (i != t.first), o.reverseV = o.reverseV != (j != t.second);
      }
      return srf::flowAlongSrfWarp(from, to, o);
    });
  }

  // ---------------------------------------------------------------- Twist, Bend
  {
    CommandDef d;
    d.name = "Twist", d.group = "Transform", d.persona = Persona::All;
    d.help = "Twist objects about an axis, more towards the axis end; Infinite=Yes goes on twisting past both ends";
    d.inputs = {objs("Objects to twist"), pt("Start of twist axis"), pt("End of twist axis"), num("Twist angle", "90"), choice("Copy", {"No", "Yes"}, "No")};
    d.next = [](const Answers& a) -> Next {
      const std::vector<Opt> o{xf::copyOption(false), Opt::toggle("Infinite", false).as("Twist past the ends of the axis"), rigid()};
      if (!a.has("obj")) return keyed(objs("Objects to twist"), "obj", o);
      if (!a.has("p1")) return keyed(pt("Start of twist axis"), "p1");
      if (!a.has("p2")) return keyed(pt("End of twist axis"), "p2");
      if (!a.has("angle")) {
        InputSpec s = keyed(pt("Twist angle, or a first direction", "90"), "angle", o);
        s.orNumber = true, s.from = a.point("p1");
        return s;
      }
      if (a.isPoint("angle") && !a.has("angle2")) {
        InputSpec s = keyed(pt("Second direction"), "angle2", o);
        s.from = a.point("p1");
        return s;
      }
      if (a.has("accept")) return std::nullopt;
      std::vector<Opt> all = o;
      all.insert(all.begin(), Opt::number("Angle", fmt(turnFrom(a, a.point("p1"), a.point("p2") - a.point("p1")).value_or(90), 6), false));
      return xf::review(all, {"Copy"}, "Look the twist over, then press Enter");
    };
    addWarp(r, std::move(d), [](const Answers& a) {
      const Vec3 p = a.point("p1"), q = a.point("p2");
      const auto turn = turnFrom(a, p, q - p);
      if (!turn) throw GeometryError("missing number");
      return srf::twistWarp(p, q, settled(a, "Angle", *turn), a.on("Infinite"));
    });
  }
  {
    CommandDef d;
    d.name = "Bend", d.group = "Transform", d.persona = Persona::All;
    d.help = "Bend objects along a spine, by an angle or to where the end of the spine should point; Symmetric=Yes bends both ways from the start of the spine";
    d.inputs = {objs("Objects to bend"), pt("Start of spine"), pt("End of spine"), num("Bend angle", "90"), choice("Copy", {"No", "Yes"}, "No")};
    auto angleOf = [](const Answers& a) -> double {
      if (a.isNumber("angle")) return a.number("angle");
      // A spine bent into an arc ends in the direction halfway through its turn.
      const Vec3 p = a.point("p1"), along = (a.point("p2") - p).normalized(), n = a.cplane.normal();
      Vec3 side = n.cross(along).normalized();
      if (side.length() < 0.5) side = along.cross(Vec3{0, 0, 1}).normalized();
      const Vec3 v = a.point("angle") - p;
      return 2 * std::atan2(v.dot(side), v.dot(along)) * 180 / kPi;
    };
    d.next = [angleOf](const Answers& a) -> Next {
      const std::vector<Opt> o{xf::copyOption(false), Opt::toggle("Symmetric", false).as("Both ways from the start"), Opt::toggle("LimitToSpine", true).as("Straight on past the spine"), rigid()};
      if (!a.has("obj")) return keyed(objs("Objects to bend"), "obj", o);
      if (!a.has("p1")) return keyed(pt("Start of spine"), "p1");
      if (!a.has("p2")) return keyed(pt("End of spine"), "p2");
      if (!a.has("angle")) {
        InputSpec s = keyed(pt("Point to bend towards, or the angle", "90"), "angle", o);
        s.orNumber = true, s.from = a.point("p1");
        return s;
      }
      if (a.has("accept")) return std::nullopt;
      std::vector<Opt> all = o;
      all.insert(all.begin(), Opt::number("Angle", fmt(angleOf(a), 6), false));
      return xf::review(all, {"Copy"}, "Look the bend over, then press Enter");
    };
    addWarp(r, std::move(d), [angleOf](const Answers& a) {
      return srf::bendWarp(a.point("p1"), a.point("p2"), a.cplane.normal(), settled(a, "Angle", angleOf(a)), a.on("Symmetric"), a.opt("LimitToSpine") != "No");
    });
  }

  // ---------------------------------------------------------------- OffsetSrf
  {
    CommandDef d;
    d.name = "OffsetSrf", d.group = "Solid tools", d.persona = Persona::Model;
    d.help = "Offset surfaces or solids by a distance; Corner=Sharp or Round, BothSides, Solid=Yes gives a surface thickness, DeleteInput";
    d.inputs = {objs("Surfaces to offset", hasFaces), num("Distance", "1")};
    d.next = [](const Answers& a) -> Next {
      std::vector<Opt> o{Opt::list("Corner", {"Sharp", "Round"}, "Sharp"), Opt::toggle("Solid", false).as("Close it into a solid"), Opt::toggle("BothSides", false, false).as("Both sides"),
                         Opt::toggle("Flip", false, false).as("The other side"), Opt::toggle("DeleteInput", false).as("Delete the original")};
      if (!a.has("obj")) return keyed(objs("Surfaces to offset", hasFaces), "obj", o);
      if (!a.has("distance")) {
        if (a.on("ThroughPoint")) return keyed(pt("Point to offset through"), "distance", o);
        o.push_back(Opt::action("ThroughPoint"));
        return keyed(num("Distance", "1"), "distance", o);
      }
      if (a.has("accept")) return std::nullopt;
      // Through a point, the distance is the point's own until another is typed.
      if (a.isNumber("distance")) o.insert(o.begin(), Opt::number("Distance", fmt(a.number("distance"), 6), false));
      return xf::review(o, {}, "Look the offset over, then press Enter");
    };
    auto make = [](CommandContext& c) {
      const Answers a = c.a();
      const double given = a.isNumber("distance") ? a.number("distance")
                                                  : sideDistance(shapeOfRef(c.doc(), a.objects("obj").front()), a.point("distance"));
      const double h = settled(a, "Distance", given) * (a.on("Flip") ? -1 : 1);
      const bool sharp = a.opt("Corner") != "Round";
      std::vector<NamedShape> r;
      for (auto id : a.objects("obj")) {
        const NamedShape s = named(c.doc(), id);
        if (a.on("Solid")) {
          r.push_back(a.on("BothSides") ? geom::thickenSurface(geom::offsetSurface(s, -std::abs(h), sharp), 2 * std::abs(h), sharp) : geom::thickenSurface(s, h, sharp));
          continue;
        }
        r.push_back(geom::offsetSurface(s, h, sharp));
        if (a.on("BothSides")) r.push_back(geom::offsetSurface(s, -h, sharp));
      }
      return r;
    };
    d.run = [make](CommandContext& c) {
      for (auto& s : make(c)) c.addResult(s);
      if (c.a().on("DeleteInput"))
        for (auto id : c.a().objects("obj"))
          if (c.doc().get(id)) c.doc().remove(id);
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      if (!c.a().has("distance")) return;
      for (auto& s : make(c)) out.shapes.push_back(s.shape);
    };
    add(r, std::move(d));
  }
}

}  // namespace ak
