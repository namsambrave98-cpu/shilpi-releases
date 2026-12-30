// Commands on objects as a whole: more ways to select, names and user text, linetypes, the order
// flat things are drawn in, undo of several steps or of one object, and drawings of sections.
#include "curve_chain.hpp"
#include "nurbs_core.hpp"
#include "xform.hpp"

#include <akriti/annotation.hpp>
#include <akriti/clipping.hpp>
#include <akriti/hatching.hpp>
#include <akriti/layers.hpp>
#include <akriti/sections.hpp>
#include <akriti/surfaces.hpp>
#include <akriti/tessellate.hpp>

#include <BRepClass_FaceClassifier.hxx>
#include <GeomConvert.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_Line.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Face.hxx>

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

namespace ak {

using namespace cmdutil;
using Opt = OptionSpec;
using xf::keyed;
using Next = std::optional<InputSpec>;

namespace {

std::string many(std::size_t n, const std::string& one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }
bool any(const Object& o) { return notEmpty(o) || o.annotation; }

void selectIf(CommandContext& c, const std::function<bool(const Object&)>& f) {
  std::size_t n = 0;
  for (auto id : c.doc().objectIds()) {
    auto o = c.doc().get(id);
    if (!o || !c.doc().isSelectable(*o) || c.doc().selection().count(id) || !f(*o)) continue;
    c.doc().select(id), ++n;
  }
  c.resultMessage = many(n, "object") + " added to the selection";
}

void editEach(CommandContext& c, const std::vector<ObjectId>& ids, const std::function<void(Object&)>& f) {
  for (auto ref : ids) {
    Object o = *c.doc().get(refObject(ref));
    f(o);
    c.doc().replace(o.id, o);
  }
}

std::string lineTypeName(const Document& d, const std::string& typed) {
  if (typed == "ByLayer") return "";
  auto low = [](std::string s) {
    for (auto& ch : s) ch = char(std::tolower((unsigned char)ch));
    return s;
  };
  for (auto* v : {&standardLinetypes(), &d.state().linetypes})
    for (auto& l : *v)
      if (low(l.name) == low(typed)) return l.name;
  throw GeometryError("there is no linetype called " + typed);
}

// ---- drawings of sections: the cut of a clipping plane laid flat on the construction plane.
constexpr const char* kDrawing = "ClippingDrawing";  // on every part: plane id, options, where it lies

struct Drawing {
  ObjectId plane = kNoObject;
  bool hatches = true, behind = true;
  Plane at;                     // where the plane's frame lands
  std::string text() const {
    std::ostringstream s;
    s.precision(17);
    s << plane << ' ' << hatches << ' ' << behind;
    for (auto& v : {at.origin, at.xAxis, at.yAxis}) s << ' ' << v.x << ' ' << v.y << ' ' << v.z;
    return s.str();
  }
  static std::optional<Drawing> read(const Object& o) {
    auto it = o.userText.find(kDrawing);
    if (it == o.userText.end()) return std::nullopt;
    std::istringstream s(it->second);
    Drawing d;
    s >> d.plane >> d.hatches >> d.behind;
    for (auto* v : {&d.at.origin, &d.at.xAxis, &d.at.yAxis}) s >> v->x >> v->y >> v->z;
    return s ? std::optional(d) : std::nullopt;
  }
};

// Draws one; returns how many objects it made.
std::size_t draw(CommandContext& c, const Drawing& w) {
  auto po = c.doc().get(w.plane);
  if (!po || !clip::isClippingPlane(*po)) throw GeometryError("the clipping plane of that drawing is gone");
  const clip::ClipPlane pl = clip::planeOf(*po);
  const Plane from = sections::frameOf(pl);
  const gp_Trsf t = [&] {
    gp_Trsf m;
    m.SetTransformation(occ::Ax3(w.at), occ::Ax3(from));  // the frame's numbers read on `at`
    gp_Trsf n;
    n.SetDisplacement(occ::Ax3(from), occ::Ax3(w.at));
    return n;
  }();
  std::string group = "Drawing " + (po->name.empty() ? "of plane " + std::to_string(w.plane) : po->name);
  for (int n = 2;; ++n) {
    bool used = false;
    for (auto& [id, o] : c.doc().state().objects) used |= std::find(o->groups.begin(), o->groups.end(), group) != o->groups.end();
    if (!used) break;
    group = "Drawing " + (po->name.empty() ? "of plane " + std::to_string(w.plane) : po->name) + " (" + std::to_string(n) + ")";
  }
  std::size_t made = 0;
  auto put = [&](Object o, const Object& src) {
    o.layer = src.layer;
    if (!o.color) o.color = src.color;
    o.userText[kDrawing] = w.text();
    o.groups = {group};
    c.created.push_back(c.doc().add(std::move(o)));
    ++made;
  };
  std::vector<TopoDS_Shape> rest;
  for (auto id : c.doc().objectIds()) {
    auto o = c.doc().get(id);
    if (clip::isClippingPlane(*o) || o->annotation || o->space != 0 || !c.doc().isVisible(*o) || !hasFaces(*o) || !clip::cuts(pl, *o)) continue;
    const SectionStyle* st = c.doc().sectionStyle(*o, po.get());
    TopoDS_Shape region, outline;
    sections::cut(o->shape, from, st && st->fillOpen, region, outline);
    if (!outline.IsNull() && TopExp_Explorer(outline, TopAbs_EDGE).More()) {
      std::vector<TopoDS_Shape> edges;
      for (TopExp_Explorer e(outline, TopAbs_EDGE); e.More(); e.Next()) edges.push_back(e.Current());
      Object l;
      l.shape = geom::transform({outline, {}}, t).shape;
      if (st && st->boundaryColor) l.color = st->boundaryColor;
      l.plot.printWidth = 0.35;
      try {
        l.shape = geom::transform(geom::joinCurves(edges, 1e-3), t).shape;
      } catch (const std::exception&) {
      }
      put(l, *o);
    }
    if (w.hatches && !region.IsNull() && st && !st->hatch.empty()) {
      Plane flat = w.at;
      Object h = hatching::make(c.doc(), geom::transform({region, {}}, t).shape, st->hatch, st->hatchScale * c.doc().state().hatchScale, st->hatchAngle, w.at.origin, flat);
      if (st->hatchColor) h.color = st->hatchColor;
      put(h, *o);
    }
    if (w.behind) {
      const TopoDS_Shape s = sections::clipped(o->shape, {pl});
      if (!s.IsNull() && TopExp_Explorer(s, TopAbs_FACE).More()) rest.push_back(s);
    }
  }
  if (!rest.empty()) {
    // What is left behind the plane, seen square to it.
    const auto seen = geom::make2D(rest, -from.normal(), from.yAxis);
    if (!seen.visible.IsNull() && TopExp_Explorer(seen.visible, TopAbs_EDGE).More()) {
      gp_Trsf n;  // the result lies on world XY, its middle anywhere: the frame's origin goes to `at`
      Plane drawn;
      drawn.origin = {from.origin.dot(from.xAxis), from.origin.dot(from.yAxis), 0};
      n.SetDisplacement(occ::Ax3(drawn), occ::Ax3(w.at));
      Object b;
      b.shape = geom::transform({seen.visible, {}}, n).shape;
      Object like;
      like.layer = c.doc().state().currentLayer;
      b.plot.printWidth = 0.13;
      put(b, like);
    }
  }
  return made;
}
// The drawings among some objects (or all there are), with their parts.
std::map<std::string, std::vector<ObjectId>> drawings(const Document& d, const std::vector<ObjectId>& of) {
  std::set<std::string> want;
  for (auto id : of)
    if (auto o = d.get(refObject(id)); o && o->userText.count(kDrawing)) want.insert(o->userText.at(kDrawing));
  std::map<std::string, std::vector<ObjectId>> out;
  for (auto& [id, o] : d.state().objects)
    if (auto it = o->userText.find(kDrawing); it != o->userText.end() && (of.empty() || want.count(it->second))) out[it->second].push_back(id);
  return out;
}
bool isDrawing(const Object& o) { return o.userText.count(kDrawing) > 0; }
bool isClip(const Object& o) { return clip::isClippingPlane(o); }

}  // namespace

void registerObjectCommands(CommandRegistry& r) {
  auto sel = [&](const std::string& name, const std::string& help, std::vector<InputSpec> in, CommandFn run) {
    add(r, {name, {}, help, "Select", Persona::All, std::move(in), std::move(run), false});
  };
  sel("SelClippingPlane", "Select every clipping plane", {}, [](CommandContext& c) { selectIf(c, isClip); });
  sel("SelObjectsWithHistory", "Select objects that follow the ones they were made from", {}, [](CommandContext& c) { selectIf(c, [](const Object& o) { return o.history.has_value(); }); });
  sel("SelLinetype", "Select objects drawn with a linetype", {text("Linetype")}, [](CommandContext& c) {
    const std::string n = lineTypeName(c.doc(), c.text(0));
    selectIf(c, [&](const Object& o) { return c.doc().linetypeOf(o).name == n; });
  });
  sel("SelLayerNumber", "Select objects on a layer by its place in the list", {num("Number of the layer (the first is 0)", "0")}, [](CommandContext& c) {
    const auto rows = layers::tree(c.doc(), true);
    const int n = c.integer(0);
    if (n < 0 || n >= int(rows.size())) throw GeometryError("the layers run from 0 to " + std::to_string(int(rows.size()) - 1));
    const LayerId l = rows[std::size_t(n)].id;
    selectIf(c, [l](const Object& o) { return o.layer == l; });
  });
  sel("SelValue", "Select objects that have a user text value (wildcards allowed)", {text("Value (wildcards * and ?)")}, [](CommandContext& c) {
    const std::string v = c.text(0);
    selectIf(c, [&](const Object& o) {
      for (auto& [k, t] : o.userText)
        if (layers::matches(t, v)) return true;
      return false;
    });
  });
  sel("SelFontUse", "Select dimensions and text that use a font", {text("Font")}, [](CommandContext& c) {
    const std::string f = c.text(0);
    selectIf(c, [&](const Object& o) { return o.annotation && layers::matches(annotation::value(*o.annotation, "Font"), f); });
  });
  sel("SelVolumePipe", "Select objects inside a pipe round a curve, or touching it", {obj1("Curve", isCurve), num("Radius"), choice("Select", {"Inside", "Crossing", "Outside", "InvertInside"}, "Inside")}, [](CommandContext& c) {
    const TopoDS_Shape rail = shapeOfRef(c.doc(), c.object(0));
    const ObjectId self = refObject(c.object(0));
    const double rad = c.number(1);
    const std::string how = c.text(2);
    selectIf(c, [&](const Object& o) {
      if (o.id == self || o.kind() == GeomKind::Empty) return false;
      const bool touches = geom::distance(o.shape, rail) <= rad + 1e-9;
      if (how == "Crossing") return touches;
      if (how == "Outside") return !touches;
      const bool other = how == "InvertInside";   // everything that is not wholly inside
      if (!touches) return other;
      const DisplayMesh m = tessellate(o.shape);
      for (std::size_t i = 0; i + 2 < m.positions.size(); i += 3)
        if (geom::distance(geom::point(m.origin + Vec3{m.positions[i], m.positions[i + 1], m.positions[i + 2]}).shape, rail) > rad + 1e-6) return other;
      for (auto& l : m.edgePolylines)
        for (auto& p : l)
          if (geom::distance(geom::point(p).shape, rail) > rad + 1e-6) return other;
      return !other;
    });
  });

  // ---- names, text and linetypes
  add(r, {"SetObjectName", {}, "Give objects a name", "General", Persona::All, {objs("Objects", any), text("Name (- takes it off)")}, [](CommandContext& c) {
            const std::string n = c.text(1) == "-" ? "" : c.text(1);
            editEach(c, c.objects(0), [&](Object& o) { o.name = n; });
          }});
  {
    CommandDef d{"GetUserText", {}, "Say the user text of objects", "General", Persona::All, {objs("Objects", any), text("Key (Enter for every one)", "*")}, [](CommandContext& c) {
                   std::size_t n = 0;
                   for (auto id : c.objects(0)) {
                     auto o = c.doc().get(refObject(id));
                     for (auto& [k, v] : o->userText)
                       if (layers::matches(k, c.text(1))) c.print((o->name.empty() ? "Object " + std::to_string(o->id) : o->name) + ": " + k + " = " + v), ++n;
                   }
                   c.resultMessage = n ? many(n, "value") : "No user text there";
                 }};
    d.modifiesDocument = false;
    add(r, d);
  }
  add(r, {"SetLayerLinetype", {}, "Set the linetype of the layers objects are on", "Drafting", Persona::All, {objs("Objects on the layers to change", any), text("Linetype", "Continuous")}, [](CommandContext& c) {
            const std::string n = lineTypeName(c.doc(), c.text(1));
            std::set<LayerId> ls;
            for (auto id : c.objects(0)) ls.insert(c.doc().get(refObject(id))->layer);
            layers::edit(c.doc(), "Layer linetype", {ls.begin(), ls.end()}, [&](Layer& l) { l.linetype = n.empty() ? kContinuous : n; });
            c.resultMessage = many(ls.size(), "layer") + " changed";
          }});
  add(r, {"SetCustomLinetype", {}, "Give objects a dash pattern of their own: dash, gap, dash, gap in mm", "Drafting", Persona::All, {objs("Objects", any), text("Pattern, such as 5,2,0,2 (0 is a dot)")}, [](CommandContext& c) {
            std::vector<double> v;
            std::istringstream s(c.text(1));
            for (std::string t; std::getline(s, t, ',');) {
              char* e = nullptr;
              const double x = std::strtod(t.c_str(), &e);
              if (e == t.c_str() || x < 0) throw GeometryError("type lengths with commas between them, such as 5,2,0,2");
              v.push_back(x);
            }
            if (v.size() < 2 || v.size() % 2) throw GeometryError("a pattern needs a gap after every dash");
            if (v.size() > 8) throw GeometryError("a pattern has at most four dashes");
            std::string name;
            for (auto& l : c.doc().state().linetypes)
              if (l.dashes == v) name = l.name;
            if (name.empty()) {
              name = "Custom " + c.text(1);
              for (auto& ch : name)
                if (ch == ',') ch = ' ';
              c.doc().editState("Linetype", [&](Document::State& st) { st.linetypes.push_back({name, v}); });
            }
            editEach(c, c.objects(0), [&](Object& o) { o.plot.linetype = name; });
          }});

  // ---- the order flat things are drawn in
  auto order = [&](const std::string& name, const std::string& help, int how) {
    add(r, {name, {}, help, "Drafting", Persona::All, {objs("Curves, hatches, text or dimensions", [](const Object& o) { return o.annotation || (any(o) && !cuttable(o)) || hatching::isHatch(o); })}, [how](CommandContext& c) {
              std::set<ObjectId> ids;
              for (auto id : c.objects(0)) ids.insert(refObject(id));
              int lo = 0, hi = 0;
              std::vector<int> others;
              for (auto& [id, o] : c.doc().state().objects)
                if (!ids.count(id)) lo = std::min(lo, o->plot.drawOrder), hi = std::max(hi, o->plot.drawOrder);
              editEach(c, {ids.begin(), ids.end()}, [&](Object& o) {
                int& n = o.plot.drawOrder;
                n = how == 2 ? hi + 1 : how == 1 ? n + 1 : how == -1 ? n - 1 : how == -2 ? lo - 1 : 0;
              });
            }});
  };
  order("BringToFront", "Draw flat objects over all others", 2);
  order("BringForward", "Draw flat objects one step further to the front", 1);
  order("SendBackward", "Draw flat objects one step further to the back", -1);
  order("SendToBack", "Draw flat objects under all others", -2);
  order("ClearDrawOrder", "Draw objects in their ordinary order again", 0);

  // ---- undo
  auto steps = [&](const std::string& name, const std::string& help, bool back) {
    CommandDef d{name, {}, help, "General", Persona::All, {num("How many steps", "2")}, [back](CommandContext& c) {
                   int n = 0;
                   while (n < c.integer(0) && (back ? c.doc().undo() : c.doc().redo())) ++n;
                   c.resultMessage = n ? (back ? "Undid " : "Redid ") + many(std::size_t(n), "step") : back ? "Nothing to undo" : "Nothing to redo";
                 }};
    d.modifiesDocument = false;
    add(r, d);
  };
  steps("UndoMultiple", "Undo several changes at once", true);
  steps("RedoMultiple", "Redo several undone changes at once", false);
  add(r, {"UndoSelected", {}, "Take the last change of the picked objects back and leave everything else", "General", Persona::All, {objs("Objects to take back", any)}, [](CommandContext& c) {
            std::set<ObjectId> ids;
            for (auto id : c.objects(0)) ids.insert(refObject(id));
            const std::size_t n = c.doc().undoObjects(ids);
            if (!n) throw GeometryError("those objects have not changed since they were made");
            c.resultMessage = many(n, "object") + " taken back";
          }});

  // ---- layers one at a time
  {
    CommandDef d{"LayerBook", {}, "Leaf through the layers, showing one at a time", "General", Persona::All, {choice("Page", {"Next", "Previous", "First", "Last", "All"}, "Next")}, [](CommandContext& c) {
                   std::vector<LayerId> l;
                   for (auto& row : layers::tree(c.doc(), true)) l.push_back(row.id);
                   const std::string w = c.text(0);
                   if (w == "All") {
                     layers::allOn(c.doc());
                     c.resultMessage = "Every layer is on";
                     return;
                   }
                   int now = -1, on = 0;
                   for (std::size_t i = 0; i < l.size(); ++i)
                     if (c.doc().layer(l[i])->visible && l[i] == c.doc().state().currentLayer) now = int(i);
                   for (auto id : l) on += c.doc().layer(id)->visible;
                   const int n = int(l.size());
                   int to = w == "First" ? 0 : w == "Last" ? n - 1 : w == "Next" ? now + 1 : now - 1;
                   if (on > 1 + int(c.doc().sublayers(c.doc().state().currentLayer).size()) && w == "Next") to = 0;  // the book is opened
                   to = (to % n + n) % n;
                   c.doc().setCurrentLayer(l[std::size_t(to)]);
                   layers::oneLayerOn(c.doc(), l[std::size_t(to)]);
                   c.resultMessage = "Layer " + c.doc().layerPath(l[std::size_t(to)]) + ", " + std::to_string(to + 1) + " of " + std::to_string(n);
                 }};
    add(r, d);
  }

  // ---- one piece of a joined curve
  {
    InputSpec piece = objs("Piece of a polyline or joined curve", isCurve, 1, false);
    piece.acceptEdges = piece.acceptSegments = true, piece.fresh = true;
    piece.options = {OptionSpec::toggle("Copy", false, false)};
    add(r, {"MoveCrv", {}, "Move one piece of a polyline or joined curve; its neighbours follow", "Curves", Persona::All, {piece, pt("Point to move from"), pt("Point to move to")}, [](CommandContext& c) {
              const ObjectId ref = c.object(0), id = refObject(ref);
              Chain k(c.doc().get(id)->shape);
              const Vec3 by = c.point(2) - c.point(1);
              std::size_t i = 0;
              const Vec3 at = isEdgeRef(ref) ? Chain(shapeOfRef(c.doc(), ref)).point(0.5) : c.point(1);
              i = std::min(std::size_t(std::max(0.0, k.nearest(at))), k.segs.size() - 1);
              const bool ring = k.closed();
              const std::size_t n = k.segs.size();
              gp_Trsf t;
              t.SetTranslation(occ::V(by));
              // A neighbour keeps its far end and bends evenly towards the moved one.
              auto follow = [&](std::size_t j, bool endMoves) {
                Chain one;
                one.segs = {k.segs[j]};
                const Vec3 a = one.point(0), b = one.point(1);
                if (!Handle(Geom_Line)::DownCast(k.segs[j].c).IsNull()) {
                  k.segs[j] = Chain(endMoves ? geom::line(a, b + by).shape : geom::line(a + by, b).shape).segs[0];
                  return;
                }
                Handle(Geom_BSplineCurve) s = nurbs::wholeCurve(one.shape());
                double all = 0;
                std::vector<double> run{0};
                for (int p = 2; p <= s->NbPoles(); ++p) run.push_back(all += s->Pole(p).Distance(s->Pole(p - 1)));
                const bool same = (occ::toVec(s->Pole(1)) - a).length() < 1e-6;
                for (int p = 1; p <= s->NbPoles(); ++p) {
                  const double f = run[std::size_t(p - 1)] / all, w = same == endMoves ? f : 1 - f;
                  s->SetPole(p, s->Pole(p).Translated(occ::V(by * w)));
                }
                Chain m(nurbs::curveShape(s));
                if (!same) m.reverse();
                k.segs[j] = m.segs[0];
              };
              if (n == 2 && ring) throw GeometryError("a closed curve of two pieces has no room to move one of them");
              if (n > 1 && (i > 0 || ring)) follow((i + n - 1) % n, true);
              if (n > 1 && (i + 1 < n || ring)) follow((i + 1) % n, false);
              k.segs[i].c = Handle(Geom_Curve)::DownCast(k.segs[i].c->Transformed(t));
              if (c.a().on("Copy")) {   // the curve with its piece moved, beside the one it was
                Object o = *c.doc().get(id);
                o.id = kNoObject, o.shape = k.shape(), o.names = nameFresh(o.shape, nextTag("movecrv")), o.history.reset();
                c.created.push_back(c.doc().add(std::move(o)));
                return;
              }
              c.doc().replaceShape(id, k.shape(), {});
              c.created.push_back(id);
            }});
  }
  add(r, {"ExtendCrvOnSrf", {}, "Make a curve on a surface longer, to the surface's edges", "Curves", Persona::Model, {obj1("Curve on the surface", isCurve), obj1("Surface", [](const Object& o) { return o.kind() == GeomKind::Surface; }), choice("Ends", {"Both", "Start", "End"}, "Both")}, [](CommandContext& c) {
            Chain k(shapeOfRef(c.doc(), c.object(0)));
            if (k.closed()) throw GeometryError("a closed curve has no end to extend");
            Handle(Geom_BSplineSurface) s;
            const TopoDS_Face f = nurbs::faceNurbs(shapeOfRef(c.doc(), c.object(1)), s);
            double u0, u1, v0, v1;
            s->Bounds(u0, u1, v0, v1);
            auto inside = [&](const gp_Pnt2d& p) {
              if (p.X() < u0 - 1e-12 || p.X() > u1 + 1e-12 || p.Y() < v0 - 1e-12 || p.Y() > v1 + 1e-12) return false;
              return BRepClass_FaceClassifier(f, p, 1e-9).State() != TopAbs_OUT;
            };
            for (bool atEnd : {false, true}) {
              if (c.text(2) != "Both" && (c.text(2) == "End") != atEnd) continue;
              const double e = atEnd ? k.end() : 0;
              gp_Pnt2d p = nurbs::nearestParameters(s, occ::P(k.point(e)));
              Vec3 dir = k.tangent(e, atEnd) * (atEnd ? 1.0 : -1.0);
              if (s->Value(p.X(), p.Y()).Distance(occ::P(k.point(e))) > 0.1) throw GeometryError("the curve does not lie on that surface");
              const double step = std::max(geom::boundingBox(f).diagonal() / 300, 1e-4);
              std::vector<Vec3> path{k.point(e)};
              for (int n = 0; n < 2000; ++n) {
                // Straight ahead along the surface: a step in the tangent plane, then on without turning.
                gp_Pnt q;
                gp_Vec du, dv;
                s->D1(p.X(), p.Y(), q, du, dv);
                const Vec3 x = occ::toVec(du), y = occ::toVec(dv), m = x.cross(y).normalized();
                dir = (dir - m * dir.dot(m)).normalized();
                const double E = x.dot(x), F = x.dot(y), G = y.dot(y), D = E * G - F * F;
                if (D < 1e-18) break;
                const double su = step * (dir.dot(x) * G - dir.dot(y) * F) / D, sv = step * (dir.dot(y) * E - dir.dot(x) * F) / D;
                gp_Pnt2d to(p.X() + su, p.Y() + sv);
                if (!inside(to)) {
                  double lo = 0, hi = 1;
                  for (int b = 0; b < 40; ++b) (inside(gp_Pnt2d(p.X() + su * (lo + hi) / 2, p.Y() + sv * (lo + hi) / 2)) ? lo : hi) = (lo + hi) / 2;
                  if (lo * step > 1e-6) path.push_back(occ::toVec(s->Value(p.X() + su * lo, p.Y() + sv * lo)));
                  break;
                }
                p = to;
                path.push_back(occ::toVec(s->Value(p.X(), p.Y())));
              }
              if (path.size() < 2 || (path.back() - path.front()).length() < 1e-5) continue;
              Chain more(path.size() == 2 ? geom::line(path[0], path[1]).shape : geom::interpCurve(path).shape);
              if (atEnd) k.append(more);
              else {
                more.reverse();
                more.append(k);
                k = more;
              }
            }
            c.doc().replaceShape(refObject(c.object(0)), k.shape(), {});
            c.created.push_back(refObject(c.object(0)));
          }});

  // ---- what clipping planes cut
  auto extract = [&](const std::string& name, const std::string& help, bool slices) {
    add(r, {name, {}, help, "View", Persona::Model, {objs("Clipping planes", isClip), objs("Objects they cut (Enter for all)", cuttable, 0)}, [slices](CommandContext& c) {
              std::set<ObjectId> only;
              for (auto id : c.objects(1)) only.insert(refObject(id));
              for (auto pid : c.objects(0)) {
                auto po = c.doc().get(refObject(pid));
                const auto pl = clip::planeOf(*po);
                const Plane f = sections::frameOf(pl);
                for (auto id : c.doc().objectIds()) {
                  auto o = c.doc().get(id);
                  if (isClip(*o) || o->annotation || o->space != 0 || !c.doc().isVisible(*o) || !cuttable(*o) || !clip::cuts(pl, *o) || (!only.empty() && !only.count(id))) continue;
                  TopoDS_Shape region, outline;
                  try {
                    sections::cut(o->shape, f, false, region, outline);
                  } catch (const std::exception&) {
                    continue;
                  }
                  auto like = [&](const TopoDS_Shape& s) {
                    Object n;
                    n.shape = s, n.layer = o->layer, n.color = o->color, n.names = nameFresh(s, nextTag("slice"));
                    c.created.push_back(c.doc().add(n));
                  };
                  if (slices) {
                    if (!region.IsNull())
                      for (TopExp_Explorer x(region, TopAbs_FACE); x.More(); x.Next()) like(x.Current());
                    continue;
                  }
                  if (!outline.IsNull() && TopExp_Explorer(outline, TopAbs_EDGE).More()) {
                    std::vector<TopoDS_Shape> edges;
                    for (TopExp_Explorer e(outline, TopAbs_EDGE); e.More(); e.Next()) edges.push_back(e.Current());
                    TopoDS_Shape s = outline;
                    try {
                      s = geom::joinCurves(edges, 1e-3).shape;
                    } catch (const std::exception&) {
                    }
                    like(s);
                  }
                  if (const SectionStyle* st = c.doc().sectionStyle(*o, po.get()); st && !st->hatch.empty() && !region.IsNull()) {
                    Object h = hatching::make(c.doc(), region, st->hatch, st->hatchScale * c.doc().state().hatchScale, st->hatchAngle, f.origin, f);
                    h.layer = o->layer, h.color = st->hatchColor ? st->hatchColor : o->color;
                    c.created.push_back(c.doc().add(h));
                  }
                }
              }
              c.resultMessage = c.created.empty() ? "The clipping planes cut nothing" : many(c.created.size(), "object") + " made";
            }});
  };
  extract("ExtractClippingSections", "Curves and hatches where clipping planes cut objects", false);
  extract("ExtractClippingSlices", "Surfaces where clipping planes cut solids", true);
  const Opt hatches = Opt::toggle("Hatches", true), behind = Opt::toggle("ShowBehind", true);
  {
    CommandDef d;
    d.name = "ClippingDrawings", d.group = "Drafting", d.help = "Drawings of what clipping planes cut, laid flat; UpdateClippingDrawings draws them again";
    d.inputs = {objs("Clipping planes", isClip), pt("Where the drawing goes")};
    d.next = [=](const Answers& a) -> Next {
      if (!a.has("planes")) return keyed(objs("Clipping planes", isClip), "planes", {hatches, behind});
      if (!a.has("at")) return keyed(pt("Where the first drawing goes"), "at", {hatches, behind});
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      Vec3 at = a.point("at");
      std::size_t n = 0;
      for (auto id : a.objects("planes")) {
        Drawing w;
        w.plane = refObject(id), w.hatches = a.on("Hatches"), w.behind = a.on("ShowBehind"), w.at = c.cplane();
        w.at.origin = at;
        const std::size_t first = c.created.size();
        n += draw(c, w);
        BBox b;
        for (std::size_t i = first; i < c.created.size(); ++i) b.add(geom::boundingBox(c.doc().get(c.created[i])->shape));
        if (b.valid()) at = at + c.cplane().xAxis * (b.diagonal() * 1.2);  // the next one beside it
      }
      if (!n) throw GeometryError("the clipping planes cut nothing");
      c.resultMessage = many(a.objects("planes").size(), "drawing") + " made";
    };
    add(r, d);
  }
  auto redraw = [](CommandContext& c, const std::vector<ObjectId>& of, const std::function<void(Drawing&)>& edit) {
    std::size_t n = 0;
    for (auto& [key, parts] : drawings(c.doc(), of)) {
      auto w = Drawing::read(*c.doc().get(parts[0]));
      if (!w) continue;
      if (!c.doc().get(w->plane)) {
        c.print("The clipping plane of one drawing is gone; the drawing stays as it is");
        continue;
      }
      edit(*w);
      for (auto id : parts) c.doc().remove(id);
      draw(c, *w), ++n;
    }
    c.resultMessage = n ? many(n, "drawing") + " drawn again" : "There are no clipping drawings";
  };
  add(r, {"UpdateClippingDrawings", {}, "Draw the clipping drawings again after the model changed", "Drafting", Persona::Model, {}, [redraw](CommandContext& c) { redraw(c, {}, [](Drawing&) {}); }});
  add(r, {"EditClippingDrawings", {}, "Change what clipping drawings show", "Drafting", Persona::Model, {objs("Clipping drawings", isDrawing), choice("Hatches", {"Yes", "No"}, "Yes"), choice("Show what lies behind", {"Yes", "No"}, "Yes")}, [redraw](CommandContext& c) {
            redraw(c, c.objects(0), [&](Drawing& w) { w.hatches = c.text(1) == "Yes", w.behind = c.text(2) == "Yes"; });
          }});
}

}  // namespace ak
