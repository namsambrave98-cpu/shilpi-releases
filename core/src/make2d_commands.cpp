// Akriti core: Make2D, flat line drawings of the model with hidden lines worked out.
#include <akriti/mesh.hpp>
#include <akriti/annotation.hpp>
#include <akriti/clipping.hpp>
#include <akriti/drafting.hpp>
#include <akriti/sections.hpp>
#include <akriti/tessellate.hpp>

#include "xform.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepLib.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_QuasiUniformDeflection.hxx>
#include <GeomAPI_PointsToBSpline.hxx>
#include <GeomAdaptor_Curve.hxx>
#include <GeomProjLib.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_Plane.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <HLRAlgo_Projector.hxx>
#include <HLRBRep_Algo.hxx>
#include <HLRBRep_HLRToShape.hxx>
#include <HLRBRep_PolyAlgo.hxx>
#include <HLRBRep_PolyHLRToShape.hxx>
#include <Standard_Failure.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>

namespace ak {

using namespace cmdutil;
using xf::keyed;
using Next = std::optional<InputSpec>;
using Opt = OptionSpec;

namespace {

enum Kind { Curves, Tangents, Silhouettes, Cuts, Notes, Frame };
const char* const kKindNames[] = {"Curves", "Tangents", "Silhouettes", "Clipping planes", "Annotations", "View rectangle"};

struct Settings {
  bool tangents = true, hidden = true, silhouettes = false, cuts = true, frame = false;
};

// Where the drawing is seen from. x to the right and y up; the drawing keeps true size at the origin.
struct Look {
  std::string name;
  Plane screen;
  bool perspective = false;
  double lens = 0;               // eye to origin
  double width = 0, height = 0;  // what the view shows
};

struct Line {
  TopoDS_Shape shape;  // on world XY
  ObjectId from = kNoObject;
  Kind kind = Curves;
  bool hidden = false;
  std::optional<Annotation> note;
};

// Runs of a curve with the same answer to a question.
struct Run {
  double a, b;
  int what;
};
std::vector<Run> split(double f, double l, int steps, const std::function<int(double)>& ask, bool endsCross = false) {
  std::vector<double> t;
  std::vector<int> w;
  // Not at the very ends, where edges meet others.
  for (int i = 0; i <= steps; ++i) {
    double k = i == 0 ? 0.004 : i == steps ? steps - 0.004 : double(i);
    t.push_back(f + (l - f) * k / steps), w.push_back(ask(t.back()));
  }
  for (std::size_t i = 1; i + 1 < w.size(); ++i)   // a lone sample is a crossing, not a run
    if (w[i - 1] == w[i + 1] && w[i] != w[i - 1]) w[i] = w[i - 1];
  if (endsCross && w.size() > 2) w[0] = w[1], w.back() = w[w.size() - 2];  // ends touch other lines at corners
  std::vector<Run> out{{f, l, w[0]}};
  for (std::size_t i = 1; i < w.size(); ++i) {
    if (w[i] == w[i - 1]) continue;
    double a = t[i - 1], b = t[i];
    for (int k = 0; k < 24; ++k) {
      double m = (a + b) / 2;
      (ask(m) == w[i - 1] ? a : b) = m;
    }
    out.back().b = (a + b) / 2;
    out.push_back({(a + b) / 2, l, w[i]});
  }
  return out;
}

// The faces of the model on the drawing: is something in front of a point, is there anything at all?
class Faces {
 public:
  explicit Faces(double size) : cell_(std::max(size / 200, 1e-3)) {}
  void add(const DisplayMesh& m, const std::function<Vec3(const Vec3&)>& at) {
    std::vector<Vec3> p;
    for (std::size_t i = 0; i + 2 < m.positions.size(); i += 3) p.push_back(at(m.origin + Vec3{m.positions[i], m.positions[i + 1], m.positions[i + 2]}));
    for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
      std::array<Vec3, 3> t{p[m.indices[i]], p[m.indices[i + 1]], p[m.indices[i + 2]]};
      if (std::abs((t[1].x - t[0].x) * (t[2].y - t[0].y) - (t[1].y - t[0].y) * (t[2].x - t[0].x)) < 1e-12) continue;
      auto n = std::uint32_t(tris_.size());
      tris_.push_back(t);
      auto [x0, x1] = std::minmax({t[0].x, t[1].x, t[2].x});
      auto [y0, y1] = std::minmax({t[0].y, t[1].y, t[2].y});
      for (auto x = key(x0); x <= key(x1); ++x)
        for (auto y = key(y0); y <= key(y1); ++y) cells_[pack(x, y)].push_back(n);
    }
  }
  bool any(double x, double y) const {
    return hit(x, y, [](double) { return true; });
  }
  bool hides(const Vec3& p, double tol) const {
    return hit(p.x, p.y, [&](double z) { return z > p.z + tol; });
  }

 private:
  std::int64_t key(double v) const { return std::int64_t(std::floor(v / cell_)); }
  static std::int64_t pack(std::int64_t x, std::int64_t y) { return x * 0x100000001LL ^ (y + (y << 21)); }
  template <class F>
  bool hit(double x, double y, F ok) const {
    auto c = cells_.find(pack(key(x), key(y)));
    if (c == cells_.end()) return false;
    for (auto i : c->second) {
      auto& t = tris_[i];
      double d = (t[1].x - t[0].x) * (t[2].y - t[0].y) - (t[1].y - t[0].y) * (t[2].x - t[0].x);
      double u = ((x - t[0].x) * (t[2].y - t[0].y) - (y - t[0].y) * (t[2].x - t[0].x)) / d;
      double v = ((t[1].x - t[0].x) * (y - t[0].y) - (t[1].y - t[0].y) * (x - t[0].x)) / d;
      if (u < -1e-9 || v < -1e-9 || u + v > 1 + 1e-9) continue;
      if (ok(t[0].z + u * (t[1].z - t[0].z) + v * (t[2].z - t[0].z))) return true;
    }
    return false;
  }
  double cell_;
  std::vector<std::array<Vec3, 3>> tris_;
  std::unordered_map<std::int64_t, std::vector<std::uint32_t>> cells_;
};

// Lines already on the drawing, to leave out others that fall on them.
class Drawn {
 public:
  Drawn(double size, double tol) : cell_(std::max(size / 200, tol * 8)), tol_(tol) {}
  void add(const std::vector<Vec3>& p) {
    for (std::size_t i = 1; i < p.size(); ++i) {
      auto n = std::uint32_t(segs_.size());
      segs_.push_back({p[i - 1], p[i]});
      double len = (p[i] - p[i - 1]).length();
      int steps = int(len / cell_ * 2) + 1;
      std::int64_t last = 0;
      for (int k = 0; k <= steps; ++k) {
        Vec3 q = p[i - 1] + (p[i] - p[i - 1]) * (double(k) / steps);
        auto c = pack(key(q.x), key(q.y));
        if (k && c == last) continue;
        cells_[c].push_back(n), last = c;
      }
    }
  }
  bool at(const Vec3& p) const {
    for (int dx = -1; dx <= 1; ++dx)
      for (int dy = -1; dy <= 1; ++dy) {
        auto c = cells_.find(pack(key(p.x) + dx, key(p.y) + dy));
        if (c == cells_.end()) continue;
        for (auto i : c->second) {
          auto& [a, b] = segs_[i];
          double vx = b.x - a.x, vy = b.y - a.y, d = vx * vx + vy * vy;
          double t = d > 0 ? std::clamp(((p.x - a.x) * vx + (p.y - a.y) * vy) / d, 0.0, 1.0) : 0;
          if (std::hypot(p.x - a.x - vx * t, p.y - a.y - vy * t) <= tol_) return true;
        }
      }
    return false;
  }

 private:
  std::int64_t key(double v) const { return std::int64_t(std::floor(v / cell_)); }
  static std::int64_t pack(std::int64_t x, std::int64_t y) { return x * 0x100000001LL ^ (y + (y << 21)); }
  double cell_, tol_;
  std::vector<std::pair<Vec3, Vec3>> segs_;
  std::unordered_map<std::int64_t, std::vector<std::uint32_t>> cells_;
};

std::vector<Vec3> pointsOn(const Handle(Geom_Curve) & c, double f, double l, double defl) {
  GeomAdaptor_Curve ad(c, f, l);
  std::vector<Vec3> out;
  if (ad.GetType() == GeomAbs_Line) return {occ::toVec(c->Value(f)), occ::toVec(c->Value(l))};
  GCPnts_QuasiUniformDeflection d(ad, defl, f, l);
  if (d.IsDone())
    for (int i = 1; i <= d.NbPoints(); ++i) out.push_back(occ::toVec(d.Value(i)));
  if (out.size() < 2)
    for (int i = 0; i <= 16; ++i) out.push_back(occ::toVec(c->Value(f + (l - f) * i / 16)));
  return out;
}
double lengthOf(const std::vector<Vec3>& p) {
  double s = 0;
  for (std::size_t i = 1; i < p.size(); ++i) s += (p[i] - p[i - 1]).length();
  return s;
}

int faceCount(const TopoDS_Shape& s) {
  int n = 0;
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) ++n;
  return n;
}
constexpr int kExactFaces = 2000;  // above this, hidden lines are worked out on triangles

std::vector<Line> draw(const Document& doc, const std::vector<ObjectId>& ids, const Look& look, const Settings& set) {
  std::vector<Line> out;
  auto planes = clip::active(doc, 4);
  // ---- the model, less what clipping planes take away
  struct Solid {
    ObjectId id;
    TopoDS_Shape shape;
  };
  std::vector<Solid> solids;
  std::vector<ObjectPtr> loose;
  BBox box;
  for (auto id : ids) {
    auto o = doc.get(refObject(id));
    if (!o || o->detail || clip::isClippingPlane(*o)) continue;
    const auto m = mesh::of(o->shape);
    if (hasFaces(*o) || m) {
      TopoDS_Shape s = m ? mesh::toBrep(*m, true) : o->shape;
      if (!planes.empty()) s = sections::clipped(s, planes);
      if (s.IsNull() || !faceCount(s)) continue;
      for (auto& q : solids)
        if (q.shape.IsSame(s)) s = BRepBuilderAPI_Transform(s, gp_Trsf(), true).Shape();  // the same shape twice confuses the results
      box.add(geom::boundingBox(s));
      solids.push_back({o->id, s});
    } else {
      box.add(geom::boundingBox(o->shape));
      loose.push_back(o);
    }
  }
  if (!box.valid()) return out;
  const Vec3 zAxis = look.screen.normal();  // towards the eye
  if (look.perspective)
    for (int i = 0; i < 8; ++i) {
      Vec3 q{i & 1 ? box.max.x : box.min.x, i & 2 ? box.max.y : box.min.y, i & 4 ? box.max.z : box.min.z};
      if ((q - look.screen.origin).dot(zAxis) > look.lens * 0.98)
        throw GeometryError("part of the model is beside or behind the camera; move back, or choose another view");
    }
  const Plane scr = look.screen;
  auto at = [&](const Vec3& p) {  // on the drawing; z larger is nearer
    Vec3 d = p - scr.origin;
    Vec3 q{d.dot(scr.xAxis), d.dot(scr.yAxis), d.dot(zAxis)};
    return look.perspective ? q * (look.lens / (look.lens - q.z)) : q;
  };
  const double size = std::max(box.diagonal(), 1e-3);
  const double defl = std::clamp(size * 1e-5, 1e-4, 0.05), same = std::max(defl * 3, doc.state().absoluteTolerance);

  Faces faces(size);
  if (set.silhouettes || !loose.empty())
    for (auto& s : solids) faces.add(tessellate(s.shape), at);

  // ---- hidden lines of surfaces and solids
  struct Raw {
    TopoDS_Edge edge;
    ObjectId from;
    bool tangent, hidden;
  };
  std::vector<Raw> raw;
  if (!solids.empty()) {
    gp_Ax2 cs(occ::P(scr.origin), occ::D(zAxis), occ::D(scr.xAxis));
    HLRAlgo_Projector proj = look.perspective ? HLRAlgo_Projector(cs, look.lens) : HLRAlgo_Projector(cs);
    auto take = [&](TopoDS_Shape s, ObjectId id, bool tangent, bool hidden) {
      if (s.IsNull()) return;
      BRepLib::BuildCurves3d(s);
      for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) raw.push_back({TopoDS::Edge(e.Current()), id, tangent, hidden});
    };
    auto all = [&](auto& r) {
      for (int pass = 0; pass < 2; ++pass)
        for (auto& s : solids) {
          if (pass == 0) {
            take(r.VCompound(s.shape), s.id, false, false);
            take(r.OutLineVCompound(s.shape), s.id, false, false);
            if (set.hidden) take(r.HCompound(s.shape), s.id, false, true), take(r.OutLineHCompound(s.shape), s.id, false, true);
          } else if (set.tangents) {
            take(r.Rg1LineVCompound(s.shape), s.id, true, false);
            if (set.hidden) take(r.Rg1LineHCompound(s.shape), s.id, true, true);
          }
        }
    };
    int n = 0;
    for (auto& s : solids) n += faceCount(s.shape);
    bool done = false;
    if (n <= kExactFaces) {
      try {
        Handle(HLRBRep_Algo) algo = new HLRBRep_Algo();
        for (auto& s : solids) algo->Add(s.shape);
        algo->Projector(proj);
        algo->Update();
        algo->Hide();
        HLRBRep_HLRToShape r(algo);
        all(r);
        done = true;
      } catch (const Standard_Failure&) {
        raw.clear();
      }
    }
    if (!done) {
      Handle(HLRBRep_PolyAlgo) poly = new HLRBRep_PolyAlgo();
      for (auto& s : solids) {
        if (shadedFinerThanUsual(s.shape)) meshForDisplay(s.shape);  // or the view would keep these coarser ones
        BRepMesh_IncrementalMesh(s.shape, std::max(size * 2e-4, 0.01), false, 0.2, true);
        poly->Load(s.shape);
      }
      poly->Projector(proj);
      poly->Update();
      HLRBRep_PolyHLRToShape r;
      r.Update(poly);
      all(r);
    }
  }
  std::stable_sort(raw.begin(), raw.end(), [](const Raw& a, const Raw& b) { return a.hidden != b.hidden ? !a.hidden : a.tangent < b.tangent; });

  // ---- what the clipping planes cut, to know those lines from the others
  Drawn cutLines(size, same);
  const bool cutAny = !planes.empty();
  if (cutAny) {
    std::set<ObjectId> want;
    for (auto& s : solids) want.insert(s.id);
    for (auto& c : sections::cuts(doc, {})) {
      if (!want.count(c.object) || c.outline.IsNull()) continue;
      for (TopExp_Explorer e(c.outline, TopAbs_EDGE); e.More(); e.Next()) {
        double f, l;
        auto g = BRep_Tool::Curve(TopoDS::Edge(e.Current()), f, l);
        if (g.IsNull()) continue;
        auto p = pointsOn(g, f, l, defl);
        for (auto& q : p) q = at(q), q.z = 0;
        cutLines.add(p);
      }
    }
  }

  // ---- each line once, visible lines first
  Drawn drawn(size, same);
  auto stepsFor = [&](double len) { return std::clamp(int(len / size * 200), 8, 200); };
  auto edgeOf = [](const Handle(Geom_Curve) & g, double a, double b) -> TopoDS_Shape {
    BRepBuilderAPI_MakeEdge mk(g, a, b);
    return mk.IsDone() ? TopoDS_Shape(mk.Edge()) : TopoDS_Shape();
  };
  auto put = [&](const Handle(Geom_Curve) & g, double f, double l, ObjectId from, Kind kind, bool hidden) {
    auto whole = pointsOn(g, f, l, defl);
    const double len = lengthOf(whole);
    if (len < same) return;
    for (auto& r : split(f, l, stepsFor(len), [&](double t) { return drawn.at(occ::toVec(g->Value(t))) ? 1 : 0; }, true)) {
      if (r.what) continue;
      auto part = pointsOn(g, r.a, r.b, defl);
      if (lengthOf(part) < same * 2) continue;
      // Lines of a cut, and the outline of everything, get their own layers.
      const int steps = stepsFor(lengthOf(part));
      for (auto& q : split(r.a, r.b, steps, [&](double t) {
             Vec3 p = occ::toVec(g->Value(t));
             if (cutAny && cutLines.at(p)) return int(Cuts);
             if (set.silhouettes && !hidden && kind == Curves) {
               gp_Pnt pp;
               gp_Vec d;
               g->D1(t, pp, d);
               double m = std::hypot(d.X(), d.Y()), off = size * 1e-3;
               if (m > 1e-12) {
                 double nx = -d.Y() / m * off, ny = d.X() / m * off;
                 if (!faces.any(p.x + nx, p.y + ny) || !faces.any(p.x - nx, p.y - ny)) return int(Silhouettes);
               }
             }
             return int(kind);
           }, true)) {
        if (q.what == Cuts && !set.cuts) continue;
        auto s = edgeOf(g, q.a, q.b);
        if (s.IsNull()) continue;
        out.push_back({s, from, Kind(q.what), hidden, {}});
      }
      for (auto& q : part) q.z = 0;
      drawn.add(part);
    }
  };
  for (auto& r : raw) {
    double f, l;
    auto g = BRep_Tool::Curve(r.edge, f, l);
    if (!g.IsNull() && l > f) put(g, f, l, r.from, r.tangent ? Tangents : Curves, r.hidden);
  }

  // ---- curves, points, text and dimensions
  const double tol = size * 2e-3;  // a curve drawn on a surface is not behind it
  gp_Trsf flat;
  flat.SetTransformation(gp_Ax3(occ::P(scr.origin), occ::D(zAxis), occ::D(scr.xAxis)));
  Handle(Geom_Plane) paper = new Geom_Plane(gp_Pln());
  std::vector<std::tuple<Handle(Geom_Curve), double, double, ObjectId>> behind;
  for (auto& o : loose) {
    if (o->annotation) {
      if (look.perspective) continue;
      Annotation a = *o->annotation;
      a.plane = a.plane.xAxis.length() > 0.5 ? a.plane : Plane::worldXY();
      if (std::abs(a.plane.normal().dot(zAxis)) < 0.9999) continue;  // seen askew it says nothing true
      auto s = drafting::mapAnnotation(a, [&](const Vec3& p) { Vec3 q = at(p); return Vec3{q.x, q.y, 0}; });
      out.push_back({s, o->id, Notes, false, a});
      continue;
    }
    if (o->kind() == GeomKind::Point) {
      for (TopExp_Explorer e(o->shape, TopAbs_VERTEX); e.More(); e.Next()) {
        Vec3 w = occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(e.Current())));
        if (clip::clipped(planes, w)) continue;
        Vec3 q = at(w);
        bool hid = faces.hides(q, tol);
        if (!hid || set.hidden) out.push_back({BRepBuilderAPI_MakeVertex(gp_Pnt(q.x, q.y, 0)).Shape(), o->id, Curves, hid, {}});
      }
      continue;
    }
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(o->shape, TopAbs_EDGE, edges);
    for (int i = 1; i <= edges.Extent(); ++i) {
      double f, l;
      auto g = BRep_Tool::Curve(TopoDS::Edge(edges(i)), f, l);
      if (g.IsNull()) continue;
      auto pts = pointsOn(g, f, l, defl);
      const bool straight = GeomAdaptor_Curve(g, f, l).GetType() == GeomAbs_Line;
      for (auto& r : split(f, l, stepsFor(lengthOf(pts)), [&](double t) {
             Vec3 w = occ::toVec(g->Value(t));
             if (cutAny && clip::clipped(planes, w)) return 2;
             return faces.hides(at(w), tol) ? 1 : 0;
           })) {
        if (r.what == 2 || (r.what == 1 && !set.hidden)) continue;
        Handle(Geom_Curve) h;
        double a = r.a, b = r.b;
        if (straight) {
          Vec3 p = at(occ::toVec(g->Value(a))), q = at(occ::toVec(g->Value(b)));
          p.z = q.z = 0;
          if ((q - p).length() < same) continue;
          auto e = BRepBuilderAPI_MakeEdge(occ::P(p), occ::P(q)).Edge();
          h = BRep_Tool::Curve(e, a, b);
        } else if (!look.perspective) {
          Handle(Geom_Curve) c = Handle(Geom_Curve)::DownCast(g->Transformed(flat));
          h = GeomProjLib::ProjectOnPlane(new Geom_TrimmedCurve(c, a, b), paper, gp_Dir(0, 0, 1), true);
          if (h.IsNull()) continue;
          a = h->FirstParameter(), b = h->LastParameter();
        } else {
          TColgp_Array1OfPnt p(1, 65);
          for (int k = 0; k < 65; ++k) {
            Vec3 q = at(occ::toVec(g->Value(a + (b - a) * k / 64)));
            p(k + 1) = gp_Pnt(q.x, q.y, 0);
          }
          GeomAPI_PointsToBSpline fit(p, 3, 3, GeomAbs_C2, defl);
          if (!fit.IsDone()) continue;
          h = fit.Curve();
          a = h->FirstParameter(), b = h->LastParameter();
        }
        if (r.what == 1) behind.push_back({h, a, b, o->id});
        else put(h, a, b, o->id, Curves, false);
      }
    }
  }
  for (auto& [g, a, b, id] : behind) put(g, a, b, id, Curves, true);

  if (set.frame && look.width > 0) {
    double x = look.width / 2, y = look.height / 2;
    Vec3 c[4] = {{-x, -y, 0}, {x, -y, 0}, {x, y, 0}, {-x, y, 0}};
    out.push_back({geom::polyline({c[0], c[1], c[2], c[3]}, true).shape, kNoObject, Frame, false, {}});
  }
  return out;
}

// ---- views
Look standard(const std::string& v) {
  Vec3 x{1, 0, 0}, y{0, 1, 0};
  if (v == "Bottom") y = {0, -1, 0};
  else if (v == "Front") y = {0, 0, 1};
  else if (v == "Back") x = {-1, 0, 0}, y = {0, 0, 1};
  else if (v == "Right") x = {0, 1, 0}, y = {0, 0, 1};
  else if (v == "Left") x = {0, -1, 0}, y = {0, 0, 1};
  else if (v == "Iso") {
    x = Vec3{1, 1, 0}.normalized();
    y = Vec3{1, -1, 1}.normalized().cross(x);
  }
  Look l;
  l.name = v, l.screen = Plane{{0, 0, 0}, x, y};
  return l;
}
std::vector<Look> looks(const Answers& a) {
  const auto p = a.opt("Projection");
  if (p == "CPlane") {
    Look l;
    l.name = "CPlane", l.screen = a.cplane;
    return {l};
  }
  if (p == "ThirdAngle") return {standard("Front"), standard("Top"), standard("Right"), standard("Iso")};
  if (p == "FirstAngle") return {standard("Front"), standard("Top"), standard("Left"), standard("Iso")};
  if (auto v = a.opt("View"); !v.empty() && v != "Current") return {standard(v)};
  Look l;
  l.name = a.view.name, l.screen = a.view.screen, l.perspective = a.view.perspective, l.lens = a.view.lens;
  l.width = a.view.width, l.height = a.view.height;
  if (l.perspective && l.lens <= 0) l.lens = (a.view.eye - l.screen.origin).length();
  return {l};
}

struct Sheet {
  Look look;
  std::vector<Line> lines;
  Vec3 offset;
  std::string note;   // where this view's drawing was put, for the next one
};

BBox extent(const std::vector<Line>& l) {
  BBox b;
  for (auto& x : l) b.add(geom::boundingBox(x.shape));
  return b;
}

std::vector<Sheet> sheets(const Answers& a) {
  Settings s;
  s.tangents = a.on("TangentEdges"), s.hidden = a.on("HiddenLines"), s.silhouettes = a.on("SceneSilhouette");
  s.cuts = a.on("ClippingPlaneLines"), s.frame = a.on("ViewRectangle");
  std::vector<Sheet> out;
  auto ids = a.objects("obj");
  for (auto& l : looks(a)) {
    Sheet sh;
    sh.look = l;
    sh.lines = draw(a.doc, ids, l, s);
    sh.note = "Make2D " + a.opt("Projection") + " " + l.name;
    out.push_back(std::move(sh));
  }
  if (std::all_of(out.begin(), out.end(), [](const Sheet& x) { return x.lines.empty(); })) throw GeometryError("there is nothing to see from there");
  // ---- several views: lined up on the front one, as the projection asks
  std::vector<BBox> b;
  for (auto& x : out) b.push_back(extent(x.lines));
  if (out.size() == 4 && b[0].valid()) {
    double gap = std::max(10.0, 0.25 * std::max({b[0].size().x, b[0].size().y, b[1].valid() ? b[1].size().y : 0, b[2].valid() ? b[2].size().x : 0}));
    const bool third = a.opt("Projection") == "ThirdAngle";
    if (b[1].valid()) out[1].offset.y = third ? b[0].max.y + gap - b[1].min.y : b[0].min.y - gap - b[1].max.y;
    if (b[2].valid()) out[2].offset.x = b[0].max.x + gap - b[2].min.x;
    if (b[3].valid()) {
      out[3].offset.x = (b[2].valid() ? out[2].offset.x + b[2].min.x : b[0].max.x + gap) - b[3].min.x;
      out[3].offset.y = b[0].max.y + gap - b[3].min.y;
    }
  }
  BBox all;
  for (std::size_t i = 0; i < out.size(); ++i)
    if (b[i].valid()) all.add(b[i].min + out[i].offset), all.add(b[i].max + out[i].offset);
  // ---- where it all goes
  Vec3 move = -Vec3{all.min.x, all.min.y, 0};
  if (a.opt("Place") == "Pick" && a.has("at")) {
    Vec3 p = a.point("at");
    move = move + Vec3{p.x, p.y, p.z};
  } else if (a.opt("Place") != "Origin") {
    BBox m, in;
    for (auto& [id, o] : a.doc.state().objects)
      if (o->space == 0 && a.doc.isVisible(*o)) m.add(geom::boundingBox(o->shape));
    for (auto id : ids) in.add(xf::boxOf(a.doc, refObject(id)));
    if (m.valid() && in.valid()) move = move + Vec3{m.max.x + std::max(10.0, all.size().x * 0.25), in.min.y, 0};
  }
  for (auto& x : out) x.offset = x.offset + move;
  if (a.on("AlignWithPrevious")) {
    auto& n = a.doc.state().notes;
    for (auto& x : out)
      if (auto f = n.find(x.note); f != n.end())
        std::sscanf(f->second.c_str(), "%lf,%lf,%lf", &x.offset.x, &x.offset.y, &x.offset.z);
  }
  return out;
}

// A drawing is slow to work out for every frame: the preview keeps the last one, and leaves out big models.
struct Kept {
  std::string key, wrong;
  std::vector<TopoDS_Shape> shapes;
};

}  // namespace

void registerMake2DCommands(CommandRegistry& r) {
  CommandDef d;
  d.name = "Make2D", d.aliases = {"M2D"}, d.group = "Drawing", d.persona = Persona::Draft;
  d.help = "Flat line drawing of objects as seen in a view, with hidden lines, on its own layers";
  auto pick = [] { return objs("Select objects to draw", [](const Object& o) { return notEmpty(o) && !o.detail; }); };
  d.inputs = {pick()};
  d.next = [pick](const Answers& a) -> Next {
    if (!a.has("obj")) return keyed(pick(), "obj");
    if (!a.has("ok")) {
      auto s = keyed(xf::accept({Opt::list("Projection", {"View", "CPlane", "ThirdAngle", "FirstAngle"}, "View"),
                                 Opt::list("View", {"Current", "Top", "Bottom", "Front", "Back", "Right", "Left", "Iso"}, "Current"),
                                 Opt::toggle("TangentEdges", true).as("Tangent edges"), Opt::toggle("HiddenLines", true).as("Hidden lines"),
                                 Opt::toggle("SceneSilhouette", false).as("Outline of the whole scene"),
                                 Opt::toggle("ClippingPlaneLines", true).as("Lines where clipping planes cut"),
                                 Opt::toggle("ViewRectangle", false).as("Rectangle round the view"),
                                 Opt::toggle("GroupOutput", false).as("Group the drawing"),
                                 Opt::toggle("SourceLayers", false).as("Sublayers named after the objects' layers"),
                                 Opt::list("Look", {"ByLayer", "FromObjects"}, "ByLayer").as("Line look"),
                                 Opt::text("LayerName", "Make2D").as("Layer"),
                                 Opt::list("Place", {"Beside", "Origin", "Pick"}, "Beside").as("Put it"),
                                 Opt::toggle("AlignWithPrevious", false).as("In place with the last drawing of this view")},
                                "Set up the drawing, then press Enter"),
                     "ok");
      s.window = true;
      return s;
    }
    if (a.opt("Place") == "Pick" && !a.has("at")) {
      auto s = keyed(pt("Lower left corner of the drawing"), "at");
      s.rubberBand = false;
      return s;
    }
    return std::nullopt;
  };
  d.run = [](CommandContext& c) {
    auto a = c.a();
    Document& doc = c.doc();
    auto all = sheets(a);
    const LayerId current = doc.state().currentLayer;
    std::string root = a.opt("LayerName");
    if (root.empty()) root = "Make2D";
    const bool sources = a.on("SourceLayers"), own = a.opt("Look") == "FromObjects";
    std::map<std::string, LayerId> layers;
    auto layerFor = [&](const Line& l) {
      std::string path = root;
      if (l.kind == Notes || l.kind == Frame) path += std::string("::") + kKindNames[l.kind];
      else path += std::string(l.hidden ? "::Hidden::" : "::Visible::") + kKindNames[l.kind];
      auto src = doc.get(l.from);
      if (sources && src) {
        std::string n = doc.layerPath(src->layer);
        for (std::size_t p = 0; (p = n.find("::", p)) != std::string::npos;) n.replace(p, 2, " - ");
        path += "::" + n;
      }
      if (auto f = layers.find(path); f != layers.end()) return f->second;
      bool there = false;
      for (auto& x : doc.state().layers) there |= doc.layerPath(x.id) == path;
      LayerId id = doc.addLayer(path, l.hidden ? Color{140, 140, 140} : Color{0, 0, 0});
      if (!there)
        for (auto x : doc.state().layers)
          if (x.id == id) {  // pens an architect would pick: cuts and outlines heavy, hidden lines light and dashed
            x.printWidth = l.kind == Cuts ? 0.5 : l.kind == Silhouettes ? 0.35 : l.hidden || l.kind == Tangents ? 0.13 : 0.25;
            if (l.hidden) x.linetype = "Hidden";
            doc.setLayer(x);
            break;
          }
      return layers[path] = id;
    };
    std::set<std::string> groups;
    for (auto& [id, o] : doc.state().objects) groups.insert(o->groups.begin(), o->groups.end());
    int seen = 0, hidden = 0;
    for (auto& sh : all) {
      std::string group = "Make2D " + sh.look.name;
      for (int n = 2; groups.count(group); ++n) group = "Make2D " + sh.look.name + " " + std::to_string(n);
      groups.insert(group);
      for (auto& l : sh.lines) {
        Object o;
        if (l.note) {
          Annotation note = *l.note;
          o.shape = drafting::mapAnnotation(note, [&](const Vec3& p) { return p + sh.offset; });
          o.annotation = note;
        } else {
          o.shape = geom::move({l.shape, {}}, sh.offset).shape;
        }
        o.layer = layerFor(l);
        if (auto src = doc.get(l.from); src && own) {
          o.color = doc.displayColor(*src);
          if (auto lk = doc.layerLook(src->layer, {}); lk.layer) {
            o.plot.linetype = src->plot.linetype.empty() ? lk.layer->linetype : src->plot.linetype;
            o.plot.printWidth = src->plot.printWidth.value_or(lk.printWidth);
            o.plot.printColor = src->plot.printColor.value_or(lk.printColor);
          }
          o.plot.linetypeScale = src->plot.linetypeScale;
          if (l.hidden) o.plot.linetype = "Hidden";
        }
        if (a.on("GroupOutput")) o.groups.push_back(group);
        (l.hidden ? hidden : seen) += l.kind != Frame && l.kind != Notes;
        c.created.push_back(doc.add(o));
      }
      char b[96];
      std::snprintf(b, sizeof b, "%.9g,%.9g,%.9g", sh.offset.x, sh.offset.y, sh.offset.z);
      doc.setNote(sh.note, b);
    }
    doc.setCurrentLayer(current);
    std::string what = a.opt("Projection") == "ThirdAngle" || a.opt("Projection") == "FirstAngle" ? "four views" : all[0].look.name + " view";
    c.resultMessage = "Drew the " + what + ": " + std::to_string(seen) + " visible and " + std::to_string(hidden) + " hidden lines, on layer " + root;
  };
  auto kept = std::make_shared<Kept>();
  d.preview = [kept](CommandContext& c, CommandPreview& out) {
    auto a = c.a();
    if (!a.has("obj") || a.opt("Projection").empty()) return;
    std::string key;
    int faces = 0;
    for (auto& [n, v] : a.options()) key += n + "=" + v + ";";
    for (auto id : a.objects("obj"))
      if (auto o = a.doc.get(refObject(id))) key += std::to_string(id) + "r" + std::to_string(o->revision) + ",", faces += faceCount(o->shape);
    for (auto& p : {a.view.screen.origin, a.view.screen.xAxis, a.view.screen.yAxis})
      key += std::to_string(p.x) + "," + std::to_string(p.y) + "," + std::to_string(p.z) + ";";
    if (faces > 300) {
      out.label = "Press Enter to work the drawing out";
      return;
    }
    if (key != kept->key) {
      *kept = {key, "", {}};
      try {
        for (auto& sh : sheets(a))
          for (auto& l : sh.lines) kept->shapes.push_back(geom::move({l.shape, {}}, sh.offset).shape);
      } catch (const std::exception& e) {
        kept->wrong = e.what();
      }
    }
    out.shapes = kept->shapes;
    out.label = kept->wrong;
  };
  r.add(std::move(d));
}

}  // namespace ak
