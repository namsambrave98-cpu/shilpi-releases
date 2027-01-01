// What a layout prints: every page object and every detail as pens, fills, texts and
// pictures in mm on the page.
#include <akriti/blocks.hpp>
#include <akriti/mesh.hpp>
#include <akriti/annotation.hpp>
#include <akriti/clipping.hpp>
#include <akriti/draft/text.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/hatching.hpp>
#include <akriti/layouts.hpp>
#include <akriti/plotstyles.hpp>
#include <akriti/plotting.hpp>
#include <akriti/sections.hpp>
#include <akriti/tessellate.hpp>

#include "occt_util.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepLib.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Tool.hxx>
#include <Geom_Plane.hxx>
#include <GCPnts_QuasiUniformDeflection.hxx>
#include <HLRAlgo_Projector.hxx>
#include <HLRBRep_Algo.hxx>
#include <HLRBRep_HLRToShape.hxx>
#include <HLRBRep_PolyAlgo.hxx>
#include <HLRBRep_PolyHLRToShape.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>

namespace ak::layouts {

namespace {

constexpr double kPi = 3.14159265358979323846;
Rasterizer& rasterizer() {
  static Rasterizer r;
  return r;
}

Color gray(const Color& c) {
  std::uint8_t g = std::uint8_t(0.299 * c.r + 0.587 * c.g + 0.114 * c.b);
  return Color{g, g, g};
}

std::vector<Vec3> samples(const TopoDS_Edge& e, double defl) {
  std::vector<Vec3> out;
  if (BRep_Tool::Degenerated(e)) return out;
  BRepAdaptor_Curve c(e);
  if (c.GetType() == GeomAbs_Line) {
    out = {occ::toVec(c.Value(c.FirstParameter())), occ::toVec(c.Value(c.LastParameter()))};
  } else {
    GCPnts_QuasiUniformDeflection q(c, std::max(defl, 1e-6));
    if (!q.IsDone()) return out;
    for (int i = 1; i <= q.NbPoints(); ++i) out.push_back(occ::toVec(q.Value(i)));
  }
  if (e.Orientation() == TopAbs_REVERSED) std::reverse(out.begin(), out.end());
  return out;
}

// A shape's edges as paths. Wires that stand alone run through in one go, so dashes carry on
// round their corners and thick corners close.
std::vector<std::vector<Vec3>> paths(const TopoDS_Shape& s, double defl) {
  std::vector<std::vector<Vec3>> out;
  if (s.IsNull()) return out;
  TopTools_IndexedMapOfShape done;
  auto join = [](std::vector<Vec3>& a, const std::vector<Vec3>& b) {
    if (a.empty()) a = b;
    else a.insert(a.end(), b.begin() + 1, b.end());
  };
  for (TopExp_Explorer w(s, TopAbs_WIRE, TopAbs_FACE); w.More(); w.Next()) {
    std::vector<Vec3> run;
    for (BRepTools_WireExplorer e(TopoDS::Wire(w.Current())); e.More(); e.Next()) {
      auto p = samples(e.Current(), defl);
      done.Add(e.Current());
      if (p.size() < 2) continue;
      if (!run.empty() && (run.back() - p.front()).length() > 1e-6 + defl) {
        out.push_back(run);
        run.clear();
      }
      join(run, p);
    }
    if (run.size() > 1) out.push_back(run);
  }
  TopTools_IndexedMapOfShape all;
  TopExp::MapShapes(s, TopAbs_EDGE, all);
  for (int i = 1; i <= all.Extent(); ++i) {
    if (done.Contains(all(i))) continue;
    auto p = samples(TopoDS::Edge(all(i)), defl);
    if (p.size() > 1) out.push_back(p);
  }
  return out;
}

// The parts of a path in front of a plane: keep where f(p) <= 0.
std::vector<std::vector<Vec3>> cutPath(const std::vector<std::vector<Vec3>>& in, const std::function<double(const Vec3&)>& f) {
  std::vector<std::vector<Vec3>> out;
  for (auto& path : in) {
    std::vector<Vec3> run;
    for (std::size_t i = 0; i < path.size(); ++i) {
      double d = f(path[i]);
      if (i > 0) {
        double e = f(path[i - 1]);
        if ((d <= 0) != (e <= 0)) {
          Vec3 x = path[i - 1] + (path[i] - path[i - 1]) * (e / (e - d));
          run.push_back(x);
          if (d > 0) {
            if (run.size() > 1) out.push_back(run);
            run.clear();
          }
        }
      }
      if (d <= 0) run.push_back(path[i]);
    }
    if (run.size() > 1) out.push_back(run);
  }
  return out;
}

std::shared_ptr<const plotstyles::Table> tableOf(const PrintOptions& opt) {
  try {
    return plotstyles::find(opt.plotStyles);
  } catch (const std::exception&) {
    return nullptr;                  // said once by the page that draws
  }
}

// Something went wrong or came out otherwise than asked: said once.
void say(Group& g, const std::string& what) {
  if (g.note.find(what) == std::string::npos) g.note += (g.note.empty() ? "" : "; ") + what;
}

struct Drawer {
  const Document& doc;
  const PrintOptions& opt;
  ViewContext view;
  Group& g;
  std::shared_ptr<const plotstyles::Table> table = tableOf(opt);

  // The row of the plot style table for this object, when a table is set and has its colour.
  const plotstyles::Style* style(const Object& o) const {
    if (!table) return nullptr;
    const Color c = doc.displayColor(o, view);
    const int i = plotstyles::indexOf(std::uint32_t(c.r) << 16 | std::uint32_t(c.g) << 8 | std::uint32_t(c.b));
    return i ? &table->at(i) : nullptr;
  }
  Color color(const Object& o) const {
    if (auto* s = style(o)) {
      const Color c = plotstyles::printed(*s, doc.displayColor(o, view));
      return opt.color == ColorMode::Grayscale ? gray(c) : opt.color == ColorMode::Black ? Color{0, 0, 0} : c;
    }
    if (opt.color == ColorMode::Display) return doc.displayColor(o, view);
    if (opt.color == ColorMode::Black) return {0, 0, 0};
    Color c = doc.printColor(o, view);
    return opt.color == ColorMode::Grayscale ? gray(c) : c;
  }
  Color tone(const Color& c) const { return opt.color == ColorMode::Grayscale ? gray(c) : opt.color == ColorMode::Black ? Color{0, 0, 0} : c; }
  // Behind lines and texts: with black ink only, the paper.
  Color ground(const Color& c) const { return opt.color == ColorMode::Black ? Color{255, 255, 255} : tone(c); }
  // mm of pen, or kNoPrint.
  double width(const Object& o) const {
    double w = o.plot.printWidth ? *o.plot.printWidth : doc.layerLook(o.layer, view).printWidth;
    if (w < 0) return kNoPrint;
    if (auto* s = style(o); s && s->width >= 0) w = s->width;
    if (w == 0) w = opt.defaultWidth.value_or(doc.state().defaultPrintWidth);
    return w <= 0.001 ? w : w * opt.widthScale;
  }
  std::vector<double> dashes(const Object& o) const {
    std::vector<double> d;
    if (!opt.linetypes) return d;
    d = doc.linetypeOf(o).dashes;
    for (auto& x : d) x *= o.plot.linetypeScale * opt.patternScale;
    return d;
  }
  bool prints(const Object& o) const {
    if (!doc.isVisible(o, view)) return false;
    if (opt.onlySelected && !doc.selection().count(o.id)) return false;
    if (!opt.lockedObjects && (o.locked || doc.layerLook(o.layer, view).locked)) return false;
    return width(o) >= 0;
  }
  void stroke(const Object& o, std::vector<std::vector<P2>> p, double w, const Color& c, std::vector<double> d = {}) const {
    if (p.empty()) return;
    Item it;
    it.kind = Item::Stroke, it.layer = o.layer, it.paths = std::move(p);
    it.pen = {w, c}, it.dashes = std::move(d);
    g.items.push_back(std::move(it));
  }
  void fill(const Object& o, std::vector<std::vector<P2>> loops, const Color& c) const {
    if (loops.empty()) return;
    Item it;
    it.kind = Item::Fill, it.layer = o.layer, it.paths = std::move(loops), it.pen.color = c;
    g.items.push_back(std::move(it));
  }
  void text(const Object& o, const std::string& s, P2 at, double h, double ang, const Color& c) const {
    if (s.empty() || h <= 0) return;
    Item it;
    it.kind = Item::Text, it.layer = o.layer, it.text = s, it.at = at, it.height = h, it.angleDeg = ang, it.pen.color = c;
    g.items.push_back(std::move(it));
  }
};

std::vector<P2> flat(const std::vector<Vec3>& p) {
  std::vector<P2> out;
  for (auto& q : p) out.push_back({q.x, q.y});
  return out;
}

// A gradient hatch, band by band, each in its own colour. False: not a gradient, or printing in black
// ink, where it is filled as any solid hatch is.
bool gradientFill(const Drawer& d, const Object& o, const std::function<bool(const Vec3&, Vec3&)>& page) {
  if (!o.drafting || !o.drafting->fill || !o.drafting->fill->gradient || d.opt.color == ColorMode::Black) return false;
  for (auto& s : hatching::shades(*o.drafting->fill)) {
    std::vector<P2> l;
    Vec3 q;
    for (auto& p : s.at)
      if (page(p, q)) l.push_back({q.x, q.y});
    if (l.size() == 4) d.fill(o, {l}, d.tone(s.colour));
  }
  return true;
}

// A hatch area of the model, seen in a detail. `gone` says that a spot of it is not to be seen (cut
// away, or behind a solid); the area is then filled in small pieces, those spots left out.
void areaFill(const Drawer& d, const Object& o, const std::function<bool(const Vec3&, Vec3&)>& page,
              const std::function<bool(const Vec3& at, const Vec3& onPaper)>& gone) {
  const bool gradient = o.drafting->fill && o.drafting->fill->gradient && d.opt.color != ColorMode::Black;
  const Color c = d.color(o);
  struct Piece {
    std::array<Vec3, 4> at;
    Color colour;
  };
  std::vector<Piece> pieces;
  std::vector<std::vector<P2>> whole;
  const double cell = std::max(1e-6, geom::boundingBox(o.shape).diagonal() / 96);
  auto cut = [&](const hatching::Shade& s, const Color& colour) {   // across, into pieces no wider than a cell
    const int n = gone ? std::clamp(int(std::ceil(std::max((s.at[1] - s.at[0]).length(), (s.at[2] - s.at[3]).length()) / cell)), 1, 96) : 1;
    for (int i = 0; i < n; ++i) {
      const double u = double(i) / n, v = double(i + 1) / n;
      auto low = [&](double t) { return s.at[0] + (s.at[1] - s.at[0]) * t; };
      auto high = [&](double t) { return s.at[3] + (s.at[2] - s.at[3]) * t; };
      pieces.push_back({{low(u), low(v), high(v), high(u)}, colour});
    }
  };
  if (gradient)
    for (auto& s : hatching::shades(*o.drafting->fill)) cut(s, d.tone(s.colour));
  for (TopExp_Explorer it(o.shape, TopAbs_FACE); !gradient && it.More(); it.Next()) {
    const TopoDS_Face face = TopoDS::Face(it.Current());
    const auto surface = Handle(Geom_Plane)::DownCast(BRep_Tool::Surface(face));
    if (surface.IsNull()) continue;
    const gp_Ax3 ax = surface->Pln().Position();
    Plane pl;
    pl.origin = occ::toVec(ax.Location()), pl.xAxis = occ::toVec(gp_Pnt(ax.XDirection().XYZ())), pl.yAxis = occ::toVec(gp_Pnt(ax.YDirection().XYZ()));
    for (auto& l : sections::loops(face, pl, 0.02)) {
      std::vector<P2> on;
      Vec3 q;
      for (auto& p : l)
        if (page(pl.toWorld(p[0], p[1]), q)) on.push_back({q.x, q.y});
      if (on.size() > 2) whole.push_back(std::move(on));
    }
    if (gone) {   // the same area in pieces, to test one by one
      HatchFill f;
      f.region = face, f.plane = pl;
      f.gradient = HatchGradient{HatchGradient::Radial, {{0, c}, {1, c}}, pl.origin, pl.origin, 1, false};
      for (auto& s : hatching::shades(f, 64)) cut(s, c);
    }
  }
  std::vector<std::pair<std::vector<P2>, Color>> seen;
  bool missing = false;
  for (auto& piece : pieces) {
    std::vector<P2> l;
    Vec3 q, middle, paper;
    for (auto& p : piece.at) {
      middle = middle + p * 0.25;
      if (page(p, q)) l.push_back({q.x, q.y}), paper = paper + q * 0.25;
    }
    if (l.size() != 4 || (gone && gone(middle, paper))) missing = true;
    else seen.push_back({std::move(l), piece.colour});
  }
  if (!gradient && !missing) return d.fill(o, std::move(whole), c);
  for (auto& [l, colour] : seen) d.fill(o, {std::move(l)}, colour);
}

// Arrowheads, masks and letters of an annotation, and arrowheads on curves. `page` brings a
// point onto the paper in mm; false = not to be seen.
enum class Pass { Backgrounds, Masks, Rest };
void note(const Drawer& d, const Object& o, const Color& c, const std::function<bool(const Vec3&, Vec3&)>& page, Pass pass) {
  auto loop = [&](const auto& pts) {
    std::vector<P2> l;
    for (auto& p : pts) {
      Vec3 q;
      if (!page(p, q)) return std::vector<P2>{};
      l.push_back({q.x, q.y});
    }
    return l;
  };
  auto poly = [&](const auto& pts, const Color& col) {
    if (auto l = loop(pts); l.size() > 2) d.fill(o, {l}, col);
  };
  if (o.drafting && o.drafting->fill && o.drafting->fill->background && pass == Pass::Backgrounds) {
    Plane pl = o.drafting->fill->plane;
    std::vector<std::vector<P2>> loops;
    for (auto& l : sections::loops(o.drafting->fill->region, pl, 0.05)) {
      std::vector<Vec3> w;
      for (auto& p : l) w.push_back(pl.toWorld(p[0], p[1]));
      if (auto q = loop(w); q.size() > 2) loops.push_back(q);
    }
    if (!loops.empty()) d.fill(o, loops, d.ground(*o.drafting->fill->background));
  }
  if (o.annotation && pass == Pass::Masks)
    for (auto& f : o.annotation->fills)
      if (f.mask) poly(f.loop, d.ground(f.color.value_or(Color{255, 255, 255})));
  if (pass != Pass::Rest) return;
  for (auto& f : drafting::curveArrows(o)) poly(f, c);
  if (!o.annotation) return;
  const Annotation& a = *o.annotation;
  for (auto& f : a.fills)
    if (!f.mask) poly(f.loop, c);
  if (a.kind == "Dot") {
    Vec3 q;
    if (page(a.points[0], q)) {
      const double h = d.opt.dotHeight, w = annotation::textWidth(a, a.display) * h / 2 + 1.2;
      d.fill(o, {{{q.x - w, q.y - 1.2}, {q.x + w, q.y - 1.2}, {q.x + w, q.y + h + 1.2}, {q.x - w, q.y + h + 1.2}}}, c);
      d.text(o, a.display, {q.x, q.y}, h, 0, c.r + c.g + c.b < 380 ? Color{255, 255, 255} : Color{0, 0, 0});
    }
    return;
  }
  if (annotation::plainFont(a)) {
    for (auto& r : a.runs) {
      Vec3 at = r.at - r.dir * (annotation::textWidth(a, r.text) * r.height * 0.5 * r.align), up = a.plane.normal().cross(r.dir).normalized(), b, x, y;
      if (!page(at, b) || !page(at + r.dir * r.height, x) || !page(at + up * r.height, y)) continue;
      double h = std::hypot(y.x - b.x, y.y - b.y), l = std::hypot(x.x - b.x, x.y - b.y);
      if (l < h * 0.2 || h < 0.05) continue;   // seen from the side
      d.text(o, r.text, {b.x, b.y}, h, std::atan2(x.y - b.y, x.x - b.x) * 180 / kPi, c);
    }
    return;
  }
  auto l = annotation::letters(a, 2);
  std::vector<std::vector<P2>> strokes;
  for (auto& s : l.strokes)
    if (auto q = loop(s); q.size() > 1) strokes.push_back(q);
  if (!strokes.empty()) d.stroke(o, strokes, d.width(o), c);
  // The pieces of the letters as one shape, so that no seams show between them.
  std::vector<std::vector<P2>> pieces;
  for (auto& f : l.fills) {
    auto q = loop(f);
    if (q.size() < 3) continue;
    double area = 0;
    for (std::size_t i = 0; i < q.size(); ++i) area += q[i][0] * q[(i + 1) % q.size()][1] - q[(i + 1) % q.size()][0] * q[i][1];
    if (area < 0) std::reverse(q.begin(), q.end());
    pieces.push_back(std::move(q));
  }
  if (pieces.empty()) return;
  d.fill(o, std::move(pieces), c);
  if (!d.g.items.empty() && d.g.items.back().kind == Item::Fill) d.g.items.back().nonzero = true;
}

// Hatches lie under the lines, as on the screen: solid ones first.
void hatchesFirst(std::vector<ObjectPtr>& v) {
  std::stable_partition(v.begin(), v.end(), [](const ObjectPtr& o) {
    return o->drafting && !o->drafting->hatch.empty() && TopExp_Explorer(o->shape, TopAbs_FACE).More();
  });
  std::stable_sort(v.begin(), v.end(), [](const ObjectPtr& a, const ObjectPtr& b) { return a->plot.drawOrder < b->plot.drawOrder; });
}

// ---- the page's own objects
void pageObject(const Drawer& d, const Object& o) {
  const double w = d.width(o);
  const Color c = d.color(o);
  if (o.kind() == GeomKind::Point && !o.annotation) {
    TopExp_Explorer e(o.shape, TopAbs_VERTEX);
    Vec3 p = occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(e.Current())));
    const double r = d.opt.pointSize / 2;
    d.stroke(o, {{{p.x - r, p.y - r}, {p.x + r, p.y + r}}, {{p.x - r, p.y + r}, {p.x + r, p.y - r}}}, w, c);
    return;
  }
  note(d, o, c, [](const Vec3& p, Vec3& q) { return q = p, true; }, Pass::Masks);
  // Solid hatches and other flat faces are filled; everything else is lines.
  bool faces = TopExp_Explorer(o.shape, TopAbs_FACE).More();
  if (faces && o.drafting && !o.drafting->hatch.empty()) {
    Plane page;
    std::vector<std::vector<P2>> loops;
    for (auto& l : sections::loops(o.shape, page, 0.01)) loops.push_back(l);
    if (!gradientFill(d, o, [](const Vec3& p, Vec3& q) { return q = p, true; })) d.fill(o, loops, c);
  } else {
    std::vector<std::vector<P2>> p;
    for (auto& q : paths(o.shape, 0.01)) p.push_back(flat(q));
    d.stroke(o, p, w, c, o.annotation ? std::vector<double>{} : d.dashes(o));
  }
  note(d, o, c, [](const Vec3& p, Vec3& q) { return q = p, true; }, Pass::Rest);
}

// ---- hidden lines
struct Seen {
  std::vector<std::vector<Vec3>> visible, hidden;   // x and y in mm at the target, z unused
};

std::vector<Seen> hiddenLines(const std::vector<TopoDS_Shape>& shapes, const DetailView& v, double defl) {
  std::vector<Seen> out(shapes.size());
  if (shapes.empty()) return out;
  Axes a = axesOf(v);
  gp_Ax2 cs(occ::P(v.target), occ::D(-a.dir), occ::D(a.right));
  HLRAlgo_Projector proj = v.isParallel() ? HLRAlgo_Projector(cs) : HLRAlgo_Projector(cs, v.distance);
  auto take = [&](std::vector<std::vector<Vec3>>& to, TopoDS_Shape s) {
    if (s.IsNull()) return;
    BRepLib::BuildCurves3d(s);
    for (auto& p : paths(s, defl)) to.push_back(std::move(p));
  };
  int faces = 0;
  for (auto& s : shapes)
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) ++faces;
  // Exact outlines for models of a drawing's size; triangles for very heavy ones, and when exact fails.
  if (faces <= 3000) {
    try {
      Handle(HLRBRep_Algo) algo = new HLRBRep_Algo();
      for (auto& s : shapes) algo->Add(s);
      algo->Projector(proj);
      algo->Update();
      algo->Hide();
      HLRBRep_HLRToShape r(algo);
      for (std::size_t i = 0; i < shapes.size(); ++i) {
        take(out[i].visible, r.VCompound(shapes[i]));
        take(out[i].visible, r.OutLineVCompound(shapes[i]));
        take(out[i].visible, r.Rg1LineVCompound(shapes[i]));
        take(out[i].hidden, r.HCompound(shapes[i]));
        take(out[i].hidden, r.OutLineHCompound(shapes[i]));
      }
      return out;
    } catch (const Standard_Failure&) {
      for (auto& s : out) s = {};
    }
  }
  Handle(HLRBRep_PolyAlgo) poly = new HLRBRep_PolyAlgo();
  for (auto& s : shapes) {
    if (shadedFinerThanUsual(s)) meshForDisplay(s);  // or the view would keep these coarser ones
    BRepMesh_IncrementalMesh(s, std::max(defl, 0.01), false, 0.2, true);
    poly->Load(s);
  }
  poly->Projector(proj);
  poly->Update();
  HLRBRep_PolyHLRToShape r;
  r.Update(poly);
  for (std::size_t i = 0; i < shapes.size(); ++i) {
    take(out[i].visible, r.VCompound(shapes[i]));
    take(out[i].visible, r.OutLineVCompound(shapes[i]));
    take(out[i].visible, r.Rg1LineVCompound(shapes[i]));
    take(out[i].hidden, r.HCompound(shapes[i]));
    take(out[i].hidden, r.OutLineHCompound(shapes[i]));
  }
  return out;
}

// Which parts of loose curves stand behind faces: triangles sorted into cells of the page.
class Occluders {
 public:
  explicit Occluders(const Rect& f) : frame_(f) {
    cell_ = std::max({f.width() / 200, f.height() / 200, 0.5});
    nx_ = int(f.width() / cell_) + 1, ny_ = int(f.height() / cell_) + 1;
    cells_.resize(std::size_t(nx_) * ny_);
  }
  // page: x, y on the page and depth, larger is farther.
  void add(const DisplayMesh& m, const std::vector<clip::ClipPlane>& planes, const std::function<bool(const Vec3&, Vec3&)>& page) {
    planes_.push_back(planes);
    double eps = std::max(m.box.diagonal() * 0.004, 1e-4);
    std::vector<Vec3> model(m.positions.size() / 3), on(model.size());
    std::vector<char> ok(model.size());
    for (std::size_t i = 0; i < model.size(); ++i) {
      model[i] = m.origin + Vec3{m.positions[i * 3], m.positions[i * 3 + 1], m.positions[i * 3 + 2]};
      ok[i] = page(model[i], on[i]);
    }
    for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3) {
      auto i = m.indices[t], j = m.indices[t + 1], k = m.indices[t + 2];
      if (!ok[i] || !ok[j] || !ok[k]) continue;
      Tri tr{{on[i], on[j], on[k]}, {model[i], model[j], model[k]}, eps, planes_.size() - 1};
      double det = (on[j].x - on[i].x) * (on[k].y - on[i].y) - (on[k].x - on[i].x) * (on[j].y - on[i].y);
      if (std::abs(det) < 1e-12) continue;
      auto clampX = [&](double x) { return std::clamp(int((x - frame_.x0) / cell_), 0, nx_ - 1); };
      auto clampY = [&](double y) { return std::clamp(int((y - frame_.y0) / cell_), 0, ny_ - 1); };
      double xa = std::min({on[i].x, on[j].x, on[k].x}), xb = std::max({on[i].x, on[j].x, on[k].x});
      double ya = std::min({on[i].y, on[j].y, on[k].y}), yb = std::max({on[i].y, on[j].y, on[k].y});
      if (xb < frame_.x0 || xa > frame_.x1 || yb < frame_.y0 || ya > frame_.y1) continue;
      int id = int(tris_.size());
      tris_.push_back(tr);
      for (int y = clampY(ya); y <= clampY(yb); ++y)
        for (int x = clampX(xa); x <= clampX(xb); ++x) cells_[std::size_t(y) * nx_ + x].push_back(id);
    }
  }
  bool hides(const Vec3& p) const {
    if (!frame_.contains(p.x, p.y)) return false;
    int x = std::clamp(int((p.x - frame_.x0) / cell_), 0, nx_ - 1), y = std::clamp(int((p.y - frame_.y0) / cell_), 0, ny_ - 1);
    for (int id : cells_[std::size_t(y) * nx_ + x]) {
      const Tri& t = tris_[std::size_t(id)];
      const Vec3 &a = t.on[0], &b = t.on[1], &c = t.on[2];
      double det = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
      double u = ((p.x - a.x) * (c.y - a.y) - (c.x - a.x) * (p.y - a.y)) / det;
      double v = ((b.x - a.x) * (p.y - a.y) - (p.x - a.x) * (b.y - a.y)) / det;
      if (u < 0 || v < 0 || u + v > 1) continue;
      if (a.z + (b.z - a.z) * u + (c.z - a.z) * v > p.z - t.eps) continue;
      if (const auto& pl = planes_[t.planes]; !pl.empty() && clip::clipped(pl, t.model[0] + (t.model[1] - t.model[0]) * u + (t.model[2] - t.model[0]) * v)) continue;
      return true;
    }
    return false;
  }
  bool empty() const { return tris_.empty(); }

 private:
  struct Tri {
    Vec3 on[3], model[3];
    double eps;
    std::size_t planes;    // the clipping planes of its object
  };
  Rect frame_;
  std::vector<std::vector<clip::ClipPlane>> planes_;
  double cell_ = 1;
  int nx_ = 1, ny_ = 1;
  std::vector<Tri> tris_;
  std::vector<std::vector<int>> cells_;
};

// The document without what is not to print, for pictures: what cuts and lights the rest stays.
std::unique_ptr<Document> only(const Document& doc, const PrintOptions& opt, const ViewContext& view) {
  auto kept = std::make_unique<Document>();
  Document& out = *kept;
  Transaction tx(out, "Print");
  out.editState("Print", [&](Document::State& s) { s = doc.state(); });
  for (auto& [id, o] : doc.state().objects) {
    if (o->space != 0 || clip::isClippingPlane(*o) || o->light) continue;
    if ((opt.onlySelected && !doc.selection().count(id)) || (!opt.lockedObjects && (o->locked || doc.layerLook(o->layer, view).locked))) out.remove(id);
  }
  return kept;
}

// The part of a triangle on the side of a plane its normal points to.
std::vector<Vec3> beyond(const std::array<Vec3, 3>& t, const Vec3& origin, const Vec3& normal) {
  std::vector<Vec3> out;
  for (std::size_t i = 0; i < 3; ++i) {
    const Vec3 &a = t[i], &b = t[(i + 1) % 3];
    const double p = (a - origin).dot(normal), q = (b - origin).dot(normal);
    if (p >= 0) out.push_back(a);
    if ((p > 0 && q < 0) || (p < 0 && q > 0)) out.push_back(a + (b - a) * (p / (p - q)));
  }
  return out;
}

// ---- a detail
void detailContents(const Document& doc, const Object& frameObj, const PrintOptions& opt, const ViewContext& view, Group& g) {
  const DetailView& v = *frameObj.detail;
  const Rect f = frameOf(frameObj);
  g.clip = f;
  Drawer d{doc, opt, view, g};
  const Axes ax = axesOf(v);
  const double per = v.isParallel() ? v.scale : 2 * v.distance * std::tan(v.fov * kPi / 360) / std::max(f.height(), 1e-9);
  const double defl = 0.01 * per;        // a hundredth of a mm on paper
  const auto planes = clip::active(doc, clip::kMaxPlanes, view);
  const double nearZ = v.distance * 1e-3;
  auto page = [&](const Vec3& p, Vec3& out) {
    Vec3 q = p - v.target;
    double k = 1 / per, z = q.dot(ax.dir);
    if (!v.isParallel()) {
      double e = v.distance + z;
      if (e < nearZ) return false;
      k *= v.distance / e;
    }
    out = {f.cx() + q.dot(ax.right) * k, f.cy() + q.dot(ax.up) * k, z};
    return true;
  };
  // 3D paths to the page: cut by the clipping planes and in front of the eye.
  auto onPage = [&](const Object& o, std::vector<std::vector<Vec3>> p, int skipPlane = -1) {
    for (std::size_t i = 0; i < planes.size(); ++i)
      if (int(i) != skipPlane && clip::cuts(planes[i], o)) p = cutPath(p, [&](const Vec3& q) { return (q - planes[i].origin).dot(planes[i].normal) - 1e-7; });
    if (!v.isParallel()) p = cutPath(p, [&](const Vec3& q) { return nearZ * 1.01 - (v.distance + (q - v.target).dot(ax.dir)); });
    std::vector<std::vector<Vec3>> out;
    for (auto& path : p) {
      std::vector<Vec3> r;
      for (auto& q : path)
        if (Vec3 x; page(q, x)) r.push_back(x);
      if (r.size() > 1) out.push_back(r);
    }
    return out;
  };
  auto flatAll = [](const std::vector<std::vector<Vec3>>& p) {
    std::vector<std::vector<P2>> out;
    for (auto& q : p) out.push_back(flat(q));
    return out;
  };

  const bool raster = v.display == "Shaded" || v.display == "Rendered" || v.display == "Ghosted" || !opt.vector;
  bool drawn = false;                  // a picture was made: only texts go over it
  if (raster && !rasterizer()) {
    say(g, "no graphics card here to draw shaded details; they print as lines");
  } else if (raster) {
    // At the resolution asked for, within what a graphics card can hold.
    const double asked = opt.dpi / 25.4;
    const double px = std::min({asked, 8192 / std::max(f.width(), 1.0), 8192 / std::max(f.height(), 1.0)});
    if (px < asked * 0.99) say(g, "a detail this large prints at " + std::to_string(int(px * 25.4)) + " dots per inch, not " + std::to_string(int(opt.dpi)));
    int w = std::max(1, int(std::lround(f.width() * px))), h = std::max(1, int(std::lround(f.height() * px)));
    std::vector<std::uint8_t> rgb;
    try {
      rgb = opt.onlySelected || !opt.lockedObjects ? rasterizer()(*only(doc, opt, view), frameObj, w, h, opt) : rasterizer()(doc, frameObj, w, h, opt);
    } catch (const std::exception&) {
      rgb.clear();
    }
    if (rgb.size() == std::size_t(w) * h * 3) {
      Item it;
      it.kind = Item::Image, it.at = {f.x0, f.y0}, it.w = f.width(), it.h = f.height(), it.pxW = w, it.pxH = h;
      it.rgb = std::make_shared<const std::vector<std::uint8_t>>(std::move(rgb));
      g.items.push_back(std::move(it));
      drawn = true;
    } else {
      say(g, "the picture of a detail could not be made; it prints as lines");
    }
  }
  const bool wire = v.display == "Wireframe";
  const bool dashedHidden = v.display == "Technical";

  std::vector<ObjectPtr> solid, loose, areas;
  for (auto& o : blocks::flat(doc, view)) {
    if (o->space != 0 || clip::isClippingPlane(*o) || !d.prints(*o)) continue;
    // A solid or gradient hatch is an area of colour, not a surface that stands in the way.
    if (!drawn && !o->annotation && o->drafting && !o->drafting->hatch.empty() && TopExp_Explorer(o->shape, TopAbs_FACE).More()) {
      areas.push_back(o);
      continue;
    }
    auto k = o->kind();
    bool faces = !o->annotation && (k == GeomKind::Solid || k == GeomKind::PolySurface || k == GeomKind::Surface || k == GeomKind::Mesh);
    if (auto m = mesh::of(o->shape)) {
      // Drawn by its flat patches, so that only edges that show a bend are lines.
      try {
        auto c = std::make_shared<Object>(*o);
        c->shape = mesh::toBrep(*m, true);
        solid.push_back(c);
      } catch (const GeometryError& e) {
        say(g, e.what());
      }
      continue;
    }
    (faces ? solid : loose).push_back(o);
  }
  std::vector<Seen> seen;
  std::vector<ObjectPtr> from;
  // Lines come back at the target's depth, in mm there.
  auto place = [&](const std::vector<std::vector<Vec3>>& p) {
    std::vector<std::vector<P2>> out;
    for (auto& q : p) {
      std::vector<P2> r;
      for (auto& x : q) r.push_back({f.cx() + x.x / per, f.cy() + x.y / per});
      out.push_back(r);
    }
    return out;
  };
  if (!areas.empty()) {   // first, so that lines lie over them
    std::unique_ptr<Occluders> front;
    if (!wire && !solid.empty()) {
      front = std::make_unique<Occluders>(f);
      for (auto& o : solid) front->add(tessellate(o->shape), clip::onlyFor(planes, *o), page);
    }
    for (auto& o : areas) {
      const auto mine = clip::onlyFor(planes, *o);
      std::function<bool(const Vec3&, const Vec3&)> gone;
      if (!mine.empty() || (front && !front->empty()))
        gone = [&](const Vec3& at, const Vec3& paper) { return (!mine.empty() && clip::clipped(mine, at)) || (front && !front->empty() && front->hides(paper)); };
      areaFill(d, *o, page, gone);
      if (o->drafting->fill && o->drafting->fill->border) d.stroke(*o, flatAll(onPage(*o, paths(o->shape, defl))), d.width(*o), d.color(*o), d.dashes(*o));
    }
  }
  if (!drawn && wire) {
    for (auto& o : solid) d.stroke(*o, flatAll(onPage(*o, paths(o->shape, defl))), d.width(*o), d.color(*o), d.dashes(*o));
  } else if (!drawn) {
    std::vector<TopoDS_Shape> shapes;
    for (auto& o : solid) {
      TopoDS_Shape s = o->shape;
      auto cutting = clip::onlyFor(planes, *o);
      if (!v.isParallel()) {
        // What is behind the eye would come out in front of it, turned round.
        const double near = v.distance * 0.01;
        const Vec3 at = v.target - ax.dir * (v.distance - near);
        const BBox b = geom::boundingBox(s);
        bool behind = false, ahead = false;
        for (int i = 0; b.valid() && i < 8; ++i)
          ((Vec3{i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z} - at).dot(ax.dir) < 0 ? behind : ahead) = true;
        if (behind && !ahead) continue;
        if (behind) cutting.push_back({kNoObject, at, -ax.dir});
      }
      if (!cutting.empty()) {
        try {
          s = sections::clipped(s, cutting);
        } catch (const Standard_Failure&) {
          say(g, "an object could not be cut by a clipping plane");
        }
      }
      if (s.IsNull() || !TopExp_Explorer(s, TopAbs_FACE).More()) continue;
      shapes.push_back(s), from.push_back(o);
    }
    try {
      seen = hiddenLines(shapes, v, defl);
    } catch (const Standard_Failure&) {
      say(g, "hidden lines could not be worked out; the detail prints as a wireframe");
      for (auto& o : solid) d.stroke(*o, flatAll(onPage(*o, paths(o->shape, defl))), d.width(*o), d.color(*o), d.dashes(*o));
    }
    if (dashedHidden)
      for (std::size_t i = 0; i < seen.size(); ++i) {
        double w = d.width(*from[i]);
        d.stroke(*from[i], place(seen[i].hidden), w > 0.001 ? w * 0.5 : w, d.color(*from[i]), {2, 1});
      }
  }
  // What the clipping planes cut.
  std::vector<std::pair<Vec3, Vec3>> faced;     // the planes whose cuts were painted
  if (!drawn)
    for (auto& c : sections::cuts(doc, view)) {
      auto o = doc.get(c.object), po = doc.get(c.plane);
      if (!o || !d.prints(*o)) continue;
      const bool facing = c.frame.normal().dot(v.isParallel() ? -ax.dir : (v.target - ax.dir * v.distance - c.frame.origin)) > 1e-9;
      if (!wire && !facing) continue;
      static const SectionStyle plain;
      const SectionStyle* st = doc.sectionStyle(*o, po.get());
      if (!st) st = &plain;
      const Color own = d.color(*o);
      const double w = d.width(*o);
      const HatchPattern* hp = st->hatch.empty() ? nullptr : doc.hatch(st->hatch);
      // The other planes may take part of the cut face away.
      TopoDS_Shape region = c.region;
      if (std::vector<clip::ClipPlane> rest; planes.size() > 1 && !region.IsNull()) {
        for (std::size_t i = 0; i < planes.size(); ++i)
          if (int(i) != c.planeIndex && clip::cuts(planes[i], *o)) rest.push_back(planes[i]);
        try {
          region = sections::clipped(region, rest);
        } catch (const Standard_Failure&) {
        }
      }
      auto loops = sections::loops(region, c.frame, defl);
      auto lift = [&](double a, double b) { return c.frame.origin + c.frame.xAxis * a + c.frame.yAxis * b; };
      std::vector<std::vector<P2>> area;
      for (auto& l : loops) {
        std::vector<P2> q;
        for (auto& p : l)
          if (Vec3 x; page(lift(p[0], p[1]), x)) q.push_back({x.x, x.y});
        if (q.size() > 2) area.push_back(q);
      }
      if (!wire && c.planeIndex >= 0 && std::size_t(c.planeIndex) < planes.size() && !area.empty()) {
        const auto& cp = planes[std::size_t(c.planeIndex)];
        if (std::none_of(faced.begin(), faced.end(), [&](auto& q) { return q.first == cp.origin && q.second == cp.normal; })) faced.push_back({cp.origin, cp.normal});
      }
      if (hp && hp->solid) d.fill(*o, area, d.tone(st->hatchColor.value_or(own)));
      else if (st->background == SectionStyle::Background::Color) d.fill(*o, area, d.ground(st->backgroundColor.value_or(own)));
      else if (!wire && st->background == SectionStyle::Background::Viewport) d.fill(*o, area, Color{255, 255, 255});
      if (hp && !hp->solid && !(wire && c.back)) {
        std::vector<std::vector<Vec3>> lines;
        for (auto& l : sections::hatchLines(loops, *hp, st->hatchScale * per, st->hatchAngle))
          lines.push_back({lift(l[0], l[1]), lift(l[2], l[3])});
        d.stroke(*o, flatAll(onPage(*o, lines, c.planeIndex)), w, d.tone(st->hatchColor.value_or(own)));
      }
      if (st->boundary && st->boundaryWidthScale > 0) {
        std::vector<double> dash;
        if (auto* lt = st->boundaryLinetype.empty() ? nullptr : doc.linetype(st->boundaryLinetype)) dash = lt->dashes;
        d.stroke(*o, flatAll(onPage(*o, paths(c.outline, defl), c.planeIndex)), w <= 0.001 ? w : w * st->boundaryWidthScale,
                 d.tone(st->boundaryColor.value_or(own)), dash);
      }
    }
  // An object that a plane leaves whole stands in front of the cut faces there: paper under it, then its lines.
  for (auto& [origin, normal] : faced)
    for (auto& o : solid) {
      const auto mine = clip::onlyFor(planes, *o);
      if (std::any_of(mine.begin(), mine.end(), [&, at = origin, n = normal](const clip::ClipPlane& p) { return p.origin == at && p.normal == n; })) continue;
      const DisplayMesh m = tessellate(o->shape);
      std::vector<std::vector<P2>> loops;
      auto corner = [&](std::uint32_t i) { return m.origin + Vec3{m.positions[i * 3], m.positions[i * 3 + 1], m.positions[i * 3 + 2]}; };
      for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        std::vector<P2> l;
        double area = 0;
        for (auto& p : beyond({corner(m.indices[t]), corner(m.indices[t + 1]), corner(m.indices[t + 2])}, origin, normal))
          if (Vec3 x; (mine.empty() || !clip::clipped(mine, p)) && page(p, x)) l.push_back({x.x, x.y});
        for (std::size_t i = 0; i < l.size(); ++i) area += l[i][0] * l[(i + 1) % l.size()][1] - l[(i + 1) % l.size()][0] * l[i][1];
        if (l.size() < 3 || std::abs(area) < 1e-9) continue;
        if (area < 0) std::reverse(l.begin(), l.end());
        loops.push_back(std::move(l));
      }
      d.fill(*o, std::move(loops), {255, 255, 255});
      if (!g.items.empty() && g.items.back().kind == Item::Fill) g.items.back().nonzero = true;
    }
  for (std::size_t i = 0; i < seen.size(); ++i)
    d.stroke(*from[i], place(seen[i].visible), d.width(*from[i]), d.color(*from[i]), d.dashes(*from[i]));
  // Curves, points and annotations. In hidden-line details faces hide the curves behind them.
  std::unique_ptr<Occluders> occ;
  if (!drawn && !wire && !solid.empty() && !loose.empty()) {
    occ = std::make_unique<Occluders>(f);
    for (auto& o : solid) occ->add(tessellate(o->shape), clip::onlyFor(planes, *o), page);
  }
  hatchesFirst(loose);
  for (auto& o : loose) note(d, *o, d.color(*o), page, Pass::Backgrounds);
  for (auto& o : loose) {
    const double w = d.width(*o);
    const Color c = d.color(*o);
    note(d, *o, c, page, Pass::Masks);
    if (!drawn) {
      std::vector<std::vector<Vec3>> p;
      if (o->kind() == GeomKind::Point && !o->annotation) {
        TopExp_Explorer e(o->shape, TopAbs_VERTEX);
        Vec3 q = occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(e.Current()))), r = ax.right * (opt.pointSize / 2 * per), u = ax.up * (opt.pointSize / 2 * per);
        p = {{q - r - u, q + r + u}, {q - r + u, q + r - u}};
      } else {
        p = paths(o->shape, defl);
      }
      auto on = onPage(*o, p);
      if (occ && !occ->empty()) {
        std::vector<std::vector<Vec3>> vis;
        for (auto& path : on) {
          std::vector<Vec3> run;
          for (std::size_t i = 1; i < path.size(); ++i) {
            Vec3 a = path[i - 1], b = path[i];
            int n = std::clamp(int(std::ceil(std::hypot(b.x - a.x, b.y - a.y) / 0.2)), 1, 20000);
            for (int k = 0; k < n; ++k) {
              Vec3 s = a + (b - a) * (double(k) / n), t = a + (b - a) * (double(k + 1) / n);
              if (occ->hides((s + t) * 0.5)) {
                if (run.size() > 1) vis.push_back(run);
                run.clear();
              } else {
                if (run.empty()) run.push_back(s);
                // Straight on: move the end rather than add a point.
                if (k > 0 && run.size() > 1) run.back() = t;
                else run.push_back(t);
              }
            }
          }
          if (run.size() > 1) vis.push_back(run);
        }
        on = vis;
      }
      if (o->drafting && !o->drafting->hatch.empty() && TopExp_Explorer(o->shape, TopAbs_FACE).More()) d.fill(*o, flatAll(on), c);
      else d.stroke(*o, flatAll(on), w, c, o->annotation ? std::vector<double>{} : d.dashes(*o));
    }
    if (o->annotation && !planes.empty() && clip::clipped(clip::onlyFor(planes, *o), o->annotation->textPoint)) continue;
    note(d, *o, c, page, Pass::Rest);
  }
}

// The line of text at the top and the bottom edge. Fields in it say what they say on that page.
void stamps(const Document& doc, const PrintOptions& opt, const ViewContext& view, Page& p) {
  Group g;
  Drawer d{doc, opt, view, g};
  for (int top = 0; top < 2; ++top) {
    const std::string& words = top ? opt.top : opt.bottom;
    if (words.empty()) continue;
    Object o;
    Annotation a;
    a.kind = "Text", a.text = words, a.points = {{p.width / 2, top ? p.height - 4 : 4, 0}};
    annotation::override_(a, "TextHeight", "2.2"), annotation::override_(a, "ModelScale", "1");
    annotation::override_(a, "HorizontalAlign", "Center"), annotation::override_(a, "VerticalAlign", top ? "Top" : "Bottom");
    a.styled["OnPage"] = std::to_string(view.layout);
    annotation::resolve(doc, a);
    o.shape = drafting::build(a), o.annotation = a, o.space = view.layout, o.layer = doc.state().currentLayer;
    note(d, o, {0, 0, 0}, [](const Vec3& q, Vec3& r) { return r = q, true; }, Pass::Rest);
  }
  for (auto& i : g.items) i.layer = kNoLayer;
  if (!g.items.empty()) p.groups.push_back(std::move(g));
}

}  // namespace

void setRasterizer(Rasterizer r) { rasterizer() = std::move(r); }

Page draw(const Document& doc, LayoutId id, const PrintOptions& opt) {
  auto* l = doc.layout(id);
  if (!l) throw GeometryError("there is no such layout");
  plotstyles::find(opt.plotStyles);              // throws now rather than printing without the table
  Page p;
  p.name = l->name, p.width = l->width, p.height = l->height;
  const ViewContext page{id, 0};
  std::vector<ObjectPtr> rest;
  // Dates, page numbers and the like say what is true of this page now.
  std::unique_ptr<Document> here;
  if (!opt.top.empty() || !opt.bottom.empty() || std::any_of(doc.special()->begin(), doc.special()->end(), [&](const ObjectPtr& o) {
        return o->space == id && o->annotation && annotation::hasFields(o->annotation->text);
      })) {
    here = std::make_unique<Document>();
    here->editState("Print", [&](Document::State& s) { s = doc.state(); });
    here->peekView(page);
  }
  auto now = [&](const ObjectPtr& o) {
    if (!here || !o->annotation || !annotation::hasFields(o->annotation->text)) return o;
    auto c = std::make_shared<Object>(*o);
    c->annotation->styled["OnPage"] = std::to_string(id);
    annotation::resolve(*here, *c->annotation);
    if (c->annotation->fields == o->annotation->fields) return o;
    c->shape = drafting::build(*c->annotation);
    return ObjectPtr(c);
  };
  // Only what is selected: a picked detail prints whole, the others just the picked objects seen in them.
  const bool inModel = std::any_of(doc.selection().begin(), doc.selection().end(), [&](ObjectId s) {
    auto o = doc.get(s);
    return o && o->space == 0;
  });
  for (auto& o : objectsOn(doc, id)) {
    if (o->block) {                    // taken apart, so that its texts, fills and layers print as they are
      if (doc.isVisible(*o, page))
        for (auto& m : blocks::drawn(doc, *o)) rest.push_back(now(m));
      continue;
    }
    if (!o->detail) {
      rest.push_back(now(o));
      continue;
    }
    if (!doc.isVisible(*o, page)) continue;
    PrintOptions in = opt;
    if (opt.onlySelected) {
      in.onlySelected = !doc.selection().count(o->id);
      if (in.onlySelected && !inModel) continue;
    }
    Group g;
    detailContents(doc, *o, in, {id, o->id}, g);
    p.groups.push_back(std::move(g));
    Group frame;
    Drawer d{doc, opt, page, frame};
    if (d.prints(*o)) pageObject(d, *o);
    if (!frame.items.empty()) p.groups.push_back(std::move(frame));
  }
  Group g;
  Drawer d{doc, opt, page, g};
  hatchesFirst(rest);
  for (auto& o : rest)
    if (d.prints(*o)) note(d, *o, d.color(*o), [](const Vec3& p, Vec3& q) { return q = p, true; }, Pass::Backgrounds);
  for (auto& o : rest)
    if (d.prints(*o)) pageObject(d, *o);
  if (opt.margins) {
    Item m;
    m.paths = {{{l->marginLeft, l->marginBottom}, {l->width - l->marginRight, l->marginBottom}, {l->width - l->marginRight, l->height - l->marginTop},
                {l->marginLeft, l->height - l->marginTop}, {l->marginLeft, l->marginBottom}}};
    m.pen = {0.1, Color{120, 120, 120}}, m.dashes = {2, 2};
    g.items.push_back(m);
  }
  if (!g.items.empty()) p.groups.push_back(std::move(g));
  if (here) stamps(*here, opt, page, p);
  return p;
}

void transform(Page& p, double kx, double ky, double dx, double dy) {
  const double k = std::sqrt(std::abs(kx * ky));         // for widths and letter heights
  auto to = [&](P2& q) { q = {q[0] * kx + dx, q[1] * ky + dy}; };
  auto vec = [&](P2& q) { q = {q[0] * kx, q[1] * ky}; };
  auto rect = [&](std::optional<Rect>& r) {
    if (r) r = Rect{r->x0 * kx + dx, r->y0 * ky + dy, r->x1 * kx + dx, r->y1 * ky + dy};
  };
  rect(p.trim), rect(p.bleed);
  for (auto& g : p.groups) {
    rect(g.clip);
    for (auto& q : g.outline) to(q);
    for (auto& i : g.items) {
      for (auto& path : i.paths)
        for (auto& q : path) to(q);
      if (i.pen.width > 0.001) i.pen.width *= k;
      for (auto& x : i.dashes) x *= k;
      to(i.at), vec(i.across), vec(i.up);
      i.height *= k, i.w *= kx, i.h *= ky;
    }
  }
}

Page onPaper(const Page& p, double w, double h, double margin, bool grow) {
  margin = std::clamp(margin, 0.0, std::min(w, h) / 2 - 1);
  double k = std::min((w - 2 * margin) / p.width, (h - 2 * margin) / p.height);
  if (!grow) k = std::min(k, 1.0);
  const double dx = (w - p.width * k) / 2, dy = (h - p.height * k) / 2;
  Page out = p;
  out.width = w, out.height = h;
  const Rect sheet{0, 0, p.width, p.height};
  for (auto& g : out.groups)
    if (!g.clip) g.clip = sheet;
  transform(out, k, k, dx, dy);
  return out;
}

Page withCutMarks(const Page& p, double bleed, double mark) {
  bleed = std::clamp(bleed, 0.0, 50.0), mark = std::clamp(mark, 2.0, 20.0);
  const double pad = bleed + mark;
  Page out = p;
  out.width = p.width + 2 * pad, out.height = p.height + 2 * pad;
  const Rect ink{-bleed, -bleed, p.width + bleed, p.height + bleed};
  for (auto& g : out.groups)
    if (!g.clip) g.clip = ink;
  transform(out, 1, 1, pad, pad);
  out.trim = Rect{pad, pad, pad + p.width, pad + p.height};
  out.bleed = Rect{mark, mark, out.width - mark, out.height - mark};
  Group g;
  Item m;
  m.pen = {0.1, Color{0, 0, 0}};
  const Rect& t = *out.trim;
  for (const double x : {t.x0, t.x1})
    m.paths.push_back({{x, 0}, {x, mark}}), m.paths.push_back({{x, out.height - mark}, {x, out.height}});
  for (const double y : {t.y0, t.y1})
    m.paths.push_back({{0, y}, {mark, y}}), m.paths.push_back({{out.width - mark, y}, {out.width, y}});
  g.items.push_back(std::move(m));
  out.groups.push_back(std::move(g));
  return out;
}

Page testSheet(double width, double height) {
  Page p;
  p.name = "Printer test", p.width = width, p.height = height;
  Group g;
  Item l;
  l.pen = {0.18, Color{0, 0, 0}};
  auto seg = [&](double x0, double y0, double x1, double y1) { l.paths.push_back({{x0, y0}, {x1, y1}}); };
  auto say = [&](double x, double y, const std::string& t, double h = 2.5) {
    Item it;
    it.kind = Item::Text, it.text = t, it.at = {x, y}, it.height = h;
    g.items.push_back(std::move(it));
  };
  const double x0 = (width - 200) / 2, y0 = height - 250;
  seg(x0, y0, x0 + 200, y0), seg(x0, y0, x0, y0 + 200);
  for (int i = 0; i <= 20; ++i) {
    const double len = i % 5 ? 3 : 5;
    seg(x0 + 10 * i, y0, x0 + 10 * i, y0 + len), seg(x0, y0 + 10 * i, x0 + len, y0 + 10 * i);
  }
  say(x0 + 100, y0 + 8, "200 mm across");
  say(x0 + 20, y0 + 205, "200 mm up");
  for (double m : {5.0, 10.0, 15.0}) {
    seg(m, m, m + 12, m), seg(m, m, m, m + 12);
    seg(width - m, m, width - m - 12, m), seg(width - m, m, width - m, m + 12);
    seg(m, height - m, m + 12, height - m), seg(m, height - m, m, height - m - 12);
    seg(width - m, height - m, width - m - 12, height - m), seg(width - m, height - m, width - m, height - m - 12);
  }
  g.items.push_back(l);
  double y = y0 + 185;
  for (double w : {0.05, 0.09, 0.13, 0.18, 0.25, 0.35, 0.5, 0.7, 1.0, 1.4, 2.0}) {
    Item s;
    s.pen = {w, Color{0, 0, 0}}, s.paths = {{{x0 + 60, y}, {x0 + 180, y}}};
    g.items.push_back(std::move(s));
    say(x0 + 45, y - 1, printWidthText(w) + " mm");
    y -= 9;
  }
  say(width / 2, height - 30, "Printer test sheet: print at actual size (1:1), then measure the two 200 mm lines", 3);
  p.groups.push_back(std::move(g));
  return p;
}

std::string notes(const std::vector<Page>& pages) {
  std::string out;
  for (auto& p : pages) {
    std::set<std::string> said;
    for (auto& g : p.groups)
      if (!g.note.empty() && said.insert(g.note).second) out += (out.empty() ? "" : "\n") + p.name + ": " + g.note;
  }
  return out;
}

Rect printedArea(const Document& doc, const ViewPrint& v, const PrintOptions& opt) {
  if (v.area == ViewPrint::Area::Window && v.window.width() > 1e-9 && v.window.height() > 1e-9) return v.window;
  const double hw = std::max(v.viewWidth, 1e-6) / 2, hh = std::max(v.viewHeight, 1e-6) / 2;
  if (v.area != ViewPrint::Area::Extents) return {-hw, -hh, hw, hh};
  // Everything that prints, by its own lines rather than its box, so that nothing is lost and
  // turned views are not loose.
  const Axes ax = axesOf(v.view);
  const ViewContext view{0, 0, opt.pane};
  const auto planes = clip::active(doc, clip::kMaxPlanes, view);
  Rect r{1e300, 1e300, -1e300, -1e300};
  auto add = [&](const Vec3& p) {
    Vec3 q = p - v.view.target;
    double k = 1;
    if (!v.view.isParallel()) {
      double e = v.view.distance + q.dot(ax.dir);
      if (e < v.view.distance * 1e-3) return;
      k = v.view.distance / e;
    }
    double x = q.dot(ax.right) * k, y = q.dot(ax.up) * k;
    r.x0 = std::min(r.x0, x), r.x1 = std::max(r.x1, x), r.y0 = std::min(r.y0, y), r.y1 = std::max(r.y1, y);
  };
  Group none;
  Drawer d{doc, opt, view, none};
  for (auto& o : blocks::flat(doc, view)) {
    if (o->space != 0 || o->detail || clip::isClippingPlane(*o) || !d.prints(*o)) continue;
    const auto mine = clip::onlyFor(planes, *o);
    auto put = [&](const Vec3& p) {
      if (mine.empty() || !clip::clipped(mine, p)) add(p);
    };
    BBox b = geom::boundingBox(o->shape);
    for (auto& path : paths(o->shape, std::max(b.valid() ? b.diagonal() * 1e-3 : 0.01, 1e-3)))
      for (auto& p : path) put(p);
    const auto k = o->kind();
    if (k == GeomKind::Solid || k == GeomKind::PolySurface || k == GeomKind::Surface || k == GeomKind::Mesh) {
      const DisplayMesh m = tessellate(o->shape);
      for (std::size_t i = 0; i + 2 < m.positions.size(); i += 3) put(m.origin + Vec3{m.positions[i], m.positions[i + 1], m.positions[i + 2]});
    }
    if (o->annotation) {
      const Annotation& a = *o->annotation;
      const double w = a.height * 0.35 * double(a.display.size());
      put(a.textPoint - a.textDir * w), put(a.textPoint + a.textDir * w);
      put(a.textPoint + a.plane.normal().cross(a.textDir) * a.height);
    }
  }
  for (auto& c : sections::cuts(doc, view))
    for (auto& path : paths(c.outline, 0.1))
      for (auto& p : path)
        if (auto o = doc.get(c.object); o && d.prints(*o)) add(p);
  if (r.x1 < r.x0) return {-hw, -hh, hw, hh};
  if (r.width() < 1e-6) r.x0 -= 1, r.x1 += 1;
  if (r.height() < 1e-6) r.y0 -= 1, r.y1 += 1;
  return r;
}

namespace {
Rect printable(const ViewPrint& v) {
  Rect p{v.left, v.bottom, v.width - v.right, v.height - v.top};
  if (p.width() < 1 || p.height() < 1) throw GeometryError("the margins leave no room on the paper");
  return p;
}
double fitScale(const Rect& a, const Rect& p) { return std::max({a.width() / p.width(), a.height() / p.height(), 1e-9}); }
}  // namespace

double printedScale(const Document& doc, const ViewPrint& v, const PrintOptions& opt) {
  return v.scale > 0 && v.view.isParallel() ? v.scale : fitScale(printedArea(doc, v, opt), printable(v));
}

Page drawView(const Document& doc, const ViewPrint& v, const PrintOptions& opt) {
  const Rect room = printable(v), a = printedArea(doc, v, opt);
  const double k = v.scale > 0 && v.view.isParallel() ? v.scale : fitScale(a, room);
  const double w = a.width() / k, h = a.height() / k;     // on paper
  double x = room.cx() - w / 2, y = room.cy() - h / 2;
  if (!v.centered) {
    using C = ViewPrint::Corner;
    x = v.corner == C::LowerLeft || v.corner == C::UpperLeft ? room.x0 + v.offsetX : room.x1 - v.offsetX - w;
    y = v.corner == C::LowerLeft || v.corner == C::LowerRight ? room.y0 + v.offsetY : room.y1 - v.offsetY - h;
  }
  Rect on{std::max(x, room.x0), std::max(y, room.y0), std::min(x + w, room.x1), std::min(y + h, room.y1)};
  if (v.area == ViewPrint::Area::Extents) {    // lines along the very edge keep their full width
    if (on.x0 == x) on.x0 -= 1;
    if (on.y0 == y) on.y0 -= 1;
    if (on.x1 == x + w) on.x1 += 1;
    if (on.y1 == y + h) on.y1 += 1;
    on = {std::max(on.x0, 0.0), std::max(on.y0, 0.0), std::min(on.x1, v.width), std::min(on.y1, v.height)};
  }
  Page p;
  p.name = v.view.title.empty() ? "Model" : v.view.title, p.width = v.width, p.height = v.height;
  if (on.width() > 1e-6 && on.height() > 1e-6) {
    Object o;
    o.detail = v.view;
    Rect frame = on;
    if (v.view.isParallel()) {
      // The frame is just what prints; the view moves so that its middle is in the middle.
      const Axes ax = axesOf(v.view);
      const double u = a.x0 + (on.cx() - x) * k, t = a.y0 + (on.cy() - y) * k;
      o.detail->target = v.view.target + ax.right * u + ax.up * t;
      o.detail->scale = k;
    } else {
      // The line of sight stays in the middle of the frame, which can then be larger than the paper.
      const double cx = x - a.x0 / k, cy = y - a.y0 / k;
      const double hw = std::max({cx - on.x0, on.x1 - cx, 1.0}), hh = std::max({cy - on.y0, on.y1 - cy, 1.0});
      frame = {cx - hw, cy - hh, cx + hw, cy + hh};
      o.detail->fov = 2 * std::atan(hh * k / v.view.distance) * 180 / kPi;
    }
    o.shape = frameShape(frame);
    Group g;
    detailContents(doc, o, opt, {0, 0, opt.pane}, g);
    g.clip = on;
    p.groups.push_back(std::move(g));
  }
  if (opt.margins) {
    Group g;
    Item m;
    m.paths = {{{room.x0, room.y0}, {room.x1, room.y0}, {room.x1, room.y1}, {room.x0, room.y1}, {room.x0, room.y0}}};
    m.pen = {0.1, Color{120, 120, 120}}, m.dashes = {2, 2};
    g.items.push_back(m);
    p.groups.push_back(std::move(g));
  }
  stamps(doc, opt, {}, p);
  return p;
}

}  // namespace ak::layouts
