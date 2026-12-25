// Akriti core: hatches.
#include <akriti/commands.hpp>
#include <akriti/draft/text.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/hatching.hpp>
#include <akriti/plotting.hpp>
#include <akriti/sections.hpp>

#include "occt_util.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepLib_FindSurface.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <GProp_GProps.hxx>
#include <Geom_Plane.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace ak::hatching {

namespace {
std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
double areaOf(const TopoDS_Shape& f) {
  GProp_GProps g;
  BRepGProp::SurfaceProperties(f, g);
  return std::abs(g.Mass());
}
TopoDS_Wire wireOf(const TopoDS_Shape& s) {
  if (s.ShapeType() == TopAbs_WIRE) return TopoDS::Wire(s);
  if (s.ShapeType() == TopAbs_EDGE) return BRepBuilderAPI_MakeWire(TopoDS::Edge(s)).Wire();
  TopTools_ListOfShape l;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) l.Append(e.Current());
  BRepBuilderAPI_MakeWire mw;
  mw.Add(l);
  if (!mw.IsDone()) throw GeometryError("hatch boundaries must be closed curves");
  return mw.Wire();
}
gp_Pln planeUnder(const TopoDS_Shape& s, const Plane& hint) {
  BRepLib_FindSurface fs(s, 1e-3, true);
  if (fs.Found())
    if (auto p = Handle(Geom_Plane)::DownCast(fs.Surface()); !p.IsNull()) return p->Pln();
  return occ::Pln(hint);
}
Vec3 onto(const gp_Pln& pl, const Vec3& p) {
  Vec3 n = occ::toVec(pl.Axis().Direction());
  return p - n * (p - occ::toVec(pl.Location())).dot(n);
}
bool inside(const TopoDS_Face& f, const Vec3& p) {
  BRepClass_FaceClassifier c(f, occ::P(p), 1e-6);
  return c.State() == TopAbs_IN || c.State() == TopAbs_ON;
}
Vec3 firstPoint(const TopoDS_Shape& s) {
  TopExp_Explorer e(s, TopAbs_VERTEX);
  return occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(e.Current())));
}
}  // namespace

std::vector<TopoDS_Shape> region(const std::vector<TopoDS_Shape>& curves) {
  struct Loop {
    TopoDS_Wire w;
    TopoDS_Face f;
    double area;
    int parent = -1, depth = 0;
    std::vector<int> holes;
  };
  std::vector<Loop> ls;
  for (auto& c : curves) {
    if (!drafting::isClosed(c)) throw GeometryError("hatch boundaries must be closed curves");
    TopoDS_Wire w = wireOf(c);
    w.Orientation(TopAbs_FORWARD);
    BRepBuilderAPI_MakeFace mf(w, true);
    if (!mf.IsDone()) throw GeometryError("hatch boundaries must be flat");
    ls.push_back({w, mf.Face(), areaOf(mf.Face()), -1, 0, {}});
  }
  std::sort(ls.begin(), ls.end(), [](auto& a, auto& b) { return a.area > b.area; });
  for (std::size_t i = 0; i < ls.size(); ++i)
    for (std::size_t j = i; j-- > 0;)
      if (inside(ls[j].f, firstPoint(ls[i].w))) {   // the smallest one around it
        ls[i].parent = int(j), ls[i].depth = ls[j].depth + 1;
        if (ls[i].depth % 2) ls[j].holes.push_back(int(i));
        break;
      }
  std::vector<TopoDS_Shape> out;
  for (auto& l : ls) {
    if (l.depth % 2) continue;
    if (l.holes.empty()) {
      out.push_back(l.f);
      continue;
    }
    BRepBuilderAPI_MakeFace mf(l.f);
    for (int h : l.holes) {
      TopoDS_Wire w = ls[std::size_t(h)].w;
      // Holes run the other way round.
      gp_Dir a = BRepAdaptor_Surface(l.f).Plane().Axis().Direction(), b = BRepAdaptor_Surface(ls[std::size_t(h)].f).Plane().Axis().Direction();
      bool same = (a.Dot(b) > 0) == ((l.f.Orientation() == TopAbs_FORWARD) == (ls[std::size_t(h)].f.Orientation() == TopAbs_FORWARD));
      if (same) w.Reverse();
      mf.Add(w);
    }
    ShapeFix_Shape fix(mf.Face());
    fix.Perform();
    for (TopExp_Explorer e(fix.Shape(), TopAbs_FACE); e.More(); e.Next()) out.push_back(e.Current());
  }
  return out;
}

std::vector<TopoDS_Shape> cells(const std::vector<TopoDS_Shape>& curves, const Plane& hint) {
  std::vector<TopoDS_Shape> out;
  if (curves.empty()) return out;
  BRep_Builder b;
  TopoDS_Compound all;
  b.MakeCompound(all);
  for (auto& k : curves) b.Add(all, k);
  gp_Pln pln = planeUnder(all, hint);
  BBox bb = geom::boundingBox(all);
  Vec3 c = bb.center(), o = occ::toVec(pln.Location());
  double u = (c - o).dot(occ::toVec(pln.XAxis().Direction())), v = (c - o).dot(occ::toVec(pln.YAxis().Direction()));
  const double half = bb.diagonal() + 1;
  TopoDS_Face big = BRepBuilderAPI_MakeFace(pln, u - half, u + half, v - half, v + half).Face();
  TopTools_ListOfShape args, tools;
  args.Append(big);
  for (TopExp_Explorer e(all, TopAbs_EDGE); e.More(); e.Next()) tools.Append(e.Current());
  BRepAlgoAPI_Splitter sp;
  sp.SetArguments(args);
  sp.SetTools(tools);
  sp.SetFuzzyValue(1e-5);
  sp.Build();
  if (!sp.IsDone()) throw GeometryError("could not work out the areas between the curves");
  for (TopExp_Explorer e(sp.Shape(), TopAbs_FACE); e.More(); e.Next())
    if (geom::boundingBox(e.Current()).diagonal() < 2 * half) out.push_back(e.Current());  // not the outside
  return out;
}

std::optional<std::size_t> cellAt(const std::vector<TopoDS_Shape>& cs, const Vec3& p, const Plane& hint) {
  for (std::size_t i = 0; i < cs.size(); ++i) {
    TopoDS_Face f = TopoDS::Face(cs[i]);
    if (inside(f, onto(planeUnder(f, hint), p))) return i;
  }
  return std::nullopt;
}

TopoDS_Shape joined(const std::vector<TopoDS_Shape>& faces) {
  if (faces.size() < 2) return faces.empty() ? TopoDS_Shape() : faces[0];
  TopTools_ListOfShape a, t;
  for (std::size_t i = 0; i < faces.size(); ++i) (i ? t : a).Append(faces[i]);
  BRepAlgoAPI_Fuse fu;
  fu.SetArguments(a);
  fu.SetTools(t);
  fu.Build();
  if (!fu.IsDone()) throw GeometryError("could not join the areas");
  ShapeUpgrade_UnifySameDomain u(fu.Shape(), true, true, false);
  u.Build();
  return u.Shape();
}

std::vector<std::string> patterns(const Document& doc) {
  std::vector<std::string> out;
  for (auto& h : standardHatches()) out.push_back(h.name);
  for (auto& h : doc.state().hatches)
    if (std::find(out.begin(), out.end(), h.name) == out.end()) out.push_back(h.name);
  return out;
}

const HatchPattern& pattern(const Document& doc, const std::string& name) {
  if (auto* p = doc.hatch(name)) return *p;
  static const std::vector<HatchPattern> older = [] {
    auto line = [](double a, double off) {
      HatchLine l;
      l.angleDeg = a, l.offsetY = off;
      return l;
    };
    return std::vector<HatchPattern>{{"Lines", false, {line(45, 3)}}, {"Dense", false, {line(45, 1.5)}}, {"Cross", false, {line(45, 3), line(135, 3)}},
                                     {"Horizontal", false, {line(0, 3)}}, {"Vertical", false, {line(90, 3)}}};
  }();
  std::string all;
  for (auto& n : patterns(doc)) {
    if (lower(n) == lower(name)) return *doc.hatch(n);
    all += (all.empty() ? "" : ", ") + n;
  }
  for (auto& p : older)
    if (lower(p.name) == lower(name)) return p;
  throw GeometryError("there is no hatch pattern called " + name + " (" + all + ")");
}

TopoDS_Shape build(const HatchPattern& p, const HatchFill& f) {
  if (f.region.IsNull()) throw GeometryError("the hatch has no area");
  if (p.solid) return f.region;
  if (f.scale <= 0) throw GeometryError("the hatch scale must be more than 0");
  auto loops = sections::loops(f.region, f.plane, std::max(0.001, geom::boundingBox(f.region).diagonal() * 1e-4));
  // Count before drawing: a fine pattern on a big area would never end.
  double lines = 0, area = areaOf(f.region);
  for (auto& l : p.lines) {
    double run = 0;
    for (double d : l.dashes) run += d;
    lines += area / std::max(1e-9, std::abs(l.offsetY) * f.scale) / (run > 0 ? run * f.scale : std::sqrt(area));
  }
  if (lines > 60000) throw GeometryError("the pattern is too fine for this area; use a larger scale");
  auto segs = sections::hatchLines(loops, p, f.scale, f.angle);
  if (segs.empty()) throw GeometryError("the area is smaller than one pattern line; use a smaller scale");
  BRep_Builder b;
  TopoDS_Compound c;
  b.MakeCompound(c);
  if (f.border)
    for (TopExp_Explorer e(f.region, TopAbs_EDGE); e.More(); e.Next()) b.Add(c, e.Current());
  for (auto& s : segs) {
    Vec3 p0 = f.plane.toWorld(s[0], s[1]), p1 = f.plane.toWorld(s[2], s[3]);
    if ((p1 - p0).length() < 1e-6) p1 = p0 + f.plane.xAxis * std::max(1e-3, 0.05 * f.scale);  // a dot
    b.Add(c, BRepBuilderAPI_MakeEdge(occ::P(p0), occ::P(p1)).Edge());
  }
  return c;
}

Object make(const Document& doc, const TopoDS_Shape& reg, const std::string& name, double scale, double angle, const Vec3& base,
            const Plane& cplane, std::optional<Color> background) {
  auto& p = pattern(doc, name);
  gp_Pln pln = planeUnder(reg, cplane);
  HatchFill f;
  f.region = reg;
  Vec3 n = occ::toVec(pln.Axis().Direction());
  if (n.dot(cplane.normal()) < 0) n = -n;
  Vec3 x = cplane.xAxis - n * cplane.xAxis.dot(n);
  if (x.length() < 1e-6) x = cplane.yAxis - n * cplane.yAxis.dot(n);
  f.plane = {onto(pln, base), x.normalized(), n.cross(x.normalized()).normalized()};
  f.scale = scale, f.angle = angle, f.background = background;
  Object o;
  o.drafting = DraftingComponent{};
  o.drafting->hatch = p.name;
  o.drafting->fill = f;
  o.shape = build(p, f);
  o.names = {};
  return o;
}

Vec3 insideOf(const TopoDS_Shape& area, const Plane& hint) {
  // The middle of the widest stretch across it, looked for at a few heights.
  const Plane pl = drafting::planeOf(area, hint).value_or(hint);
  std::vector<std::vector<std::array<double, 2>>> ls;
  double y0 = 1e300, y1 = -1e300;
  for (auto& l : sections::loops(area, pl, std::max(0.001, geom::boundingBox(area).diagonal() * 1e-4))) {
    ls.push_back({l.begin(), l.end()});
    for (auto& p : l) y0 = std::min(y0, p[1]), y1 = std::max(y1, p[1]);
  }
  double wide = -1, bx = 0, by = 0;
  for (double t : {0.5, 0.31, 0.69, 0.12, 0.88, 0.03, 0.97}) {
    const double y = y0 + (y1 - y0) * t;
    std::vector<double> xs;
    for (auto& l : ls)
      for (std::size_t i = 0; i < l.size(); ++i) {
        auto &p = l[i], &q = l[(i + 1) % l.size()];
        if ((p[1] <= y) != (q[1] <= y)) xs.push_back(p[0] + (q[0] - p[0]) * (y - p[1]) / (q[1] - p[1]));
      }
    std::sort(xs.begin(), xs.end());
    for (std::size_t i = 0; i + 1 < xs.size(); i += 2)
      if (xs[i + 1] - xs[i] > wide * 1.05) wide = xs[i + 1] - xs[i], bx = (xs[i] + xs[i + 1]) / 2, by = y;
  }
  if (wide < 0) throw GeometryError("the area has no inside");
  return pl.toWorld(bx, by);
}

HatchSource sourceOf(const Document& doc, const TopoDS_Shape& area, const std::vector<ObjectId>& from, bool cells) {
  HatchSource s;
  s.cells = cells;
  s.seeds = {insideOf(area, {})};
  std::vector<TopoDS_Shape> marks;                      // the middle of each edge round it
  for (TopExp_Explorer e(area, TopAbs_EDGE); e.More(); e.Next()) {
    if (BRep_Tool::Degenerated(TopoDS::Edge(e.Current()))) continue;
    BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
    marks.push_back(BRepBuilderAPI_MakeVertex(c.Value((c.FirstParameter() + c.LastParameter()) / 2)).Vertex());
  }
  std::vector<bool> met(marks.size(), false);
  const BBox round = geom::boundingBox(area);
  for (auto id : from) {
    const auto shape = shapeOfRef(doc, id);
    const BBox b = geom::boundingBox(shape);
    if (b.min.x > round.max.x + 1e-3 || b.max.x < round.min.x - 1e-3 || b.min.y > round.max.y + 1e-3 || b.max.y < round.min.y - 1e-3 || b.min.z > round.max.z + 1e-3 || b.max.z < round.min.z - 1e-3) continue;
    bool bounds = false;
    for (std::size_t i = 0; i < marks.size(); ++i) {
      if (met[i] && bounds) continue;
      BRepExtrema_DistShapeShape d(marks[i], shape);
      if (d.IsDone() && d.Value() < 1e-3 && !met[i]) met[i] = bounds = true;
    }
    if (bounds) s.ids.push_back(id);
  }
  if (std::find(met.begin(), met.end(), false) != met.end()) s.ids.clear();   // something else bounds it too
  return s;
}

std::optional<std::vector<double>> strokes(const std::vector<double>& given, double& lead) {
  lead = 0;
  const std::size_t n = given.size();
  if (std::none_of(given.begin(), given.end(), [](double d) { return d < 0; })) return std::vector<double>{};
  if (std::none_of(given.begin(), given.end(), [](double d) { return d >= 0; })) return std::nullopt;
  std::size_t first = 0;                                // a stroke with a gap in front of it
  while (given[first] < 0 || given[(first + n - 1) % n] >= 0) ++first;
  for (std::size_t i = 0; i < first; ++i) lead += std::abs(given[i]);
  std::vector<double> out;
  for (std::size_t i = 0; i < n; ++i) {
    const double d = given[(first + i) % n];
    if ((out.size() % 2 == 1) == (d >= 0)) out.back() += std::abs(d);
    else out.push_back(std::abs(d));
  }
  return out;
}

std::vector<HatchPattern> readPatterns(std::istream& f, double k) {
  std::vector<HatchPattern> got;
  for (std::string l; std::getline(f, l);) {
    if (auto p = l.find(';'); p != std::string::npos) l.erase(p);
    while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
    if (l.empty()) continue;
    if (l[0] == '*') {
      HatchPattern p;
      p.name = l.substr(1, l.find(',') == std::string::npos ? std::string::npos : l.find(',') - 1);
      got.push_back(p);
      continue;
    }
    if (got.empty()) continue;
    std::vector<double> v;
    std::stringstream ss(l);
    for (std::string t; std::getline(ss, t, ',');) v.push_back(std::strtod(t.c_str(), nullptr) * k);
    if (v.size() < 5) continue;
    HatchLine h;
    double lead = 0;
    h.angleDeg = v[0] / k, h.baseX = v[1], h.baseY = v[2], h.offsetX = v[3], h.offsetY = v[4];
    auto dashes = strokes({v.begin() + 5, v.end()}, lead);
    if (!dashes || std::abs(h.offsetY) < 1e-9) continue;
    const double t = h.angleDeg * 3.14159265358979323846 / 180;
    h.dashes = *dashes, h.baseX += lead * std::cos(t), h.baseY += lead * std::sin(t);
    got.back().lines.push_back(h);
  }
  std::erase_if(got, [](auto& p) { return p.lines.empty(); });
  return got;
}

// ---- gradients
Color colourAt(const HatchGradient& g, const Vec3& p) {
  if (g.stops.empty()) return {};
  const Vec3 d = g.to - g.from;
  const double l = d.length();
  double t = l < 1e-12 ? 0 : g.kind == HatchGradient::Radial ? (p - g.from).length() / l : (p - g.from).dot(d) / (l * l);
  // Beyond the two points the end colours go on, unless the colours are repeated.
  const double n = std::max(1e-6, std::abs(g.repeat));
  t *= n;
  if (n > 1 || g.reflect) {
    const double whole = std::floor(t);
    t -= whole;
    if (g.reflect && std::fmod(std::abs(whole), 2) == 1) t = 1 - t;
  }
  t = std::clamp(t, 0.0, 1.0);
  auto& s = g.stops;
  if (t <= s.front().first) return s.front().second;
  for (std::size_t i = 1; i < s.size(); ++i)
    if (t <= s[i].first) {
      const double w = s[i].first - s[i - 1].first, u = w > 1e-12 ? (t - s[i - 1].first) / w : 1;
      auto mix = [&](int a, int b) { return std::uint8_t(std::lround(a + (b - a) * u)); };
      const Color &a = s[i - 1].second, &b = s[i].second;
      return {mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b)};
    }
  return s.back().second;
}

std::vector<Shade> shades(const HatchFill& f, int steps) {
  std::vector<Shade> out;
  if (!f.gradient || f.region.IsNull()) return out;
  const HatchGradient& g = *f.gradient;
  // Across the colours, so that every band of the area has one colour. A radial one is cut both ways.
  Plane pl = f.plane;
  const Vec3 n = pl.normal(), d = (g.to - g.from) - n * (g.to - g.from).dot(n);
  if (d.length() > 1e-12) pl.yAxis = d.normalized(), pl.xAxis = pl.yAxis.cross(n);
  std::vector<std::vector<draft::P2>> loops;
  double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
  for (auto& l : sections::loops(f.region, pl, std::max(0.001, geom::boundingBox(f.region).diagonal() * 1e-3))) {
    loops.emplace_back();
    for (auto& p : l) loops.back().push_back({p[0], p[1]}), x0 = std::min(x0, p[0]), x1 = std::max(x1, p[0]), y0 = std::min(y0, p[1]), y1 = std::max(y1, p[1]);
  }
  const bool radial = g.kind == HatchGradient::Radial;
  const double size = radial ? std::max(x1 - x0, y1 - y0) : y1 - y0, step = size / std::max(4, steps);
  if (!(step > 0)) return out;
  // Four-sided pieces with level tops and bottoms, cut into bands.
  for (auto& q : draft::fillPieces(loops, false)) {
    const double a = q[0].y, b = q[2].y;
    if (b - a < 1e-12) continue;
    auto side = [&](const draft::P2& lo, const draft::P2& hi, double y) { return lo.x + (hi.x - lo.x) * (y - a) / (b - a); };
    for (double lo = a; lo < b - 1e-12;) {
      const double hi = std::min(b, y0 + (std::floor((lo - y0) / step + 1e-6) + 1) * step);
      const double l0 = side(q[0], q[3], lo), r0 = side(q[1], q[2], lo), l1 = side(q[0], q[3], hi), r1 = side(q[1], q[2], hi);
      const int across = radial ? std::max(1, int(std::ceil(std::max(r0 - l0, r1 - l1) / step))) : 1;
      for (int i = 0; i < across; ++i) {
        const double u = double(i) / across, v = double(i + 1) / across;
        Shade s;
        s.at = {pl.toWorld(l0 + (r0 - l0) * u, lo), pl.toWorld(l0 + (r0 - l0) * v, lo), pl.toWorld(l1 + (r1 - l1) * v, hi), pl.toWorld(l1 + (r1 - l1) * u, hi)};
        s.colour = colourAt(g, (s.at[0] + s.at[1] + s.at[2] + s.at[3]) * 0.25);
        out.push_back(s);
      }
      lo = hi;
    }
  }
  return out;
}

bool isHatch(const Object& o) { return o.drafting && !o.drafting->hatch.empty(); }

void rebuild(const Document& doc, Object& o) {
  if (!isHatch(o) || !o.drafting->fill) return;
  o.shape = build(pattern(doc, o.drafting->hatch), *o.drafting->fill);
  o.names = {};
}

void map(const Document& doc, Object& o, const std::function<TopoDS_Shape(const TopoDS_Shape&)>& shape, const std::function<Vec3(const Vec3&)>& point) {
  if (!isHatch(o) || !o.drafting->fill) return;
  HatchFill& f = *o.drafting->fill;
  f.region = shape(f.region);
  if (f.gradient) f.gradient->from = point(f.gradient->from), f.gradient->to = point(f.gradient->to);
  if (f.source)
    for (auto& p : f.source->seeds) p = point(p);
  Vec3 at = point(f.plane.origin), x = point(f.plane.origin + f.plane.xAxis) - at, y = point(f.plane.origin + f.plane.yAxis) - at;
  if (x.length() > 1e-9 && y.length() > 1e-9) {
    f.scale *= std::sqrt(x.length() * y.length());
    x = x.normalized();
    y = y - x * y.dot(x);
    if (y.length() > 1e-9) f.plane = {at, x, y.normalized()};
  }
  try {
    rebuild(doc, o);
  } catch (const GeometryError&) {
    o.shape = f.region;  // squeezed flat, or bent out of its plane
  }
}

}  // namespace ak::hatching
