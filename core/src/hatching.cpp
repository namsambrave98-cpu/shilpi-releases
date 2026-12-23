// Akriti core: hatches.
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/hatching.hpp>
#include <akriti/plotting.hpp>
#include <akriti/sections.hpp>

#include "occt_util.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepLib_FindSurface.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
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
