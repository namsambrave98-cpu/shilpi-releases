// Trim and Extend, in Rhino's order: cutting or boundary objects, Enter, then one click for each
// part until Enter. Every click is made at once and can be taken back with Undo; the whole run is
// one undo step. Enter with no object picked makes every visible object a cutter or boundary.
#include "command_helpers.hpp"
#include "curve_chain.hpp"
#include "xform.hpp"

#include <akriti/mesh.hpp>

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRep_Tool.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom_Circle.hxx>
#include <Geom_Line.hxx>
#include <TopoDS_Vertex.hxx>

#include <algorithm>
#include <set>

namespace ak {

using namespace cmdutil;
using Opt = OptionSpec;
using xf::keyed;
using Next = std::optional<InputSpec>;

namespace {

// What a curve can be cut by or extended to: curves, surfaces, solids, meshes and blocks.
bool edgeLike(const Object& o) {
  return !o.annotation && !hatching::isHatch(o) && (o.block || o.kind() == GeomKind::Curve || o.kind() == GeomKind::Mesh || hasFaces(o));
}

TopoDS_Shape solidLook(const Object& o) {
  const TopoDS_Shape shape = subd::smoothShape(o);   // a flat look is only a look
  auto m = mesh::of(shape);
  return m ? mesh::toBrep(*m, true) : shape;
}

std::vector<TopoDS_Shape> shapesOf(const Document& d, const Object& o) {
  std::vector<TopoDS_Shape> out;
  if (o.block) {
    for (auto& k : blocks::members(d, o, false))
      if (edgeLike(k) && !k.block && !k.shape.IsNull()) out.push_back(solidLook(k));
  } else if (!o.shape.IsNull()) {
    out.push_back(solidLook(o));
  }
  return out;
}

bool boxesMeet(const BBox& a, const BBox& b, double slack) {
  return a.min.x <= b.max.x + slack && b.min.x <= a.max.x + slack && a.min.y <= b.max.y + slack && b.min.y <= a.max.y + slack &&
         a.min.z <= b.max.z + slack && b.min.z <= a.max.z + slack;
}

double sceneSize(const Document& d) {
  BBox all;
  for (auto id : d.objectIds())
    if (auto o = d.get(id); o && !o->shape.IsNull()) all.add(geom::boundingBox(o->shape));
  return all.diagonal() + 1;
}

// The ids an answer's cutting or boundary objects stand for, kept for the run. None: every object.
void rememberEdges(CommandContext& c, const std::string& key) {
  if (c.memory.count("edges")) return;
  c.memory["edges"] = c.a().has(key) ? c.a().objects(key) : std::vector<ObjectId>{};
  if (c.memory["edges"].empty()) c.memory["all"] = {};
}

// The shapes that cut or bound `self` now. `near`: with every object in use, only those whose box
// reaches it (nullptr: all of them).
std::vector<TopoDS_Shape> edgesFor(CommandContext& c, ObjectId self, const BBox* near) {
  const Document& d = c.doc();
  std::vector<TopoDS_Shape> out;
  const bool all = c.memory.count("all") > 0;
  const std::vector<ObjectId> ids = all ? d.objectIds() : c.memory["edges"];
  for (auto id : ids) {
    if (id == self) continue;
    auto o = d.get(id);
    if (!o || !edgeLike(*o)) continue;
    if (all) {
      if (!d.isVisible(*o)) continue;
      if (near && !o->block && !o->shape.IsNull() && !boxesMeet(geom::boundingBox(o->shape), *near, 1)) continue;
    }
    for (auto& s : shapesOf(d, *o)) out.push_back(s);
  }
  return out;
}

// ApparentIntersections: curves are taken as they look in the view, so each becomes a wall along it.
void standUp(CommandContext& c, std::vector<TopoDS_Shape>& edges) {
  const Vec3 along = (c.view().pane >= 0 ? c.view().screen.normal() : c.cplane().normal()).normalized();
  if (along.length() < 0.5) return;
  const double far = sceneSize(c.doc()) * 2;
  for (auto& t : edges) {
    if (TopExp_Explorer(t, TopAbs_FACE).More()) continue;
    gp_Trsf down;
    down.SetTranslation(occ::V(along * -far));
    t = BRepPrimAPI_MakePrism(BRepBuilderAPI_Transform(t, down, true).Shape(), occ::V(along * (2 * far))).Shape();
  }
}

// ExtendCuttingLines: a straight cutting line goes on both ways past everything it could cut.
void lengthenLines(const Document& d, std::vector<TopoDS_Shape>& edges) {
  const double far = sceneSize(d) * 2;
  for (auto& t : edges) {
    if (TopExp_Explorer(t, TopAbs_FACE).More()) continue;
    const Chain k(t);
    if (k.segs.size() != 1 || Handle(Geom_Line)::DownCast(k.segs[0].c).IsNull()) continue;
    const Vec3 a = k.point(0), b = k.point(k.end()), along = (b - a).normalized();
    t = geom::line(a - along * far, b + along * far).shape;
  }
}

// The object a click or a typed point means, following what has been cut from it in this run.
ObjectId clickedObject(CommandContext& c, const std::string& key, const Vec3& p) {
  ObjectId id = c.a().pointObject(key);
  if (id == kNoObject) return nearestCurveOrSurface(c.doc(), p);  // a typed point
  if (const auto it = c.memory.find("of:" + std::to_string(id)); it != c.memory.end()) {
    const auto at = geom::point(p).shape;
    double best = 1e300;
    for (auto x : it->second)
      if (auto o = c.doc().get(x))
        if (const double away = geom::distance(o->shape, at); away < best) best = away, id = x;
  }
  return id;
}

Chain::By howFor(const Chain& k, bool atEnd, const std::string& type) {
  if (type == "Line") return Chain::By::Line;
  if (type == "Smooth") return Chain::By::Smooth;
  if (type == "Arc") return Chain::By::Arc;
  // Natural: lines go on straight, arcs round, anything else smoothly.
  const Chain::Seg& last = atEnd ? k.segs.back() : k.segs.front();
  const bool bent = Handle(Geom_Line)::DownCast(last.c).IsNull() && Handle(Geom_Circle)::DownCast(last.c).IsNull();
  return bent ? Chain::By::Smooth : Chain::By::Arc;
}

bool nearerEnd(const Chain& k, const Vec3& at) { return (at - k.point(k.end())).length() <= (at - k.point(0)).length(); }

// The curve with the end nearest `at` carried on to the first of `edges` it meets.
TopoDS_Shape reachTo(const TopoDS_Shape& curve, const Vec3& at, const std::vector<TopoDS_Shape>& edges, const std::string& type) {
  const Chain k(curve);
  if (k.closed()) throw GeometryError("a closed curve has no end to extend");
  if (edges.empty()) throw GeometryError("there is nothing to extend to");
  const bool atEnd = nearerEnd(k, at);
  Chain x = k;
  BBox b;
  for (auto& t : edges) b.add(geom::boundingBox(t));
  b.add(geom::boundingBox(curve));
  x.extend(atEnd, b.diagonal() * 3, howFor(k, atEnd, type));
  const TopoDS_Shape whole = x.shape();
  const BBox reach = geom::boundingBox(whole);
  const double from = x.nearest(atEnd ? k.point(k.end()) : k.point(0));
  double best = 1e300, stop = -1;
  for (auto& t : edges) {
    if (!boxesMeet(geom::boundingBox(t), reach, 1)) continue;
    for (auto& hit : srf::intersect({whole, t}))
      for (TopExp_Explorer v(hit, TopAbs_VERTEX); v.More(); v.Next()) {
        const double s = x.nearest(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(v.Current()))));
        const double away = atEnd ? s - from : from - s;
        if (away > 1e-6 && away < best) best = away, stop = s;
      }
  }
  if (stop < 0) throw GeometryError("there is nothing in that direction to extend to");
  return (atEnd ? x.part(0, stop) : x.part(stop, x.end())).shape();
}

// Puts the longer curve in place; Join=No keeps the old one and adds only what was grown.
void putExtended(CommandContext& c, ObjectId id, const TopoDS_Shape& made, const Vec3& at, bool join) {
  const Chain was(c.doc().get(id)->shape), now(made);
  const double grown = now.length() - was.length();
  if (join || grown <= 1e-9) {
    c.doc().replaceShape(id, made, {});
    c.created.push_back(id);
    return;
  }
  const Chain add = nearerEnd(was, at) ? now.part(now.atLength(was.length()), now.end()) : now.part(0, now.atLength(grown));
  Object o = *c.doc().get(id);
  o.id = kNoObject, o.shape = add.shape(), o.names = {}, o.history.reset(), o.mapping.reset(), o.faceMaterials.clear(), o.revision = 1;
  c.created.push_back(c.doc().add(std::move(o)));
}

// Cuts the object and removes the part clicked.
void cutAway(CommandContext& c, ObjectId id, const Vec3& p, std::vector<TopoDS_Shape> edges, ObjectId whole) {
  const auto cur = c.doc().get(id);
  const std::set<ObjectId> made(c.memory["made"].begin(), c.memory["made"].end());
  std::vector<TopoDS_Shape> pieces;
  try {
    if (edges.empty())
      throw GeometryError(c.memory.count("all") ? "no other object crosses this curve" : "the cutting objects don't cross this curve");
    pieces = cur->kind() == GeomKind::Curve ? drafting::trimCurve(cur->shape, edges, p, c.doc().state().absoluteTolerance)
                                            : srf::trimSurface(cur->shape, edges, c.cplane().normal(), p);
  } catch (const GeometryError&) {
    if (!made.count(id)) throw;
    // What an earlier click left between two cuts goes whole: both ends of a line, one after the other.
    c.doc().remove(id);
    return;
  }
  const bool cutter = !c.memory.count("all") &&
                      std::find(c.memory["edges"].begin(), c.memory["edges"].end(), id) != c.memory["edges"].end();
  replaceByPieces(c, id, pieces);
  auto& fresh = c.memory["made"];
  fresh.insert(fresh.end(), c.created.begin(), c.created.end());
  // A trimmed cutter keeps cutting with what is left of it.
  if (cutter) {
    auto& list = c.memory["edges"];
    for (auto x : c.created)
      if (std::find(list.begin(), list.end(), x) == list.end()) list.push_back(x);
  }
  if (whole != kNoObject) {
    auto& list = c.memory["of:" + std::to_string(whole)];
    if (list.empty()) list.push_back(whole);
    list.insert(list.end(), c.created.begin(), c.created.end());
  }
}

// One click of Trim, or of Extend with Shift held.
void trimAtPick(CommandContext& c, const std::string& edgesKey, const std::string& pickKey_, bool carryOn) {
  const Answers a = c.a();
  const Vec3 p = a.point(pickKey_);
  const ObjectId whole = a.pointObject(pickKey_);
  const bool line = a.on("Line") && a.has("l2");
  if (!line) rememberEdges(c, edgesKey);
  const ObjectId id = clickedObject(c, pickKey_, p);
  const auto cur = c.doc().get(id);
  if (!cur) throw GeometryError("nothing is left of that object to trim");
  std::vector<TopoDS_Shape> edges;
  if (line) {
    edges.push_back(geom::polyline({a.point("l1"), a.point("l2")}).shape);
  } else {
    const bool anywhere = a.on("ExtendCuttingLines") || a.on("ApparentIntersections") || cur->kind() != GeomKind::Curve;
    const BBox near = geom::boundingBox(cur->shape);
    edges = edgesFor(c, id, anywhere ? nullptr : &near);
  }
  if (a.on("ExtendCuttingLines")) lengthenLines(c.doc(), edges);
  if (a.on("ApparentIntersections") && cur->kind() == GeomKind::Curve) standUp(c, edges);
  if (carryOn && curveToPick(*cur)) {   // Shift+click in Trim: carry the curve on to the cutting objects
    putExtended(c, id, reachTo(cur->shape, p, edges, "Natural"), p, true);
    return;
  }
  cutAway(c, id, p, std::move(edges), whole);
}

// ---- TRIM ---------------------------------------------------------------------------------------------

void registerTrim(CommandRegistry& r) {
  const std::vector<Opt> options{Opt::toggle("ExtendCuttingLines", false), Opt::toggle("ApparentIntersections", false)};
  InputSpec cutters = keyed(objs("Select cutting objects (Enter: every object)", edgeLike, 0), "0", options);
  cutters.quick = true;
  InputSpec part = keyed(ptOf("Select object to trim (Enter: done)", trimmable), "1", options);
  part.options.push_back(Opt::action("Undo"));
  part.minCount = 0;
  part.apply = [](CommandContext& c) { trimAtPick(c, "0", "1", c.shifted); };
  CommandDef d{"Trim", {"Tr"}, "Cut curves or surfaces at cutting objects, or at a line you draw (Line): click each part to remove", "Drafting",
               Persona::All, {cutters, part}, [](CommandContext&) {}};
  d.next = [cutters, part](const Answers& a) -> Next {
    auto ask = [](InputSpec s, const char* key) {
      s.key = key;
      return s;
    };
    auto lineOption = [&](InputSpec s) {
      s.options.push_back(Opt::toggle("Line", a.on("Line"), false));
      return s;
    };
    if (a.on("Line")) {
      if (!a.has("l1")) return lineOption(ask(pt("Start of the cutting line"), "l1"));
      if (!a.has("l2")) return ask(pt("End of the cutting line"), "l2");
    } else if (!a.has("0")) {
      return lineOption(cutters);
    }
    return part;
  };
  add(r, std::move(d));
}

// ---- EXTEND -------------------------------------------------------------------------------------------

// Without boundaries: the end clicked grows by a length or to a point.
TopoDS_Shape grown(const Answers& a, const Document& d, ObjectId id, const Vec3& at, const Vec3* cursor) {
  Chain k(d.get(id)->shape);
  if (k.closed()) throw GeometryError("a closed curve has no end to extend");
  const bool atEnd = nearerEnd(k, at);
  const std::string type = a.opt("Type");
  const Chain::By how = howFor(k, atEnd, type);
  double len;
  if (a.isNumber("len")) {
    len = a.number("len");
  } else {
    const Vec3 p = cursor ? *cursor : a.point("len");
    if (type == "Arc") {  // an arc that leaves the end smoothly and ends on the point
      const Vec3 from = atEnd ? k.point(k.end()) : k.point(0);
      const Vec3 out = atEnd ? k.tangent(k.end(), true) : -k.tangent(0);
      GC_MakeArcOfCircle arc(occ::P(from), occ::V(out), occ::P(p));
      if (!arc.IsDone()) throw GeometryError("that point is straight ahead or on the end: use Type=Line");
      Chain added(BRepBuilderAPI_MakeEdge(arc.Value()).Edge());
      Chain x = atEnd ? k : added;
      if (atEnd) x.append(added);
      else {
        x.reverse();
        x.append(k);
      }
      return x.shape();
    }
    const double most = (p - (atEnd ? k.point(k.end()) : k.point(0))).length();
    Chain x = k;
    x.extend(atEnd, most * 1.5 + 1e-6, how);
    const double s = x.nearest(p);
    return (atEnd ? x.part(0, std::max(s, 1e-9)) : x.part(std::min(s, x.end() - 1e-9), x.end())).shape();
  }
  if (len < 0) {
    const double l = k.length();
    if (-len >= l) throw GeometryError("the curve is not that long");
    return (atEnd ? k.part(0, k.atLength(l + len)) : k.part(k.atLength(-len), k.end())).shape();
  }
  k.extend(atEnd, len, how);
  return k.shape();
}

void registerExtend(CommandRegistry& r) {
  const std::vector<Opt> looks{Opt::list("Type", {"Natural", "Line", "Arc", "Smooth"}, "Natural"), Opt::toggle("Join", true),
                               Opt::toggle("ApparentIntersections", false)};
  InputSpec bounds = keyed(objs("Select boundary objects or type a length (Enter: every object)", edgeLike, 0), "to", looks);
  bounds.quick = true;
  bounds.orPoint = true;
  bounds.numberOption = "Length";
  bounds.options.push_back(Opt::number("Length", "", false));
  bounds.options.push_back(Opt::action("Dynamic"));
  Opt old = Opt::toggle("ToObjects", false, false);   // scripts written before boundaries came first
  old.quiet = true;
  bounds.options.push_back(old);
  InputSpec part = keyed(ptOf("Select curve near the end to extend (Enter: done)", curveToPick), "at", looks);
  part.options.push_back(Opt::action("Undo"));
  part.minCount = 0;

  CommandDef d;
  d.name = "Extend", d.aliases = {"Ex", "ExtendDynamic"}, d.group = "Curves";
  d.help = "Carry curves on to boundary objects, one click for each end; or by a length, or to a point (Dynamic)";
  d.inputs = {bounds, part};
  d.next = [bounds, part, looks](const Answers& a) -> Next {
    const bool dynamic = a.on("Dynamic") || a.isPoint("to");
    const bool byLength = a.num("Length") != 0;
    if (dynamic) {
      InputSpec end = keyed(ptOf("Select curve near the end to extend", curveToPick), "at", looks);
      if (!a.has("at") && !a.isPoint("to")) return end;
      if (!a.has("len")) {
        auto s = keyed(pt("End of the extension, or a length"), "len", looks);
        s.orNumber = true;
        return s;
      }
      return std::nullopt;
    }
    if (!byLength && !a.has("to")) return bounds;
    InputSpec s = part;
    s.apply = [byLength](CommandContext& c) {
      const Answers a = c.a();
      const Vec3 p = a.point("at");
      if (c.shifted && !byLength) return trimAtPick(c, "to", "at", false);   // Shift+click: trim at the boundaries
      if (!byLength) rememberEdges(c, "to");
      const ObjectId clicked = a.pointObject("at");
      const ObjectId id = clicked != kNoObject ? clicked : nearestCurve(c.doc(), p);
      const auto cur = c.doc().get(id);
      if (!cur) throw GeometryError("there is no curve there");
      TopoDS_Shape made;
      if (byLength) {
        Chain k(cur->shape);
        if (k.closed()) throw GeometryError("a closed curve has no end to extend");
        const bool atEnd = nearerEnd(k, p);
        k.extend(atEnd, a.num("Length"), howFor(k, atEnd, a.opt("Type")));
        made = k.shape();
      } else {
        const bool apparent = a.on("ApparentIntersections");
        auto edges = edgesFor(c, id, nullptr);
        if (apparent) standUp(c, edges);
        made = reachTo(cur->shape, p, edges, a.opt("Type"));
      }
      putExtended(c, id, made, p, a.on("Join"));
    };
    return s;
  };
  // Dynamic extend: the end and where it goes. A point typed at the first prompt is the end.
  auto endAt = [](const Answers& a) { return a.has("at") ? std::string("at") : std::string("to"); };
  auto withEnd = [endAt](CommandContext& c) {
    const Answers a = c.a();
    const ObjectId id = a.pointObject(endAt(a));
    return id != kNoObject ? id : nearestCurve(c.doc(), a.point(endAt(a)));
  };
  d.preview = [endAt, withEnd](CommandContext& c, CommandPreview& out) {
    const Answers a = c.a();
    if (!a.isPoint("len")) return;
    out.shapes.push_back(grown(a, c.doc(), withEnd(c), a.point(endAt(a)), nullptr));
  };
  d.run = [endAt, withEnd](CommandContext& c) {
    const Answers a = c.a();
    const ObjectId id = withEnd(c);
    const Vec3 at = a.point(endAt(a));
    putExtended(c, id, grown(a, c.doc(), id, at, nullptr), at, a.on("Join"));
  };
  add(r, d);
}

}  // namespace

void registerTrimExtendCommands(CommandRegistry& r) {
  registerTrim(r);
  registerExtend(r);
}

}  // namespace ak
