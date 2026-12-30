// Akriti core: dimensions, text, leaders, their styles, and the small drafting tools around them.
#include <regex>
#include <akriti/annotation.hpp>
#include <akriti/mesh.hpp>
#include <akriti/modelling.hpp>
#include <akriti/surfaces.hpp>

#include "xform.hpp"

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_UniformAbscissa.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GeomLProp_CLProps.hxx>
#include <TopExp.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ak {

using namespace cmdutil;
using xf::keyed;
using Next = std::optional<InputSpec>;
using Opt = OptionSpec;

namespace {

void addCmd(CommandRegistry& r, CommandDef d) { r.add(std::move(d)); }
bool isNote(const Object& o) { return o.annotation.has_value(); }
bool isDim(const Object& o) { return o.annotation && drafting::isDimension(*o.annotation); }
std::string num9(double v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.9g", v);
  return b;
}
// "\n" typed on the command line is a new line and "\t" a tab. One more backslash in front keeps
// the letters: C:\\new for C:\new.
std::string unescape(const std::string& s) {
  std::string out;
  for (std::size_t i = 0; i < s.size();) {
    std::size_t k = i;
    while (k < s.size() && s[k] == '\\') ++k;
    const std::size_t n = k - i;
    if (n && k < s.size() && (s[k] == 'n' || s[k] == 't')) {
      out += n == 1 ? std::string(1, s[k] == 'n' ? '\n' : '\t') : std::string(n - 1, '\\') + s[k];
      i = k + 1;
    } else if (n) {
      out.append(n, '\\'), i = k;
    } else {
      out += s[i++];
    }
  }
  return out;
}
std::string escape(const std::string& s) {
  std::string out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\n') out += "\\n";
    else if (s[i] == '\t') out += "\\t";
    else out += s[i];
    if (s[i] == '\\' && i + 1 < s.size() && (s[i + 1] == 'n' || s[i + 1] == 't')) out += '\\';
  }
  return out;
}

std::string lower(std::string s) {
  for (auto& ch : s) ch = char(std::tolower((unsigned char)ch));
  return s;
}
// Points at equal steps along a curve.
std::vector<Vec3> along(const TopoDS_Shape& s, int steps) {
  TopTools_ListOfShape l;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) l.Append(e.Current());
  BRepBuilderAPI_MakeWire mw;
  mw.Add(l);
  if (!mw.IsDone()) throw GeometryError("pick one connected curve");
  BRepAdaptor_CompCurve c(mw.Wire());
  GCPnts_UniformAbscissa u(c, steps + 1, 1e-6);
  if (!u.IsDone()) throw GeometryError("could not divide the curve");
  std::vector<Vec3> out;
  for (int i = 1; i <= u.NbPoints(); ++i) out.push_back(occ::toVec(c.Value(u.Parameter(i))));
  return out;
}

// ---- round things
struct Round {
  Vec3 centre, on, a, b, normal;   // a and b: the ends of an arc
  double r = 0;
  bool closed = false;
};
std::optional<Round> roundOf(const TopoDS_Shape& s) {
  Round out;
  int edges = 0;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
    BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
    if (c.GetType() != GeomAbs_Circle) return std::nullopt;
    gp_Circ k = c.Circle();
    Vec3 ctr = occ::toVec(k.Location());
    if (edges++ && ((ctr - out.centre).length() > 1e-4 || std::abs(out.r - k.Radius()) > 1e-4)) return std::nullopt;
    if (edges == 1) {
      out.centre = ctr, out.r = k.Radius(), out.normal = occ::toVec(k.Axis().Direction());
      out.a = out.on = occ::toVec(c.Value(c.FirstParameter()));
      out.b = occ::toVec(c.Value(c.LastParameter()));
    } else {
      out.b = occ::toVec(c.Value(c.LastParameter()));
    }
  }
  if (!edges) return std::nullopt;
  out.closed = (out.a - out.b).length() < 1e-6;
  return out;
}
// The circle that fits a curve best at the point nearest p.
std::optional<Round> roundAt(const TopoDS_Shape& s, const Vec3& p) {
  if (auto k = roundOf(s)) {
    Vec3 n = k->normal, d = p - k->centre;
    d = d - n * d.dot(n);
    if (d.length() > 1e-9) k->on = k->centre + d.normalized() * k->r;
    return k;
  }
  double best = 1e300;
  std::optional<Round> out;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
    double f, l;
    auto c = BRep_Tool::Curve(TopoDS::Edge(e.Current()), f, l);
    if (c.IsNull()) continue;
    double t = f, d = 1e300;
    for (int pass = 0; pass < 6; ++pass) {
      double lo = pass ? t - (l - f) / std::pow(20, pass) : f, hi = pass ? t + (l - f) / std::pow(20, pass) : l;
      for (int i = 0; i <= 40; ++i) {
        double u = std::clamp(lo + (hi - lo) * i / 40, f, l), q = (occ::toVec(c->Value(u)) - p).length();
        if (q < d) d = q, t = u;
      }
    }
    if (d >= best) continue;
    GeomLProp_CLProps pr(c, t, 2, 1e-9);
    if (!pr.IsTangentDefined() || pr.Curvature() < 1e-9) continue;
    gp_Pnt ctr;
    pr.CentreOfCurvature(ctr);
    best = d;
    Round k;
    k.centre = occ::toVec(ctr), k.on = occ::toVec(c->Value(t)), k.r = 1 / pr.Curvature(), k.a = k.b = k.on;
    out = k;
  }
  return out;
}
bool closedMesh(const Object& o) {
  auto m = mesh::of(o.shape);
  return m && mesh::closed(*m);
}
// The layer of SetDimensionLayer: by its name, or by its number when it was renamed since.
const Layer* dimensionLayer(const Document& d) {
  auto& notes = d.state().notes;
  auto it = notes.find("akriti.dimensionLayer");
  if (it == notes.end()) return nullptr;
  if (auto* l = d.layerByName(it->second)) return l;
  auto id = notes.find("akriti.dimensionLayerId");
  return id == notes.end() ? nullptr : d.layer(LayerId(std::atoi(id->second.c_str())));
}
bool curveOnly(const Object& o) { return isCurve(o) && !o.annotation; }

// ---- making them
Opt styleOption(const Answers& a) {
  std::vector<std::string> n;
  for (auto& s : annotation::styles(a.doc)) n.push_back(s.name);
  auto cur = a.doc.state().annotationStyle;
  if (std::find(n.begin(), n.end(), cur) == n.end()) cur = "Default";
  Opt o = Opt::list("AnnotationStyle", n, cur).as("Style");
  o.remember = false;  // the current style says which
  return o;
}

// A dimension lies on the construction plane's direction, through its first point.
Annotation sketch(const Answers& a, const std::string& kind, std::vector<Vec3> pts) {
  Annotation n;
  n.kind = kind;
  n.points = std::move(pts);
  n.plane = a.cplane;
  if (!n.points.empty()) n.plane.origin = n.points[0];
  if (kind == "Text" || kind == "Leader" || kind == "Dot" || kind == "Table") n.text = "";
  auto s = a.opt("AnnotationStyle");
  n.style = s.empty() ? a.doc.state().annotationStyle : s;
  return n;
}
// The letters of a dimension are 3.5 mm: right for a part in the hand, too small to see on a
// room. Where neither the style nor the dimension says a scale, one is taken from the size of
// what is there, in the usual steps (1:1, 1:2, 1:5 ...).
double scaleToRead(const Document& doc, const Annotation& n) {
  BBox all;
  for (const Vec3& p : n.points) all.add(p);
  for (auto& [id, o] : doc.state().objects)
    if (o->space == 0 && !o->annotation && !o->light && !o->clip && !o->shape.IsNull()) all.add(geom::boundingBox(o->shape));
  if (!all.valid()) return 1;
  // Small things keep 1:1. From two metres across, the letters are about a fortieth of the model,
  // so that a room is drawn at the 1:50 it would be plotted at.
  const double across = all.diagonal() * annotation::modelMm(n);
  if (across < 2000) return 1;
  const double want = across / 40 / annotation::number(n, "TextHeight");
  double best = 1;
  for (double step : {10.0, 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0})
    if (want >= step * 0.75) best = step;
  // One size of letters in a model: the last one's, unless the model has far outgrown it.
  double last = 0;
  for (auto& [id, o] : doc.state().objects)
    if (o->space == 0 && o->annotation && o->annotation->style == n.style) {
      if (auto k = o->annotation->overrides.find("ModelScale"); k != o->annotation->overrides.end()) last = std::atof(k->second.c_str());
      else if (o->annotation->autoScale != 1) last = o->annotation->autoScale;
    }
  if (last > 0 && best <= last * 5 && last <= best * 5) return last;
  return best;
}

void finish(const Document& doc, Annotation& n) {
  // On a page over a detail, a dimension measures the model behind it.
  n.measureScale = measureScaleAt(doc, n);
  if (auto in = detailUnder(doc, n)) n.through = in->id;
  if (doc.view().space() != 0) n.styled["OnPage"] = std::to_string(doc.view().space());
  annotation::resolve(doc, n);
  // Sizes on a page are sizes on paper: the scale for the model is not for them.
  if (doc.view().space() != 0 && annotation::number(n, "ModelScale") != 1) annotation::override_(n, "ModelScale", "1");
  const AnnotationStyle* style = annotation::find(doc, n.style);
  // Text typed with a height of its own has the height that was asked for.
  const bool sized = (n.kind == "Text" && n.overrides.count("TextHeight")) || n.kind == "Dot" || (doc.view().space() == 0 && n.through);
  if (doc.view().space() == 0 && !sized && !n.overrides.count("ModelScale") && !(style && style->set.count("ModelScale"))) n.autoScale = std::max(1.0, scaleToRead(doc, n));
}
// `on`: the objects it was made from, for its points to follow.
ObjectId keep(CommandContext& c, Annotation n, const std::vector<ObjectId>& on = {}) {
  finish(c.doc(), n);
  if (annotation::tying() && !annotation::tie(c.doc(), n, on) && !on.empty()) annotation::tie(c.doc(), n);
  bool split = false;
  detailUnder(c.doc(), n, &split);
  if (split && drafting::isDimension(n) && n.kind != "Angle" && n.kind != "CentreMark")
    c.print("Its points do not lie in one detail with a scale, so it measures the paper");
  Object o;
  o.shape = drafting::build(n);
  o.annotation = n;
  o.layer = c.doc().state().currentLayer;
  ObjectId id = c.doc().add(o);
  if (drafting::isDimension(n)) {
    if (auto* l = dimensionLayer(c.doc())) {
      Object k = *c.doc().get(id);
      k.layer = l->id;
      c.doc().replace(id, k);
    }
  }
  c.created.push_back(id);
  return id;
}
void show(const Answers& a, CommandPreview& out, Annotation n) {
  finish(a.doc, n);
  out.notes.push_back(std::move(n));
}

// ---------------------------------------------------------------- linear dimensions

// The dimensions a run of the command makes: one, or a chain of them.
std::vector<Annotation> linearNotes(const Answers& a, const std::string& kind) {
  std::vector<Annotation> out;
  Vec3 p1 = a.point("p1"), p2 = a.point("p2");
  Vec3 loc = a.point("loc");
  const Plane& pl = a.cplane;
  std::string k = kind, dir = a.opt("Direction");
  Vec3 along;
  if (kind == "Rotated") {
    double t = a.isNumber("turn") ? a.number("turn") : xf::angleOn(pl, a.point("turn"), a.point("turn2"));
    t *= kPi / 180;
    along = pl.xAxis * std::cos(t) + pl.yAxis * std::sin(t);
  } else if (kind == "Linear") {
    along = dir == "Horizontal" ? pl.xAxis : dir == "Vertical" ? pl.yAxis : drafting::linearAxis(pl, p1, p2, loc);
    if (dir == "Horizontal" || dir == "Vertical" || a.has("more")) k = "Rotated";
  } else {
    along = xf::alongPlane(pl, p2 - p1).normalized();
    if (a.has("more")) k = "Rotated";
  }
  auto one = [&](const Vec3& q1, const Vec3& q2, const Vec3& at) {
    auto n = sketch(a, k, {q1, q2, at});
    if (k == "Rotated") n.points.push_back(q1 + along);
    out.push_back(n);
  };
  one(p1, p2, loc);
  auto more = a.points("more");
  if (a.on("Baseline")) {
    auto look = out[0];
    annotation::resolve(a.doc, look);
    double step = annotation::number(look, "BaselineSpacing") * annotation::number(look, "ModelScale") / annotation::sizeMm(look);
    Vec3 up = pl.normal().cross(along).normalized();
    if ((loc - p1).dot(up) < 0) up = -up;
    for (std::size_t i = 0; i < more.size(); ++i) one(p1, more[i], loc + up * (step * double(i + 1)));
  } else {
    Vec3 from = p2;
    for (auto& q : more) one(from, q, loc), from = q;
  }
  return out;
}

void addLinear(CommandRegistry& r, const char* name, std::vector<std::string> aliases, const char* help, const std::string& kind) {
  CommandDef d;
  d.name = name, d.aliases = std::move(aliases), d.help = help, d.group = "Drafting";
  d.inputs = {pt("First dimension point"), pt("Second dimension point"), pt("Dimension line location")};
  d.next = [kind](const Answers& a) -> Next {
    std::vector<Opt> o{styleOption(a)};
    if (kind == "Rotated" && !a.has("turn")) {
      auto s = keyed(pt("Rotation angle, or first point of the direction"), "turn", o);
      s.orNumber = true;
      return s;
    }
    if (kind == "Rotated" && a.isPoint("turn") && !a.has("turn2")) return keyed(pt("Second point of the direction"), "turn2", o);
    if (a.on("Object") && !a.has("crv")) {
      auto s = obj1("Select the line, curve or edge to dimension", curveOnly);
      s.acceptEdges = s.acceptSegments = true;
      return keyed(s, "crv");
    }
    std::vector<Opt> chain = o;
    chain.push_back(Opt::toggle("Continue", false));
    chain.push_back(Opt::toggle("Baseline", false));
    if (!a.has("p1") && !a.has("crv")) {
      auto f = chain;
      f.insert(f.begin(), Opt::action("Object"));
      return keyed(pt("First dimension point"), "p1", f);
    }
    if (!a.has("p2") && !a.has("crv")) return keyed(pt("Second dimension point"), "p2", chain);
    if (!a.has("loc")) {
      auto f = chain;
      if (kind == "Linear") f.push_back(Opt::list("Direction", {"Automatic", "Horizontal", "Vertical"}, "Automatic"));
      auto s = keyed(pt("Dimension line location"), "loc", f);
      s.rubberBand = false;
      return s;
    }
    if ((a.on("Continue") || a.on("Baseline")) && !a.has("more")) {
      auto s = keyed(pt("Next dimension point"), "more", chain);
      s.repeat = true, s.minCount = 0, s.rubberBand = false;
      return s;
    }
    return std::nullopt;
  };
  // With Object, the curve's ends stand in for the two points.
  auto notes = [kind](const Answers& a) {
    if (!a.has("crv")) return linearNotes(a, kind);
    Vec3 e0, e1, t0, t1;
    auto s = shapeOfRef(a.doc, a.object("crv"));
    if (auto k = roundOf(s); k && k->closed) {
      Vec3 loc = a.point("loc");
      auto at = roundAt(s, loc);
      return std::vector<Annotation>{sketch(a, "Diameter", {at->centre, at->on, loc})};
    }
    mdl::curveEnds(s, e0, e1, t0, t1);
    std::vector<std::string> keys{"p1", "p2", "loc"};
    std::vector<InputValue> values{e0, e1, a.point("loc")};
    if (a.has("more")) keys.push_back("more"), values.push_back(a.points("more"));
    if (a.isNumber("turn")) keys.push_back("turn"), values.push_back(a.number("turn"));
    if (a.isPoint("turn")) keys.push_back("turn"), values.push_back(a.point("turn"));
    if (a.isPoint("turn2")) keys.push_back("turn2"), values.push_back(a.point("turn2"));
    Answers b(a.doc, a.cplane, keys, values, a.options(), a.startCPlane, a.view);
    return linearNotes(b, kind);
  };
  d.run = [notes](CommandContext& c) {
    auto a = c.a();
    auto ns = notes(a);
    for (auto& n : ns) keep(c, n, a.has("crv") ? std::vector<ObjectId>{a.object("crv")} : std::vector<ObjectId>{});
    if (ns.size() == 1) c.resultMessage = c.doc().get(c.created.back())->annotation->display;
  };
  d.preview = [notes](CommandContext& c, CommandPreview& out) {
    auto a = c.a();
    if (!a.has("loc")) {
      if (a.isPoint("p1") && a.isPoint("p2")) out.lines.push_back({a.point("p1"), a.point("p2")});
      return;
    }
    for (auto& n : notes(a)) show(a, out, n);
  };
  addCmd(r, d);
}

// ---------------------------------------------------------------- radius and diameter

void addRound(CommandRegistry& r, const char* name, std::vector<std::string> aliases, const char* help, const std::string& kind) {
  CommandDef d;
  d.name = name, d.aliases = std::move(aliases), d.help = help, d.group = "Drafting";
  auto pick = [] {
    auto s = obj1("Select curve for the dimension", curveOnly);
    s.acceptEdges = s.acceptSegments = true;
    return s;
  };
  d.inputs = {pick(), pt("Location for the dimension text")};
  d.next = [pick](const Answers& a) -> Next {
    std::vector<Opt> o{styleOption(a), Opt::toggle("PointOnCurve", false)};
    if (!a.has("crv")) return keyed(pick(), "crv", o);
    auto s = shapeOfRef(a.doc, a.object("crv"));
    if ((a.on("PointOnCurve") || !roundOf(s)) && !a.has("on")) {
      auto q = keyed(pt("Point on the curve"), "on", o);
      q.onShape = s, q.rubberBand = false;
      return q;
    }
    if (!a.has("loc")) {
      auto q = keyed(pt("Location for the dimension text"), "loc", o);
      q.rubberBand = false;
      return q;
    }
    return std::nullopt;
  };
  auto make = [kind](const Answers& a) {
    auto s = shapeOfRef(a.doc, a.object("crv"));
    Vec3 loc = a.point("loc");
    auto k = roundAt(s, a.has("on") ? a.point("on") : loc);
    if (!k) throw GeometryError("the curve is straight there; pick a bend, a circle or an arc");
    // Measured in the circle's own plane, so it reads true from any view.
    auto n = sketch(a, kind, {k->centre, k->on, loc});
    if (auto p = drafting::planeOf(s, a.cplane); p && std::abs(p->normal().dot(a.cplane.normal())) < 0.9999) {
      p->origin = k->centre;
      n.plane = *p;
      n.points[2] = loc - p->normal() * (loc - k->centre).dot(p->normal());
    }
    return n;
  };
  d.run = [make](CommandContext& c) {
    keep(c, make(c.a()), {c.a().object("crv")});
    c.resultMessage = c.doc().get(c.created.back())->annotation->display;
  };
  d.preview = [make](CommandContext& c, CommandPreview& out) {
    auto a = c.a();
    if (a.has("loc")) show(a, out, make(a));
  };
  addCmd(r, d);
}

// ---------------------------------------------------------------- text

// The settings of a text that its command offers, as options of a window.
struct TextSetting {
  const char* option;
  const char* key;
};
const TextSetting kTextSettings[] = {{"TextHeight", "TextHeight"}, {"Font", "Font"}, {"Bold", "Bold"}, {"Italic", "Italic"},
                                     {"Horizontal", "HorizontalAlign"}, {"Vertical", "VerticalAlign"}, {"WrapWidth", "WrapWidth"},
                                     {"Mask", "Mask"}, {"Frame", "MaskFrame"}};

std::vector<Opt> settingOptions(const Answers& a, const Annotation* from = nullptr) {
  Annotation base;
  if (from) base = *from;
  else base.style = a.opt("AnnotationStyle").empty() ? a.doc.state().annotationStyle : a.opt("AnnotationStyle");
  annotation::resolve(a.doc, base);
  std::vector<Opt> out;
  for (auto& s : kTextSettings) {
    auto* f = annotation::styleField(s.key);
    std::string v = annotation::value(base, s.key);
    Opt o = f->kind == annotation::StyleField::Toggle ? Opt::toggle(s.option, v == "Yes")
            : f->kind == annotation::StyleField::List ? Opt::list(s.option, f->choices, v)
            : f->kind == annotation::StyleField::Number ? Opt::number(s.option, v)
                                                        : Opt::text(s.option, v);
    o.remember = false;
    out.push_back(o.as(f->label));
  }
  return out;
}
void applySettings(const Answers& a, Annotation& n) {
  annotation::resolve(a.doc, n);
  for (auto& s : kTextSettings)
    if (auto v = a.opt(s.option); !v.empty()) annotation::override_(n, s.key, v);
}
std::string wordsOf(const Answers& a) { return a.has("text") ? unescape(a.text("text")) : unescape(a.opt("Text")); }
Opt wordsOption(const std::string& now = "") {
  auto o = Opt::text("Text", now, false);
  return o.as("Text");
}
Opt turnOption() {
  auto o = Opt::number("Rotation", "0").as("Turned by, degrees");
  o.remember = false;
  return o;
}
Plane turned(const Answers& a, Plane p) {
  const double t = a.num("Rotation", 0) * kPi / 180;
  const Vec3 x = p.xAxis, y = p.yAxis;
  p.xAxis = x * std::cos(t) + y * std::sin(t), p.yAxis = y * std::cos(t) - x * std::sin(t);
  return p;
}
// The words, typed on the command line or in the window.
InputSpec wordsInput(const Answers& a, std::vector<Opt> options, const std::string& def = "") {
  auto s = text("Text", a.opt("Text").empty() ? def : a.opt("Text"));
  s.window = true;
  options.insert(options.begin(), wordsOption(def));
  return keyed(s, "text", options);
}

// Pieces of an annotation as objects of their own.
std::vector<Object> pieces(const Document& doc, const Object& src) {
  std::vector<Object> out;
  Object base = src;
  base.id = kNoObject, base.annotation.reset(), base.names = {}, base.history.reset();
  for (TopExp_Explorer e(src.shape, TopAbs_EDGE); e.More(); e.Next()) {
    base.shape = e.Current();
    out.push_back(base);
  }
  for (auto& f : src.annotation->fills) {
    if (f.mask) continue;
    std::vector<TopoDS_Shape> loop;
    BRepBuilderAPI_MakeWire w;
    for (std::size_t i = 0; i < f.loop.size(); ++i) {
      Vec3 p = f.loop[i], q = f.loop[(i + 1) % f.loop.size()];
      if ((q - p).length() > 1e-7) w.Add(BRepBuilderAPI_MakeEdge(occ::P(p), occ::P(q)).Edge());
    }
    if (!w.IsDone()) continue;
    auto h = hatching::make(doc, hatching::region({w.Wire()})[0], "Solid", 1, 0, f.loop[0], src.annotation->plane);
    Object o = base;
    o.shape = h.shape, o.drafting = h.drafting;
    out.push_back(o);
  }
  if (src.annotation->kind == "Text") {
    base.shape = annotation::outlines(*src.annotation, false);
    for (auto& p : geom::explode({base.shape, {}})) {
      Object o = base;
      o.shape = p.shape;
      out.push_back(o);
    }
  } else {
    for (auto& run : src.annotation->runs) {
      Annotation t;
      t.kind = "Text", t.text = run.text, t.style = src.annotation->style;
      t.points = {run.at};
      t.plane = {run.at, run.dir, src.annotation->plane.normal().cross(run.dir).normalized()};
      if (src.annotation->styled.count("OnPage")) t.styled["OnPage"] = src.annotation->styled.at("OnPage");
      annotation::resolve(doc, t);
      annotation::override_(t, "TextHeight", num9(run.height * annotation::sizeMm(t) / annotation::number(t, "ModelScale")));
      annotation::override_(t, "HorizontalAlign", run.align < 0 ? "Left" : run.align > 0 ? "Right" : "Center");
      annotation::override_(t, "VerticalAlign", "Bottom");
      if (run.look & 1) annotation::override_(t, "Bold", "Yes");
      if (run.look & 2) annotation::override_(t, "Italic", "Yes");
      Object o = base;
      o.shape = drafting::build(t);
      o.annotation = t;
      out.push_back(o);
    }
  }
  return out;
}

void changeNotes(CommandContext& c, const std::vector<ObjectId>& ids, const std::function<void(Annotation&)>& f) {
  int n = 0;
  for (auto id : ids) {
    auto o = c.doc().get(id);
    if (!o || !o->annotation) continue;
    Object k = *o;
    f(*k.annotation);
    annotation::resolve(c.doc(), *k.annotation);
    k.shape = drafting::build(*k.annotation);
    if (k.annotation == o->annotation) continue;
    c.doc().replace(id, k);
    c.created.push_back(id);
    ++n;
  }
  c.resultMessage = std::to_string(n) + (n == 1 ? " object" : " objects") + " changed";
}

InputSpec notesInput(const std::string& prompt, bool dims = false) {
  auto s = objs(prompt, dims ? isDim : isNote);
  return s;
}

}  // namespace

std::vector<Object> explodedAnnotation(const Document& doc, const Object& o) { return pieces(doc, o); }

void registerAnnotationCommands(CommandRegistry& r) {
  addLinear(r, "Dim", {"DimLinear", "Dimension"}, "Horizontal or vertical dimension; Continue and Baseline make a chain", "Linear");
  addLinear(r, "DimAligned", {"DimA"}, "Dimension along the line between two points", "Aligned");
  addLinear(r, "DimRotated", {}, "Dimension measured in a direction you give", "Rotated");
  addRound(r, "DimRadius", {"DimR"}, "Radius of a circle, an arc or a bend in a curve", "Radius");
  addRound(r, "DimDiameter", {"DimD"}, "Diameter of a circle, an arc or a bend in a curve", "Diameter");

  // ---- DimAngle
  {
    CommandDef d;
    d.name = "DimAngle", d.aliases = {"DimAngular"}, d.group = "Drafting";
    d.help = "Angle of an arc, between two lines, or from three points";
    auto pick = [](const std::string& p) {
      auto s = obj1(p, curveOnly);
      s.acceptEdges = s.acceptSegments = true;
      return s;
    };
    d.inputs = {pick("Select an arc or the first line"), pick("Select the second line"), pt("Dimension location")};
    d.next = [pick](const Answers& a) -> Next {
      std::vector<Opt> o{styleOption(a)};
      if (a.on("Points")) {
        if (!a.has("v")) return keyed(pt("Vertex of the angle"), "v", o);
        if (!a.has("p1")) return keyed(pt("Point in the first direction"), "p1", o);
        if (!a.has("p2")) {
          auto s = keyed(pt("Point in the second direction"), "p2", o);
          s.from = a.point("v");
          return s;
        }
      } else {
        auto f = o;
        f.push_back(Opt::action("Points"));
        if (!a.has("l1")) return keyed(pick("Select an arc or the first line"), "l1", f);
        if (!roundOf(shapeOfRef(a.doc, a.object("l1"))) && !a.has("l2")) return keyed(pick("Select the second line"), "l2", o);
      }
      if (!a.has("loc")) {
        auto s = keyed(pt("Dimension location"), "loc", o);
        s.rubberBand = false;
        return s;
      }
      return std::nullopt;
    };
    auto make = [](const Answers& a) {
      Vec3 loc = a.point("loc");
      if (a.has("v")) return sketch(a, "Angle", {a.point("v"), a.point("p1"), a.point("p2"), loc});
      auto s1 = shapeOfRef(a.doc, a.object("l1"));
      if (auto k = roundOf(s1)) {
        if (k->closed) throw GeometryError("a full circle has no angle; pick an arc or two lines");
        auto n = sketch(a, "Angle", {k->centre, k->a, k->b, loc});
        if (auto p = drafting::planeOf(s1, a.cplane)) p->origin = k->centre, n.plane = *p;
        // The side the arc is on, wherever the location is clicked: beyond it, or outside for the rest of the turn.
        return n;
      }
      Vec3 a0, a1, b0, b1, t0, t1;
      mdl::curveEnds(s1, a0, a1, t0, t1);
      mdl::curveEnds(shapeOfRef(a.doc, a.object("l2")), b0, b1, t0, t1);
      const Plane& pl = a.cplane;
      auto flat = [&](const Vec3& p) { return std::pair{(p - pl.origin).dot(pl.xAxis), (p - pl.origin).dot(pl.yAxis)}; };
      auto [x1, y1] = flat(a0);
      auto [x2, y2] = flat(a1);
      auto [x3, y3] = flat(b0);
      auto [x4, y4] = flat(b1);
      double det = (x2 - x1) * (y4 - y3) - (y2 - y1) * (x4 - x3);
      if (std::abs(det) < 1e-9 * (a1 - a0).length() * (b1 - b0).length()) throw GeometryError("the two lines are parallel");
      double t = ((x3 - x1) * (y4 - y3) - (y3 - y1) * (x4 - x3)) / det;
      Vec3 v = pl.toWorld(x1 + (x2 - x1) * t, y1 + (y2 - y1) * t, (a0 - pl.origin).dot(pl.normal()));
      // Of the four corners where the lines cross, the one the location is in.
      Vec3 da = (a1 - a0).normalized(), db = (b1 - b0).normalized(), q = xf::alongPlane(pl, loc - v);
      auto [ax, ay] = std::pair{da.dot(pl.xAxis), da.dot(pl.yAxis)};
      auto [bx, by] = std::pair{db.dot(pl.xAxis), db.dot(pl.yAxis)};
      double k = ax * by - ay * bx, qx = q.dot(pl.xAxis), qy = q.dot(pl.yAxis);
      double u = (qx * by - qy * bx) / k, w = (ax * qy - ay * qx) / k;
      auto leg = [&](const Vec3& e0, const Vec3& e1, Vec3 dir, double sign) {
        dir = dir * (sign < 0 ? -1 : 1);
        double l = std::max((e0 - v).dot(dir), (e1 - v).dot(dir));
        return v + dir * std::max(l, 1e-3);
      };
      return sketch(a, "Angle", {v, leg(a0, a1, da, u), leg(b0, b1, db, w), loc});
    };
    d.run = [make](CommandContext& c) {
      auto a = c.a();
      std::vector<ObjectId> on;
      for (const char* k : {"l1", "l2"})
        if (a.has(k)) on.push_back(a.object(k));
      keep(c, make(a), on);
      c.resultMessage = c.doc().get(c.created.back())->annotation->display;
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (a.has("loc")) show(a, out, make(a));
    };
    addCmd(r, d);
  }

  // ---- DimOrdinate
  {
    CommandDef d;
    d.name = "DimOrdinate", d.aliases = {"DimOrd"}, d.group = "Drafting";
    d.help = "Distance from a base point along x or y, at the end of a leader";
    d.inputs = {pt("Dimension location"), pt("Leader end point")};
    d.next = [](const Answers& a) -> Next {
      std::vector<Opt> o{styleOption(a), Opt::list("Direction", {"Automatic", "XDatum", "YDatum"}, "Automatic"),
                         Opt::number("Kink1", "").as("Bend from the text"), Opt::number("Kink2", "").as("Length of the slope")};
      if (a.on("Basepoint") && !a.has("base")) return keyed(pt("Base point"), "base");
      if (!a.has("p")) {
        auto f = o;
        f.insert(f.begin() + 1, Opt::action("Basepoint"));
        return keyed(pt("Dimension location"), "p", f);
      }
      if (!a.has("end")) return keyed(pt("Leader end point"), "end", o);
      return std::nullopt;
    };
    auto make = [](const Answers& a) {
      const Plane& pl = a.cplane;
      Vec3 base = a.has("base") ? a.point("base") : pl.origin, p = a.point("p"), e = a.point("end"), off = e - p;
      std::string dir = a.opt("Direction");
      bool x = dir == "XDatum" || (dir != "YDatum" && std::abs(off.dot(pl.yAxis)) >= std::abs(off.dot(pl.xAxis)));
      auto n = sketch(a, "Ordinate", {base, p, e, base + (x ? pl.xAxis : pl.yAxis)});
      annotation::resolve(a.doc, n);
      for (const char* k : {"Kink1", "Kink2"})
        if (!a.opt(k).empty()) annotation::override_(n, k, a.opt(k));
      return n;
    };
    d.run = [make](CommandContext& c) {
      keep(c, make(c.a()));
      c.resultMessage = c.doc().get(c.created.back())->annotation->display;
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (a.has("end")) show(a, out, make(a));
    };
    addCmd(r, d);
  }

  // ---- DimArea, DimCurveLength, DimVolume
  auto addMeasured = [&](const char* name, const char* help, const char* prompt, const std::string& kind, std::function<bool(const Object&)> fits) {
    CommandDef d;
    d.name = name, d.group = "Drafting", d.help = help;
    auto pick = [prompt, fits, kind] {
      auto s = objs(prompt, fits);
      s.acceptEdges = kind == "CurveLength", s.acceptFaces = kind == "Area";
      return s;
    };
    d.inputs = {pick(), pts("Point on the leader", 1)};
    d.next = [pick](const Answers& a) -> Next {
      std::vector<Opt> o{styleOption(a), Opt::list("Type", {"Leader", "Text"}, "Leader"), Opt::text("Before", ""), Opt::text("After", "")};
      if (!a.has("obj")) return keyed(pick(), "obj", o);
      if (a.opt("Type") == "Text") {
        if (!a.has("at")) return keyed(pt("Text location"), "at", o);
      } else if (!a.has("pts")) {
        auto s = keyed(pts("Point on the leader (arrow first)", 2), "pts", o);
        return s;
      }
      return std::nullopt;
    };
    auto make = [kind](const Answers& a) {
      auto n = sketch(a, kind, a.has("at") ? std::vector<Vec3>{a.point("at")} : a.points("pts"));
      n.refs = a.objects("obj");
      n.text = a.opt("Before") + "<>" + a.opt("After");
      return n;
    };
    d.run = [make](CommandContext& c) {
      keep(c, make(c.a()));
      c.resultMessage = c.doc().get(c.created.back())->annotation->display;
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (a.has("at") || a.points("pts").size() > 1) show(a, out, make(a));
    };
    addCmd(r, d);
  };
  auto notNote = [](const Object& o) { return !o.annotation && notEmpty(o); };
  addMeasured("DimCurveLength", "Length of curves, written on a leader or as text; follows the curves", "Select curves to measure", "CurveLength",
              [](const Object& o) { return curveOnly(o); });
  addMeasured("DimArea", "Area of closed curves, surfaces, solids, meshes or hatches; follows them", "Select objects to measure", "Area",
              [notNote](const Object& o) { return notNote(o) && (hasFaces(o) || o.kind() == GeomKind::Mesh || hatching::isHatch(o) || (isCurve(o) && drafting::isClosed(o.shape))); });
  addMeasured("DimVolume", "Volume of solids and closed meshes, written on a leader or as text; follows them", "Select solids or closed meshes to measure", "Volume",
              [notNote](const Object& o) { return notNote(o) && (isSolid(o) || (o.kind() == GeomKind::Mesh && closedMesh(o))); });

  // ---- DimCreaseAngle
  {
    CommandDef d;
    d.name = "DimCreaseAngle", d.group = "Drafting", d.help = "Angle between two flat faces";
    auto pick = [](const std::string& p) {
      auto s = obj1(p, [](const Object& o) { return hasFaces(o); });
      s.acceptFaces = true;
      return s;
    };
    d.inputs = {pick("Select the first flat face"), pick("Select the second flat face"), pt("Dimension location")};
    d.next = [pick](const Answers& a) -> Next {
      std::vector<Opt> o{styleOption(a)};
      if (!a.has("f1")) return keyed(pick("Select the first flat face"), "f1", o);
      if (!a.has("f2")) return keyed(pick("Select the second flat face"), "f2", o);
      if (!a.has("loc")) {
        auto s = keyed(pt("Dimension location"), "loc", o);
        s.rubberBand = false;
        return s;
      }
      return std::nullopt;
    };
    auto make = [](const Answers& a) {
      auto s1 = shapeOfRef(a.doc, a.object("f1")), s2 = shapeOfRef(a.doc, a.object("f2"));
      auto p1 = drafting::planeOf(s1, a.cplane), p2 = drafting::planeOf(s2, a.cplane);
      if (!p1 || !p2) throw GeometryError("both faces must be flat");
      Vec3 n1 = p1->normal(), n2 = p2->normal(), l = n1.cross(n2);
      if (l.length() < 1e-9) throw GeometryError("the faces are parallel");
      l = l.normalized();
      // The point of the crease nearest the location.
      Vec3 loc = a.point("loc");
      double d1 = n1.dot(p1->origin), d2 = n2.dot(p2->origin), c = n1.dot(n2), k = 1 - c * c;
      Vec3 on = n1 * ((d1 - d2 * c) / k) + n2 * ((d2 - d1 * c) / k);
      Vec3 v = on + l * (loc - on).dot(l);
      auto toward = [&](const TopoDS_Shape& s, const Vec3& n) {
        Vec3 q = geom::boundingBox(s, true).center() - v;
        Vec3 e = l.cross(n).normalized();
        return q.dot(e) < 0 ? -e : e;
      };
      Vec3 e1 = toward(s1, n1), e2 = toward(s2, n2);
      double reach = std::max((loc - v).length(), 1.0);
      auto n = sketch(a, "Angle", {v, v + e1 * reach, v + e2 * reach, loc});
      Vec3 x = (e1 + e2).length() > 1e-6 ? (e1 + e2).normalized() : e1;
      Vec3 z = l.dot(a.view.screen.normal()) < 0 ? -l : l;
      n.plane = {v, z.cross(x).dot(Vec3{0, 0, 1}) >= 0 ? x : -x, {}};
      n.plane.yAxis = z.cross(n.plane.xAxis).normalized();
      return n;
    };
    d.run = [make](CommandContext& c) {
      keep(c, make(c.a()));
      c.resultMessage = c.doc().get(c.created.back())->annotation->display;
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (a.has("loc")) show(a, out, make(a));
    };
    addCmd(r, d);
  }

  // ---- Centermark
  {
    CommandDef d;
    d.name = "Centermark", d.aliases = {"CentreMark"}, d.group = "Drafting", d.help = "Mark the centre of circles and arcs";
    auto pick = [] {
      auto s = objs("Select circles and arcs", [](const Object& o) { return !o.annotation && (hasFaces(o) || roundOf(o.shape).has_value()); });
      s.acceptEdges = s.acceptSegments = true;
      return s;
    };
    d.inputs = {pick()};
    d.next = [pick](const Answers& a) -> Next {
      if (!a.has("obj"))
        return keyed(pick(), "obj", {styleOption(a), Opt::list("Type", {"Mark", "MarkAndLines"}, "MarkAndLines"), Opt::number("Size", "")});
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      auto a = c.a();
      for (auto id : a.objects("obj")) {
        auto s = shapeOfRef(c.doc(), id);
        auto k = roundOf(s);
        if (!k) {
          c.print("one of them is not round; pick its round edge");
          continue;
        }
        auto n = sketch(a, "CentreMark", {k->centre, k->on});
        if (auto p = drafting::planeOf(s, a.cplane)) p->origin = k->centre, n.plane = *p;
        annotation::resolve(c.doc(), n);
        annotation::override_(n, "CentreMark", a.opt("Type"));
        if (!a.opt("Size").empty()) annotation::override_(n, "CentreMarkSize", a.opt("Size"));
        keep(c, n, {id});
      }
    };
    addCmd(r, d);
  }

  // ---- Text
  {
    CommandDef d;
    d.name = "Text", d.aliases = {"T"}, d.group = "Drafting", d.help = "Place text on the construction plane";
    d.inputs = {pt("Start point"), text("Text")};
    d.next = [](const Answers& a) -> Next {
      std::vector<Opt> o = settingOptions(a);
      o.push_back(turnOption());
      o.insert(o.begin(), styleOption(a));
      if (!a.has("at")) {
        o.insert(o.begin(), wordsOption());
        auto s = keyed(pt("Start point of the text"), "at", o);
        s.window = true;
        return s;
      }
      if (!a.has("text") && a.opt("Text").empty()) return wordsInput(a, o);
      return std::nullopt;
    };
    auto make = [](const Answers& a) {
      auto n = sketch(a, "Text", {a.point("at")});
      n.plane = turned(a, n.plane);
      n.text = wordsOf(a);
      applySettings(a, n);
      return n;
    };
    d.run = [make](CommandContext& c) { keep(c, make(c.a())); };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (!a.has("at")) return;
      auto n = make(a);
      if (n.text.empty()) n.text = "Text";
      show(a, out, n);
    };
    addCmd(r, d);
  }

  // ---- Leader
  {
    CommandDef d;
    d.name = "Leader", d.aliases = {"Ld"}, d.group = "Drafting", d.help = "Arrow with a note";
    d.inputs = {pts("Point on the leader (arrow first)", 2), text("Text")};
    auto lineOption = [](const Answers& a) {
      Annotation b;
      b.style = a.opt("AnnotationStyle").empty() ? a.doc.state().annotationStyle : a.opt("AnnotationStyle");
      annotation::resolve(a.doc, b);
      auto o = Opt::list("Line", {"Straight", "Curved", "None"}, annotation::value(b, "LeaderLine"));
      o.remember = false;
      auto w = Opt::list("Arrow", annotation::arrowNames(), annotation::value(b, "LeaderArrow"));
      w.remember = false;
      return std::vector<Opt>{o, w};
    };
    d.next = [lineOption](const Answers& a) -> Next {
      std::vector<Opt> o{styleOption(a)};
      for (auto& x : lineOption(a)) o.push_back(x);
      if (!a.has("pts")) return keyed(pts("Point on the leader (arrow first)", 2), "pts", o);
      if (!a.has("text")) return wordsInput(a, o);
      return std::nullopt;
    };
    auto make = [](const Answers& a) {
      auto n = sketch(a, "Leader", a.points("pts"));
      n.text = wordsOf(a);
      annotation::resolve(a.doc, n);
      if (!a.opt("Line").empty()) annotation::override_(n, "LeaderLine", a.opt("Line"));
      if (!a.opt("Arrow").empty()) annotation::override_(n, "LeaderArrow", a.opt("Arrow"));
      return n;
    };
    d.run = [make](CommandContext& c) { keep(c, make(c.a())); };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (a.points("pts").size() > 1) show(a, out, make(a));
    };
    addCmd(r, d);
  }

  // ---- Dot
  {
    CommandDef d;
    d.name = "Dot", d.aliases = {"TextDot"}, d.group = "Drafting", d.help = "A small label that always faces you and keeps its size on screen";
    d.inputs = {text("Dot text"), pt("Location for the dot")};
    d.next = [](const Answers& a) -> Next {
      if (!a.has("text")) return keyed(text("Dot text"), "text", {Opt::number("TextHeight", "14").as("Height on screen")});
      if (!a.has("at")) return keyed(pt("Location for the dot"), "at");
      return std::nullopt;
    };
    auto make = [](const Answers& a) {
      auto n = sketch(a, "Dot", {a.point("at")});
      n.text = unescape(a.text("text"));
      annotation::resolve(a.doc, n);
      annotation::override_(n, "TextHeight", num9(std::clamp(a.num("TextHeight", 14), 4.0, 200.0)));
      return n;
    };
    d.run = [make](CommandContext& c) { keep(c, make(c.a())); };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (a.has("text") && a.has("at")) show(a, out, make(a));
    };
    addCmd(r, d);
  }

  // ---- ConvertDots
  {
    CommandDef d;
    d.name = "ConvertDots", d.group = "Drafting", d.help = "Turn dots into text or points";
    auto dots = objs("Select dots", [](const Object& o) { return o.annotation && o.annotation->kind == "Dot"; });
    d.inputs = {dots};
    d.next = [dots](const Answers& a) -> Next {
      if (!a.has("obj")) return keyed(dots, "obj", {Opt::list("Output", {"Text", "Points"}, "Text"), Opt::number("TextHeight", "").as("Height of the text (empty: the style's)"), Opt::toggle("DeleteInput", true)});
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      auto a = c.a();
      for (auto id : a.objects("obj")) {
        Object o = *c.doc().get(id);
        if (a.opt("Output") == "Points") {
          o.shape = geom::point(o.annotation->points[0]).shape;
          o.annotation.reset();
        } else {
          o.annotation->kind = "Text";
          o.annotation->overrides.erase("TextHeight");
          annotation::resolve(c.doc(), *o.annotation);
          if (!a.opt("TextHeight").empty()) annotation::override_(*o.annotation, "TextHeight", a.opt("TextHeight"));
          o.shape = drafting::build(*o.annotation);
        }
        if (a.on("DeleteInput")) c.doc().replace(id, o), c.created.push_back(id);
        else o.id = kNoObject, c.created.push_back(c.doc().add(o));
      }
    };
    addCmd(r, d);
  }

  // ---- SetText
  {
    CommandDef d;
    d.name = "SetText", d.aliases = {"EditText", "TextEdit", "RTextEdit", "RLeaderEdit"}, d.group = "Drafting";
    d.help = "Change the words of text, a dimension or a leader (<> is the measurement)";
    d.inputs = {obj1("Select the text, dimension or leader", isNote), text("New text")};
    d.next = [](const Answers& a) -> Next {
      if (!a.has("obj")) return keyed(obj1("Select the text, dimension or leader", isNote), "obj");
      if (!a.has("text")) return wordsInput(a, {}, escape(a.doc.get(a.object("obj"))->annotation->text));
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      auto a = c.a();
      auto words = wordsOf(a);
      changeNotes(c, a.objects("obj"), [&](Annotation& n) { n.text = words; });
    };
    d.preview = [](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (!a.has("obj") || a.opt("Text").empty()) return;
      auto n = *c.doc().get(a.object("obj"))->annotation;
      n.text = wordsOf(a);
      show(a, out, n);
    };
    addCmd(r, d);
  }

  // ---- FindText
  {
    CommandDef d;
    d.name = "FindText", d.group = "Drafting", d.help = "Select text, dimensions, leaders and dots with given words, and replace the words if you like";
    d.inputs = {text("Text to find")};
    d.next = [](const Answers& a) -> Next {
      auto with = Opt::text("With", "").as("Replace with");
      with.remember = false;
      if (!a.has("text"))
        return keyed(text("Text to find"), "text", {Opt::toggle("MatchCase", false), Opt::toggle("WholeWord", false).as("Whole words only"), Opt::toggle("WholeText", false), Opt::toggle("Regex", false), Opt::toggle("Replace", false), with});
      if (a.on("Replace") && !a.has("with") && a.opt("With").empty()) {
        auto s = keyed(text("Replace with"), "with");
        s.minCount = 0;
        return s;
      }
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      auto a = c.a();
      auto low = [&](std::string s) {
        if (!a.on("MatchCase")) std::transform(s.begin(), s.end(), s.begin(), [](unsigned char x) { return char(std::tolower(x)); });
        return s;
      };
      const std::string what = low(a.text("text"));
      if (what.empty()) throw GeometryError("type the words to look for");
      auto letter = [](const std::string& t, std::size_t p) { return p < t.size() && (std::isalnum((unsigned char)t[p]) || t[p] == '_' || (unsigned char)t[p] >= 0x80); };
      auto next = [&](const std::string& t, std::size_t p) {
        while ((p = t.find(what, p)) != std::string::npos && a.on("WholeWord") && ((p && letter(t, p - 1) && letter(t, p)) || (letter(t, p + what.size()) && letter(t, p + what.size() - 1)))) ++p;
        return p;
      };
      // Regex: the words are a regular expression, and $1 in the replacement is its first bracket.
      std::optional<std::regex> pattern;
      if (a.on("Regex")) {
        try {
          const std::string typed = a.on("WholeWord") ? "\\b(?:" + a.text("text") + ")\\b" : a.text("text");
          pattern.emplace(typed, a.on("MatchCase") ? std::regex::ECMAScript : std::regex::ECMAScript | std::regex::icase);
        } catch (const std::regex_error&) {
          throw GeometryError("that is not a regular expression");
        }
      }
      std::vector<ObjectId> hits;
      for (auto id : c.doc().objectIds()) {
        auto o = c.doc().get(id);
        if (!o->annotation || !c.doc().isSelectable(*o)) continue;
        const std::string shown = o->annotation->display.empty() ? o->annotation->text : o->annotation->display;
        const std::string t = low(shown);
        const bool found = pattern ? (a.on("WholeText") ? std::regex_match(shown, *pattern) : std::regex_search(shown, *pattern))
                                   : (a.on("WholeText") ? t == what : next(t, 0) != std::string::npos);
        if (found) hits.push_back(id);
      }
      c.doc().selectOnly(hits);
      if (!a.on("Replace")) {
        c.resultMessage = std::to_string(hits.size()) + " found";
        return;
      }
      const std::string with = unescape(a.has("with") ? a.text("with") : a.opt("With"));
      changeNotes(c, hits, [&](Annotation& n) {
        if (a.on("WholeText")) {
          if (pattern ? std::regex_match(n.text, *pattern) : low(n.text) == what)
            n.text = pattern ? std::regex_replace(n.text, *pattern, with) : with;
          return;
        }
        // Only words that were typed: not the letters of a field, nor the sign of the measured figure.
        std::string out;
        for (std::size_t p = 0; p < n.text.size();) {
          std::size_t e = std::min(n.text.find("%<", p), n.text.find("<>", p));
          std::string part = n.text.substr(p, e == std::string::npos ? e : e - p);
          if (pattern)
            part = std::regex_replace(part, *pattern, with);
          else
            for (std::size_t q = 0; (q = next(low(part), q)) != std::string::npos; q += with.size()) part.replace(q, what.size(), with);
          out += part;
          if (e == std::string::npos) break;
          const bool field = n.text.compare(e, 2, "%<") == 0;
          std::size_t end = field ? n.text.find(">%", e) : e;
          end = end == std::string::npos ? n.text.size() : end + 2;
          out += n.text.substr(e, end - e), p = end;
        }
        n.text = out;
      });
      if (c.created.size() < hits.size())
        c.resultMessage += "; " + std::to_string(hits.size() - c.created.size()) + " more only show the words in a measured figure or a field";
    };
    addCmd(r, d);
  }

  // ---- DimRecenterText
  {
    CommandDef d;
    d.name = "DimRecenterText", d.aliases = {"DimRecentreText"}, d.group = "Drafting", d.help = "Put dimension text back in its usual place";
    d.inputs = {notesInput("Select dimensions", true)};
    d.run = [](CommandContext& c) { changeNotes(c, c.objects(0), [](Annotation& n) { n.textAt.reset(); }); };
    addCmd(r, d);
  }
  {
    CommandDef d;
    d.name = "DimMoveText", d.group = "Drafting", d.help = "Move the text of a dimension or leader";
    d.inputs = {obj1("Select a dimension or leader", [](const Object& o) { return o.annotation && o.annotation->kind != "Text" && o.annotation->kind != "Dot"; }), pt("New place for the text")};
    d.next = [in = d.inputs](const Answers& a) -> Next {
      if (!a.has("obj")) return keyed(in[0], "obj");
      if (!a.has("at")) return keyed(in[1], "at");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      auto a = c.a();
      changeNotes(c, a.objects("obj"), [&](Annotation& n) { n.textAt = a.point("at"); });
    };
    d.preview = [](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (!a.has("at")) return;
      auto n = *c.doc().get(a.object("obj"))->annotation;
      n.textAt = a.point("at");
      show(a, out, n);
    };
    addCmd(r, d);
  }

  // ---- SetDimensionLayer
  {
    CommandDef d;
    d.name = "SetDimensionLayer", d.group = "Drafting", d.help = "Put new dimensions on one layer, whichever is current";
    d.inputs = {text("Layer for new dimensions (Current: the current layer)", "Current")};
    d.run = [](CommandContext& c) {
      std::string n = c.text(0);
      if (lower(n) == "current") {
        c.doc().removeNote("akriti.dimensionLayer");
        c.doc().removeNote("akriti.dimensionLayerId");
        c.resultMessage = "New dimensions go on the current layer";
        return;
      }
      auto* l = c.doc().layerByName(n);
      LayerId id = l ? l->id : c.doc().addLayer(n);
      c.doc().setNote("akriti.dimensionLayer", c.doc().layerPath(id));
      c.doc().setNote("akriti.dimensionLayerId", std::to_string(id));
      c.resultMessage = "New dimensions go on " + c.doc().layerPath(id);
    };
    addCmd(r, d);
  }

  // ---- ScaleTextHeight
  {
    CommandDef d;
    d.name = "ScaleTextHeight", d.group = "Drafting", d.help = "Make text larger or smaller by a factor, where it stands";
    d.inputs = {notesInput("Select text, dimensions, leaders and dots"), num("Scale factor", "1")};
    d.run = [](CommandContext& c) {
      double f = c.number(1);
      if (f <= 0) throw GeometryError("the factor must be more than 0");
      changeNotes(c, c.objects(0), [&](Annotation& n) { annotation::override_(n, "TextHeight", num9(annotation::number(n, "TextHeight") * f)); });
    };
    addCmd(r, d);
  }

  // ---- TextObject
  {
    CommandDef d;
    d.name = "TextObject", d.group = "Drafting", d.help = "Letters as curves, surfaces or solids";
    d.inputs = {pt("Insertion point"), text("Text")};
    d.next = [](const Answers& a) -> Next {
      std::vector<Opt> o{Opt::text("Font", "Arial"), Opt::toggle("Bold", false), Opt::toggle("Italic", false), Opt::number("TextHeight", "10").as("Height"),
                         Opt::list("Output", {"Curves", "Surfaces", "Solids"}, "Solids"), Opt::number("Thickness", "2"),
                         Opt::list("Horizontal", {"Left", "Center", "Right"}, "Left").as("Text sits"),
                         Opt::list("Vertical", {"Top", "Middle", "Bottom"}, "Bottom").as("Point is at its"), Opt::toggle("Group", true).as("Group the letters"), turnOption()};
      if (!a.has("at")) {
        o.insert(o.begin(), wordsOption());
        auto s = keyed(pt("Insertion point"), "at", o);
        s.window = true;
        return s;
      }
      if (!a.has("text") && a.opt("Text").empty()) return wordsInput(a, o);
      return std::nullopt;
    };
    auto make = [](const Answers& a) {
      Annotation n;
      n.kind = "Text", n.points = {a.point("at")}, n.plane = turned(a, a.cplane), n.text = wordsOf(a);
      annotation::resolve(a.doc, n);       // fields say what they say now
      n.styled.clear();
      n.plane.origin = n.points[0];
      n.overrides = {{"Font", a.opt("Font")}, {"Bold", a.opt("Bold")}, {"Italic", a.opt("Italic")}, {"HorizontalAlign", a.opt("Horizontal")}, {"VerticalAlign", a.opt("Vertical")}};
      annotation::override_(n, "TextHeight", a.opt("TextHeight"));
      return n;
    };
    d.run = [make](CommandContext& c) {
      auto a = c.a();
      auto n = make(a);
      drafting::build(n);
      const std::string out = a.opt("Output");
      const double thick = a.num("Thickness", 2);
      if (out == "Solids" && thick <= 0) throw GeometryError("the thickness must be more than 0");
      auto shape = annotation::outlines(n, out != "Curves");
      std::vector<ObjectId> made;
      for (auto t = out == "Curves" ? TopAbs_WIRE : TopAbs_FACE; auto& s : [&] {
             std::vector<TopoDS_Shape> v;
             for (TopExp_Explorer e(shape, t); e.More(); e.Next()) v.push_back(e.Current());
             return v;
           }()) {
        NamedShape ns{s, {}};
        if (out == "Solids") ns = geom::extrude(ns, n.plane.normal() * thick, true);
        made.push_back(c.addResult(ns, "text"));
      }
      if (made.empty()) throw GeometryError(out == "Curves" ? "there is nothing to draw" : "this font has single lines only; use Output=Curves or another font");
      // What it says and in which font, for whoever has to make it again.
      for (auto id : made) {
        Object o = *c.doc().get(id);
        o.userText["Text"] = n.text, o.userText["Font"] = annotation::value(n, "Font");
        c.doc().replace(id, o);
      }
      if (a.on("Group") && made.size() > 1) {
        std::set<std::string> used;
        for (auto& [id, x] : c.doc().state().objects) used.insert(x->groups.begin(), x->groups.end());
        std::string g;
        for (int i = 1; g.empty() || used.count(g); ++i) g = "Text" + std::to_string(i);
        for (auto id : made) {
          Object o = *c.doc().get(id);
          o.groups.push_back(g);
          c.doc().replace(id, o);
        }
      }
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (!a.has("at")) return;
      auto n = make(a);
      if (n.text.empty()) n.text = "Text";
      out.notes.push_back(n);
    };
    addCmd(r, d);
  }

  // ---- Arrowhead
  {
    CommandDef d;
    d.name = "Arrowhead", d.aliases = {"Arrowheads"}, d.group = "Drafting", d.help = "Arrowheads at the ends of curves";
    auto pick = objs("Select open curves", [](const Object& o) { return curveOnly(o) && !hatching::isHatch(o) && !drafting::isClosed(o.shape); });
    d.inputs = {pick};
    d.next = [pick](const Answers& a) -> Next {
      if (!a.has("obj"))
        return keyed(pick, "obj", {Opt::list("Position", {"End", "Start", "Both", "None"}, "End"),
                                   Opt::list("Type", {"Triangle", "ShortTriangle", "LongTriangle", "Dot", "Rectangle"}, "Triangle"), Opt::number("Size", "3")});
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      auto a = c.a();
      double size = a.num("Size", 3);
      if (size <= 0) throw GeometryError("the size must be more than 0");
      for (auto id : a.objects("obj")) {
        Object o = *c.doc().get(id);
        DraftingComponent dc = o.drafting.value_or(DraftingComponent{});
        auto p = a.opt("Position"), t = a.opt("Type");
        dc.arrows = p == "None" ? std::optional<CurveArrows>() : CurveArrows{p == "End" ? "" : t, p == "Start" ? "" : t, size};
        o.drafting = dc;
        c.doc().replace(id, o);
        c.created.push_back(id);
      }
    };
    addCmd(r, d);
  }

  // ---- MatchAnnotation
  {
    CommandDef d;
    d.name = "MatchAnnotation", d.group = "Drafting", d.help = "Give text and dimensions the style and settings of another";
    d.inputs = {notesInput("Select text, dimensions and leaders to change"), obj1("Select the one to match", isNote)};
    d.run = [](CommandContext& c) {
      auto src = c.doc().get(c.object(1));
      changeNotes(c, c.objects(0), [&](Annotation& n) {
        const Annotation& s = *src->annotation;
        auto own = s.overrides;
        // How large a dot is on the screen, and where one text sits, say nothing about the other.
        auto keepOwn = [&](const char* k) {
          own.erase(k);
          if (auto it = n.overrides.find(k); it != n.overrides.end()) own[k] = it->second;
        };
        if ((s.kind == "Dot") != (n.kind == "Dot")) keepOwn("TextHeight");
        if (s.kind != n.kind)
          for (const char* k : {"WrapWidth", "HorizontalAlign", "VerticalAlign", "Prefix", "Suffix"}) keepOwn(k);
        n.style = s.style, n.overrides = own, n.autoScale = s.autoScale;
      });
    };
    addCmd(r, d);
  }

  // ---- settings of one or many
  {
    CommandDef d;
    d.name = "AnnotationOverride", d.aliases = {"DimOverride"}, d.group = "Drafting", d.help = "Change one setting of chosen text and dimensions, over their style";
    d.inputs = {notesInput("Select text, dimensions and leaders"), text("Setting (such as TextHeight)"), text("Value (Style: back to the style's)")};
    d.run = [](CommandContext& c) {
      auto* f = annotation::styleField(c.text(1));
      if (!f) throw GeometryError("there is no setting called " + c.text(1));
      auto v = c.text(2);
      changeNotes(c, c.objects(0), [&](Annotation& n) {
        if (lower(v) == "style") n.overrides.erase(f->key);
        else annotation::override_(n, f->key, v);
      });
    };
    addCmd(r, d);
  }
  {
    CommandDef d;
    d.name = "DimRemoveOverrides", d.aliases = {"RemoveAnnotationOverrides"}, d.group = "Drafting", d.help = "Take text and dimensions back to their style";
    d.inputs = {notesInput("Select text, dimensions and leaders")};
    d.run = [](CommandContext& c) { changeNotes(c, c.objects(0), [](Annotation& n) { n.overrides.clear(); }); };
    addCmd(r, d);
  }

  // ---- styles
  auto styleNames = [](const Document& doc) {
    std::vector<std::string> n;
    for (auto& s : annotation::styles(doc)) n.push_back(s.name);
    return n;
  };
  auto styleChoice = [styleNames](const Answers& a, const std::string& prompt, const std::string& def) {
    auto s = choice(prompt, styleNames(a.doc), def);
    return s;
  };
  {
    CommandDef d;
    d.name = "SetCurrentAnnotationStyle", d.aliases = {"SetCurrentDimStyle"}, d.group = "Drafting", d.help = "Choose the style new text and dimensions get";
    d.inputs = {choice("Annotation style", {"Default"}, "Default")};
    d.next = [styleChoice](const Answers& a) -> Next {
      if (!a.has("name")) return keyed(styleChoice(a, "Annotation style", a.doc.state().annotationStyle), "name");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) { annotation::setCurrent(c.doc(), c.a().text("name")); };
    addCmd(r, d);
  }
  {
    CommandDef d;
    d.name = "NewAnnotationStyle", d.group = "Drafting", d.help = "Add a ready-made style: millimetres, metres or feet and inches at a drawing scale";
    std::vector<std::string> n;
    for (auto& s : annotation::starters()) n.push_back(s.name);
    auto pick = choice("Start from", n, n[0]);
    d.inputs = {pick, text("Name", "Same")};
    d.run = [](CommandContext& c) {
      for (auto& s : annotation::starters()) {
        if (s.name != c.text(0)) continue;
        auto k = s;
        k.name = annotation::freeName(c.doc(), c.text(1) == "Same" || c.text(1).empty() ? s.name : c.text(1));
        annotation::put(c.doc(), k);
        annotation::setCurrent(c.doc(), k.name);
        c.resultMessage = k.name + " is the current annotation style";
      }
    };
    addCmd(r, d);
  }
  {
    CommandDef d;
    d.name = "DupAnnotationStyle", d.aliases = {"DupDimStyle"}, d.group = "Drafting", d.help = "Copy an annotation style under a new name";
    d.inputs = {choice("Style to copy", {"Default"}, "Default"), text("Name of the copy")};
    d.next = [styleChoice](const Answers& a) -> Next {
      if (!a.has("name")) return keyed(styleChoice(a, "Style to copy", a.doc.state().annotationStyle), "name");
      if (!a.has("to")) return keyed(text("Name of the copy", annotation::freeName(a.doc, a.text("name") + " copy")), "to");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      auto a = c.a();
      AnnotationStyle s{annotation::freeName(c.doc(), a.text("to")), annotation::settings(c.doc(), a.text("name"))};
      annotation::put(c.doc(), s);
    };
    addCmd(r, d);
  }
  {
    CommandDef d;
    d.name = "DeleteAnnotationStyle", d.group = "Drafting", d.help = "Delete an annotation style; what used it gets the Default style";
    d.inputs = {choice("Style to delete", {"Default"}, "")};
    d.next = [styleNames](const Answers& a) -> Next {
      if (a.has("name")) return std::nullopt;
      auto n = styleNames(a.doc);
      std::erase(n, "Default");
      if (n.empty()) throw GeometryError("there is only the Default style, and it stays");
      return keyed(choice("Style to delete", n, ""), "name");
    };
    d.run = [](CommandContext& c) { annotation::remove(c.doc(), c.a().text("name")); };
    addCmd(r, d);
  }
  {
    CommandDef d;
    d.name = "SetAnnotationStyle", d.group = "Drafting", d.help = "Change one setting of an annotation style; everything drawn with it follows";
    d.inputs = {text("Style", "Current"), text("Setting (such as TextHeight)"), text("Value")};
    d.run = [](CommandContext& c) {
      std::string n = c.text(0) == "Current" ? c.doc().state().annotationStyle : c.text(0);
      // Two words that are not settings: CopyFrom takes all of another style's; ScaleSizes makes every size larger.
      const std::string setting = lower(c.text(1));
      const bool copy = setting == "copyfrom", grow = setting == "scalesizes";
      auto* f = annotation::styleField(c.text(1));
      if (!f && !copy && !grow) throw GeometryError("there is no setting called " + c.text(1));
      std::string known;
      bool there = false;
      for (auto& s : annotation::styles(c.doc())) {
        if (lower(s.name) == lower(n)) n = s.name, there = true;
        known += (known.empty() ? "" : ", ") + s.name;
      }
      if (!there) throw GeometryError("there is no annotation style called " + n + " (" + known + "); NewAnnotationStyle and DupAnnotationStyle make one");
      auto* have = annotation::find(c.doc(), n);
      AnnotationStyle s = have ? *have : AnnotationStyle{n, {}};
      if (copy) {
        std::string from = c.text(2);
        bool found = false;
        for (auto& other : annotation::styles(c.doc()))
          if (lower(other.name) == lower(from)) from = other.name, found = true;
        if (!found) throw GeometryError("there is no annotation style called " + from);
        const auto* source = annotation::find(c.doc(), from);
        s.set = source ? source->set : decltype(s.set){};
      } else if (grow) {
        double by = 0;
        try {
          by = std::stod(c.text(2));
        } catch (const std::exception&) {
        }
        if (!(by > 0 && by < 1e4)) throw GeometryError("ScaleSizes takes a factor above zero, such as 2");
        for (const char* key : {"TextHeight", "ArrowSize", "LeaderArrowSize", "ExtensionOffset", "ExtensionBeyond", "ExtensionLength", "TextGap",
                                "LineBeyond", "LandingLength", "Kink1", "Kink2", "BaselineSpacing", "CentreMarkSize", "MaskMargin", "WrapWidth"}) {
          const auto* field = annotation::styleField(key);
          if (!field) continue;
          const auto own = s.set.find(field->key);
          const double now = std::atof((own != s.set.end() ? own->second : field->standard).c_str());
          if (now != 0) s.set[field->key] = annotation::checked(*field, fmt(now * by, 6));
        }
      } else
        s.set[f->key] = annotation::checked(*f, c.text(2));
      annotation::put(c.doc(), s);
    };
    addCmd(r, d);
  }

  // ---- a style from what one note has of its own
  {
    CommandDef d;
    d.name = "UpdateAnnotationStyle", d.group = "Drafting", d.help = "Give the style of a text or dimension the settings that one has of its own; everything drawn with the style follows";
    d.inputs = {obj1("Select the text or dimension to take the settings from", isNote)};
    d.run = [](CommandContext& c) {
      const std::string style = c.doc().get(c.object(0))->annotation->style;
      annotation::intoStyle(c.doc(), c.object(0));
      c.resultMessage = style + " has its settings now";
    };
    addCmd(r, d);
  }
  {
    CommandDef d;
    d.name = "SaveAnnotationStyle", d.group = "Drafting", d.help = "Make a new annotation style from a text or dimension as it is";
    d.inputs = {obj1("Select the text or dimension to take the settings from", isNote), text("Name of the style")};
    d.run = [](CommandContext& c) {
      annotation::intoStyle(c.doc(), c.object(0), c.text(1).empty() ? "Style" : c.text(1));
      c.resultMessage = c.doc().get(c.object(0))->annotation->style + " is a new annotation style";
    };
    addCmd(r, d);
  }

  // ---- InsertField
  {
    CommandDef d;
    d.name = "InsertField", d.aliases = {"TextField"}, d.group = "Drafting";
    d.help = "Add a fact that keeps itself up to date to a text: a date, a page number, a scale, the area of an object";
    std::vector<std::string> names;
    for (auto& f : annotation::fieldList()) names.push_back(f.name);
    auto which = choice("Field", names, names[0]);
    auto about = obj1("Select the object it is about", [](const Object& o) { return !o.annotation; });
    d.inputs = {obj1("Select the text to add it to", isNote), which};
    auto field = [](const Answers& a) -> const annotation::Field& {
      for (auto& f : annotation::fieldList())
        if (f.name == a.text("field")) return f;
      throw GeometryError("there is no such field");
    };
    d.next = [which, about, field](const Answers& a) -> Next {
      if (!a.has("obj")) return keyed(obj1("Select the text to add it to", isNote), "obj");
      if (!a.has("field")) return keyed(which, "field", {Opt::toggle("ReplaceText", false).as("In place of the words there are")});
      if (field(a).code.find("\"@\"") != std::string::npos && !a.has("about")) {
        auto s = about;
        if (field(a).name == "Scale of a detail") s = obj1("Select the detail", [](const Object& o) { return o.detail.has_value(); });
        return keyed(s, "about");
      }
      return std::nullopt;
    };
    d.run = [field](CommandContext& c) {
      auto a = c.a();
      const std::string code = annotation::fieldCode(field(a), a.has("about") ? refObject(a.object("about")) : kNoObject);
      changeNotes(c, a.objects("obj"), [&](Annotation& n) {
        if (a.on("ReplaceText")) n.text.clear();
        n.text += (n.text.empty() || n.text.back() == ' ' || n.text.back() == '\n' ? "" : " ") + code;
      });
      if (!c.created.empty()) c.resultMessage = "It says " + c.doc().get(c.created[0])->annotation->fields.at(code.substr(2, code.size() - 4)) + " now";
    };
    addCmd(r, d);
  }

  // ---- RevCloud
  {
    CommandDef d;
    d.name = "RevCloud", d.aliases = {"RevisionCloud"}, d.group = "Drafting", d.help = "A cloud of arcs round a change, along points you click or a curve";
    d.inputs = {pts("Next point of the cloud", 3)};
    d.next = [](const Answers& a) -> Next {
      std::vector<Opt> o{Opt::number("Angle", "110").as("Angle of the arcs"), Opt::number("ArcLength", "10").as("Width of the arcs"),
                         Opt::number("Divide", "0").as("Number of arcs (0: by their width)"), Opt::toggle("Flip", false), Opt::toggle("Close", true)};
      if (a.on("Curve")) {
        if (a.has("crv")) return a.has("ok") ? Next() : Next(keyed(xf::accept(o), "ok"));
        return keyed(obj1("Select the curve to turn into a cloud", curveOnly), "crv", o);
      }
      if (!a.has("pts")) {
        o.push_back(Opt::action("Curve"));
        return keyed(pts("Next point of the cloud", 2), "pts", o);
      }
      return std::nullopt;
    };
    auto make = [](const Answers& a) {
      double deg = a.num("Angle", 110), len = a.num("ArcLength", 10);
      if (deg < 10 || deg > 270) throw GeometryError("the angle of the arcs must be from 10 to 270 degrees");
      if (len <= 0) throw GeometryError("the arcs need a width");
      std::vector<Vec3> path;
      bool closed = a.on("Close");
      if (const int arcs = int(a.num("Divide", 0)); arcs < 0 || arcs > 5000) throw GeometryError("from 1 to 5000 arcs, or 0 to go by their width");
      else if (arcs > 0) {
        double total = 0;
        if (a.has("crv")) {
          total = geom::length(shapeOfRef(a.doc, a.object("crv")));
        } else {
          auto p = a.points("pts");
          for (std::size_t i = 0; i + (closed && p.size() > 2 ? 0 : 1) < p.size(); ++i) total += (p[(i + 1) % p.size()] - p[i]).length();
        }
        len = total / arcs;
      }
      if (a.has("crv")) {
        auto s = shapeOfRef(a.doc, a.object("crv"));
        closed = drafting::isClosed(s);
        double total = geom::length(s);
        int n = std::max(closed ? 3 : 1, int(std::lround(total / len)));
        path = along(s, n);
        if (closed && path.size() > 1) path.pop_back();
      } else {
        auto p = a.points("pts");
        if (p.size() < 2) throw GeometryError("missing points");
        for (std::size_t i = 0; i < p.size() - (closed && p.size() > 2 ? 0 : 1); ++i) {
          Vec3 q0 = p[i], q1 = p[(i + 1) % p.size()];
          int n = std::max(1, int(std::lround((q1 - q0).length() / len)));
          if (n > 5000) throw GeometryError("the arcs are too small for this outline");
          for (int k = 0; k < n; ++k) path.push_back(q0 + (q1 - q0) * (double(k) / n));
        }
        if (!(closed && p.size() > 2)) path.push_back(p.back()), closed = false;
      }
      const Vec3 n = a.cplane.normal();
      // Bulge outwards whichever way round it was drawn.
      double area = 0;
      for (std::size_t i = 0; i < path.size(); ++i) area += path[i].cross(path[(i + 1) % path.size()]).dot(n);
      double side = (area >= 0 ? -1.0 : 1.0) * (a.on("Flip") ? -1 : 1);
      const double t = std::tan(deg * kPi / 720);
      TopTools_ListOfShape edges;
      for (std::size_t i = 0; i + (closed ? 0 : 1) < path.size(); ++i) {
        Vec3 q0 = path[i], q1 = path[(i + 1) % path.size()], m = (q0 + q1) * 0.5, up = n.cross(q1 - q0) * (side * 0.5 * t);
        if ((q1 - q0).length() < 1e-7) continue;
        GC_MakeArcOfCircle arc(occ::P(q0), occ::P(m + up), occ::P(q1));
        if (arc.IsDone()) edges.Append(BRepBuilderAPI_MakeEdge(arc.Value()).Edge());
      }
      BRepBuilderAPI_MakeWire w;
      w.Add(edges);
      if (!w.IsDone()) throw GeometryError("could not make the cloud");
      return TopoDS_Shape(w.Wire());
    };
    d.run = [make](CommandContext& c) { c.addResult({make(c.a()), {}}, "cloud"); };
    d.preview = [make](CommandContext& c, CommandPreview& out) { out.shapes.push_back(make(c.a())); };
    addCmd(r, d);
  }

  // ---- Table
  {
    CommandDef d;
    d.name = "Table", d.group = "Drafting", d.help = "A table of words and figures; the first row is its heading";
    d.inputs = {pt("Top left corner"), text("Cells: Tab or | between them, a new line for each row")};
    d.next = [](const Answers& a) -> Next {
      std::vector<Opt> o{styleOption(a)};
      if (!a.has("at")) {
        o.insert(o.begin(), wordsOption().as("Cells, | between"));
        auto s = keyed(pt("Top left corner"), "at", o);
        s.window = true;
        return s;
      }
      if (!a.has("text") && a.opt("Text").empty()) return wordsInput(a, o);
      return std::nullopt;
    };
    auto make = [](const Answers& a) {
      auto n = sketch(a, "Table", {a.point("at")});
      n.text = wordsOf(a);
      std::string t;
      for (std::size_t i = 0; i < n.text.size(); ++i) {
        if (n.text[i] != '|') { t += n.text[i]; continue; }
        while (!t.empty() && t.back() == ' ') t.pop_back();
        t += '\t';
        while (i + 1 < n.text.size() && n.text[i + 1] == ' ') ++i;
      }
      n.text = t;
      return n;
    };
    d.run = [make](CommandContext& c) { keep(c, make(c.a())); };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (!a.has("at")) return;
      auto n = make(a);
      if (n.text.empty()) n.text = "Item\tSize\nA\t100";
      show(a, out, n);
    };
    addCmd(r, d);
  }

  // ---- selecting
  auto addSel = [&](const char* name, const char* help, std::function<bool(const Object&)> pred) {
    CommandDef d;
    d.name = name, d.help = help, d.group = "Select", d.modifiesDocument = false;
    d.run = [pred](CommandContext& c) {
      std::vector<ObjectId> hits;
      for (auto id : c.doc().objectIds())
        if (auto o = c.doc().get(id); c.doc().isSelectable(*o) && pred(*o)) hits.push_back(id);
      int n = 0;
      for (auto id : hits)
        if (!c.doc().selection().count(id)) c.doc().select(id), ++n;
      c.resultMessage = std::to_string(n) + " objects added to the selection";
    };
    addCmd(r, d);
  };
  auto kind = [](const char* k) { return [k](const Object& o) { return o.annotation && o.annotation->kind == k; }; };
  addSel("SelDimOrdinate", "Select all ordinate dimensions", kind("Ordinate"));
  addSel("SelDimCentermark", "Select all centre marks", kind("CentreMark"));
  addSel("SelDot", "Select all dots", kind("Dot"));
  addSel("SelTable", "Select all tables", kind("Table"));
  addSel("SelDimOverride", "Select text and dimensions with settings of their own", [](const Object& o) { return o.annotation && o.annotation->kind != "Dot" && !o.annotation->overrides.empty(); });
  addSel("SelDimTextOverride", "Select dimensions whose figure was replaced by words",
         [](const Object& o) { return isDim(o) && o.annotation->kind != "CentreMark" && o.annotation->text.find("<>") == std::string::npos; });
  {
    CommandDef d;
    d.name = "SelAnnotationStyle", d.aliases = {"SelDimStyle"}, d.group = "Select", d.modifiesDocument = false;
    d.help = "Select everything drawn with an annotation style";
    d.inputs = {choice("Annotation style", {"Default"}, "Default")};
    d.next = [styleChoice](const Answers& a) -> Next {
      if (!a.has("name")) return keyed(styleChoice(a, "Annotation style", a.doc.state().annotationStyle), "name");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      auto n = c.a().text("name");
      int k = 0;
      for (auto id : c.doc().objectIds())
        if (auto o = c.doc().get(id); o->annotation && o->annotation->style == n && c.doc().isSelectable(*o) && !c.doc().selection().count(id)) c.doc().select(id), ++k;
      c.resultMessage = std::to_string(k) + " objects added to the selection";
    };
    addCmd(r, d);
  }
}

}  // namespace ak
