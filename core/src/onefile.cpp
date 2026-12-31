#include <akriti/annotation.hpp>
#include <akriti/draft/note.hpp>
#include <akriti/drafting.hpp>
#include <akriti/onefile.hpp>

#include <akriti/draft/entity.hpp>
#include <akriti/draft/text.hpp>
#include <akriti/draft/display.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <BRep_Tool.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GeomConvert.hxx>
#include <GeomConvert_CompCurveToBSplineCurve.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BezierCurve.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Elips.hxx>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace ak::onefile {

using draft::Entity;
using draft::EType;
using draft::kPi;
using draft::P2;

namespace {

constexpr double kFlat = 1e-6;       // mm: what counts as lying level
constexpr double kShort = 1e-7;      // mm: shorter than this is nothing
constexpr std::size_t kMost = 20000;  // edges of one thing that is only shown

gp_Pnt at(P2 p, double z, double mm) { return gp_Pnt(p.x * mm, p.y * mm, z * mm); }

struct Edges {
  BRep_Builder b;
  TopoDS_Compound c;
  std::size_t n = 0;
  Edges() { b.MakeCompound(c); }
  void add(const TopoDS_Shape& s) {
    if (s.IsNull() || n >= kMost) return;
    b.Add(c, s);
    ++n;
  }
  void line(const gp_Pnt& p, const gp_Pnt& q) {
    if (p.Distance(q) > kShort) add(BRepBuilderAPI_MakeEdge(p, q).Edge());
  }
  // Several edges at once: a letter made before, moved to where it stands.
  void add(const TopoDS_Shape& s, std::size_t edges, const gp_Vec& to) {
    if (!edges || n >= kMost) return;
    gp_Trsf t;
    t.SetTranslation(to);
    b.Add(c, s.Moved(TopLoc_Location(t)));
    n += edges;
  }
};

// Letters already made: each is kept once and only moved, so a drawing full of text costs little more
// than its alphabet. A letter is the same when its font, sign, size, turn and slant are.
struct Glyphs {
  struct Glyph {
    TopoDS_Compound shape;
    std::size_t edges = 0;
  };
  std::map<std::tuple<const draft::Font*, char32_t, double, double, double, double>, Glyph> made;
};

// One segment of a polyline: straight, or the arc its bulge says.
TopoDS_Edge segment(P2 a, P2 b, double bulge, double z, double mm) {
  const gp_Pnt p = at(a, z, mm), q = at(b, z, mm);
  if (p.Distance(q) <= kShort) return {};
  if (std::fabs(bulge) > 1e-9) {
    const P2 mid = (a + b) * 0.5 + (b - a).perp() * (-bulge * 0.5);
    GC_MakeArcOfCircle arc(p, at(mid, z, mm), q);
    if (arc.IsDone()) return BRepBuilderAPI_MakeEdge(arc.Value()).Edge();
  }
  return BRepBuilderAPI_MakeEdge(p, q).Edge();
}

TopoDS_Shape polyline(const std::vector<draft::Vertex>& v, bool closed, double z, double mm) {
  const std::size_t n = v.size();
  if (n < 2) return {};
  BRepBuilderAPI_MakeWire wire;
  std::size_t made = 0;
  Edges loose;                      // where the pieces would not make one wire, they stay pieces
  for (std::size_t i = 0; i + 1 < n + (closed && n > 2 - (v[0].bulge != 0) ? 1 : 0); ++i) {
    const TopoDS_Edge e = segment(v[i % n].p, v[(i + 1) % n].p, v[i % n].bulge, z, mm);
    if (e.IsNull()) continue;
    loose.add(e);
    wire.Add(e);
    ++made;
  }
  if (!made) return {};
  if (wire.IsDone() && wire.Error() == BRepBuilderAPI_WireDone) return wire.Wire();
  return loose.c;
}

TopoDS_Shape spline(const Entity& e, double mm) {
  const int poles = int(e.v.size());
  if (poles < 2) return {};
  const int degree = std::clamp(e.degree, 1, std::min(poles - 1, Geom_BSplineCurve::MaxDegree()));
  std::vector<double> flat = e.knots;
  if (int(flat.size()) != poles + degree + 1 || !std::is_sorted(flat.begin(), flat.end())) {
    flat.assign(std::size_t(degree + 1), 0);
    for (int i = 1; i < poles - degree; ++i) flat.push_back(i);
    flat.insert(flat.end(), std::size_t(degree + 1), std::max(1, poles - degree));
  }
  std::vector<double> knots;
  std::vector<int> mults;
  for (double k : flat) {
    if (!knots.empty() && k - knots.back() < 1e-12) ++mults.back();
    else knots.push_back(k), mults.push_back(1);
  }
  if (knots.size() < 2) return {};
  TColgp_Array1OfPnt P(1, poles);
  TColStd_Array1OfReal W(1, poles), K(1, int(knots.size()));
  TColStd_Array1OfInteger M(1, int(knots.size()));
  const bool rational = int(e.weights.size()) == poles;
  for (int i = 0; i < poles; ++i) {
    P(i + 1) = at(e.v[std::size_t(i)].p, e.lift, mm);
    W(i + 1) = rational ? e.weights[std::size_t(i)] : 1;
  }
  for (std::size_t i = 0; i < knots.size(); ++i) K(int(i) + 1) = knots[i], M(int(i) + 1) = mults[i];
  Handle(Geom_BSplineCurve) c = rational ? new Geom_BSplineCurve(P, W, K, M, degree) : new Geom_BSplineCurve(P, K, M, degree);
  return BRepBuilderAPI_MakeEdge(c).Edge();
}

// The letters of a text, as lines, where the drafting screen puts them.
void letters(const Entity& e, const draft::Tables& t, double mm, Edges& out, Glyphs& glyphs) {
  const auto L = draft::layoutText(e, t);
  if (!L.font) return;
  L.starts([&](const draft::TextLayout::Run& r, char32_t c, double x) {
    if (c == ' ') return;
    // A point of the letter, from where the letter starts: along(1, 0) and along(0, 1) say its size, turn and slant.
    const P2 across = L.place.dir(P2{r.wide, 0}), up = L.place.dir(P2{r.lean, r.height});
    auto [it, fresh] = glyphs.made.try_emplace({r.font, c, across.x, across.y, up.x, up.y});
    Glyphs::Glyph& g = it->second;
    if (fresh) {
      Edges one;
      auto pt = [&](P2 q) { return at(across * q.x + up * q.y, 0, mm); };
      if (r.font->stroke()) {
        for (auto& s : r.font->strokes(c, 1))
          for (std::size_t i = 0; i + 1 < s.size(); ++i) one.line(pt(s[i]), pt(s[i + 1]));
      } else {
        for (auto& s : r.font->outline(c, 1))
          for (std::size_t i = 0; i < s.size(); ++i) one.line(pt(s[i]), pt(s[(i + 1) % s.size()]));
      }
      g.shape = one.c, g.edges = one.n;
    }
    const gp_Pnt o = at(L.place(P2{x, r.y}), e.lift, mm);
    out.add(g.shape, g.edges, gp_Vec(o.X(), o.Y(), o.Z()));
  });
  for (auto& r : L.rules) out.line(at(L.place(r.a), e.lift, mm), at(L.place(r.b), e.lift, mm));
}

// What the drawing shows of something that is more than a curve.
void picture(const Entity& e, const draft::Tables& t, double mm, double z, Edges& out, Glyphs& glyphs, int depth) {
  if (depth > 16 || out.n >= kMost) return;
  switch (e.type) {
    case EType::Line:
      if (e.v.size() > 1) out.line(at(e.p(0), z, mm), at(e.p(1), z, mm));
      break;
    case EType::Circle:
      if (e.radius * mm > kShort) out.add(BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(at(e.p(), z, mm), gp::DZ()), e.radius * mm)).Edge());
      break;
    case EType::Text:
    case EType::MText: {
      Entity c = e;
      c.lift = z;
      letters(c, t, mm, out, glyphs);
      break;
    }
    case EType::Solid: {
      // Corners as DWG keeps them: the last two cross over.
      std::vector<P2> p;
      for (auto& v : e.v) p.push_back(v.p);
      if (p.size() == 4) std::swap(p[2], p[3]);
      for (std::size_t i = 0; i < p.size(); ++i) out.line(at(p[i], z, mm), at(p[(i + 1) % p.size()], z, mm));
      break;
    }
    case EType::Insert:
    case EType::Dimension:
    case EType::Leader:
      for (auto& c : draft::expand(e, t)) picture(c, t, mm, z, out, glyphs, depth + 1);
      break;
    case EType::Hatch: {
      for (auto& loop : e.loops) out.add(polyline(loop, true, z, mm));
      if (e.pattern == "SOLID") break;
      draft::Box2 box;
      for (auto& loop : e.loops)
        for (auto& v : loop) box.add(v.p);
      if (!box.valid()) break;
      draft::DisplayOptions o;
      o.origin = box.center();
      o.pixel = std::max(1e-9, (box.hi - box.lo).len() / 2000);
      std::vector<draft::Piece> pieces;
      draft::display(e, t, o, pieces);
      // Positions come back in drawing units from the origin.
      for (auto& k : pieces)
        if (k.width > 0) out.line(at(o.origin + P2{k.x0, k.y0}, z, mm), at(o.origin + P2{k.x1, k.y1}, z, mm));
      break;
    }
    case EType::Wipeout:
    case EType::Image:
    case EType::Viewport:
    case EType::XLine:
    case EType::Ray:
    case EType::AttDef: break;
    default: {
      Entity c = e;
      c.lift = z;
      const TopoDS_Shape s = shapeOf(c, t, mm);
      out.add(s);
    }
  }
}

draft::Vertex vertex(const gp_Pnt& p, double mm) { return {P2{p.X() / mm, p.Y() / mm}}; }

struct Curve {
  TopoDS_Edge edge;
  gp_Pnt from, to;      // along the wire
};

// One edge as the drafting entity that is the same curve.
std::optional<Entity> single(const TopoDS_Edge& edge, double mm) {
  if (BRep_Tool::Degenerated(edge)) return std::nullopt;
  BRepAdaptor_Curve c(edge);
  const double t0 = c.FirstParameter(), t1 = c.LastParameter();
  const gp_Pnt a = c.Value(t0), b = c.Value(t1), m = c.Value((t0 + t1) / 2);
  Entity e;
  auto flat = [&](const gp_Pnt& p) { return std::fabs(p.Z() - a.Z()) <= kFlat; };
  e.lift = std::fabs(a.Z()) <= kFlat ? 0 : a.Z() / mm;
  auto p2 = [&](const gp_Pnt& p) { return P2{p.X() / mm, p.Y() / mm}; };
  switch (c.GetType()) {
    case GeomAbs_Line: {
      if (!flat(b)) return std::nullopt;
      e.type = EType::Line;
      e.v = {vertex(a, mm), vertex(b, mm)};
      return e;
    }
    case GeomAbs_Circle: {
      const gp_Circ k = c.Circle();
      if (std::fabs(std::fabs(k.Axis().Direction().Z()) - 1) > 1e-9) return std::nullopt;
      e.v = {vertex(k.Location(), mm)};
      e.radius = k.Radius() / mm;
      if (std::fabs(t1 - t0 - 2 * kPi) < 1e-9) {
        e.type = EType::Circle;
        e.closed = true;
        return e;
      }
      const auto arc = draft::arc3(p2(a), p2(m), p2(b));
      if (!arc) return std::nullopt;
      e.type = EType::Arc;
      e.a0 = arc->a0, e.a1 = arc->a1;
      return e;
    }
    case GeomAbs_Ellipse: {
      const gp_Elips k = c.Ellipse();
      const double nz = k.Axis().Direction().Z();
      if (std::fabs(std::fabs(nz) - 1) > 1e-9) return std::nullopt;
      e.type = EType::Ellipse;
      e.v = {vertex(k.Location(), mm)};
      const gp_Dir x = k.XAxis().Direction();
      e.major = P2{x.X(), x.Y()} * (k.MajorRadius() / mm);
      e.ratio = k.MinorRadius() / k.MajorRadius();
      if (std::fabs(t1 - t0 - 2 * kPi) < 1e-9) e.a0 = 0, e.a1 = 2 * kPi;
      else if (nz > 0) e.a0 = draft::norm2pi(t0), e.a1 = draft::norm2pi(t1);
      else e.a0 = draft::norm2pi(-t1), e.a1 = draft::norm2pi(-t0);
      return e;
    }
    case GeomAbs_BSplineCurve:
    case GeomAbs_BezierCurve: {
      Handle(Geom_BSplineCurve) s;
      if (c.GetType() == GeomAbs_BSplineCurve) s = Handle(Geom_BSplineCurve)::DownCast(c.BSpline()->Copy());
      else s = GeomConvert::CurveToBSplineCurve(c.Bezier());
      if (s.IsNull()) return std::nullopt;
      if (t0 > s->FirstParameter() + 1e-12 || t1 < s->LastParameter() - 1e-12) s->Segment(t0, t1);
      if (s->IsPeriodic()) s->SetNotPeriodic();
      e.type = EType::Spline;
      e.degree = s->Degree();
      const gp_Trsf where = c.Trsf();
      for (int i = 1; i <= s->NbPoles(); ++i) {
        // The adaptor gives the curve where it stands already.
        const gp_Pnt p = c.GetType() == GeomAbs_BSplineCurve || where.Form() == gp_Identity ? s->Pole(i) : s->Pole(i).Transformed(where);
        if (!flat(p)) return std::nullopt;
        e.v.push_back(vertex(p, mm));
        if (s->IsRational()) e.weights.push_back(s->Weight(i));
      }
      for (int i = 1; i <= s->NbKnots(); ++i) e.knots.insert(e.knots.end(), std::size_t(s->Multiplicity(i)), s->Knot(i));
      return e;
    }
    default: return std::nullopt;
  }
}

// Lines and arcs end to end: a polyline.
std::optional<Entity> chain(const TopoDS_Wire& wire, double mm) {
  std::vector<draft::Vertex> v;
  double z = 0;
  gp_Pnt last;
  std::size_t seen = 0, all = 0;
  for (TopExp_Explorer it(wire, TopAbs_EDGE); it.More(); it.Next()) ++all;
  for (BRepTools_WireExplorer w(wire); w.More(); w.Next()) {
    const TopoDS_Edge edge = w.Current();
    BRepAdaptor_Curve c(edge);
    const bool back = edge.Orientation() == TopAbs_REVERSED;
    const double t0 = c.FirstParameter(), t1 = c.LastParameter();
    const gp_Pnt a = c.Value(back ? t1 : t0), b = c.Value(back ? t0 : t1), m = c.Value((t0 + t1) / 2);
    if (!seen) z = a.Z();
    if (std::fabs(a.Z() - z) > kFlat || std::fabs(b.Z() - z) > kFlat || std::fabs(m.Z() - z) > kFlat) return std::nullopt;
    double bulge = 0;
    if (c.GetType() == GeomAbs_Circle) {
      const gp_Circ k = c.Circle();
      if (std::fabs(std::fabs(k.Axis().Direction().Z()) - 1) > 1e-9 || t1 - t0 >= 2 * kPi - 1e-9) return std::nullopt;
      const P2 pa{a.X(), a.Y()}, pb{b.X(), b.Y()}, pm{m.X(), m.Y()};
      // Anticlockwise arcs run to the right of the way from their start to their end.
      bulge = std::tan((t1 - t0) / 4) * ((pb - pa).cross(pm - pa) < 0 ? 1 : -1);
    } else if (c.GetType() != GeomAbs_Line) return std::nullopt;
    if (seen && a.Distance(last) > 1e-4) return std::nullopt;
    v.push_back(vertex(a, mm));
    v.back().bulge = bulge;
    last = b;
    ++seen;
  }
  if (!seen || seen != all) return std::nullopt;
  Entity e;
  e.type = EType::Polyline;
  e.lift = std::fabs(z) <= kFlat ? 0 : z / mm;
  e.closed = seen > 1 && std::hypot(last.X() - v.front().p.x * mm, last.Y() - v.front().p.y * mm) <= 1e-4;
  if (!e.closed) v.push_back(vertex(last, mm));
  e.v = std::move(v);
  return e;
}

// A flat run that no polyline can hold (a rounded outline stretched one way has elliptic
// corners): one spline that is exactly it, so that it stays one object in the drawing.
std::optional<Entity> joined(const TopoDS_Wire& wire, double mm) {
  GeomConvert_CompCurveToBSplineCurve all;
  std::size_t seen = 0, edges = 0;
  for (TopExp_Explorer it(wire, TopAbs_EDGE); it.More(); it.Next()) ++edges;
  for (BRepTools_WireExplorer w(wire); w.More(); w.Next(), ++seen) {
    TopLoc_Location at;
    double f = 0, l = 0;
    Handle(Geom_Curve) c = BRep_Tool::Curve(w.Current(), at, f, l);
    if (c.IsNull()) return std::nullopt;
    Handle(Geom_TrimmedCurve) piece = new Geom_TrimmedCurve(Handle(Geom_Curve)::DownCast(c->Transformed(at.Transformation())), f, l);
    if (w.Current().Orientation() == TopAbs_REVERSED) piece->Reverse();
    if (!all.Add(piece, 1e-4, Standard_True)) return std::nullopt;
  }
  if (!seen || seen != edges) return std::nullopt;
  return single(BRepBuilderAPI_MakeEdge(all.BSplineCurve()).Edge(), mm);
}

Color colorOf(int index, const std::optional<std::uint32_t>& rgb) {
  if (!rgb && (index == 7 || index <= 0 || index > 255)) return Color{0, 0, 0};
  const std::uint32_t c = rgb ? *rgb : draft::indexColor(index);
  return Color{std::uint8_t(c >> 16), std::uint8_t(c >> 8), std::uint8_t(c)};
}

void indexOf(const Color& c, int& index, std::optional<std::uint32_t>& rgb) {
  const std::uint32_t v = std::uint32_t(c.r) << 16 | std::uint32_t(c.g) << 8 | c.b;
  rgb.reset();
  if (v == 0 || v == 0xFFFFFF) {
    index = 7;
    return;
  }
  for (int i = 1; i < 256; ++i)
    if (i != 7 && draft::indexColor(i) == v) {
      index = i;
      return;
    }
  index = 7;
  rgb = v;
}

std::string replaced(std::string s, const std::string& from, const std::string& to) {
  for (std::size_t i = 0; (i = s.find(from, i)) != std::string::npos; i += to.size()) s.replace(i, from.size(), to);
  return s;
}

std::string drawingName(const Document& doc, const Layer& l) {
  if (l.id == 0 && l.name == "Default") return "0";
  return replaced(doc.layerPath(l.id), "::", "$");
}

// Layers go by name; what changed on one side since last time goes to the other.
void layers(draft::MemDb& db, Document& doc, Links& links, Side from) {
  draft::Tables t = db.tables();
  bool tables = false;
  std::set<LayerId> model;
  std::set<std::string> drawing;
  std::vector<Links::LayerPair> kept;
  auto shown = [](const draft::LayerDef& d) { return d.on && !d.frozen; };
  auto toDrawing = [&](draft::LayerDef& d, const Layer& l, const Links::LayerPair* was) {
    if (was ? !(l.color == was->color) : !(colorOf(d.color, d.trueColor) == l.color)) indexOf(l.color, d.color, d.trueColor), tables = true;
    if (was ? l.visible != was->visible : shown(d) != l.visible) {
      if (shown(d) != l.visible) d.on = l.visible, d.frozen = false, tables = true;
    }
    if (was ? l.locked != was->locked : d.locked != l.locked)
      if (d.locked != l.locked) d.locked = l.locked, tables = true;
  };
  auto toModel = [&](const draft::LayerDef& d, Layer l, const Links::LayerPair* was) {
    Layer before = l;
    const Color c = colorOf(d.color, d.trueColor);
    if (was ? !(c == was->color) : true) l.color = c;
    if (was ? shown(d) != was->visible : true) l.visible = shown(d);
    if (was ? d.locked != was->locked : true) l.locked = d.locked;
    if (!(l == before)) doc.setLayer(l);
  };
  auto pair = [&](LayerId id, const std::string& name, const Links::LayerPair* was) {
    const Layer* l = doc.layer(id);
    draft::LayerDef* d = t.layer(name);
    if (!l || !d) return;
    const Color dc = colorOf(d->color, d->trueColor);
    const bool modelMoved = was && !(l->color == was->color && l->visible == was->visible && l->locked == was->locked);
    const bool drawingMoved = was && !(dc == was->color && shown(*d) == was->visible && d->locked == was->locked);
    if (!was) {
      if (from == Side::Drawing) toModel(*d, *l, nullptr);
      else toDrawing(*d, *l, nullptr);
    } else if (drawingMoved && (!modelMoved || from == Side::Drawing)) {
      toModel(*d, *l, was);
    } else if (modelMoved) {
      toDrawing(*d, *l, was);
    }
    l = doc.layer(id);
    kept.push_back({id, d->name, l->color, l->visible, l->locked});
    model.insert(id);
    drawing.insert(draft::lower(d->name));
  };
  for (auto& p : links.layers)
    if (doc.layer(p.model) && t.layer(p.drawing) && !model.count(p.model) && !drawing.count(draft::lower(p.drawing))) pair(p.model, p.drawing, &p);
  // Model layers the drawing has not met.
  std::vector<Layer> all = doc.state().layers;
  for (auto& l : all) {
    if (model.count(l.id)) continue;
    const std::string name = drawingName(doc, l);
    if (drawing.count(draft::lower(name))) continue;
    if (!t.layer(name)) {
      draft::LayerDef d;
      d.name = name;
      indexOf(l.color, d.color, d.trueColor);
      d.on = l.visible, d.locked = l.locked;
      t.layers.push_back(d);
      tables = true;
      kept.push_back({l.id, name, l.color, l.visible, l.locked});
      model.insert(l.id);
      drawing.insert(draft::lower(name));
    } else pair(l.id, name, nullptr);
  }
  // Drawing layers the model has not met.
  std::vector<draft::LayerDef> theirs = t.layers;
  for (auto& d : theirs) {
    if (drawing.count(draft::lower(d.name))) continue;
    const std::string path = d.name == "0" ? "Default" : replaced(d.name, "$", "::");
    const Layer* l = doc.layerByName(path);
    LayerId id = l && !model.count(l->id) ? l->id : doc.addLayer(path, colorOf(d.color, d.trueColor));
    if (model.count(id)) continue;
    if (const Layer* made = doc.layer(id)) {
      toModel(d, *made, nullptr);
      made = doc.layer(id);
      kept.push_back({id, d.name, made->color, made->visible, made->locked});
      model.insert(id);
      drawing.insert(draft::lower(d.name));
    }
  }
  links.layers = std::move(kept);
  if (tables) db.setTables(t);
}

using Settings = std::map<std::string, std::string>;
// Settings that say the same, however the figures are written.
Settings plain(const Settings& s) {
  Settings o;
  for (auto& [k, v] : s) {
    const auto* f = annotation::styleField(k);
    if (!f) continue;
    std::string w = v;
    if (f->kind == annotation::StyleField::Number) {
      char b[40];
      std::snprintf(b, sizeof b, "%.6g", std::strtod(v.c_str(), nullptr));
      w = b;
    }
    if (w != f->standard) o[k] = w;
  }
  return o;
}

// Dimension styles go by name, like layers.
void styles(draft::MemDb& db, Document& doc, Links& links, Side from) {
  draft::Tables t = db.tables();
  bool tables = false;
  auto drawingStyle = [&](const std::string& n) { return std::find_if(t.dimStyles.begin(), t.dimStyles.end(), [&](auto& d) { return draft::sameName(d.name, n); }); };
  auto attached = [](const std::string& n) { return n.find('|') != std::string::npos; };   // of another drawing
  auto linked = [&](const std::string& n) { return std::find_if(links.styles.begin(), links.styles.end(), [&](auto& p) { return draft::sameName(p.name, n); }); };
  std::vector<Links::StylePair> kept;
  std::set<std::string> done;
  auto toDrawing = [&](const std::string& name, const Settings& set) {
    auto d = drawingStyle(name);
    if (d == t.dimStyles.end()) t.dimStyles.push_back(draft::dimStyleFrom(t, name, set));
    else {
      draft::DimStyleDef k = *d;
      const Settings now = plain(draft::dimSettings(k, t));
      auto value = [](const Settings& s, const annotation::StyleField& f) { auto i = s.find(f.key); return i == s.end() ? f.standard : i->second; };
      for (auto& f : annotation::styleFields())
        if (value(now, f) != value(set, f)) draft::setDimSetting(t, k, f.key, value(set, f));
      *drawingStyle(name) = k;
    }
    tables = true;
  };
  for (const AnnotationStyle& m : annotation::styles(doc)) {
    const Settings model = plain(m.set);
    done.insert(draft::lower(m.name));
    auto d = drawingStyle(m.name);
    auto was = linked(m.name);
    if (d == t.dimStyles.end()) {
      if (was != links.styles.end() && from == Side::Drawing && m.name != "Default") {   // purged there
        annotation::remove(doc, m.name);
        continue;
      }
      toDrawing(m.name, model);
      kept.push_back({m.name, model});
      continue;
    }
    const Settings drawing = plain(draft::dimSettings(*d, t));
    Settings end = drawing;
    if (drawing != model) {
      const bool modelMoved = was != links.styles.end() && was->set != model, drawingMoved = was != links.styles.end() && was->set != drawing;
      const bool model_ = modelMoved != drawingMoved ? modelMoved : from == Side::Model;
      if (model_) toDrawing(m.name, model), end = model;
      else annotation::put(doc, {m.name, drawing});
    }
    kept.push_back({m.name, end});
  }
  for (std::size_t i = 0; i < t.dimStyles.size(); ++i) {
    const draft::DimStyleDef d = t.dimStyles[i];
    if (attached(d.name) || !done.insert(draft::lower(d.name)).second) continue;
    if (linked(d.name) != links.styles.end() && from == Side::Model && t.dimStyles.size() > 1) {   // deleted there
      t.dimStyles.erase(t.dimStyles.begin() + std::ptrdiff_t(i--));
      tables = true;
      continue;
    }
    const Settings set = plain(draft::dimSettings(d, t));
    annotation::put(doc, {d.name, set});
    kept.push_back({d.name, set});
  }
  // The style new dimensions get.
  const std::string inModel = doc.state().annotationStyle;
  if (!draft::sameName(inModel, t.dimStyle) || drawingStyle(t.dimStyle) == t.dimStyles.end()) {
    const bool modelMoved = !links.style.empty() && !draft::sameName(inModel, links.style), drawingMoved = !links.style.empty() && !draft::sameName(t.dimStyle, links.style);
    const bool model_ = drawingStyle(t.dimStyle) == t.dimStyles.end() || (modelMoved != drawingMoved ? modelMoved : from == Side::Model);
    if (model_ && drawingStyle(inModel) != t.dimStyles.end()) t.dimStyle = drawingStyle(inModel)->name, tables = true;
    else if (annotation::find(doc, t.dimStyle) || t.dimStyle == "Default") annotation::setCurrent(doc, t.dimStyle);
  }
  links.style = t.dimStyle;
  links.styles = std::move(kept);
  if (tables) db.setTables(t);
}

// A dimension or leader of the drawing as an object of the model; false for what is no such thing.
bool note(const Entity& e, const draft::Tables& t, const Document& doc, double mm, Object& o) {
  if ((e.type != EType::Dimension && e.type != EType::Leader) || !e.space.empty() || e.v.size() < 2) return false;
  try {
    Annotation a = draft::noteOf(e, t);
    auto put = [&](Vec3& p) { p = {p.x * mm, p.y * mm, e.lift * mm}; };
    for (auto& p : a.points) put(p);
    if (a.textAt) put(*a.textAt);
    put(a.plane.origin);
    a.styled.clear();
    annotation::resolve(doc, a);
    o.shape = drafting::build(a);
    o.annotation = std::move(a);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

// Only the shape of the entity, as against its layer, colour and the like.
void reshape(Entity& e, const Entity& g) {
  if (g.type == EType::Dimension || g.type == EType::Leader) {
    Entity n = e;
    n.type = g.type, n.dim = g.dim, n.v = g.v, n.rotation = g.rotation, n.text = g.text, n.style = g.style, n.own = g.own, n.lift = g.lift;
    if (g.type == EType::Leader) n.height = g.height;
    // Broken lines stay where the dimension stayed.
    if (!(n == e)) {
      if (n.v != e.v) n.fit.clear();
      n.block.clear();
      e = std::move(n);
    }
    return;
  }
  if (e.type == g.type && e.type == EType::Polyline && e.v.size() == g.v.size()) {
    for (std::size_t i = 0; i < e.v.size(); ++i) e.v[i].p = g.v[i].p, e.v[i].bulge = g.v[i].bulge;
  } else {
    e.v = g.v;
  }
  if (e.type != g.type || g.type == EType::Polyline) e.closed = g.closed;
  e.type = g.type;
  e.radius = g.radius;
  e.a0 = g.a0, e.a1 = g.a1;
  e.major = g.major, e.ratio = g.ratio;
  if (g.type == EType::Spline) e.degree = g.degree, e.knots = g.knots, e.weights = g.weights, e.fit.clear();
  e.lift = g.lift;
}

}  // namespace

double mmPerUnit(const draft::MemDb& db) {
  const std::string& u = db.tables().insunits;
  return u == "Inches" ? 25.4 : u == "Feet" ? 304.8 : u == "Centimeters" ? 10 : u == "Meters" ? 1000 : 1;
}

double modelPerUnit(const draft::MemDb& db, const Document& doc) { return mmPerUnit(db) / unitToMm(doc.state().units); }

namespace {

TopoDS_Shape shapeOf(const Entity& e, const draft::Tables& t, double mm, bool* owned, Glyphs& glyphs) {
  if (owned) *owned = false;
  if (!e.space.empty()) return {};
  const double z = e.lift;
  try {
    switch (e.type) {
      case EType::Point: return e.v.empty() ? TopoDS_Shape() : TopoDS_Shape(BRepBuilderAPI_MakeVertex(at(e.p(), z, mm)).Vertex());
      case EType::Line:
        if (e.v.size() < 2 || draft::dist(e.p(0), e.p(1)) * mm <= kShort) return {};
        return BRepBuilderAPI_MakeEdge(at(e.p(0), z, mm), at(e.p(1), z, mm)).Edge();
      case EType::Circle:
        if (e.v.empty() || e.radius * mm <= kShort) return {};
        return BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(at(e.p(), z, mm), gp::DZ(), gp::DX()), e.radius * mm)).Edge();
      case EType::Arc: {
        if (e.v.empty() || e.radius * mm <= kShort) return {};
        const double a0 = draft::norm2pi(e.a0);
        double sweep = draft::norm2pi(e.a1 - e.a0);
        if (sweep < 1e-12) sweep = 2 * kPi;
        return BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(at(e.p(), z, mm), gp::DZ(), gp::DX()), e.radius * mm), a0, a0 + sweep).Edge();
      }
      case EType::Ellipse: {
        const double major = e.major.len() * mm, ratio = std::min(1.0, std::fabs(e.ratio));
        if (e.v.empty() || major * ratio <= kShort) return {};
        const P2 x = e.major.unit();
        const gp_Elips k(gp_Ax2(at(e.p(), z, mm), gp::DZ(), gp_Dir(x.x, x.y, 0)), major, major * ratio);
        double a0 = draft::norm2pi(e.a0), sweep = draft::norm2pi(e.a1 - e.a0);
        if (sweep < 1e-12) a0 = 0, sweep = 2 * kPi;
        return BRepBuilderAPI_MakeEdge(k, a0, a0 + sweep).Edge();
      }
      case EType::Polyline: return polyline(e.v, e.closed, z, mm);
      case EType::Spline: return spline(e, mm);
      case EType::Solid:
      case EType::Text:
      case EType::MText:
      case EType::Dimension:
      case EType::Leader:
      case EType::Hatch:
      case EType::Insert: {
        Edges out;
        picture(e, t, mm, z, out, glyphs, 0);
        if (!out.n) return {};
        if (owned) *owned = true;
        return out.c;
      }
      default: return {};
    }
  } catch (const Standard_Failure&) {
    return {};
  }
}

std::pair<std::size_t, Bnd_Box> extent(const TopoDS_Shape& s) {
  std::size_t edges = 0;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) ++edges;
  Bnd_Box box;
  BRepBndLib::Add(s, box, Standard_False);
  return {edges, box};
}
bool sameExtent(const TopoDS_Shape& a, const TopoDS_Shape& b) {
  const auto [na, ba] = extent(a);
  const auto [nb, bb] = extent(b);
  if (na != nb || ba.IsVoid() || bb.IsVoid()) return false;
  return ba.CornerMin().Distance(bb.CornerMin()) < 1e-3 && ba.CornerMax().Distance(bb.CornerMax()) < 1e-3;
}

// A file keeps every object's shape by itself, so letters come back as copies. Where the drawing still
// makes the same picture, the object gets the drawing's own again, which shares them.
void shareLetters(const draft::MemDb& db, Document& doc, Links& links) {
  const double mm = modelPerUnit(db, doc);
  Glyphs glyphs;
  std::vector<std::pair<ObjectId, TopoDS_Shape>> again;
  for (auto& item : links.items) {
    if (!item.owned) continue;
    const Entity* e = db.get(item.ent);
    const ObjectPtr o = doc.get(item.obj);
    if (!e || !o || o->annotation || o->block || o->detail || (e->type != EType::Text && e->type != EType::MText && e->type != EType::Insert)) continue;
    const TopoDS_Shape s = shapeOf(*e, db.tables(), mm, nullptr, glyphs);
    if (!s.IsNull() && sameExtent(s, o->shape)) again.emplace_back(item.obj, s);
  }
  if (again.empty()) return;
  {
    Transaction tx(doc, "Open");
    for (auto& [id, s] : again) {
      Object next = *doc.get(id);
      next.shape = s;
      next.names = {};
      doc.replace(id, std::move(next));
    }
  }
  doc.clearUndo();
}

}  // namespace

TopoDS_Shape shapeOf(const Entity& e, const draft::Tables& t, double mm, bool* owned) {
  Glyphs glyphs;
  return shapeOf(e, t, mm, owned, glyphs);
}

std::optional<Entity> entityOf(const Object& o, double mm) {
  if (o.annotation && !o.shape.IsNull() && !o.block && !o.detail && o.space == 0) {
    auto e = draft::entityOfNote(*o.annotation, mm);
    if (e) for (auto& v : e->v) if (!std::isfinite(v.p.x) || !std::isfinite(v.p.y)) return std::nullopt;
    return e;
  }
  if (o.shape.IsNull() || o.annotation || o.drafting || o.block || o.detail || o.light || o.cage || o.subd || o.clip || o.bim || o.parametric || o.space != 0)
    return std::nullopt;
  const GeomKind kind = o.kind();
  if (kind != GeomKind::Curve && kind != GeomKind::Point) return std::nullopt;
  try {
    if (kind == GeomKind::Point) {
      TopExp_Explorer v(o.shape, TopAbs_VERTEX);
      const gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(v.Current()));
      v.Next();
      if (v.More()) return std::nullopt;
      Entity e;
      e.type = EType::Point;
      e.v = {vertex(p, mm)};
      e.lift = std::fabs(p.Z()) <= kFlat ? 0 : p.Z() / mm;
      return e;
    }
    TopoDS_Shape s = o.shape;
    while (s.ShapeType() == TopAbs_COMPOUND) {   // a compound of one thing is that thing
      TopoDS_Iterator it(s);
      if (!it.More()) return std::nullopt;
      const TopoDS_Shape first = it.Value();
      it.Next();
      if (it.More()) return std::nullopt;
      s = first;
    }
    if (s.ShapeType() == TopAbs_EDGE) return single(TopoDS::Edge(s), mm);
    if (s.ShapeType() != TopAbs_WIRE) return std::nullopt;
    TopExp_Explorer edge(s, TopAbs_EDGE);
    if (!edge.More()) return std::nullopt;
    const TopoDS_Edge first = TopoDS::Edge(edge.Current());
    edge.Next();
    if (!edge.More()) return single(first, mm);
    if (auto e = chain(TopoDS::Wire(s), mm)) return e;
    return joined(TopoDS::Wire(s), mm);
  } catch (const Standard_Failure&) {
    return std::nullopt;
  }
}

std::vector<ObjectId> modelOnly(const Document& doc, const Links& links) {
  std::unordered_set<ObjectId> held;
  for (auto& i : links.items) held.insert(i.obj);
  std::vector<ObjectId> out;
  for (auto& [id, o] : doc.state().objects)
    if (!held.count(id) && o->space == 0 && !o->detail) out.push_back(id);
  return out;
}

Report sync(draft::MemDb& db, Document& doc, Links& links, Side from) {
  Report r;
  const double mm = modelPerUnit(db, doc);
  Glyphs glyphs;
  const ViewContext view = doc.view();
  const std::string space = db.space;
  doc.peekView({});
  db.space.clear();
  doc.begin(from == Side::Drawing ? "From drafting" : "Match drafting");
  db.begin(from == Side::Model ? "From the model" : "Match the model");
  layers(db, doc, links, from);
  styles(db, doc, links, from);

  std::map<std::string, LayerId> toModelLayer;
  std::map<LayerId, std::string> toDrawingLayer;
  for (auto& p : links.layers) toModelLayer[draft::lower(p.drawing)] = p.model, toDrawingLayer[p.model] = p.drawing;
  auto dress = [&](Object& o, const Entity& e) {
    if (auto l = toModelLayer.find(draft::lower(e.props.layer)); l != toModelLayer.end()) o.layer = l->second;
    if (e.props.trueColor || (e.props.color > 0 && e.props.color < 256)) o.color = colorOf(e.props.color, e.props.trueColor);
    else o.color.reset();
  };
  auto describe = [&](Entity& e, const Object& o) {
    if (auto l = toDrawingLayer.find(o.layer); l != toDrawingLayer.end()) e.props.layer = l->second;
    if (!o.color) e.props.color = draft::kByLayer, e.props.trueColor.reset();
    else if (!(colorOf(e.props.color, e.props.trueColor) == *o.color) || e.props.color == draft::kByLayer) indexOf(*o.color, e.props.color, e.props.trueColor);
  };

  std::vector<Links::Item> kept;
  std::unordered_set<ObjectId> heldObj;
  std::unordered_set<draft::Id> heldEnt;
  std::vector<ObjectId> dropObj;
  std::vector<draft::Id> dropEnt;

  for (auto& item : links.items) {
    const Entity* e = db.get(item.ent);
    if (e && !e->space.empty()) e = nullptr;
    ObjectPtr o = doc.get(item.obj);
    if (o && o->space != 0) o = nullptr;
    const bool entChanged = e && db.rev(item.ent) != item.entRev;
    const bool objChanged = o && o->revision != item.objRev;
    if (!e || !o) {
      // Gone on one side. A change made on the side being left brings it back.
      if (!e && o && !(objChanged && from == Side::Model && !item.owned)) dropObj.push_back(item.obj);
      if (!o && e && !(entChanged && from == Side::Drawing)) dropEnt.push_back(item.ent);
      continue;
    }
    bool drawingWins = entChanged && (!objChanged || from == Side::Drawing || item.owned);
    if (item.owned && objChanged) drawingWins = true;   // shown only: the drawing says how it looks
    Object made;
    const bool isNote = (drawingWins || (item.owned && !o->annotation)) && note(*e, db.tables(), doc, mm, made);
    if (isNote) drawingWins = true;                     // files of earlier versions had only its picture
    if (drawingWins) {
      bool owned = false;
      const TopoDS_Shape s = isNote ? made.shape : shapeOf(*e, db.tables(), mm, &owned, glyphs);
      if (s.IsNull()) {
        dropObj.push_back(item.obj);
        continue;
      }
      Object next = *o;
      next.shape = s;
      next.annotation = made.annotation;
      next.names = {};
      next.history.reset();
      dress(next, *e);
      next.locked = owned ? std::uint8_t(1) : item.owned ? std::uint8_t(0) : o->locked;
      doc.replace(item.obj, std::move(next));
      item.owned = owned;
      ++r.changedInModel;
    } else if (objChanged) {
      Entity next = *e;
      if (!o->shape.IsPartner(item.shape) || !(o->shape.Location() == item.shape.Location())) {
        const auto g = entityOf(*o, mm);
        if (!g) {   // it is no flat curve any more: it lives in the model alone now
          dropEnt.push_back(item.ent);
          continue;
        }
        reshape(next, *g);
      }
      describe(next, *o);
      if (!(next == *e)) {
        db.set(item.ent, next);
        ++r.changedInDrawing;
      }
    }
    heldObj.insert(item.obj);
    heldEnt.insert(item.ent);
    kept.push_back(item);
  }
  for (auto id : dropObj)
    if (doc.get(id)) doc.remove(id), ++r.removedInModel;
  for (auto id : dropEnt)
    if (db.get(id)) db.erase(id), ++r.removedInDrawing;

  // New in the drawing.
  const std::vector<draft::Id> order = db.orderOf("");
  for (auto id : order) {
    if (heldEnt.count(id)) continue;
    const Entity* e = db.get(id);
    if (!e) continue;
    bool owned = false;
    Object o;
    if (!note(*e, db.tables(), doc, mm, o)) o.shape = shapeOf(*e, db.tables(), mm, &owned, glyphs);
    if (o.shape.IsNull()) continue;
    dress(o, *e);
    o.locked = owned ? 1 : 0;
    if (db.hidden.count(id)) o.hidden = 1;
    const ObjectId made = doc.add(std::move(o));
    heldObj.insert(made);
    heldEnt.insert(id);
    Links::Item item;
    item.obj = made, item.ent = id, item.owned = owned;
    kept.push_back(item);
    ++r.madeInModel;
  }
  // New in the model.
  std::vector<ObjectPtr> fresh;
  for (auto& [id, o] : doc.state().objects)
    if (!heldObj.count(id)) fresh.push_back(o);
  db.asGiven = true;
  for (auto& o : fresh) {
    auto e = entityOf(*o, mm);
    if (!e) continue;
    e->props = db.tables().current;
    describe(*e, *o);
    const draft::Id id = db.add(std::move(*e));
    Links::Item item;
    item.obj = o->id, item.ent = id;
    kept.push_back(item);
    ++r.madeInDrawing;
  }
  db.asGiven = false;

  // Hidden and shown is not part of undo in the drawing.
  for (auto& item : kept) {
    const ObjectPtr o = doc.get(item.obj);
    if (!o) continue;
    const bool inModel = o->hidden != 0, inDrawing = db.hidden.count(item.ent) != 0;
    if (inModel == inDrawing) continue;
    if (from == Side::Model) {
      if (inModel) db.hidden.insert(item.ent);
      else db.hidden.erase(item.ent);
    } else {
      Object next = *o;
      next.hidden = inDrawing ? 1 : 0;
      doc.replace(item.obj, std::move(next));
    }
  }

  db.commit();
  doc.commit();
  for (auto& item : kept) {
    item.entRev = db.rev(item.ent);
    if (const ObjectPtr o = doc.get(item.obj)) item.objRev = o->revision, item.shape = o->shape;
  }
  links.items = std::move(kept);
  db.space = space;
  doc.peekView(view);
  return r;
}

std::string writeLinks(const Links& links, const draft::MemDb& db) {
  std::unordered_map<draft::Id, std::size_t> place;
  const auto& order = db.orderOf("");
  for (std::size_t i = 0; i < order.size(); ++i) place[order[i]] = i;
  nlohmann::json j;
  j["items"] = nlohmann::json::array();
  for (auto& i : links.items)
    if (auto p = place.find(i.ent); p != place.end()) j["items"].push_back({i.obj, p->second, i.owned});
  j["layers"] = nlohmann::json::array();
  for (auto& l : links.layers) j["layers"].push_back({l.model, l.drawing, l.color.toHex(), l.visible, l.locked});
  j["count"] = order.size();
  return j.dump();
}

void readLinks(Links& links, const std::string& text, const draft::MemDb& db, Document& doc) {
  links = {};
  const auto j = nlohmann::json::parse(text, nullptr, false);
  if (!j.is_object()) return;
  const auto& order = db.orderOf("");
  // A drawing that lost or gained something on the way cannot be matched by place.
  if (j.value("count", std::size_t(0)) != order.size()) return;
  for (auto& i : j.value("items", nlohmann::json::array())) {
    const ObjectId obj = i[0].get<ObjectId>();
    const std::size_t p = i[1].get<std::size_t>();
    const ObjectPtr o = doc.get(obj);
    if (!o || p >= order.size()) continue;
    links.items.push_back({obj, order[p], o->revision, db.rev(order[p]), o->shape, i[2].get<bool>()});
  }
  for (auto& l : j.value("layers", nlohmann::json::array()))
    links.layers.push_back({l[0].get<LayerId>(), l[1].get<std::string>(), Color::fromHex(l[2].get<std::string>()), l[3].get<bool>(), l[4].get<bool>()});
  shareLetters(db, doc, links);
  for (auto& item : links.items)
    if (const ObjectPtr o = doc.get(item.obj)) item.objRev = o->revision, item.shape = o->shape;
}

}  // namespace ak::onefile
