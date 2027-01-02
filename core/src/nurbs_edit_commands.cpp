// Commands that edit curves and surfaces as NURBS: knots, control points, weights, degree, seams,
// matching, blending, merging and joining. The geometry is in nurbs_*.cpp.
#include <Geom_BSplineCurve.hxx>
#include <gp_Ax3.hxx>
#include <gp_Trsf.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <akriti/commands.hpp>
#include <akriti/mesh.hpp>
#include <akriti/geometry.hpp>
#include <akriti/modelling.hpp>
#include <akriti/nurbs.hpp>
#include <akriti/subd.hpp>

#include "nurbs_core.hpp"
#include "command_helpers.hpp"

#include <BRepTools_History.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>

#include <algorithm>
#include <map>
#include <sstream>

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
// Each point of a mesh or cage moves towards the middle of its neighbours; points on an open border stay.
void smoothNet(std::vector<Vec3>& p, const std::vector<std::vector<int>>& faces, double f, int steps, bool x, bool y, bool z) {
  std::map<std::pair<int, int>, int> edges;   // ends, and how many faces use it
  for (auto& face : faces)
    for (std::size_t i = 0; i < face.size(); ++i) {
      const int a = face[i], b = face[(i + 1) % face.size()];
      if (a != b) ++edges[std::minmax(a, b)];
    }
  std::vector<char> fixed(p.size(), 0);
  std::vector<std::vector<int>> next(p.size());
  for (auto& [e, uses] : edges) {
    next[std::size_t(e.first)].push_back(e.second), next[std::size_t(e.second)].push_back(e.first);
    if (uses == 1) fixed[std::size_t(e.first)] = fixed[std::size_t(e.second)] = 1;
  }
  for (int step = 0; step < steps; ++step) {
    const std::vector<Vec3> was = p;
    for (std::size_t i = 0; i < p.size(); ++i) {
      if (fixed[i] || next[i].empty()) continue;
      Vec3 m{};
      for (int k : next[i]) m += was[std::size_t(k)];
      m = m * (1.0 / double(next[i].size()));
      if (x) p[i].x = was[i].x + (m.x - was[i].x) * f;
      if (y) p[i].y = was[i].y + (m.y - was[i].y) * f;
      if (z) p[i].z = was[i].z + (m.z - was[i].z) * f;
    }
  }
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
      // Several: the places are clicked one after another until Enter.
      if (s.kind == InputKind::Point && a.on("Several")) s.repeat = true, s.minCount = 1, s.prompt += " (Enter: done)";
      if (s.onObject >= 0) s.onShape = shapeOfRef(a.doc, a.object(std::to_string(s.onObject))), s.onObject = -1;
      return s;
    }
    return std::nullopt;
  };
  return d;
}
std::string opt(CommandContext& c, const char* name) { return c.a().opt(name); }
// The place, or with Several the places, given as the second answer.
std::vector<Vec3> placesOf(CommandContext& c) { return c.a().on("Several") ? c.points(1) : std::vector<Vec3>{c.point(1)}; }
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
// The furthest a place of the old curve or surface lies from the new one.
void sayMoved(CommandContext& c, const TopoDS_Shape& was, const TopoDS_Shape& now) {
  double far = 0;
  auto look = [&](const gp_Pnt& p) {
    const Vec3 q{p.X(), p.Y(), p.Z()};
    far = std::max(far, (geom::closestPoint(now, q) - q).length());
  };
  for (TopExp_Explorer e(was, TopAbs_EDGE); e.More(); e.Next()) {
    const BRepAdaptor_Curve k(TopoDS::Edge(e.Current()));
    for (int i = 0; i <= 64; ++i) look(k.Value(k.FirstParameter() + (k.LastParameter() - k.FirstParameter()) * i / 64));
  }
  c.resultMessage += "; the shape moved by up to " + fmt(far, 4) + " " + unitName(c.doc().state().units);
}

std::string describe(const Document& doc, const nurbs::Continuity& k) {
  const std::string unit = unitName(doc.state().units);
  return k.grade() + ": gap " + fmt(k.distance, 6) + " " + unit + ", tangents " + fmt(k.angle, 4) + " degrees apart, curvature " +
         fmt(k.curvature, 6) + " per " + unit + " apart";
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

// All edges of the surfaces in the document that a chain may follow, except those of one object.
std::vector<nurbs::EdgeOf> chainable(const Document& doc, ObjectId except) {
  std::vector<nurbs::EdgeOf> r;
  for (ObjectId id : doc.objectIds()) {
    auto o = doc.get(id);
    if (!o || id == except || o->hidden || o->annotation || !hasFaces(*o)) continue;
    TopTools_IndexedDataMapOfShapeListOfShape m;
    TopExp::MapShapesAndAncestors(o->shape, TopAbs_EDGE, TopAbs_FACE, m);
    for (int i = 1; i <= m.Extent(); ++i)
      if (m(i).Extent() == 1) r.push_back({m.FindKey(i), m(i).First()});
  }
  return r;
}
// The picked edge, or with `chain` all edges that carry on smoothly from it.
std::vector<nurbs::EdgeOf> edgesFrom(const Document& doc, ObjectId id, bool chain, ObjectId except = kNoObject) {
  nurbs::EdgeOf e{shapeOfRef(doc, id), {}};
  if (!isEdgeRef(id)) return {e};
  TopTools_IndexedDataMapOfShapeListOfShape m;
  TopExp::MapShapesAndAncestors(doc.get(refObject(id))->shape, TopAbs_EDGE, TopAbs_FACE, m);
  if (m.Contains(e.edge)) e.face = m.FindFromKey(e.edge).First();
  if (!chain) return {e};
  return nurbs::chainFrom(e, chainable(doc, except), std::max(1e-6, 2 * doc.state().absoluteTolerance));
}

// ---- BlendSrf
// What has been done to the shape curves travels in the names of the prompts, so that history can
// make the blend again from its edges: "<prompt>|<number>|<flags>|<state>".
struct BlendState {
  double bulge = 1;
  Vec3 plane;  // normal of planar sections, zero until it is given
  std::vector<nurbs::BlendShape> shapes;
  std::string text() const {
    std::ostringstream o;
    o.precision(17);
    o << bulge << ' ' << plane.x << ' ' << plane.y << ' ' << plane.z << ' ' << shapes.size();
    for (auto& h : shapes) {
      o << ' ' << h.t;
      for (int s = 0; s < 2; ++s) o << ' ' << h.bulge[s] << ' ' << h.slide[s] << ' ' << h.turn[s];
    }
    return o.str();
  }
  static BlendState from(const std::string& t) {
    std::istringstream i(t);
    BlendState r;
    std::size_t n = 0;
    i >> r.bulge >> r.plane.x >> r.plane.y >> r.plane.z >> n;
    for (std::size_t k = 0; k < n && i; ++k) {
      nurbs::BlendShape h;
      i >> h.t;
      for (int s = 0; s < 2; ++s) i >> h.bulge[s] >> h.slide[s] >> h.turn[s];
      r.shapes.push_back(h);
    }
    return r;
  }
};
struct BlendStep {
  std::string kind;  // edit, move, add, remove, p1, p2
  int count = 0, handle = -1;
  std::string flags;
  BlendState state;
  std::string key() const { return kind + "|" + std::to_string(count) + "|" + std::to_string(handle) + "|" + flags + "|" + state.text(); }
  static std::optional<BlendStep> from(const std::string& k) {
    std::vector<std::string> p{""};
    for (char c : k)
      if (c == '|') p.emplace_back();
      else p.back() += c;
    if (p.size() != 5) return std::nullopt;
    return BlendStep{p[0], std::stoi(p[1]), std::stoi(p[2]), p[3], BlendState::from(p[4])};
  }
};
nurbs::Blend blendOf(const Answers& a, const BlendState& s) {
  const bool chain = a.on("ChainEdges");
  nurbs::BlendOptions o;
  o.continuity[0] = matchOf(a.opt("Continuity1")), o.continuity[1] = matchOf(a.opt("Continuity2"));
  o.bulge[0] = a.num("Bulge1", 1) * s.bulge, o.bulge[1] = a.num("Bulge2", 1) * s.bulge;
  o.sameHeight = a.on("SameHeight");
  o.planar = a.on("PlanarSections") && s.plane.length() > 0.5;
  o.planeNormal = s.plane;
  o.shapes = s.shapes;
  return nurbs::Blend(edgesFrom(a.doc, a.object("0"), chain), edgesFrom(a.doc, a.object("1"), chain), o);
}
int nearestHandle(const std::vector<nurbs::BlendHandle>& h, const Vec3& p) {
  int best = -1;
  for (int i = 0; i < int(h.size()); ++i)
    if (best < 0 || (h[std::size_t(i)].at - p).length() < (h[std::size_t(best)].at - p).length()) best = i;
  return best;
}
// The state after the last answer, and what to ask next. `done`: Enter was pressed at the handles.
BlendStep blendNow(const Answers& a, bool& done) {
  done = false;
  BlendStep now{"edit", 0, -1, "", {}};
  const BlendStep* was = nullptr;
  std::optional<BlendStep> last;
  if (!a.keys().empty()) last = BlendStep::from(a.keys().back());
  if (last) was = &*last;
  if (!was) {
    if (a.has("2")) now.state.bulge = a.number("2");  // recorded before there were handles
    done = a.has("2");
    return now;
  }
  const std::string k = a.keys().back();
  now = *was, now.kind = "edit", now.handle = -1, now.flags.clear(), ++now.count;
  BlendState& s = now.state;
  if (was->kind == "p1") return now.kind = "p2", now;
  if (was->kind == "p2") {
    for (std::size_t i = a.keys().size(); i-- > 0;)
      if (a.keys()[i].rfind("p1|", 0) == 0) {
        s.plane = (a.point(k) - a.point(a.keys()[i])).cross(a.cplane.xAxis.cross(a.cplane.yAxis));
        if (s.plane.length() < 1e-9) throw GeometryError("the direction needs two different points");
        s.plane = s.plane.normalized();
        break;
      }
    return now;
  }
  if (a.isNumber(k)) {
    if (!(a.number(k) > 0)) throw GeometryError("the bulge must be more than zero");
    s.bulge = a.number(k);
    return now;
  }
  if (!a.isPoint(k)) {
    done = was->kind == "edit" || was->kind == "add" || was->kind == "remove";
    now = *was;
    return now;
  }
  const nurbs::Blend b = blendOf(a, was->state);
  const Vec3 p = a.point(k);
  if (was->kind == "edit") now.kind = "move", now.handle = nearestHandle(b.handles(), p);
  else if (was->kind == "move") s.shapes = b.moved(was->handle, p, was->flags.find('s') != std::string::npos, was->flags.find('t') != std::string::npos);
  else if (was->kind == "add") s.shapes = b.added(b.placeOf(p));
  else if (was->kind == "remove") {
    const double t = b.placeOf(p);
    int best = 0;
    for (int i = 1; i < int(b.shapes().size()); ++i)
      if (std::abs(b.shapes()[std::size_t(i)].t - t) < std::abs(b.shapes()[std::size_t(best)].t - t)) best = i;
    s.shapes = b.removed(best);
  }
  return now;
}
std::vector<OptionSpec> blendOptions() {
  return {OptionSpec::list("Continuity1", {"Position", "Tangency", "Curvature"}, "Curvature"),
          OptionSpec::list("Continuity2", {"Position", "Tangency", "Curvature"}, "Curvature"),
          OptionSpec::toggle("ChainEdges", false)};
}
std::optional<InputSpec> blendNext(const Answers& a) {
  for (int i = 0; i < 2; ++i) {
    const std::string key = std::to_string(i);
    if (a.has(key)) continue;
    InputSpec s = edgeOrCurve(i ? "Second edge" : "First edge");
    s.key = key, s.options = blendOptions();
    s.enterAfter = i == 0;
    return s;
  }
  bool done = false;
  BlendStep n = blendNow(a, done);
  if (done) return std::nullopt;
  InputSpec s = pt("Handle to move, a number for the bulge, or Enter to make the surface");
  s.options = blendOptions();
  for (auto& o : {OptionSpec::number("Bulge1", "1", false), OptionSpec::number("Bulge2", "1", false), OptionSpec::toggle("SameHeight", false),
                  OptionSpec::toggle("PlanarSections", false, false), OptionSpec::list("Handles", {"Move", "AddShape", "RemoveShape"}, "Move").as("Click to"),
                  OptionSpec::toggle("Symmetric", false), OptionSpec::toggle("Turning", false)})
    s.options.push_back(o);
  for (auto& o : s.options)
    if (o.name == "Handles") o.remember = false;
  s.minCount = 0, s.rubberBand = false, s.window = true;
  if (n.kind == "edit" && a.on("PlanarSections") && n.state.plane.length() < 0.5) n.kind = "p1";
  if (n.kind == "p1" || n.kind == "p2") {
    s.prompt = n.kind == "p1" ? "Start of the direction the sections lie in" : "End of the direction";
    s.minCount = 1, s.rubberBand = n.kind == "p2";
    s.key = n.key();
    return s;
  }
  const std::string todo = a.opt("Handles");
  if (n.kind == "edit" && todo == "AddShape") n.kind = "add", s.prompt = "Place on an edge for a new shape, or Enter to make the surface";
  if (n.kind == "edit" && todo == "RemoveShape") n.kind = "remove", s.prompt = "Shape to take away, or Enter to make the surface";
  if (a.opt("Bulge1").empty()) return s.key = n.key(), s;  // the options get their values first
  const nurbs::Blend b = blendOf(a, n.state);
  if (n.kind == "edit") {
    s.orNumber = true;
    const auto h = b.handles();
    if (!h.empty()) {
      TopoDS_Compound dots;  // too short to see, long enough to be found by the cursor
      BRep_Builder make;
      make.MakeCompound(dots);
      for (auto& x : h) make.Add(dots, geom::line(x.at, x.at + x.axis * 1e-3).shape);
      s.onShape = dots;
      s.adjust = [h](const Vec3& p) { return h[std::size_t(nearestHandle(h, p))].at; };
    } else {
      s.prompt = "A number for the bulge, or Enter to make the surface";
    }
  } else if (n.kind == "move") {
    if (a.on("Symmetric")) n.flags += "s";
    const auto h = b.handles();
    if (n.handle < 0 || n.handle >= int(h.size())) return n.kind = "edit", s.key = n.key(), s;
    const nurbs::BlendHandle x = h[std::size_t(n.handle)];
    s.prompt = "New place for the handle";
    s.minCount = 1, s.from = x.at;
    if (a.on("Turning") && x.order == 1 && !a.on("PlanarSections")) {
      n.flags += "t";
      s.adjust = [x](const Vec3& p) { return p - x.normal * (p - x.at).dot(x.normal); };
    } else {
      s.alongLine = std::make_pair(x.at, x.axis);
    }
  }
  s.key = n.key();
  return s;
}
void blendPreview(CommandContext& c, CommandPreview& out) {
  const Answers a = c.a();
  if (!a.has("0") || !a.has("1") || a.opt("Bulge1").empty()) return;
  bool done = false;
  BlendStep n{"edit", 0, -1, "", {}};
  // A point under the cursor counts only where it changes the shape.
  if (auto last = a.keys().empty() ? std::nullopt : BlendStep::from(a.keys().back()); last && (last->kind == "edit" || last->kind == "remove")) n = *last;
  else {
    try {
      n = blendNow(a, done);
    } catch (const GeometryError&) {
      if (!last) throw;
      n = *last;
    }
  }
  const nurbs::Blend b = blendOf(a, n.state);
  out.shapes.push_back(b.surface());
  auto across = [&](double t) {  // the shape curve at one place, by repeated halfway points
    const auto p = b.section(t);
    std::vector<Vec3> q;
    for (int i = 0; i <= 24; ++i) {
      std::vector<Vec3> k = p;
      for (std::size_t m = k.size(); m > 1; --m)
        for (std::size_t j = 0; j + 1 < m; ++j) k[j] = k[j] + (k[j + 1] - k[j]) * (i / 24.0);
      q.push_back(k[0]);
    }
    for (std::size_t i = 0; i + 1 < q.size(); ++i) out.lines.push_back({q[i], q[i + 1]});
  };
  for (int i = 1; i < 8; ++i) across(i / 8.0);
  const auto handles = b.handles();
  for (int k = 0; k < int(b.shapes().size()); ++k) {
    const double t = b.shapes()[std::size_t(k)].t;
    across(t);
    const auto p = b.section(t);
    for (std::size_t i = 0; i + 1 < p.size(); ++i) out.lines.push_back({p[i], p[i + 1]});
    const double r = (p.back() - p.front()).length() * 0.03;
    for (auto& x : handles) {
      if (x.shape != k) continue;
      Vec3 c[8];
      for (int i = 0; i < 8; ++i) c[i] = x.at + Vec3{i & 1 ? r : -r, i & 2 ? r : -r, i & 4 ? r : -r};
      for (int i = 0; i < 8; ++i)
        for (int e = 1; e < 8; e <<= 1)
          if (!(i & e)) out.lines.push_back({c[i], c[i | e]});
    }
  }
}

std::vector<TopoDS_Shape> piecesOf(const TopoDS_Shape& s) {
  if (s.ShapeType() != TopAbs_COMPOUND) return {s};
  std::vector<TopoDS_Shape> r;
  for (TopoDS_Iterator i(s); i.More(); i.Next()) r.push_back(i.Value());
  return r;
}

// Do two cages have an open side in common?
bool sidesMeet(const SubD& a, const SubD& b, double tol) {
  auto open = [](const SubD& s) {
    const subd::Net n(s);
    std::vector<std::pair<Vec3, Vec3>> r;
    for (std::size_t e = 0; e < n.edges.size(); ++e)
      if (n.open(int(e))) r.push_back({s.v[std::size_t(n.edges[e][0])], s.v[std::size_t(n.edges[e][1])]});
    return r;
  };
  const auto x = open(a), y = open(b);
  auto at = [tol](const Vec3& p, const Vec3& q) { return (p - q).length() <= tol; };
  for (auto& [p, q] : x)
    for (auto& [s, t] : y)
      if ((at(p, s) && at(q, t)) || (at(p, t) && at(q, s))) return true;
  return false;
}

// SubD objects whose open sides lie on one another become one SubD. The seams stay sharp, so nothing
// changes its form; RemoveCrease makes them smooth. The first object of each lends its layer and name.
std::string joinSubDs(CommandContext& c, const std::vector<ObjectId>& ids, double tol) {
  struct Group {
    SubD cage;
    std::vector<ObjectId> of;
  };
  std::vector<Group> all;
  for (auto id : ids) all.push_back({c.doc().get(id)->subd->cage, {id}});
  for (std::size_t i = 0; i < all.size(); ++i)
    for (std::size_t k = i + 1; k < all.size();) {
      if (!sidesMeet(all[i].cage, all[k].cage, tol)) {
        ++k;
        continue;
      }
      SubD s;
      try {
        s = subd::joined({&all[i].cage, &all[k].cage}, tol, true);
      } catch (const GeometryError&) {
        s = {};
      }
      if (s.f.size() != all[i].cage.f.size() + all[k].cage.f.size() || !subd::trouble(s).empty()) {
        ++k;   // a third face at an edge, say: that one stays by itself
        continue;
      }
      all[i].cage = std::move(s);
      all[i].of.insert(all[i].of.end(), all[k].of.begin(), all[k].of.end());
      all.erase(all.begin() + std::ptrdiff_t(k));
      k = i + 1;   // what did not touch before may do so now
    }
  if (all.size() == ids.size())
    throw GeometryError("no edges of these SubD objects match, so nothing was joined; both sides need the same edges, and InsertEdge or Stitch can bring them together");
  int closed = 0;
  for (auto& g : all) {
    if (g.of.size() < 2) continue;
    closed += subd::closed(g.cage) ? 1 : 0;
    Object o = *c.doc().get(g.of[0]);
    o.history.reset();
    subd::reshape(o, std::move(g.cage));
    c.doc().replace(g.of[0], o);
    c.created.push_back(g.of[0]);
    for (std::size_t i = 1; i < g.of.size(); ++i) c.doc().remove(g.of[i]);
  }
  return std::to_string(ids.size()) + " SubD objects joined into " + std::to_string(all.size()) + (closed ? ", " + std::to_string(closed) + " closed" : "") + "; RemoveCrease makes the seams smooth";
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
    throw GeometryError("no edges are within " + fmt(2 * tol, 4) + " " + unitName(c.doc().state().units) + " of each other, so nothing was joined; JoinEdge closes wider gaps");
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

// The ends that were clicked at the first two prompts; where none was, the one nearest the other's.
void clickedEnds(const CommandContext& c, const TopoDS_Shape& a, const TopoDS_Shape& b, Vec3& ea, Vec3& eb) {
  nearestEnds(a, b, ea, eb);
  const auto x = c.pickedEnd(0), y = c.pickedEnd(1);
  auto nearer = [](const TopoDS_Shape& s, const Vec3& p) {
    const auto at = nurbs::controlPoints(s).at;
    return (at.front() - p).length() < (at.back() - p).length() ? at.front() : at.back();
  };
  if (x) ea = nearer(a, *x);
  if (y) eb = nearer(b, *y);
  if (x && !y) eb = nearer(b, ea);
  if (y && !x) ea = nearer(a, eb);
}

}  // namespace

void registerNurbsEditCommands(CommandRegistry& r) {
  const char* group = "Surfaces";

  // ---- knots and control points
  for (auto [name, help] : {std::pair{"InsertKnot", "Add a knot to a curve or surface where you pick (the shape stays)"},
                            std::pair{"InsertEditPoint", "Add an edit point to a curve or surface where you pick (the shape stays)"}})
    add(r, with({direction(), OptionSpec::toggle("Symmetrical", false), OptionSpec::toggle("Midpoints", false), OptionSpec::toggle("Several", false)}, {name, {}, help, group, Persona::All,
            {obj1("Curve or surface", curveOrSurface), ptOn("Place for the knot")},
            [](CommandContext& c) {
              const TopoDS_Shape was = shapeOf(c, 0);
              TopoDS_Shape now = was;
              if (c.a().on("Midpoints")) now = nurbs::insertMidKnots(was, dirOf(opt(c, "Direction")));
              else
                for (const Vec3& p : c.a().on("Several") ? c.points(1) : std::vector<Vec3>{c.point(1)})
                  now = nurbs::insertKnot(now, p, dirOf(opt(c, "Direction")), c.a().on("Symmetrical"));
              put(c, c.object(0), now, "knot");
              sayPoints(c, was, now);
            }}));
  add(r, with({direction(), OptionSpec::toggle("Several", false)}, {"RemoveKnot", {}, "Remove the knot of a curve or surface nearest a point", group, Persona::All,
          {obj1("Curve or surface", curveOrSurface), ptOn("Point near the knot")},
          [](CommandContext& c) {
            const TopoDS_Shape was = shapeOf(c, 0);
            TopoDS_Shape now = was;
            for (const Vec3& p : placesOf(c)) now = nurbs::removeKnot(now, p, dirOf(opt(c, "Direction")));
            put(c, c.object(0), now, "knot");
            sayPoints(c, was, now);
            sayMoved(c, was, now);
          }}));
  add(r, with({direction(), OptionSpec::toggle("Several", false)}, {"InsertControlPoint", {}, "Add a control point to a curve, or a row of them to a surface, where you pick", group, Persona::All,
          {obj1("Curve or surface", curveOrSurface), ptOn("Place for the control point")},
          [](CommandContext& c) {
            const TopoDS_Shape was = shapeOf(c, 0);
            TopoDS_Shape now = was;
            for (const Vec3& p : placesOf(c)) now = nurbs::insertControlPoint(now, p, dirOf(opt(c, "Direction")));
            put(c, c.object(0), now, "points");
            sayPoints(c, was, now);
          }}));
  add(r, with({direction(), OptionSpec::toggle("Several", false)}, {"RemoveControlPoint", {}, "Take out the control point (on a surface the row) nearest a point; the shape changes a little",
          group, Persona::All,
          {obj1("Curve or surface", curveOrSurface), ptOn("Point at or near the control point")},
          [](CommandContext& c) {
            const TopoDS_Shape was = shapeOf(c, 0);
            TopoDS_Shape now = was;
            for (const Vec3& p : placesOf(c)) now = nurbs::removeControlPoint(now, p, dirOf(opt(c, "Direction")));
            put(c, c.object(0), now, "points");
            sayPoints(c, was, now);
            sayMoved(c, was, now);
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
  add(r, {"MoveUVN", {}, "Move control points along the curve's or surface's own directions", group, Persona::All,
          {objs("Curve or surface", curveOrSurface, 1, false), pts("Points at or near the control points", 1),
           num("Distance in U", "0"), num("Distance in V", "0"), num("Distance along the normal", "0")},
          [](CommandContext& c) {
            std::vector<int> which;
            for (auto& p : c.points(1)) which.push_back(nurbs::nearestControlPoint(shapeOf(c, 0), p));
            put(c, c.object(0), nurbs::moveUVN(shapeOf(c, 0), which, c.number(2), c.number(3), c.number(4)), "uvn");
          }});
  add(r, with({OptionSpec::toggle("X", true), OptionSpec::toggle("Y", true), OptionSpec::toggle("Z", true), OptionSpec::list("Axes", {"World", "CPlane"}, "World")}, {"Smooth", {}, "Even out curves, surfaces, meshes and SubD (each control point or vertex moves towards its neighbours)", group, Persona::All,
          {objs("Curves, surfaces, meshes or SubD", [](const Object& o) { return curveOrSurface(o) || o.subd || o.kind() == GeomKind::Mesh; }),
           num("Smoothing factor (0 to 1)", "0.5"), num("Steps", "1")},
          [](CommandContext& c) {
            const double f = std::clamp(c.number(1), -10.0, 10.0);   // outside 0 to 1 exaggerates or overshoots
            const int steps = std::clamp(c.integer(2), 1, 100);
            const bool x = c.a().opt("X") != "No", y = c.a().opt("Y") != "No", z = c.a().opt("Z") != "No";
            // Axes=CPlane: X, Y and Z are the construction plane's, so the shape is turned to lie with it and back.
            const bool turned = c.a().opt("Axes") == "CPlane";
            const Plane cp = c.cplane();
            const Vec3 up = cp.normal();
            auto toLocal = [&](std::vector<Vec3>& v) {
              if (turned)
                for (Vec3& p : v) p = {p.dot(cp.xAxis), p.dot(cp.yAxis), p.dot(up)};
            };
            auto toWorld = [&](std::vector<Vec3>& v) {
              if (turned)
                for (Vec3& p : v) p = cp.xAxis * p.x + cp.yAxis * p.y + up * p.z;
            };
            for (auto id : c.objects(0)) {
              const Object o = *c.doc().get(id);
              if (o.subd) {
                SubD s = o.subd->cage;
                std::vector<std::vector<int>> faces = s.f;
                toLocal(s.v);
                smoothNet(s.v, faces, f, steps, x, y, z);
                toWorld(s.v);
                Object made = o;
                subd::reshape(made, std::move(s));
                c.doc().replace(id, made);
                c.created.push_back(id);
              } else if (const auto m = mesh::of(o.shape)) {
                const auto t = mesh::topologyOf(o.shape);
                std::vector<Vec3> at;
                for (int k : t->first) at.push_back(m->v[std::size_t(k)]);
                std::vector<std::vector<int>> faces;
                for (auto& face : m->f) {
                  faces.emplace_back();
                  for (int k = 0; k < face.size(); ++k) faces.back().push_back(t->at[std::size_t(face[k])]);
                }
                toLocal(at);
                smoothNet(at, faces, f, steps, x, y, z);
                toWorld(at);
                Mesh made = *m;
                for (std::size_t i = 0; i < made.v.size(); ++i) made.v[i] = at[std::size_t(t->at[i])];
                made.n.clear();
                c.doc().replaceShape(id, mesh::toShape(std::move(made)), o.names);
                c.created.push_back(id);
              } else {
                if (turned) {
                  gp_Trsf into;
                  into.SetTransformation(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(up.x, up.y, up.z), gp_Dir(cp.xAxis.x, cp.xAxis.y, cp.xAxis.z)));
                  const TopoDS_Shape local = BRepBuilderAPI_Transform(o.shape, into, true).Shape();
                  put(c, id, BRepBuilderAPI_Transform(nurbs::smooth(local, f, steps, x, y, z), into.Inverted(), true).Shape(), "smooth");
                } else
                  put(c, id, nurbs::smooth(o.shape, f, steps, x, y, z), "smooth");
              }
            }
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
  add(r, with({OptionSpec::toggle("Flip", false, false)},
              {"CrvSeam", {}, "Move the start of closed curves (the shapes stay); Flip turns them the other way", "Curves", Persona::All,
               {objs("Closed curves", isCurve, 1, false), ptOn("New start")},
               [](CommandContext& c) {
                 const ObjectId first = c.object(0);
                 std::vector<ObjectId> ids{first};
                 if (c.doc().selection().count(first))   // several picked beforehand: all of them move
                   for (auto id : c.doc().selectionInOrder())
                     if (auto o = c.doc().get(id); id != first && o && o->kind() == GeomKind::Curve && !o->annotation) ids.push_back(id);
                 int left = 0;
                 for (auto id : ids) try {
                     TopoDS_Shape s = nurbs::moveSeam(c.doc().get(id)->shape, c.point(1));
                     if (c.a().on("Flip")) s = mdl::reverseCurve(s);
                     put(c, id, s, "seam");
                   } catch (const GeometryError&) {   // an open curve among them stays as it is
                     if (id == first) throw;
                     ++left;
                   }
                 if (left) c.print(std::to_string(left) + " open curve(s) stayed as before");
               }}));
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
  add(r, {"GCon", {}, "Report how two curves meet at the ends you click: position, tangency, curvature", "Analyze", Persona::All,
          {edgeOrCurve("First curve (near the end)"), edgeOrCurve("Second curve (near the end)")},
          [](CommandContext& c) {
            const TopoDS_Shape a = c.shapes(0)[0], b = c.shapes(1)[0];
            Vec3 p, q;
            clickedEnds(c, a, b, p, q);
            c.print("The curves meet with " + describe(c.doc(), nurbs::curveContinuity(a, p, b, q)));
          },
          false});
  add(r, with({OptionSpec::toggle("PreserveOtherEnd", true), OptionSpec::toggle("Average", false), OptionSpec::toggle("Join", false), OptionSpec::toggle("Merge", false)}, {"Match", {}, "Change the end of a curve so it carries on from another curve or edge (Join, or Merge into one curve)", "Curves", Persona::All,
          {objs("Curve to change, open (near the end)", isCurve, 1, false), edgeOrCurve("Curve or edge to match (near the end)"),
           choice("Continuity", {"Position", "Tangency", "Curvature"}, "Curvature")},
          [](CommandContext& c) {
            const ObjectId ia = c.object(0), ib = c.object(1);
            if (ia == ib) throw GeometryError("pick two different curves");
            const TopoDS_Shape a = c.shapes(0)[0], b = c.shapes(1)[0];
            const bool average = c.a().on("Average"), merge = c.a().on("Merge"), join = c.a().on("Join") || merge;
            if (isEdgeRef(ib) && (average || join)) throw GeometryError("Average, Join and Merge need two curves, not a surface edge");
            Vec3 p, q;
            clickedEnds(c, a, b, p, q);
            TopoDS_Shape b2 = b;
            const TopoDS_Shape a2 = nurbs::matchCurve(a, p, b, q, matchOf(c.text(2)), c.a().on("PreserveOtherEnd"), average, average ? &b2 : nullptr);
            if (average) nearestEnds(a2, b2, p, q);
            else p = q;
            c.resultMessage = "Matched. " + describe(c.doc(), nurbs::curveContinuity(a2, p, b2, q));
            TopoDS_Shape made = join ? geom::joinCurves({a2, b2}, 1e-4).shape : a2;
            if (merge) {   // one curve without a joint; where the two only touch, a corner stays
              Handle(Geom_BSplineCurve) one = nurbs::wholeCurve(made);
              for (int i = one->LastUKnotIndex() - 1; i > one->FirstUKnotIndex(); --i)
                for (int m = one->Multiplicity(i) - 1; m >= 1; --m)
                  if (!one->RemoveKnot(i, m, c.doc().state().absoluteTolerance)) break;
              made = nurbs::curveShape(one);
            }
            put(c, ia, made, "match");
            if (join) c.doc().remove(ib);
            else if (average) put(c, ib, b2, "match");
          }}));
  add(r, {"EndBulge", {}, "Make a curve leave its end faster or slower, keeping its direction and curvature there", "Curves", Persona::All,
          {objs("Open curve", isCurve, 1, false), ptOn("Point near the end to change"), num("Bulge (1 stays, 2 is twice as strong)", "1.5")},
          [](CommandContext& c) { put(c, c.object(0), nurbs::endBulge(shapeOf(c, 0), c.point(1), c.number(2)), "bulge"); }});
  CommandDef matchSrf = with({OptionSpec::list("PreserveOtherEnd", {"None", "Position", "Tangency", "Curvature"}, "Position"), OptionSpec::toggle("Average", false),
               OptionSpec::toggle("ChainEdges", false), OptionSpec::toggle("ClosestPoints", false),
               OptionSpec::list("Isocurves", {"Automatic", "Preserve", "Perpendicular"}, "Automatic")},
              {"MatchSrf", {}, "Change a surface near an untrimmed edge so it meets another surface's edge, or a chain of edges", group, Persona::All,
          {edgeOnly("Untrimmed edge of the surface to change"), edgeOrCurve("Edge to match"),
           choice("Continuity", {"Position", "Tangency", "Curvature"}, "Tangency")},
          [](CommandContext& c) {
            const ObjectId id = refObject(c.object(0)), other = refObject(c.object(1));
            const EdgePick a = edgePick(c, 0);
            const TopoDS_Shape s = c.doc().get(id)->shape;
            if (!oneSurface(*c.doc().get(id))) throw GeometryError("the surface to change must be a single one; Explode the polysurface first");
            const auto target = edgesFrom(c.doc(), c.object(1), c.a().on("ChainEdges"), id);
            nurbs::MatchOptions o;
            o.continuity = matchOf(c.text(2));
            // "None" still leaves the far edge alone; it only stops adding control points for its tangents.
            o.preserveOtherEnd = matchOf(opt(c, "PreserveOtherEnd"));
            const std::string iso = opt(c, "Isocurves");
            o.isocurves = iso == "Preserve" ? nurbs::Isocurves::Preserve : iso == "Perpendicular" ? nurbs::Isocurves::Perpendicular : nurbs::Isocurves::Automatic;
            o.closestPoints = c.a().on("ClosestPoints"), o.average = c.a().on("Average");
            if (o.average && (other == id || !oneSurface(*c.doc().get(other)))) throw GeometryError("Average changes both surfaces, so each must be a single one of its own");
            const nurbs::Matched m = nurbs::matchSurface(s, a.edge, target, o);
            put(c, id, m.surface, "match");
            if (o.average) put(c, other, m.other, "match");
            c.resultMessage = target[0].face.IsNull() ? "Matched to the curve"
                              : (target.size() > 1 ? "Matched to " + std::to_string(target.size()) + " edges. " : o.average ? "Matched halfway. " : "Matched. ") + describe(c.doc(), m.reached);
          }});
  // While the continuity is asked for, the surface as it would be.
  matchSrf.preview = [](CommandContext& c, CommandPreview& out) {
    if (c.objects(0).empty() || c.objects(1).empty()) return;
    const ObjectId id = refObject(c.object(0)), other = refObject(c.object(1));
    if (!oneSurface(*c.doc().get(id))) return;
    const EdgePick a = edgePick(c, 0);
    nurbs::MatchOptions o;
    o.continuity = matchOf(c.text(2).empty() ? std::string("Tangency") : c.text(2));
    o.preserveOtherEnd = matchOf(opt(c, "PreserveOtherEnd").empty() ? std::string("Position") : opt(c, "PreserveOtherEnd"));
    const std::string iso = opt(c, "Isocurves");
    o.isocurves = iso == "Preserve" ? nurbs::Isocurves::Preserve : iso == "Perpendicular" ? nurbs::Isocurves::Perpendicular : nurbs::Isocurves::Automatic;
    o.closestPoints = c.a().on("ClosestPoints"), o.average = c.a().on("Average");
    if (o.average && (other == id || !oneSurface(*c.doc().get(other)))) return;
    const nurbs::Matched m = nurbs::matchSurface(c.doc().get(id)->shape, a.edge, edgesFrom(c.doc(), c.object(1), c.a().on("ChainEdges"), id), o);
    out.shapes.push_back(m.surface);
    if (o.average) out.shapes.push_back(m.other);
  };
  add(r, std::move(matchSrf));
  {
    CommandDef d{"BlendSrf", {}, "Smooth surface joining two surface edges, with handles for its shape", group, Persona::All,
                 {edgeOrCurve("First edge"), edgeOrCurve("Second edge"), num("Bulge", "1")},
                 [](CommandContext& c) {
                   bool done = false;
                   const BlendStep n = blendNow(c.a(), done);
                   const TopoDS_Shape s = blendOf(c.a(), n.state).surface();
                   c.addResult({s, nameFresh(s, nextTag("blend"))});
                 }};
    d.next = blendNext;
    d.preview = blendPreview;
    add(r, d);
  }
  add(r, with({OptionSpec::toggle("Smooth", true)}, {"MergeSrf", {}, "Make two untrimmed surfaces that share an edge into one surface", group, Persona::All,
          {objs("First surface", hasFaces, 1, false), objs("Second surface", hasFaces, 1, false)},
          [](CommandContext& c) {
            const ObjectId a = c.object(0), b = c.object(1);
            if (a == b) throw GeometryError("pick two different surfaces");
            const TopoDS_Shape first = shapeOf(c, 0), second = shapeOf(c, 1);
            const TopoDS_Shape s = nurbs::mergeSurfaces(first, second, c.a().on("Smooth"), c.doc().state().absoluteTolerance);
            put(c, a, s, "merge");
            c.doc().remove(b);
            c.resultMessage = "Merged: " + pointCount(s);
            if (c.a().on("Smooth")) {   // smoothing the seam can pull the surfaces
              BRep_Builder both;
              TopoDS_Compound was;
              both.MakeCompound(was);
              both.Add(was, first), both.Add(was, second);
              sayMoved(c, was, s);
            }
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
                c.print("The edges meet with " + describe(c.doc(), nurbs::edgeContinuity(e[0], f[0], e[1], f[1])));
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
                std::string line = std::to_string(n) + " joined edge" + (n == 1 ? "" : "s") + ": largest gap " + fmt(worst.distance, 4) + " " + unitName(c.doc().state().units) + ", largest kink " +
                                   fmt(worst.angle, 2) + " degrees, largest curvature step " + fmt(worst.curvature, 4) + " per " + unitName(c.doc().state().units) + ";";
                for (auto& [g, k] : grades) line += " " + std::to_string(k) + " " + g;
                c.print(line);
              }
            },
            false});
  }

  // ---- edges
  add(r, {"Join", {"J"}, "Join curves or surfaces that touch", "General", Persona::All, {objs("Objects to join", notEmpty, 2)},
          [](CommandContext& c) {
            std::vector<ObjectId> curves, surfaces, meshes;
            for (auto id : c.objects(0)) {
              const Object o = *c.doc().get(id);
              if (hasFaces(o)) surfaces.push_back(id);
              else if (isCurve(o)) curves.push_back(id);
              else if (o.kind() == GeomKind::Mesh) meshes.push_back(id);
            }
            // Two SubD objects or more join as SubD, by themselves; a single one joins surfaces as a surface.
            auto soft = [&](ObjectId id) { return c.doc().get(id)->subd != nullptr; };
            if (std::count_if(surfaces.begin(), surfaces.end(), soft) >= 2) {
              std::vector<ObjectId> subds;
              for (auto id : surfaces)
                if (soft(id)) subds.push_back(id);
              std::erase_if(surfaces, soft);
              const bool more = curves.size() >= 2 || surfaces.size() >= 2 || meshes.size() >= 2;
              std::string said;
              try {
                said = joinSubDs(c, subds, 2 * c.doc().state().absoluteTolerance);
              } catch (const GeometryError& e) {
                if (!more) throw;
                said = e.what();
              }
              if (!more) {
                c.resultMessage = said;
                return;
              }
              c.print(said);
            }
            if (meshes.size() >= 2) {
              // Meshes become one object; their vertices stay as they are (Weld joins those).
              std::vector<MeshPtr> parts;
              for (auto id : meshes) parts.push_back(mesh::of(c.doc().get(id)->shape));
              replaceGeometry(c, meshes[0], {mesh::toShape(mesh::joined(parts)), {}});
              c.created.push_back(meshes[0]);
              for (std::size_t i = 1; i < meshes.size(); ++i) c.doc().remove(meshes[i]);
              c.resultMessage = std::to_string(meshes.size()) + " meshes joined into one";
              if (curves.size() < 2 && surfaces.size() < 2) return;
            }
            if (curves.size() < 2 && surfaces.size() < 2) throw GeometryError("pick at least two curves or two surfaces");
            const double tol = c.doc().state().absoluteTolerance;
            std::string error, message;
            if (curves.size() >= 2) {
              std::vector<TopoDS_Shape> s;
              for (auto id : curves) s.push_back(c.doc().get(id)->shape);
              const auto out = piecesOf(geom::joinCurves(s, 2 * tol).shape);
              if (out.size() >= curves.size()) {
                error = "no curve ends are within " + fmt(2 * tol, 4) + " " + unitName(c.doc().state().units) + " of each other, so nothing was joined";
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
          {objs("Surfaces or polysurfaces to join", hasFaces), sized(num("Largest gap to close", "0.1"))},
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
