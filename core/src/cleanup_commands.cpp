// Properties and layers (MatchProperties, MatchLayer, CopyToLayer, OneLayerOn ...),
// curve clean-up (SimplifyCrv, Fair, RebuildCrvNonUniform, ReducePolyline,
// MakeUniform, ConvertToBeziers, OffsetMultiple) and flat curve booleans
// (PlanarUnion, PlanarDifference, PlanarIntersection).
#include <optional>
#include <algorithm>
#include <akriti/commands.hpp>
#include <akriti/layers.hpp>
#include <akriti/modelling.hpp>

#include "command_helpers.hpp"
#include "xform.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Tool.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GCPnts_QuasiUniformDeflection.hxx>
#include <GeomAPI_PointsToBSpline.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <GeomConvert.hxx>
#include <GeomConvert_ApproxCurve.hxx>
#include <GeomConvert_BSplineCurveToBezierCurve.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BezierCurve.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <GC_MakeSegment.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_Array1OfPnt2d.hxx>
#include <TopTools_ListOfShape.hxx>

#include <algorithm>
#include <cmath>
#include <functional>

#include <BRepAdaptor_CompCurve.hxx>

namespace ak {

using namespace cmdutil;

namespace {

NamedShape freshC(const TopoDS_Shape& s, const char* tag) { return {s, nameFresh(s, nextTag(tag))}; }

std::vector<TopoDS_Edge> edgesInOrder(const TopoDS_Shape& s) {
  std::vector<TopoDS_Edge> out;
  if (s.ShapeType() == TopAbs_WIRE) {
    for (BRepTools_WireExplorer x(TopoDS::Wire(s)); x.More(); x.Next()) out.push_back(x.Current());
  } else {
    for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) out.push_back(TopoDS::Edge(e.Current()));
  }
  return out;
}

// Joins each run of lines that carry straight on, and of arcs of one circle, into a single piece. Returns how many went.
int mergeNeighbours(std::vector<TopoDS_Edge>& edges, double tolerance) {
  auto along = [](const TopoDS_Edge& e) {   // points in the direction of travel
    BRepAdaptor_Curve c(e);
    std::vector<Vec3> p;
    for (int i = 0; i <= 32; ++i) p.push_back(occ::toVec(c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * i / 32)));
    if (e.Orientation() == TopAbs_REVERSED) std::reverse(p.begin(), p.end());
    return p;
  };
  auto one = [&](const TopoDS_Edge& a, const TopoDS_Edge& b) -> std::optional<TopoDS_Edge> {
    const GeomAbs_CurveType kind = BRepAdaptor_Curve(a).GetType();
    if (kind != BRepAdaptor_Curve(b).GetType() || (kind != GeomAbs_Line && kind != GeomAbs_Circle)) return std::nullopt;
    const std::vector<Vec3> first = along(a), second = along(b);
    const Vec3 from = first.front(), joint = first.back(), to = second.back();
    if ((joint - second.front()).length() > tolerance || (to - from).length() <= tolerance) return std::nullopt;
    std::vector<Vec3> all = first;
    all.insert(all.end(), second.begin(), second.end());
    if (kind == GeomAbs_Line) {
      const Vec3 way = (to - from).normalized();
      if ((joint - from).dot(way) <= 0 || (to - joint).dot(way) <= 0) return std::nullopt;   // doubles back
      for (const Vec3& p : all)
        if ((p - from - way * (p - from).dot(way)).length() > tolerance) return std::nullopt;
      return BRepBuilderAPI_MakeEdge(occ::P(from), occ::P(to)).Edge();
    }
    GC_MakeArcOfCircle arc(occ::P(from), occ::P(joint), occ::P(to));
    if (!arc.IsDone()) return std::nullopt;
    const TopoDS_Edge made = BRepBuilderAPI_MakeEdge(Handle(Geom_TrimmedCurve)(arc.Value())).Edge();
    const TopoDS_Shape as = made;
    for (const Vec3& p : all)
      if ((geom::closestPoint(as, p) - p).length() > tolerance) return std::nullopt;
    return made;
  };
  int gone = 0;
  std::vector<TopoDS_Edge> out;
  for (const TopoDS_Edge& e : edges) {
    if (!out.empty())
      if (const auto both = one(out.back(), e)) {
        out.back() = *both, ++gone;
        continue;
      }
    out.push_back(e);
  }
  edges = std::move(out);
  return gone;
}

TopoDS_Shape joinEdges(const std::vector<TopoDS_Edge>& es) {
  if (es.size() == 1) return es.front();
  BRepBuilderAPI_MakeWire mk;
  for (auto& e : es) mk.Add(e);
  if (!mk.IsDone()) throw GeometryError("the curve's pieces no longer join");
  return mk.Wire();
}

std::vector<Vec3> sampleEdge(const TopoDS_Edge& e, int n) {
  BRepAdaptor_Curve c(e);
  std::vector<Vec3> p;
  double f = c.FirstParameter(), l = c.LastParameter();
  for (int i = 0; i <= n; ++i) p.push_back(occ::toVec(c.Value(f + (l - f) * i / n)));
  if (e.Orientation() == TopAbs_REVERSED) std::reverse(p.begin(), p.end());
  return p;
}

double lineDev(const std::vector<Vec3>& p) {
  Vec3 a = p.front(), b = p.back(), d = b - a;
  double L = d.length(), m = 0;
  if (L < 1e-12) return 1e300;
  d = d / L;
  for (auto& q : p) m = std::max(m, ((q - a) - d * (q - a).dot(d)).length());
  return m;
}

// Circle through three points (centre and radius); false if they are in a line.
bool circle3(const Vec3& a, const Vec3& b, const Vec3& c, Vec3& ctr, double& r) {
  Vec3 ab = b - a, ac = c - a, n = ab.cross(ac);
  double n2 = n.dot(n);
  if (n2 < 1e-20) return false;
  ctr = a + (n.cross(ab) * ac.dot(ac) + ac.cross(n) * ab.dot(ab)) / (2 * n2);
  r = (ctr - a).length();
  return true;
}

Handle(Geom_BSplineCurve) bsplineOf(const TopoDS_Shape& s, double tol = 1e-6) {
  auto es = edgesInOrder(s);
  if (es.empty()) throw GeometryError("pick a curve");
  if (es.size() == 1) {
    double f, l;
    Handle(Geom_Curve) c = BRep_Tool::Curve(es[0], f, l);
    Handle(Geom_BSplineCurve) b = GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(c, f, l));
    if (es[0].Orientation() == TopAbs_REVERSED) b->Reverse();
    return b;
  }
  Handle(BRepAdaptor_CompCurve) hc = new BRepAdaptor_CompCurve(TopoDS::Wire(joinEdges(es)));
  GeomConvert_ApproxCurve ap(hc, tol, GeomAbs_C0, 1000, 5);
  if (!ap.HasResult()) throw GeometryError("could not join the curve's pieces into one");
  return ap.Curve();
}

TopoDS_Shape planarRegion(const TopoDS_Shape& closedCurve) { return geom::planarSurface({closedCurve}).shape; }

std::vector<TopoDS_Shape> outlinesOf(const TopoDS_Shape& faces) {
  ShapeUpgrade_UnifySameDomain u(faces, true, true, false);
  u.Build();
  std::vector<TopoDS_Shape> out;
  for (TopExp_Explorer f(u.Shape(), TopAbs_FACE); f.More(); f.Next())
    for (TopExp_Explorer w(f.Current(), TopAbs_WIRE); w.More(); w.Next()) {
      TopoDS_Wire wire = TopoDS::Wire(w.Current());
      wire.Orientation(TopAbs_FORWARD);
      out.push_back(wire);
    }
  return out;
}

}  // namespace

void registerCleanupCommands(CommandRegistry& r) {
  // ---------------------------------------------------------------- properties and layers
  {
    InputSpec from = obj1("Object to match");
    for (const char* what : {"Layer", "Color", "Print", "Display", "Material", "Mapping", "Hatch"})
      from.options.push_back(OptionSpec::toggle(what, true));
    add(r, {"MatchProperties", {}, "Give objects the layer, colour, line style, material, mapping and hatch of another object; "
            "switch off what is not to be copied", "General", Persona::All,
            {objs("Objects to change"), from, choice("Name too", {"No", "Yes"}, "No"), choice("User text too", {"No", "Yes"}, "No")},
            [](CommandContext& c) {
              auto src = c.doc().get(c.object(1));
              auto copy = [&](const char* what) { return c.a().opt(what) != "No"; };
              for (auto id : c.objects(0)) {
                if (id == src->id) continue;
                Object o = *c.doc().get(id);
                if (copy("Layer")) o.layer = src->layer;
                if (copy("Color")) o.color = src->color;
                if (copy("Print")) {
                  o.plot = src->plot;
                  if (src->drafting) {
                    DraftingComponent d = o.drafting.value_or(DraftingComponent{});
                    d.linetype = src->drafting->linetype;
                    d.lineweight = src->drafting->lineweight;
                    o.drafting = d;
                  }
                }
                if (copy("Display")) o.isocurves = src->isocurves, o.displayQuality = src->displayQuality, o.castsShadows = src->castsShadows, o.receivesShadows = src->receivesShadows;
                if (copy("Material")) o.material = src->material, o.faceMaterials.clear();
                if (copy("Mapping") && src->mapping) o.mapping = src->mapping;
                if (copy("Hatch") && src->drafting && !src->drafting->hatch.empty()) {
                  DraftingComponent d = o.drafting.value_or(DraftingComponent{});
                  d.hatch = src->drafting->hatch, d.fill = src->drafting->fill;
                  o.drafting = d;
                }
                if (c.text(2) == "Yes") o.name = src->name;
                if (c.text(3) == "Yes") o.userText = src->userText;
                c.doc().replace(id, o);
                c.created.push_back(id);
              }
            }});
  }
  add(r, {"MatchLayer", {}, "Move objects to the layer of another object", "General", Persona::All,
          {objs("Objects to move"), obj1("Object on the layer to use")},
          [](CommandContext& c) {
            LayerId l = c.doc().get(c.object(1))->layer;
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(id);
              o.layer = l;
              c.doc().replace(id, o);
              c.created.push_back(id);
            }
          }});
  add(r, {"ChangeToCurrentLayer", {}, "Move objects to the current layer", "General", Persona::All, {objs("Objects")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(id);
              o.layer = c.doc().state().currentLayer;
              c.doc().replace(id, o);
              c.created.push_back(id);
            }
          }});
  CommandDef copyTo{"CopyToLayer", {}, "Copy objects onto another layer, named (made if needed) or that of another object (FromObject)",
                    "General", Persona::All, {objs("Objects to copy"), text("Layer name")},
          [](CommandContext& c) {
            const Answers a = c.a();
            LayerId lid;
            if (a.on("FromObject"))
              lid = c.doc().get(refObject(a.object("like")))->layer;
            else {
              const std::string wanted = a.text("layer");
              auto* l = c.doc().layerByName(wanted);
              lid = l ? l->id : c.doc().addLayer(wanted, Color{30, 110, 200, 255});
              if (!l) c.resultMessage = "There was no layer called " + wanted + ", so a new one was made (Undo takes it back)";
            }
            xf::Regroup regroup(c.doc());   // the copies are grouped among themselves
            for (auto id : a.objects("objs")) {
              Object o = *c.doc().get(id);
              o.id = kNoObject;
              o.layer = lid;
              o.names = nameFresh(o.shape, nextTag("copylayer"));
              c.created.push_back(c.doc().add(o));
              regroup(c.created.back());
            }
          }};
  copyTo.next = [](const Answers& a) -> std::optional<InputSpec> {
    if (!a.has("objs")) {
      InputSpec s = objs("Objects to copy");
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
  add(r, std::move(copyTo));
  add(r, {"SetLayerToObject", {}, "Make the layer of an object the current layer", "General", Persona::All,
          {obj1("Object")},
          [](CommandContext& c) {
            LayerId l = c.doc().get(c.object(0))->layer;
            c.doc().setCurrentLayer(l);
            c.resultMessage = "Current layer: " + c.doc().layer(l)->name;
          }});
  // A layer is named, or shown by an object that is on it (FromObject).
  auto oneLayer = [&](const char* name, const char* help, std::function<void(CommandContext&, LayerId)> act) {
    CommandDef d{name, {}, help, "General", Persona::All, {text("Layer name")}, [act](CommandContext& c) {
                   const Answers a = c.a();
                   if (a.on("FromObject")) {
                     act(c, c.doc().get(refObject(a.object("like")))->layer);
                     return;
                   }
                   auto* l = c.doc().layerByName(a.text("layer"));
                   if (!l) throw GeometryError("there is no layer called " + a.text("layer"));
                   act(c, l->id);
                 }};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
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
    add(r, std::move(d));
  };
  oneLayer("OneLayerOn", "Show only one layer and hide every other; FromObject picks the layer by an object",
           [](CommandContext& c, LayerId l) { layers::oneLayerOn(c.doc(), l); });
  oneLayer("OneLayerOff", "Hide one layer; FromObject picks the layer by an object",
           [](CommandContext& c, LayerId l) { layers::setVisible(c.doc(), {l}, false); });
  add(r, {"DupLayer", {}, "Make a copy of a layer, with or without its objects", "General", Persona::All,
          {text("Layer to copy"), text("Name of the copy"), choice("Copy its objects", {"No", "Yes"}, "No")},
          [](CommandContext& c) {
            auto* l = c.doc().layerByName(c.text(0));
            if (!l) throw GeometryError("there is no layer called " + c.text(0));
            if (c.doc().layerByName(c.text(1))) throw GeometryError("there is already a layer called " + c.text(1));
            const LayerId src = l->id;
            const auto made = layers::duplicate(c.doc(), {src}, c.text(2) == "Yes");
            if (made.empty()) throw GeometryError("that layer could not be copied");
            layers::rename(c.doc(), made.front(), c.text(1));
            for (auto id : layers::objectsOn(c.doc(), made, true)) c.created.push_back(id);
          }});

  // ---------------------------------------------------------------- curve clean-up
  add(r, {"SimplifyCrv", {}, "Replace curve pieces that are really straight or circular with true lines and arcs",
          "Curves", Persona::All, {objs("Curves", isCurve), num("Tolerance", "0.001")},
          [](CommandContext& c) {
            double tol = c.number(1);
            int lines = 0, arcs = 0, merged = 0;
            // The line or arc an edge really is, if it is one.
            auto plain = [&](const TopoDS_Edge& e) -> std::optional<TopoDS_Edge> {
                auto p = sampleEdge(e, 64);
                if (lineDev(p) <= tol) {
                  ++lines;
                  return BRepBuilderAPI_MakeEdge(occ::P(p.front()), occ::P(p.back())).Edge();
                }
                Vec3 ctr;
                double rad;
                if (circle3(p.front(), p[32], p.back(), ctr, rad)) {
                  double dev = 0;
                  for (auto& q : p) dev = std::max(dev, std::abs((q - ctr).length() - rad));
                  if (dev <= tol) {
                    GC_MakeArcOfCircle arc(occ::P(p.front()), occ::P(p[32]), occ::P(p.back()));
                    if (arc.IsDone()) {
                      ++arcs;
                      return BRepBuilderAPI_MakeEdge(Handle(Geom_TrimmedCurve)(arc.Value())).Edge();
                    }
                  }
                }
                return std::nullopt;
            };
            // One curve made of pieces (as imported drawings often are) comes apart at its corners, where the
            // knot is as full as the degree, so each piece can be looked at by itself.
            auto pieces = [](const TopoDS_Edge& e) {
              std::vector<TopoDS_Edge> parts;
              double f = 0, l = 0;
              const Handle(Geom_BSplineCurve) b = Handle(Geom_BSplineCurve)::DownCast(BRep_Tool::Curve(e, f, l));
              if (b.IsNull()) return parts;
              std::vector<double> at{f};
              for (int k = 2; k < b->NbKnots(); ++k)
                if (b->Multiplicity(k) >= b->Degree() && b->Knot(k) > f + 1e-9 && b->Knot(k) < l - 1e-9) at.push_back(b->Knot(k));
              at.push_back(l);
              if (at.size() < 3) return parts;
              for (std::size_t i = 1; i < at.size(); ++i) {
                BRepBuilderAPI_MakeEdge made(Handle(Geom_Curve)(b), at[i - 1], at[i]);
                if (!made.IsDone()) return std::vector<TopoDS_Edge>{};
                parts.push_back(made.Edge());
              }
              if (e.Orientation() == TopAbs_REVERSED) {
                std::reverse(parts.begin(), parts.end());
                for (auto& part : parts) part.Reverse();
              }
              return parts;
            };
            for (auto id : c.objects(0)) {
              std::vector<TopoDS_Edge> out;
              for (auto& e : edgesInOrder(c.doc().get(id)->shape)) {
                BRepAdaptor_Curve cu(e);
                if (cu.GetType() == GeomAbs_Line || cu.GetType() == GeomAbs_Circle) {
                  out.push_back(e);
                  continue;
                }
                if (const auto one = plain(e)) {
                  out.push_back(*one);
                  continue;
                }
                auto parts = pieces(e);
                bool any = false;
                for (auto& part : parts)
                  if (const auto one = plain(part)) part = *one, any = true;
                if (any) out.insert(out.end(), parts.begin(), parts.end());
                else out.push_back(e);   // nothing plain in it: leave the curve whole
              }
              merged += mergeNeighbours(out, tol);
              c.doc().replaceShape(id, joinEdges(out), {});
              c.created.push_back(id);
            }
            c.resultMessage = std::to_string(lines) + " pieces made straight lines, " + std::to_string(arcs) + " made arcs";
            if (merged) c.resultMessage += ", " + std::to_string(merged) + " joined to the piece before";
          }});
  add(r, {"Fair", {}, "Smooth out wiggles in curves while staying within a tolerance", "Curves", Persona::All,
          {objs("Curves", isCurve), num("Tolerance", "0.01")},
          [](CommandContext& c) {
            double tol = c.number(1);
            for (auto id : c.objects(0)) {
              auto b = bsplineOf(c.doc().get(id)->shape);
              // Fairing: relax the inner control points towards their neighbours (keeping the end
              // points and end tangents) for as long as the curve stays within the tolerance.
              const int n = 200;
              std::vector<gp_Pnt> orig;
              for (int i = 0; i <= n; ++i) orig.push_back(b->Value(b->FirstParameter() + (b->LastParameter() - b->FirstParameter()) * i / n));
              Handle(Geom_BSplineCurve) f = Handle(Geom_BSplineCurve)::DownCast(b->Copy());
              if (f->Degree() < 3) f->IncreaseDegree(3);
              // Enough control points for fine adjustment: add knots evenly if there are few.
              while (f->NbPoles() < 30) {
                int nk = f->NbKnots();
                TColStd_Array1OfReal add(1, nk - 1);
                for (int k = 1; k < nk; ++k) add(k) = 0.5 * (f->Knot(k) + f->Knot(k + 1));
                TColStd_Array1OfInteger mult(1, nk - 1);
                mult.Init(1);
                f->InsertKnots(add, mult);
              }
              int np = f->NbPoles();
              double dev = 0;
              for (int it = 0; it < 600 && np > 4; ++it) {
                Handle(Geom_BSplineCurve) g = Handle(Geom_BSplineCurve)::DownCast(f->Copy());
                std::vector<gp_Pnt> P(np + 1);
                for (int k = 1; k <= np; ++k) P[k] = f->Pole(k);
                for (int k = 3; k <= np - 2; ++k) {
                  gp_XYZ lap = P[k - 1].XYZ() + P[k + 1].XYZ() - 2 * P[k].XYZ();
                  g->SetPole(k, gp_Pnt(P[k].XYZ() + 0.1 * lap));
                }
                // distance from each point of the new curve to the original curve
                double d = 0;
                for (int i = 0; i <= 60; ++i) {
                  gp_Pnt q = g->Value(g->FirstParameter() + (g->LastParameter() - g->FirstParameter()) * i / 60);
                  GeomAPI_ProjectPointOnCurve pr(q, b);
                  d = std::max(d, pr.NbPoints() ? pr.LowerDistance() : q.Distance(orig[i * n / 60]));
                }
                if (d > tol) break;
                f = g;
                dev = d;
              }
              c.doc().replaceShape(id, BRepBuilderAPI_MakeEdge(f).Edge(), {});
              c.created.push_back(id);
              c.print("#" + std::to_string(id) + ": largest change " + fmt(dev, 5) + ", " + std::to_string(f->NbPoles()) + " control points");
            }
          }});
  add(r, {"RebuildCrvNonUniform", {}, "Rebuild curves with as few control points as a tolerance allows, placed where needed",
          "Curves", Persona::All, {objs("Curves", isCurve), num("Tolerance", "0.01"), num("Degree", "3")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              int poles = 0;
              auto res = mdl::fitCrv(c.doc().get(id)->shape, c.integer(2), c.number(1), &poles);
              c.doc().replaceShape(id, res, {});
              c.created.push_back(id);
              c.print("#" + std::to_string(id) + ": " + std::to_string(poles) + " control points");
            }
          }});
  add(r, {"ConvertToBeziers", {}, "Split curves into their single-span Bezier pieces, joined", "Curves", Persona::All,
          {objs("Curves", isCurve)},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto b = bsplineOf(c.doc().get(id)->shape);
              GeomConvert_BSplineCurveToBezierCurve cv(b);
              std::vector<TopoDS_Edge> es;
              for (int i = 1; i <= cv.NbArcs(); ++i) es.push_back(BRepBuilderAPI_MakeEdge(cv.Arc(i)).Edge());
              c.doc().replaceShape(id, joinEdges(es), {});
              c.created.push_back(id);
              c.print("#" + std::to_string(id) + ": " + std::to_string(es.size()) + " Bezier spans");
            }
          }});
  add(r, {"ReducePolyline", {}, "Remove polyline corners that lie within a tolerance of a straight run", "Curves",
          Persona::All, {objs("Polylines", isCurve), num("Tolerance", "0.1")},
          [](CommandContext& c) {
            double tol = c.number(1);
            for (auto id : c.objects(0)) {
              auto shape = c.doc().get(id)->shape;
              std::vector<Vec3> pts;
              auto es = edgesInOrder(shape);
              for (auto& e : es) {
                if (BRepAdaptor_Curve(e).GetType() != GeomAbs_Line) throw GeometryError("#" + std::to_string(id) + " is not a polyline");
                auto p = sampleEdge(e, 1);
                if (pts.empty()) pts.push_back(p.front());
                pts.push_back(p.back());
              }
              bool closed = pts.size() > 2 && (pts.front() - pts.back()).length() < 1e-9;
              // Douglas–Peucker
              std::vector<char> keep(pts.size(), 0);
              keep.front() = keep.back() = 1;
              std::function<void(std::size_t, std::size_t)> dp = [&](std::size_t a, std::size_t b) {
                if (b <= a + 1) return;
                double best = -1;
                std::size_t at = a;
                for (std::size_t i = a + 1; i < b; ++i) {
                  Vec3 d = pts[b] - pts[a];
                  double L = d.length();
                  double dist = L < 1e-12 ? (pts[i] - pts[a]).length()
                                          : ((pts[i] - pts[a]) - d / L * (pts[i] - pts[a]).dot(d / L)).length();
                  if (dist > best) best = dist, at = i;
                }
                if (best > tol) {
                  keep[at] = 1;
                  dp(a, at);
                  dp(at, b);
                }
              };
              if (closed && pts.size() > 3) {
                // split a loop at its farthest point so both halves keep their shape
                std::size_t far = 1;
                for (std::size_t i = 1; i + 1 < pts.size(); ++i)
                  if ((pts[i] - pts[0]).length() > (pts[far] - pts[0]).length()) far = i;
                keep[far] = 1;
                dp(0, far);
                dp(far, pts.size() - 1);
              } else {
                dp(0, pts.size() - 1);
              }
              std::vector<Vec3> out;
              for (std::size_t i = 0; i < pts.size(); ++i)
                if (keep[i]) out.push_back(pts[i]);
              if (closed) out.pop_back();
              std::size_t before = pts.size() - (closed ? 1 : 0);
              c.doc().replaceShape(id, geom::polyline(out, closed).shape, {});
              c.created.push_back(id);
              c.print("#" + std::to_string(id) + ": " + std::to_string(before) + " points down to " + std::to_string(out.size()));
            }
          }});
  InputSpec many = num("Number of copies", "3");
  many.options = {OptionSpec::list("Corner", {"Sharp", "Round", "Chamfer", "None"}, "Sharp")};
  add(r, {"OffsetMultiple", {}, "Several offsets of flat curves, evenly spaced (Corner: what fills an outside corner)", "Curves", Persona::All,
          {objs("Curves to offset", isCurve), num("Distance between copies (negative: other side)", "2"), many},
          [](CommandContext& c) {
            using Corner = geom::OffsetStyle::Corner;
            const std::string corner = c.a().opt("Corner");
            geom::OffsetStyle style;
            style.corner = corner == "Round" ? Corner::Round : corner == "Chamfer" ? Corner::Chamfer : corner == "None" ? Corner::None : Corner::Sharp;
            for (auto id : c.objects(0)) {
              const TopoDS_Shape s = c.doc().get(id)->shape;
              for (int i = 1; i <= c.integer(2); ++i) {
                if (style.corner == Corner::Sharp) c.addResult(geom::offsetCurve(s, c.number(1) * i, c.cplane()));
                else
                  for (auto& made : geom::offsetCurves(s, c.number(1) * i, c.cplane(), style)) c.addResult(made);
              }
            }
          }});

  // ---------------------------------------------------------------- flat curve booleans
  auto planar = [](CommandContext& c, int op) {
    auto ids = c.objects(0);
    if (ids.size() < 2) throw GeometryError("pick two or more closed flat curves");
    std::vector<TopoDS_Shape> faces;
    for (auto id : ids) faces.push_back(planarRegion(c.doc().get(id)->shape));
    TopTools_ListOfShape a, t;
    a.Append(faces[0]);
    for (std::size_t i = 1; i < faces.size(); ++i) t.Append(faces[i]);
    TopoDS_Shape res;
    if (op == 0) {
      BRepAlgoAPI_Fuse f;
      f.SetArguments(a);
      f.SetTools(t);
      f.Build();
      if (!f.IsDone()) throw GeometryError("the union failed");
      res = f.Shape();
    } else if (op == 1) {
      BRepAlgoAPI_Cut f;
      f.SetArguments(a);
      f.SetTools(t);
      f.Build();
      if (!f.IsDone()) throw GeometryError("the difference failed");
      res = f.Shape();
    } else {
      res = faces[0];
      for (std::size_t i = 1; i < faces.size(); ++i) res = BRepAlgoAPI_Common(res, faces[i]).Shape();
    }
    auto outs = outlinesOf(res);
    if (outs.empty()) throw GeometryError("the curves do not overlap");
    for (auto& w : outs) c.addResult(freshC(w, "planarbool"));
    if (c.text(1) == "Yes")
      for (auto id : ids) c.doc().remove(id);
  };
  add(r, {"PlanarUnion", {}, "Outline of closed flat curves merged together", "Curves", Persona::All,
          {objs("Closed flat curves", isClosedCurveObj, 2), choice("Delete input", {"Yes", "No"}, "Yes")},
          [planar](CommandContext& c) { planar(c, 0); }});
  add(r, {"PlanarDifference", {}, "The first closed flat curve with the others cut away", "Curves", Persona::All,
          {objs("First curve, then the curves to cut away", isClosedCurveObj, 2), choice("Delete input", {"Yes", "No"}, "Yes")},
          [planar](CommandContext& c) { planar(c, 1); }});
  add(r, {"PlanarIntersection", {}, "Outline of the area that closed flat curves share", "Curves", Persona::All,
          {objs("Closed flat curves", isClosedCurveObj, 2), choice("Delete input", {"Yes", "No"}, "Yes")},
          [planar](CommandContext& c) { planar(c, 2); }});
}

}  // namespace ak
