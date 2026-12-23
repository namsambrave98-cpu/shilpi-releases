// Commands that edit curves and surfaces as NURBS: knots, control points, weights, degree, seams,
// matching, blending, merging and joining. The geometry is in nurbs_*.cpp.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/nurbs.hpp>

#include "command_helpers.hpp"

#include <BRepTools_History.hxx>
#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>

#include <algorithm>
#include <map>

namespace ak {

using namespace cmdutil;
using nurbs::Dir;
using nurbs::Match;

namespace {

// A sphere or a torus is a solid with a single surface; it edits like one.
bool oneSurface(const Object& o) {
  if (o.kind() == GeomKind::Surface) return true;
  if (o.kind() != GeomKind::Solid) return false;
  TopExp_Explorer f(o.shape, TopAbs_FACE);
  if (f.More()) f.Next();
  return !f.More();
}
bool curveOrSurface(const Object& o) { return o.kind() == GeomKind::Curve || oneSurface(o); }

InputSpec edgeOrCurve(const std::string& prompt, bool repeat = false) {
  InputSpec s = objs(prompt, isCurve, 1, repeat);
  s.acceptEdges = true;
  return s;
}
InputSpec edgeOnly(const std::string& prompt, bool repeat = false) {
  InputSpec s = objs(prompt, [](const Object& o) { return o.id == kNoObject; }, 1, repeat);  // a picked edge has no id of its own
  s.acceptEdges = true;
  return s;
}
// A point on the curve or surface picked first; a click lands on it.
InputSpec ptOn(const std::string& prompt) {
  InputSpec s = pt(prompt);
  s.onObject = 0;
  return s;
}
OptionSpec direction(std::vector<std::string> d = {"U", "V", "Both"}) {
  std::string first = d[0];
  return OptionSpec::list("Direction", std::move(d), first);
}
// Offers options beside every prompt of a command whose questions stay the same, and holds the
// points that belong on a picked curve or surface on it.
CommandDef with(std::vector<OptionSpec> options, CommandDef d) {
  d.next = [inputs = d.inputs, options](const Answers& a) -> std::optional<InputSpec> {
    for (std::size_t i = 0; i < inputs.size(); ++i) {
      const std::string key = std::to_string(i);
      if (a.has(key)) continue;
      InputSpec s = inputs[i];
      s.key = key;
      s.options = options;
      if (s.onObject >= 0) s.onShape = shapeOfRef(a.doc, a.object(std::to_string(s.onObject))), s.onObject = -1;
      return s;
    }
    return std::nullopt;
  };
  return d;
}
std::string opt(CommandContext& c, const char* name) { return c.a().opt(name); }
Dir dirOf(const std::string& s) { return s == "V" ? Dir::V : s == "Both" ? Dir::Both : Dir::U; }
Match matchOf(const std::string& s) {
  return s == "Curvature" ? Match::Curvature : s == "Tangency" ? Match::Tangency : Match::Position;
}

// Puts an edited curve or surface in the place of the old one, which keeps its face names.
void put(CommandContext& c, ObjectId id, const TopoDS_Shape& s, const char* tag) {
  Object o = *c.doc().get(id);
  const bool solid = o.kind() == GeomKind::Solid;
  o.shape = solid ? nurbs::joinSurfaces({s}, c.doc().state().absoluteTolerance, false) : s;
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(s, TopAbs_FACE, faces);
  if (int(o.names.faces.size()) != faces.Extent()) o.names = nameFresh(s, nextTag(tag));
  c.doc().replace(id, o);
  c.created.push_back(id);
}
const TopoDS_Shape& shapeOf(CommandContext& c, std::size_t i) { return c.doc().get(c.object(i))->shape; }

// "8 x 5 control points" or "7 control points".
std::string pointCount(const TopoDS_Shape& s) {
  const auto p = nurbs::controlPoints(s);
  return (p.uCount ? std::to_string(p.uCount) + " x " + std::to_string(p.vCount) : std::to_string(p.at.size())) + " control points";
}
void sayPoints(CommandContext& c, const TopoDS_Shape& was, const TopoDS_Shape& now) {
  c.resultMessage = "Now " + pointCount(now) + " (was " + pointCount(was).substr(0, pointCount(was).find(" control")) + ")";
}

std::string describe(const nurbs::Continuity& k) {
  return k.grade() + ": gap " + fmt(k.distance, 6) + " mm, tangents " + fmt(k.angle, 4) + " degrees apart, curvature " +
         fmt(k.curvature, 6) + " per mm apart";
}

// An edge reference with a face it belongs to; for a joined edge, the first of its faces.
struct EdgePick {
  TopoDS_Shape edge, face;
};
EdgePick edgePick(CommandContext& c, std::size_t input) {
  const ObjectId id = c.object(input);
  EdgePick r{shapeOfRef(c.doc(), id), {}};
  if (!isEdgeRef(id)) return r;
  TopTools_IndexedDataMapOfShapeListOfShape m;
  TopExp::MapShapesAndAncestors(c.doc().get(refObject(id))->shape, TopAbs_EDGE, TopAbs_FACE, m);
  if (m.Contains(r.edge)) r.face = m.FindFromKey(r.edge).First();
  return r;
}

std::vector<TopoDS_Shape> piecesOf(const TopoDS_Shape& s) {
  if (s.ShapeType() != TopAbs_COMPOUND) return {s};
  std::vector<TopoDS_Shape> r;
  for (TopoDS_Iterator i(s); i.More(); i.Next()) r.push_back(i.Value());
  return r;
}

// Joins surfaces and leaves apart what does not touch. The first object lends its layer and name.
void joinInto(CommandContext& c, const std::vector<ObjectId>& ids, double tol, bool nonManifold, const char* tag) {
  std::vector<NamedShape> in;
  std::vector<TopoDS_Shape> parts;
  int pieces = 0;
  for (auto id : ids) {
    in.push_back(named(c.doc(), id));
    parts.push_back(in.back().shape);
    pieces += int(piecesOf(in.back().shape).size());
  }
  BRepTools_History h;
  int joined = 0;
  auto out = piecesOf(nurbs::joinSurfaces(parts, tol, nonManifold, &joined, &h));
  if (joined == 0 || int(out.size()) >= pieces)
    throw GeometryError("no edges are within " + fmt(2 * tol, 4) + " mm of each other, so nothing was joined; JoinEdge closes wider gaps");
  const std::string t = nextTag(tag);
  const Object first = *c.doc().get(ids[0]);
  int solids = 0;
  for (std::size_t i = 0; i < out.size(); ++i) {
    const FaceNames names = propagateNames(in, out[i], &h, t);
    if (out[i].ShapeType() == TopAbs_SOLID) ++solids;
    if (i == 0) {
      replaceGeometry(c, ids[0], {out[i], names});
      c.created.push_back(ids[0]);
      continue;
    }
    Object o = first;
    o.id = kNoObject;
    o.shape = out[i], o.names = names;
    c.created.push_back(c.doc().add(o));
  }
  for (std::size_t i = 1; i < ids.size(); ++i) c.doc().remove(ids[i]);
  std::string msg = std::to_string(joined) + " edge" + (joined == 1 ? "" : "s") + " joined";
  if (out.size() > 1) msg += ", " + std::to_string(out.size()) + " separate pieces";
  if (solids) msg += solids == 1 && out.size() == 1 ? ", closed solid" : ", " + std::to_string(solids) + " closed solid" + (solids == 1 ? "" : "s");
  nurbs::EdgeCounts n;
  for (auto& s : out) {
    const auto k = nurbs::countEdges(s);
    n.naked += k.naked, n.nonManifold += k.nonManifold;
  }
  if (n.naked) msg += ", " + std::to_string(n.naked) + " naked edge" + (n.naked == 1 ? "" : "s");
  if (n.nonManifold) msg += ", " + std::to_string(n.nonManifold) + " non-manifold";
  c.resultMessage = msg;
}

// The two ends of curves a and b that are nearest each other.
void nearestEnds(const TopoDS_Shape& a, const TopoDS_Shape& b, Vec3& ea, Vec3& eb) {
  const auto pa = nurbs::controlPoints(a).at, pb = nurbs::controlPoints(b).at;
  double best = 1e300;
  for (const Vec3& p : {pa.back(), pa.front()})
    for (const Vec3& q : {pb.front(), pb.back()})
      if (const double d = (p - q).length(); d < best - 1e-9) best = d, ea = p, eb = q;
}

}  // namespace

void registerNurbsEditCommands(CommandRegistry& r) {
  const char* group = "Surfaces";

  // ---- knots and control points
  for (auto [name, help] : {std::pair{"InsertKnot", "Add a knot to a curve or surface where you pick (the shape stays)"},
                            std::pair{"InsertEditPoint", "Add an edit point to a curve or surface where you pick (the shape stays)"}})
    add(r, with({direction(), OptionSpec::toggle("Symmetrical", false), OptionSpec::toggle("Midpoints", false)}, {name, {}, help, group, Persona::All,
            {obj1("Curve or surface", curveOrSurface), ptOn("Place for the knot")},
            [](CommandContext& c) {
              const TopoDS_Shape was = shapeOf(c, 0);
              const TopoDS_Shape now = c.a().on("Midpoints")
                                           ? nurbs::insertMidKnots(was, dirOf(opt(c, "Direction")))
                                           : nurbs::insertKnot(was, c.point(1), dirOf(opt(c, "Direction")), c.a().on("Symmetrical"));
              put(c, c.object(0), now, "knot");
              sayPoints(c, was, now);
            }}));
  add(r, with({direction()}, {"RemoveKnot", {}, "Remove the knot of a curve or surface nearest a point", group, Persona::All,
          {obj1("Curve or surface", curveOrSurface), ptOn("Point near the knot")},
          [](CommandContext& c) {
            const TopoDS_Shape was = shapeOf(c, 0), now = nurbs::removeKnot(was, c.point(1), dirOf(opt(c, "Direction")));
            put(c, c.object(0), now, "knot");
            sayPoints(c, was, now);
          }}));
  add(r, with({direction()}, {"InsertControlPoint", {}, "Add a control point to a curve, or a row of them to a surface, where you pick", group, Persona::All,
          {obj1("Curve or surface", curveOrSurface), ptOn("Place for the control point")},
          [](CommandContext& c) {
            const TopoDS_Shape was = shapeOf(c, 0), now = nurbs::insertControlPoint(was, c.point(1), dirOf(opt(c, "Direction")));
            put(c, c.object(0), now, "points");
            sayPoints(c, was, now);
          }}));
  add(r, with({direction()}, {"RemoveControlPoint", {}, "Take out the control point (on a surface the row) nearest a point; the shape changes a little",
          group, Persona::All,
          {obj1("Curve or surface", curveOrSurface), ptOn("Point at or near the control point")},
          [](CommandContext& c) {
            const TopoDS_Shape was = shapeOf(c, 0), now = nurbs::removeControlPoint(was, c.point(1), dirOf(opt(c, "Direction")));
            put(c, c.object(0), now, "points");
            sayPoints(c, was, now);
          }}));
  add(r, {"RemoveMultiKnot", {}, "Bring repeated knots down to one; where they are not a kink the shape stays", group, Persona::All,
          {objs("Curves or surfaces", curveOrSurface), choice("Remove kinks too", {"No", "Yes"}, "No"),
           num("Sharpest kink to remove, in degrees", "180")},
          [](CommandContext& c) {
            int total = 0;
            for (auto id : c.objects(0)) {
              int n = 0;
              const TopoDS_Shape now = nurbs::removeMultiKnots(c.doc().get(id)->shape, c.text(1) == "Yes", c.number(2), n);
              if (n) put(c, id, now, "knot");
              total += n;
            }
            c.resultMessage = total ? "Removed " + std::to_string(total) + " repeated knot" + (total == 1 ? "" : "s") : "No repeated knots to remove";
          }});
  for (auto [name, help, dir] :
       {std::tuple{"MakeUniform", "Give curves and surfaces evenly spaced knots, keeping their control points", Dir::Both},
        std::tuple{"MakeUniformUV", "Give surfaces evenly spaced knots in one direction, keeping their control points", Dir::U}})
    add(r, {name, {}, help, "Curves", Persona::All,
            dir == Dir::Both ? std::vector<InputSpec>{objs("Curves or surfaces", curveOrSurface)}
                             : std::vector<InputSpec>{objs("Surfaces", oneSurface),
                                                      choice("Direction", {"U", "V"}, "U")},
            [dir](CommandContext& c) {
              for (auto id : c.objects(0))
                put(c, id, nurbs::makeUniform(c.doc().get(id)->shape, dir == Dir::Both ? dir : dirOf(c.text(1))), "uniform");
            }});
  add(r, {"Weight", {}, "Set the weight of control points: more than 1 pulls the shape closer", group, Persona::All,
          {obj1("Curve or surface", curveOrSurface), pts("Points at or near the control points", 1), num("Weight", "1")},
          [](CommandContext& c) {
            const double w = c.number(2);
            if (w <= 0) throw GeometryError("a weight must be more than zero");
            std::vector<int> which;
            for (auto& p : c.points(1)) which.push_back(nurbs::nearestControlPoint(shapeOf(c, 0), p));
            put(c, c.object(0), nurbs::setWeights(shapeOf(c, 0), which, w), "weight");
            c.resultMessage = std::to_string(which.size()) + " control point" + (which.size() == 1 ? " weighs " : "s weigh ") + fmt(w, 6) + " now";
          }});
  add(r, {"MoveUVN", {}, "Move a surface's control point along the surface's own directions", group, Persona::All,
          {objs("Surface", oneSurface, 1, false), pts("Points at or near the control points", 1),
           num("Distance in U (mm)", "0"), num("Distance in V (mm)", "0"), num("Distance along the normal (mm)", "0")},
          [](CommandContext& c) {
            std::vector<int> which;
            for (auto& p : c.points(1)) which.push_back(nurbs::nearestControlPoint(shapeOf(c, 0), p));
            put(c, c.object(0), nurbs::moveUVN(shapeOf(c, 0), which, c.number(2), c.number(3), c.number(4)), "uvn");
          }});
  add(r, with({OptionSpec::toggle("X", true), OptionSpec::toggle("Y", true), OptionSpec::toggle("Z", true)}, {"Smooth", {}, "Even out the control points of curves and surfaces (each moves towards its neighbours)", group, Persona::All,
          {objs("Curves or surfaces", curveOrSurface), num("Smoothing factor (0 to 1)", "0.5"), num("Steps", "1")},
          [](CommandContext& c) {
            for (auto id : c.objects(0))
              put(c, id, nurbs::smooth(c.doc().get(id)->shape, std::clamp(c.number(1), 0.0, 1.0), std::clamp(c.integer(2), 1, 100),
                                       c.a().on("X"), c.a().on("Y"), c.a().on("Z")), "smooth");
          }}));

  // ---- structure
  add(r, with({OptionSpec::text("VDegree", "Same", false), OptionSpec::toggle("Deformable", false)},
         {"ChangeDegree", {}, "Change the degree of curves or surfaces", group, Persona::All,
          {objs("Curves or surfaces", curveOrSurface), num("New degree", "3")},
          [](CommandContext& c) {
            const int u = c.integer(1);
            int v = u;
            const std::string t = opt(c, "VDegree");
            if (!t.empty() && t != "Same") {
              try {
                v = std::stoi(t);
              } catch (const std::exception&) {
                throw GeometryError("VDegree is a whole number, or Same");
              }
            }
            for (auto id : c.objects(0)) {
              const TopoDS_Shape now = nurbs::changeDegree(c.doc().get(id)->shape, u, v, c.a().on("Deformable"));
              put(c, id, now, "degree");
              c.resultMessage = "Now " + pointCount(now);
            }
          }}));
  add(r, {"MakePeriodic", {}, "Make closed curves and surfaces smooth all the way round", group, Persona::All,
          {objs("Closed curves or surfaces", curveOrSurface), choice("Follow the old shape (No keeps the control points)", {"No", "Yes"}, "No")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) put(c, id, nurbs::makePeriodic(c.doc().get(id)->shape, c.text(1) == "Yes"), "periodic");
          }});
  add(r, {"MakeNonPeriodic", {}, "Give closed smooth curves and surfaces a fixed start that can be kinked (the shape stays)", group, Persona::All,
          {objs("Periodic curves or surfaces", curveOrSurface)},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) put(c, id, nurbs::makeNonPeriodic(c.doc().get(id)->shape), "periodic");
          }});
  add(r, {"CrvSeam", {}, "Move the start of a closed curve (the shape stays)", "Curves", Persona::All,
          {objs("Closed curve", isCurve, 1, false), ptOn("New start")},
          [](CommandContext& c) { put(c, c.object(0), nurbs::moveSeam(shapeOf(c, 0), c.point(1)), "seam"); }});
  add(r, with({direction({"Auto", "U", "V", "Both"})}, {"SrfSeam", {}, "Move the seam of a closed surface (the shape stays)", group, Persona::All,
          {objs("Closed surface", oneSurface, 1, false), ptOn("New place for the seam")},
          [](CommandContext& c) {
            Dir d = dirOf(opt(c, "Direction"));
            if (opt(c, "Direction") == "Auto") {
              const auto p = nurbs::controlPoints(shapeOf(c, 0));
              d = p.closedV && !p.closedU ? Dir::V : Dir::U;
            }
            put(c, c.object(0), nurbs::moveSeam(shapeOf(c, 0), c.point(1), d), "seam");
          }}));

  // ---- meeting smoothly
  add(r, {"GCon", {}, "Report how two curves meet at their nearest ends: position, tangency, curvature", "Analyze", Persona::All,
          {edgeOrCurve("First curve"), edgeOrCurve("Second curve")},
          [](CommandContext& c) {
            const TopoDS_Shape a = c.shapes(0)[0], b = c.shapes(1)[0];
            Vec3 p, q;
            nearestEnds(a, b, p, q);
            c.print("The curves meet with " + describe(nurbs::curveContinuity(a, p, b, q)));
          },
          false});
  add(r, with({OptionSpec::toggle("PreserveOtherEnd", true), OptionSpec::toggle("Average", false), OptionSpec::toggle("Join", false)}, {"Match", {}, "Change the end of a curve so it carries on from another curve or edge", "Curves", Persona::All,
          {objs("Curve to change, open", isCurve, 1, false), edgeOrCurve("Curve or edge to match"),
           choice("Continuity", {"Position", "Tangency", "Curvature"}, "Curvature")},
          [](CommandContext& c) {
            const ObjectId ia = c.object(0), ib = c.object(1);
            if (ia == ib) throw GeometryError("pick two different curves");
            const TopoDS_Shape a = c.shapes(0)[0], b = c.shapes(1)[0];
            const bool average = c.a().on("Average"), join = c.a().on("Join");
            if (isEdgeRef(ib) && (average || join)) throw GeometryError("Average and Join need two curves, not a surface edge");
            Vec3 p, q;
            nearestEnds(a, b, p, q);
            TopoDS_Shape b2 = b;
            const TopoDS_Shape a2 = nurbs::matchCurve(a, p, b, q, matchOf(c.text(2)), c.a().on("PreserveOtherEnd"), average, average ? &b2 : nullptr);
            nearestEnds(a2, b2, p, q);
            c.resultMessage = "Matched. " + describe(nurbs::curveContinuity(a2, p, b2, q));
            put(c, ia, join ? geom::joinCurves({a2, b2}, 1e-4).shape : a2, "match");
            if (join) c.doc().remove(ib);
            else if (average) put(c, ib, b2, "match");
          }}));
  add(r, {"EndBulge", {}, "Make a curve leave its end faster or slower, keeping its direction and curvature there", "Curves", Persona::All,
          {objs("Open curve", isCurve, 1, false), ptOn("Point near the end to change"), num("Bulge (1 stays, 2 is twice as strong)", "1.5")},
          [](CommandContext& c) { put(c, c.object(0), nurbs::endBulge(shapeOf(c, 0), c.point(1), c.number(2)), "bulge"); }});
  add(r, with({OptionSpec::list("PreserveOtherEnd", {"None", "Position", "Tangency", "Curvature"}, "Position")}, {"MatchSrf", {}, "Change a surface near an untrimmed edge so it meets another surface's edge", group, Persona::All,
          {edgeOnly("Untrimmed edge of the surface to change"), edgeOrCurve("Edge to match"),
           choice("Continuity", {"Position", "Tangency", "Curvature"}, "Tangency")},
          [](CommandContext& c) {
            const ObjectId id = refObject(c.object(0));
            const EdgePick a = edgePick(c, 0), b = edgePick(c, 1);
            const TopoDS_Shape s = c.doc().get(id)->shape;
            if (!oneSurface(*c.doc().get(id))) throw GeometryError("the surface to change must be a single one; Explode the polysurface first");
            const std::string keep = opt(c, "PreserveOtherEnd");
            nurbs::Continuity k;
            // "None" still leaves the far edge alone; it only stops adding control points for its tangents.
            put(c, id, nurbs::matchSurface(s, a.edge, b.edge, b.face, matchOf(c.text(2)), matchOf(keep), &k), "match");
            c.resultMessage = b.face.IsNull() ? "Matched to the curve" : "Matched. " + describe(k);
          }}));
  add(r, with({OptionSpec::list("Continuity1", {"Position", "Tangency", "Curvature"}, "Curvature"), OptionSpec::list("Continuity2", {"Position", "Tangency", "Curvature"}, "Curvature")}, {"BlendSrf", {}, "Smooth surface joining two surface edges", group, Persona::All,
          {edgeOrCurve("First edge"), edgeOrCurve("Second edge"), num("Bulge", "1")},
          [](CommandContext& c) {
            const EdgePick a = edgePick(c, 0), b = edgePick(c, 1);
            const TopoDS_Shape s = nurbs::blendSurface(a.edge, a.face, b.edge, b.face, matchOf(opt(c, "Continuity1")), matchOf(opt(c, "Continuity2")), c.number(2), c.number(2));
            c.addResult({s, nameFresh(s, nextTag("blend"))});
          }}));
  add(r, with({OptionSpec::toggle("Smooth", true)}, {"MergeSrf", {}, "Make two untrimmed surfaces that share an edge into one surface", group, Persona::All,
          {objs("First surface", hasFaces, 1, false), objs("Second surface", hasFaces, 1, false)},
          [](CommandContext& c) {
            const ObjectId a = c.object(0), b = c.object(1);
            if (a == b) throw GeometryError("pick two different surfaces");
            const TopoDS_Shape s = nurbs::mergeSurfaces(shapeOf(c, 0), shapeOf(c, 1), c.a().on("Smooth"), c.doc().state().absoluteTolerance);
            put(c, a, s, "merge");
            c.doc().remove(b);
            c.resultMessage = "Merged: " + pointCount(s);
          }}));
  {
    InputSpec in = objs("Polysurfaces, or two surface edges", hasFaces);
    in.acceptEdges = true;
    add(r, {"EdgeContinuity", {}, "Report gap, tangency and curvature along joined edges, or between two picked edges", "Analyze", Persona::All,
            {in},
            [](CommandContext& c) {
              const auto ids = c.objects(0);
              const auto edges = std::count_if(ids.begin(), ids.end(), [](ObjectId i) { return isEdgeRef(i); });
              if (edges) {
                if (edges != 2 || ids.size() != 2) throw GeometryError("pick exactly two edges, or whole polysurfaces");
                TopoDS_Shape e[2], f[2];
                for (int i = 0; i < 2; ++i) {
                  e[i] = shapeOfRef(c.doc(), ids[std::size_t(i)]);
                  TopTools_IndexedDataMapOfShapeListOfShape m;
                  TopExp::MapShapesAndAncestors(c.doc().get(refObject(ids[std::size_t(i)]))->shape, TopAbs_EDGE, TopAbs_FACE, m);
                  f[i] = m.FindFromKey(e[i]).First();
                }
                c.print("The edges meet with " + describe(nurbs::edgeContinuity(e[0], f[0], e[1], f[1])));
                return;
              }
              for (auto id : ids) {
                TopTools_IndexedDataMapOfShapeListOfShape m;
                TopExp::MapShapesAndAncestors(c.doc().get(id)->shape, TopAbs_EDGE, TopAbs_FACE, m);
                std::map<std::string, int> grades;
                nurbs::Continuity worst;
                int n = 0;
                for (int i = 1; i <= m.Extent(); ++i) {
                  if (m(i).Extent() != 2 || m(i).First().IsSame(m(i).Last()) || BRep_Tool::Degenerated(TopoDS::Edge(m.FindKey(i)))) continue;
                  const auto k = nurbs::edgeContinuity(m.FindKey(i), m(i).First(), m.FindKey(i), m(i).Last());
                  ++grades[k.grade()], ++n;
                  worst.distance = std::max(worst.distance, k.distance), worst.angle = std::max(worst.angle, k.angle);
                  worst.curvature = std::max(worst.curvature, k.curvature);
                }
                if (!n) {
                  c.print("No joined edges between different faces");
                  continue;
                }
                std::string line = std::to_string(n) + " joined edge" + (n == 1 ? "" : "s") + ": largest gap " + fmt(worst.distance, 4) + " mm, largest kink " +
                                   fmt(worst.angle, 2) + " degrees, largest curvature step " + fmt(worst.curvature, 4) + " per mm;";
                for (auto& [g, k] : grades) line += " " + std::to_string(k) + " " + g;
                c.print(line);
              }
            },
            false});
  }

  // ---- edges
  add(r, {"Join", {"J"}, "Join curves or surfaces that touch", "General", Persona::All, {objs("Objects to join", notEmpty, 2)},
          [](CommandContext& c) {
            std::vector<ObjectId> curves, surfaces;
            for (auto id : c.objects(0)) {
              const Object o = *c.doc().get(id);
              if (hasFaces(o)) surfaces.push_back(id);
              else if (isCurve(o)) curves.push_back(id);
            }
            if (curves.size() < 2 && surfaces.size() < 2) throw GeometryError("pick at least two curves or two surfaces");
            const double tol = c.doc().state().absoluteTolerance;
            std::string error, message;
            if (curves.size() >= 2) {
              std::vector<TopoDS_Shape> s;
              for (auto id : curves) s.push_back(c.doc().get(id)->shape);
              const auto out = piecesOf(geom::joinCurves(s, 2 * tol).shape);
              if (out.size() >= curves.size()) {
                error = "no curve ends are within " + fmt(2 * tol, 4) + " mm of each other, so nothing was joined";
              } else {
                const Object first = *c.doc().get(curves[0]);
                for (std::size_t i = 0; i < out.size(); ++i) {
                  if (i == 0) {
                    replaceGeometry(c, curves[0], {out[i], {}});
                    c.created.push_back(curves[0]);
                    continue;
                  }
                  Object o = first;
                  o.id = kNoObject;
                  o.shape = out[i], o.names = {};
                  c.created.push_back(c.doc().add(o));
                }
                for (std::size_t i = 1; i < curves.size(); ++i) c.doc().remove(curves[i]);
                message = std::to_string(curves.size()) + " curves joined into " + std::to_string(out.size());
              }
            }
            if (surfaces.size() >= 2) {
              if (message.empty()) joinInto(c, surfaces, tol, false, "join");
              else
                try {
                  joinInto(c, surfaces, tol, false, "join");
                  c.resultMessage = message + "; " + c.resultMessage;
                } catch (const GeometryError& e) {
                  c.resultMessage = message + "; " + e.what();
                }
            } else {
              if (!error.empty()) throw GeometryError(error);
              c.resultMessage = message;
            }
          }});
  add(r, {"JoinEdge", {}, "Join surfaces whose edges are further apart than the usual tolerance", group, Persona::All,
          {objs("Surfaces or polysurfaces to join", hasFaces), num("Largest gap to close (mm)", "0.1")},
          [](CommandContext& c) { joinInto(c, c.objects(0), 0.5 * c.number(1), false, "joinedge"); }});
  add(r, {"NonmanifoldMerge", {}, "Join surfaces so that more than two may share an edge", group, Persona::All,
          {objs("Surfaces to join", hasFaces, 2)},
          [](CommandContext& c) { joinInto(c, c.objects(0), c.doc().state().absoluteTolerance, true, "merge"); }});
  add(r, {"UnjoinEdge", {}, "Let the surfaces on both sides of joined edges go", group, Persona::All, {edgeOnly("Joined edges", true)},
          [](CommandContext& c) {
            std::map<ObjectId, std::vector<TopoDS_Shape>> byObject;
            for (auto id : c.objects(0)) byObject[refObject(id)].push_back(shapeOfRef(c.doc(), id));
            for (auto& [id, edges] : byObject) {
              const NamedShape was = named(c.doc(), id);
              const Object first = *c.doc().get(id);
              const auto out = nurbs::unjoinEdges(was.shape, edges);
              for (std::size_t i = 0; i < out.size(); ++i) {
                const FaceNames names = nameFresh(out[i], nextTag("unjoin"));
                if (i == 0) {
                  replaceGeometry(c, id, {out[i], names});
                  c.created.push_back(id);
                  continue;
                }
                Object o = first;
                o.id = kNoObject;
                o.shape = out[i], o.names = names;
                c.created.push_back(c.doc().add(o));
              }
              c.resultMessage = out.size() > 1 ? "Came apart into " + std::to_string(out.size()) + " objects" : "The edges are open; the object still holds together elsewhere";
            }
          }});
}

}  // namespace ak
