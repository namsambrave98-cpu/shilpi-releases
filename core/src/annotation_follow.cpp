// Akriti core: dimensions and hatches that go along with what they were placed on.
//
// Document calls follow() at the end of every change, whoever made it: a command, a drag of the
// gumball, a control point. Dimensions remember the corner, edge or centre each of their points was
// placed on (NoteTie), hatches the curves they fill (HatchSource).
#include "annotation_internal.hpp"

#include <akriti/commands.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/hatching.hpp>
#include <akriti/layouts.hpp>

#include "occt_util.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Tool.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <cmath>

namespace ak::annotation {

namespace {
bool gTying = true;
constexpr int kMostParts = 20000;    // an object with more corners than this would slow every dimension down

struct Parts {
  TopTools_IndexedMapOfShape v, e;
  int count() const { return v.Extent() + e.Extent(); }
};
std::shared_ptr<Parts> partsOf(const Object& o) {
  auto p = std::make_shared<Parts>();
  if (o.shape.IsNull() || o.annotation || o.light || o.kind() == GeomKind::Mesh) return p;
  TopExp::MapShapes(o.shape, TopAbs_VERTEX, p->v);
  TopExp::MapShapes(o.shape, TopAbs_EDGE, p->e);
  if (p->count() > kMostParts) p->v.Clear(), p->e.Clear();
  return p;
}
using PartsById = std::map<ObjectId, std::shared_ptr<Parts>>;
const Parts* parts(const Document& doc, ObjectId id, PartsById& kept) {
  auto& p = kept[id];
  if (!p) {
    auto o = doc.get(id);
    p = o ? partsOf(*o) : std::make_shared<Parts>();
  }
  return p->count() ? p.get() : nullptr;
}
bool drawnEdge(const TopoDS_Shape& e) { return !BRep_Tool::Degenerated(TopoDS::Edge(e)); }

std::optional<Vec3> centreOf(const TopoDS_Shape& edge) {
  if (!drawnEdge(edge)) return std::nullopt;
  BRepAdaptor_Curve c(TopoDS::Edge(edge));
  if (c.GetType() == GeomAbs_Circle) return occ::toVec(c.Circle().Location());
  if (c.GetType() == GeomAbs_Ellipse) return occ::toVec(c.Ellipse().Location());
  return std::nullopt;
}
std::optional<Vec3> crossing(const TopoDS_Shape& e, const TopoDS_Shape& f) {
  BRepAdaptor_Curve a(TopoDS::Edge(e)), b(TopoDS::Edge(f));
  if (a.GetType() != GeomAbs_Line || b.GetType() != GeomAbs_Line) return std::nullopt;
  const Vec3 p = occ::toVec(a.Line().Location()), u = occ::toVec(a.Line().Direction()), q = occ::toVec(b.Line().Location()), v = occ::toVec(b.Line().Direction());
  const double k = 1 - u.dot(v) * u.dot(v);
  if (k < 1e-12) return std::nullopt;
  const Vec3 w = q - p;
  return p + u * ((w.dot(u) - w.dot(v) * u.dot(v)) / k);
}

// Where a tie says its point is now, in the model or on the page; empty when that is no longer known.
std::optional<Vec3> placed(const Document& doc, const NoteTie& t, PartsById& kept) {
  const Parts* p = parts(doc, t.object, kept);
  if (!p || p->count() != t.parts || t.index < 1) return std::nullopt;
  if (t.kind == NoteTie::Vertex) {
    if (t.index > p->v.Extent()) return std::nullopt;
    return occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(p->v(t.index))));
  }
  if (t.index > p->e.Extent()) return std::nullopt;
  const TopoDS_Shape& e = p->e(t.index);
  if (!drawnEdge(e)) return std::nullopt;
  if (t.kind == NoteTie::Centre) return centreOf(e);
  if (t.kind == NoteTie::Crossing) {
    const Parts* q = parts(doc, t.other, kept);
    if (!q || t.otherIndex < 1 || t.otherIndex > q->e.Extent() || !drawnEdge(q->e(t.otherIndex))) return std::nullopt;
    return crossing(e, q->e(t.otherIndex));
  }
  BRepAdaptor_Curve c(TopoDS::Edge(e));
  return occ::toVec(c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * t.t));
}

// The point of a tie as the note has it: on a page, what is in the model is seen through the detail.
struct Seen {
  const Document& doc;
  ObjectPtr detail;                  // null: in the model, or on the page itself
  std::optional<Vec3> operator()(ObjectId object, const Vec3& p) const {
    auto o = doc.get(object);
    if (!detail || !o || o->space != 0) return p;
    double x, y;
    if (!layouts::toPage(*detail, p, x, y)) return std::nullopt;
    return Vec3{x, y, 0};
  }
};
Seen seen(const Document& doc, const Annotation& a) {
  auto d = a.through ? doc.get(a.through) : nullptr;
  return {doc, d && d->detail ? d : nullptr};
}

// The points of each kind that were placed on something, and how many of them must be tied for it to make sense.
std::pair<int, bool> tiedPoints(const std::string& kind) {
  if (kind == "Linear" || kind == "Aligned" || kind == "Rotated" || kind == "Ordinate") return {2, false};
  if (kind == "Radius" || kind == "Diameter" || kind == "CentreMark" || kind == "Jogged") return {2, true};
  if (kind == "Angle" || kind == "ArcLength") return {3, true};
  return {0, false};
}

struct Match {
  NoteTie tie;
  bool ok = false;
};
// The corner, centre or place on an edge of `o` that lies at p.
Match match(const Parts& parts, const Object& o, const Seen& see, const Vec3& p, double tol, bool centre) {
  auto near = [&](const Vec3& q) {
    auto s = see(o.id, q);
    return s && (*s - p).length() <= tol;
  };
  Match m;
  m.tie.object = o.id, m.tie.parts = parts.count(), m.ok = true;
  if (!centre)
    for (int i = 1; i <= parts.v.Extent(); ++i)
      if (near(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(parts.v(i)))))) return m.tie.kind = NoteTie::Vertex, m.tie.index = i, m;
  for (int i = 1; i <= parts.e.Extent(); ++i)
    if (auto c = centreOf(parts.e(i)); c && near(*c)) return m.tie.kind = NoteTie::Centre, m.tie.index = i, m;
  if (!centre)
    for (int i = 1; i <= parts.e.Extent(); ++i) {
      if (!drawnEdge(parts.e(i))) continue;
      const TopoDS_Edge e = TopoDS::Edge(parts.e(i));
      BRepAdaptor_Curve c(e);
      const double f = c.FirstParameter(), l = c.LastParameter();
      auto put = [&](double u) {
        m.tie.kind = NoteTie::Along, m.tie.index = i, m.tie.t = l > f ? (u - f) / (l - f) : 0;
        return m;
      };
      if (near(occ::toVec(c.Value((f + l) / 2)))) return put((f + l) / 2);
      if (see.detail && o.space == 0) continue;  // through a detail, only the points a snap finds
      double a, b;
      auto curve = BRep_Tool::Curve(e, a, b);
      if (curve.IsNull()) continue;
      GeomAPI_ProjectPointOnCurve pr(occ::P(p), curve, a, b);
      if (pr.NbPoints() && pr.LowerDistance() <= tol) return put(pr.LowerDistanceParameter());
    }
  m.ok = false;
  return m;
}
double toleranceOf(const Document& doc, const Annotation& a) {
  return a.through || a.styled.count("OnPage") ? 1e-3 : std::max(1e-5, doc.state().absoluteTolerance * 0.1);
}
void dropTies(Annotation& a, const std::set<int>& gone) {
  if (gone.empty()) return;
  const auto [n, all] = tiedPoints(a.kind);
  if (all) a.ties.clear();
  else std::erase_if(a.ties, [&](auto& t) { return gone.count(t.point) > 0; });
}

// Points moved to where their ties say: the rest of the dimension goes along.
void moveTo(Annotation& a, const std::map<int, Vec3>& to, const Vec3* normal) {
  auto old = a.points;
  auto& p = a.points;
  for (auto& [i, q] : to) p[std::size_t(i)] = q;
  std::vector<Vec3> d;
  for (std::size_t i = 0; i < p.size(); ++i) d.push_back(p[i] - old[i]);
  const auto [n, all] = tiedPoints(a.kind);
  bool same = true;
  for (int i = 1; i < n; ++i) same &= (d[std::size_t(i)] - d[0]).length() < 1e-9 * (1 + p[0].length());
  const std::string& k = a.kind;
  auto rest = [&](const Vec3& by) {
    for (std::size_t i = std::size_t(n); i < p.size(); ++i) p[i] += by;
    if (a.textAt) *a.textAt += by;
  };
  const Vec3 up = a.plane.normal();
  a.plane.origin += d[0];
  if (same) return rest(d[0]);
  if (k == "Aligned" && p.size() > 2) {
    // The line keeps its distance from the points, and its text its place along it.
    auto frame = [&](const Vec3& u, const Vec3& v) {
      Vec3 x = v - u;
      x = x - up * x.dot(up);
      return std::pair{x, up.cross(x).normalized()};
    };
    const auto [x0, y0] = frame(old[0], old[1]);
    const auto [x1, y1] = frame(p[0], p[1]);
    if (x0.length() < 1e-9 || x1.length() < 1e-9) return;
    auto go = [&, o = old[0], q = p[0], x0 = x0, x1 = x1, y0 = y0, y1 = y1](const Vec3& s) {
      return q + x1 * ((s - o).dot(x0) / x0.dot(x0)) + y1 * (s - o).dot(y0) + up * (s - o).dot(up);
    };
    p[2] = go(old[2]);
    if (a.textAt) a.textAt = go(*a.textAt);
  } else if (k == "Linear" || k == "Rotated") {
    if (p.size() > 3) p[3] += d[0];
    if (a.textAt) *a.textAt += (d[0] + d[1]) * 0.5;
  } else if (k == "Ordinate") {
    if (p.size() > 2) p[2] += d[1];
    if (p.size() > 3) p[3] += d[0];
    if (a.textAt) *a.textAt += d[1];
  } else if (k == "Angle" || k == "ArcLength" || k == "Radius" || k == "Diameter" || k == "Jogged" || k == "CentreMark") {
    rest(d[0]);
    if ((k == "Radius" || k == "Diameter") && p.size() > 2) {
      Vec3 out = p[2] - p[0];
      const double grown = (p[1] - p[0]).length() - (old[1] - old[0]).length();
      if (out.length() > 1e-9 && out.length() + grown > 1e-9) p[2] += out.normalized() * grown;
    }
  }
  // A circle that was tipped over takes its dimension along.
  if (normal && std::abs(normal->dot(up)) < 1 - 1e-9) {
    Vec3 z = normal->dot(up) < 0 ? -*normal : *normal;
    const Vec3 axis = up.cross(z);
    const double s = axis.length(), c = up.dot(z);
    const Vec3 w = axis.normalized();
    auto turn = [&](const Vec3& v) { return v * c + w.cross(v) * s + w * (w.dot(v) * (1 - c)); };
    a.plane.xAxis = turn(a.plane.xAxis), a.plane.yAxis = turn(a.plane.yAxis);
    for (std::size_t i = std::size_t(n); i < p.size(); ++i) p[i] = p[0] + turn(p[i] - p[0]);
    if (a.textAt) *a.textAt = p[0] + turn(*a.textAt - p[0]);
  }
}

std::optional<Vec3> circleNormal(const NoteTie& t, const Document& doc, PartsById& kept) {
  const Parts* p = parts(doc, t.object, kept);
  if (t.kind != NoteTie::Centre || !p || t.index < 1 || t.index > p->e.Extent()) return std::nullopt;
  BRepAdaptor_Curve c(TopoDS::Edge(p->e(t.index)));
  if (c.GetType() != GeomAbs_Circle) return std::nullopt;
  return occ::toVec(c.Circle().Axis().Direction());
}

// ---- numbers of objects in fields: #12
template <class F>
void eachNumber(std::string& text, F&& f) {
  for (std::size_t p = 0; (p = text.find("%<", p)) != std::string::npos;) {
    auto e = text.find(">%", p);
    if (e == std::string::npos) return;
    for (std::size_t q = p; (q = text.find('#', q)) != std::string::npos && q < e;) {
      std::size_t n = q + 1;
      while (n < e && std::isdigit((unsigned char)text[n])) ++n;
      // Only as an argument of its own, in quotes.
      if (n == q + 1 || (text[q - 1] != '"' && text[q - 1] != '\'') || (text[n] != '"' && text[n] != '\'')) {
        q = n;
        continue;
      }
      const std::string to = "#" + std::to_string(f(ObjectId(std::strtoull(text.c_str() + q + 1, nullptr, 10))));
      text.replace(q, n - q, to);
      e = text.find(">%", q), n = q + to.size(), q = n;
    }
    p = e + 2;
  }
}
ObjectId withPart(ObjectId ref, ObjectId object) { return (ref & ~refObject(ref)) | object; }
}  // namespace

bool tying() { return gTying; }
void setTying(bool on) { gTying = on; }

std::set<ObjectId> measured(const Annotation& a) {
  std::set<ObjectId> s;
  for (auto r : a.refs) s.insert(refObject(r));
  for (auto& t : a.ties) s.insert(t.object), s.insert(t.other);
  s.insert(a.through);
  std::string text = a.text;
  eachNumber(text, [&](ObjectId id) { return s.insert(id), id; });
  s.erase(kNoObject);
  return s;
}

void renumber(Annotation& a, const std::function<ObjectId(ObjectId)>& to, bool elsewhere) {
  bool known = true;
  auto go = [&](ObjectId id) {
    const ObjectId n = id == kNoObject ? id : to(id);
    if (n == kNoObject && id != kNoObject) known = false;
    return n == kNoObject ? id : n;
  };
  if (elsewhere) {  // what is not here is measured no more: the words stay as they are
    for (auto& [f, now] : a.fields) {
      known = true;
      std::string one = "%<" + f + ">%";
      eachNumber(one, go);
      if (known) continue;
      for (std::size_t p = 0; (p = a.text.find("%<" + f + ">%", p)) != std::string::npos; p += now.size()) a.text.replace(p, f.size() + 4, now);
    }
    if (std::any_of(a.refs.begin(), a.refs.end(), [&](ObjectId r) { return to(refObject(r)) == kNoObject; })) a.refs.clear();
    std::erase_if(a.ties, [&](auto& t) { return to(t.object) == kNoObject || (t.other && to(t.other) == kNoObject); });
    if (a.through && to(a.through) == kNoObject) a.through = kNoObject;
  }
  for (auto& r : a.refs) r = withPart(r, go(refObject(r)));
  for (auto& t : a.ties) t.object = go(t.object), t.other = go(t.other);
  a.through = go(a.through);
  eachNumber(a.text, go);
}

bool tie(const Document& doc, Annotation& a, const std::vector<ObjectId>& on) {
  a.ties.clear();
  const auto [n, all] = tiedPoints(a.kind);
  if (!n || int(a.points.size()) < n) return false;
  const double tol = toleranceOf(doc, a);
  const Seen see = seen(doc, a);
  const LayoutId space = pageOf(doc, a);
  PartsById kept;
  struct Found {
    std::vector<NoteTie> ties;
    double score = 0;
  };
  Found best;
  std::vector<std::vector<NoteTie>> each(static_cast<std::size_t>(n));
  auto consider = [&](const Object& o, double extra) {
    if (o.annotation || o.light || o.detail || hatching::isHatch(o) || o.kind() == GeomKind::Mesh) return;
    if (!(o.space == space || (o.space == 0 && see.detail))) return;
    if (o.space == space) {  // quick: is any point near it
      BBox b = measure::box(o);
      bool in = false;
      for (int i = 0; i < n && b.valid(); ++i) {
        const Vec3& p = a.points[std::size_t(i)];
        const double e = tol + 1e-3 * b.diagonal();
        in |= (p.x >= b.min.x - e && p.x <= b.max.x + e && p.y >= b.min.y - e && p.y <= b.max.y + e && p.z >= b.min.z - e && p.z <= b.max.z + e);
        in |= all && i == 0;  // the centre of an arc lies outside it
      }
      if (!in) return;
    }
    const Parts* ps = parts(doc, o.id, kept);
    if (!ps) return;
    Found f;
    const bool round = a.kind == "Radius" || a.kind == "Diameter" || a.kind == "CentreMark" || a.kind == "Jogged" || a.kind == "ArcLength";
    for (int i = 0; i < n; ++i)
      if (auto m = match(*ps, o, see, a.points[std::size_t(i)], tol, round && i == 0); m.ok) {
        m.tie.point = i, f.ties.push_back(m.tie), f.score += m.tie.kind == NoteTie::Along ? 1 : 1.5;
        each[std::size_t(i)].push_back(m.tie);
      }
    if (!f.ties.empty()) f.score += extra;
    if (f.score > best.score) best = f;
  };
  if (!on.empty()) {
    std::set<ObjectId> once;
    for (auto r : on)
      if (auto o = doc.get(refObject(r)); o && once.insert(o->id).second) consider(*o, 10);
  } else {
    for (auto& [id, o] : doc.state().objects)
      if (doc.isVisible(*o, {space, 0}) || (o->space == 0 && see.detail && doc.isVisible(*o, {space, see.detail->id}))) consider(*o, 0);
  }
  // Two picked edges: the vertex of the angle is where they meet.
  if (a.kind == "Angle" && on.size() == 2 && isEdgeRef(on[0]) == isEdgeRef(on[1])) {
    auto edge = [&](ObjectId r) { return isEdgeRef(r) ? refEdge(r) : 1; };
    const Parts *p = parts(doc, refObject(on[0]), kept), *q = parts(doc, refObject(on[1]), kept);
    if (p && q && !isFaceRef(on[0]) && edge(on[0]) <= p->e.Extent() && edge(on[1]) <= q->e.Extent()) {
      NoteTie t;
      t.kind = NoteTie::Crossing, t.object = refObject(on[0]), t.index = edge(on[0]), t.other = refObject(on[1]), t.otherIndex = edge(on[1]), t.parts = p->count();
      auto at = placed(doc, t, kept);
      if (at && (*at - a.points[0]).length() <= tol) each[0] = {t};
      best = {};
    }
  }
  a.ties = best.ties;
  for (int i = 0; i < n; ++i)  // the points that the best object does not hold
    if (std::none_of(a.ties.begin(), a.ties.end(), [&](auto& t) { return t.point == i; }) && !each[std::size_t(i)].empty())
      a.ties.push_back(each[std::size_t(i)].front()), a.ties.back().point = i;
  if (all && int(a.ties.size()) < n) a.ties.clear();
  std::sort(a.ties.begin(), a.ties.end(), [](auto& x, auto& y) { return x.point < y.point; });
  return !a.ties.empty();
}

namespace {

// Bring the points of one note to what they were placed on. `byHand`: the note was changed itself.
bool followTies(const Document& doc, Annotation& a, bool byHand, PartsById& kept, const std::set<ObjectId>& changed) {
  if (a.ties.empty()) return false;
  const double tol = toleranceOf(doc, a);
  const Seen see = seen(doc, a);
  std::set<int> gone;
  std::map<int, Vec3> to;
  std::optional<Vec3> normal;
  const auto was = a.ties;
  for (auto& t : a.ties) {
    if (t.point < 0 || t.point >= int(a.points.size())) {
      gone.insert(t.point);
      continue;
    }
    const Vec3 now = a.points[std::size_t(t.point)];
    auto p = placed(doc, t, kept);
    if (p) p = see(t.object, *p);
    if (!p) {
      // The object is made of other parts now: go on with the one that lies where the point is.
      auto o = doc.get(t.object);
      const Parts* ps = o ? parts(doc, t.object, kept) : nullptr;
      auto m = ps && t.kind != NoteTie::Crossing ? match(*ps, *o, see, now, tol, t.kind == NoteTie::Centre) : Match{};
      if (!m.ok) {
        gone.insert(t.point);
        continue;
      }
      m.tie.point = t.point, t = m.tie, p = now;
    }
    if (byHand) {
      const Vec3 n = a.plane.normal(), d = *p - now;
      if ((d - n * d.dot(n)).length() > std::max(tol, 1e-3)) gone.insert(t.point);
    } else if ((*p - now).length() > 1e-9) {
      to[t.point] = *p;
      if (changed.count(t.object) && !normal) normal = circleNormal(t, doc, kept);
    }
  }
  if (tiedPoints(a.kind).second && !gone.empty()) to.clear();
  dropTies(a, gone);
  for (int i : gone) to.erase(i);
  if (!to.empty()) {
    if (see.detail) normal.reset();
    moveTo(a, to, normal ? &*normal : nullptr);
  }
  return !to.empty() || a.ties != was;
}

// A note that went from the model to a page, or back: its letters are sized for the place it is in.
void changeSpace(const Document& doc, Object& o, const Annotation& was) {
  Annotation& a = *o.annotation;
  const bool onPage = o.space != 0, words = a.kind == "Text" || a.kind == "Table";
  const double tall = a.height;                         // of the letters, in units of where it is now
  double k = was.measureScale / a.measureScale;         // model for one mm of paper, or the other way about
  if (onPage) k = 1 / k;
  if (std::abs(a.measureScale - 1) < 1e-9) a.measureScale = 1;
  a.ties.clear(), a.through = kNoObject;
  a.styled.erase("OnPage");
  if (onPage) a.styled["OnPage"] = std::to_string(o.space);
  a.overrides.erase("ModelScale"), a.autoScale = 1;
  resolve(doc, a);
  auto figure = [](double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.6g", v);
    return std::string(b);
  };
  if (onPage) {
    if (number(a, "ModelScale") != 1) override_(a, "ModelScale", "1");
    if (!a.points.empty() && a.measureScale != 1)
      if (auto d = layouts::detailAt(doc, o.space, a.points[0].x, a.points[0].y); d && d->detail->isParallel() && std::abs(d->detail->scale / a.measureScale - 1) < 1e-6) a.through = d->id;
  } else {
    const double scale = k * modelMm(a);
    if (scale > 0 && number(a, "ModelScale") != scale) {
      auto* st = find(doc, a.style);
      if (st && st->set.count("ModelScale")) override_(a, "ModelScale", figure(scale));
      else a.autoScale = std::strtod(figure(scale).c_str(), nullptr);
    }
  }
  if (words) override_(a, "TextHeight", figure(tall * sizeMm(a) / number(a, "ModelScale")));
  o.shape = drafting::build(a);
}

// ---- hatches
std::vector<TopoDS_Shape> facesOf(const TopoDS_Shape& s) {
  std::vector<TopoDS_Shape> out;
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) out.push_back(e.Current());
  return out;
}
TopoDS_Shape fromSource(const Document& doc, const HatchSource& src, const Plane& plane, const Vec3& by) {
  std::vector<TopoDS_Shape> curves, areas;
  for (auto id : src.ids) {
    auto s = shapeOfRef(doc, id);
    if (classify(s) == GeomKind::Curve) curves.push_back(s);
    else
      for (auto& f : facesOf(s)) areas.push_back(f);
  }
  if (!curves.empty())
    for (auto& f : src.cells ? hatching::cells(curves, plane) : hatching::region(curves)) areas.push_back(f);
  std::set<std::size_t> in;
  for (auto& p : src.seeds) {
    auto i = hatching::cellAt(areas, p + by, plane);
    if (i) {
      in.insert(*i);
      continue;
    }
    if (areas.size() != src.seeds.size()) return {};
    for (std::size_t k = 0; k < areas.size(); ++k) in.insert(k);   // it fills all there is between them
    break;
  }
  std::vector<TopoDS_Shape> out;
  for (auto i : in) out.push_back(areas[i]);
  return hatching::joined(out);
}
bool sameArea(const TopoDS_Shape& a, const TopoDS_Shape& b) {
  if (a.IsNull() || b.IsNull()) return false;
  const BBox p = geom::boundingBox(a, true), q = geom::boundingBox(b, true);
  const double e = 1e-4 * (1 + p.diagonal());
  return (p.min - q.min).length() < e && (p.max - q.max).length() < e && std::abs(geom::area(a) - geom::area(b)) < 1e-5 * (1 + geom::area(a));
}
// How far the curves of a hatch moved together.
Vec3 movedBy(const Document& doc, const Document::State& before, const HatchSource& s) {
  Vec3 sum;
  int n = 0;
  for (auto id : s.ids) {
    auto now = doc.get(refObject(id));
    auto* was = before.objects.get(refObject(id));
    if (!now || !was || now == *was) continue;
    sum += geom::boundingBox(now->shape, true).center() - geom::boundingBox((*was)->shape, true).center(), ++n;
  }
  return n ? sum / double(n) : sum;
}

}  // namespace

void follow(Document& doc, const Document::State& before) {
  std::set<ObjectId> added, changed;                    // changed: those removed as well
  doc.state().objects.differences(before.objects, [&](ObjectId id, const ObjectPtr*, const ObjectPtr* was) { (was ? changed : added).insert(id); });
  const auto& now = doc.state();
  const bool facts = now.layouts != before.layouts || now.notes != before.notes || now.units != before.units;
  auto follows = [](const Object& o) { return o.annotation || (o.drafting && o.drafting->fill && o.drafting->fill->source); };

  // ---- copies follow the copies of what the originals followed
  if (!doc.copies().empty()) {
    std::map<std::uint64_t, std::vector<ObjectId>> by;
    std::map<ObjectId, ObjectId> brought;               // from another document: the number it had there, and here
    for (auto& [rev, id, was] : doc.copies()) {
      by[rev].push_back(id);
      if (doc.isElsewhere(rev) && was) brought[was] = id;
    }
    for (auto& [from, id, was] : doc.copies()) {
      auto o = doc.get(id);
      if (!o || !follows(*o)) continue;
      const auto* mine = &by[from];
      const std::size_t at = std::size_t(std::find(mine->begin(), mine->end(), id) - mine->begin());
      if (doc.isElsewhere(from)) {                      // from another document: its numbers mean other objects here
        if (o->annotation ? measured(*o->annotation).empty() : false) continue;
        if (!added.count(id)) continue;
        auto here = [&](ObjectId r) {
          auto i = brought.find(r);
          return i == brought.end() ? kNoObject : i->second;
        };
        Object n = *o;
        if (n.annotation) {
          renumber(*n.annotation, here, true);
        } else {
          auto& s = n.drafting->fill->source;
          if (std::any_of(s->ids.begin(), s->ids.end(), [&](ObjectId r) { return here(refObject(r)) == kNoObject; })) s.reset();
          else
            for (auto& r : s->ids) r = withPart(r, here(refObject(r)));
        }
        doc.replace(id, n);
        continue;
      }
      auto to = [&](ObjectId r) {
        for (auto* st : {before.objects.get(r), now.objects.get(r)})
          if (st)
            if (auto i = by.find((*st)->revision); i != by.end() && i->second.size() == mine->size()) return i->second[at];
        return r;
      };
      Object n = *o;
      if (n.annotation) renumber(*n.annotation, to);
      else
        for (auto& r : n.drafting->fill->source->ids) r = withPart(r, to(refObject(r)));
      if (n.annotation == o->annotation && n.drafting == o->drafting) continue;
      doc.replace(id, n);
    }
  }
  // ---- what is new follows only what it really lies on: a copy put elsewhere stands alone
  {
    PartsById parts;
    for (auto id : added) {
      auto o = doc.get(id);
      if (!o || !follows(*o)) continue;
      Object n = *o;
      if (n.annotation) {
        if (n.annotation->ties.empty() || !followTies(doc, *n.annotation, true, parts, {})) continue;
      } else {
        TopoDS_Shape made;
        try {
          made = fromSource(doc, *n.drafting->fill->source, n.drafting->fill->plane, {});
        } catch (const std::exception&) {
        }
        if (!made.IsNull() && sameArea(made, n.drafting->fill->region)) continue;
        n.drafting->fill->source.reset();
      }
      doc.replace(id, n);
    }
  }
  if (changed.empty() && !facts) {
    // Only new objects: nothing there was follows them. Copies of notes read their own objects.
    std::set<ObjectId> notes;
    for (auto id : added)
      if (auto o = doc.get(id); o->annotation && (!o->annotation->refs.empty() || hasFields(o->annotation->text))) notes.insert(id);
    for (auto id : notes) refreshOne(doc, id);
    return;
  }

  const auto all = doc.special();                       // as it is now; what is replaced below is looked up again
  auto touched = [&](const std::vector<ObjectId>& ids) { return std::any_of(ids.begin(), ids.end(), [&](ObjectId r) { return changed.count(refObject(r)) > 0; }); };
  std::set<ObjectId> more;

  // ---- hatches
  for (auto& h : *all) {
    if (!h->drafting || !h->drafting->fill || !h->drafting->fill->source) continue;
    const bool self = changed.count(h->id) > 0;
    const HatchSource& src = *h->drafting->fill->source;
    if (!self && !touched(src.ids)) continue;
    if (added.count(h->id)) continue;
    Object n = *h;
    HatchFill& f = *n.drafting->fill;
    if (self) {
      auto* was = before.objects.get(h->id);
      if (was && (*was)->drafting && (*was)->drafting->fill && (*was)->drafting->fill->region.IsSame(f.region) && !touched(src.ids)) continue;
    }
    TopoDS_Shape made;
    Vec3 by;
    try {
      if (!self) by = movedBy(doc, before, src);
      made = fromSource(doc, src, f.plane, by);
      if (made.IsNull() && by.length() > 0) made = fromSource(doc, src, f.plane, by = {});
    } catch (const std::exception&) {
      made = {};
    }
    if (made.IsNull() || (self && !sameArea(made, f.region))) {
      f.source.reset();                                 // moved away from its curves, or they are open now
      doc.replace(h->id, n);
      continue;
    }
    for (auto& s : f.source->seeds) s += by;
    if (!self) {
      if (f.source->seeds.size() == 1) {
        try {
          f.source->seeds[0] = hatching::insideOf(made, f.plane);
        } catch (const std::exception&) {
        }
      }
      if (f.gradient) {                                 // its colours go on from side to side of the area
        const BBox p = geom::boundingBox(f.region, true), q = geom::boundingBox(made, true);
        auto along = [](double v, double p0, double p1, double q0, double q1) { return p1 - p0 > 1e-9 ? q0 + (v - p0) * (q1 - q0) / (p1 - p0) : v + q0 - p0; };
        for (Vec3* v : {&f.gradient->from, &f.gradient->to})
          *v = {along(v->x, p.min.x, p.max.x, q.min.x, q.max.x), along(v->y, p.min.y, p.max.y, q.min.y, q.max.y), along(v->z, p.min.z, p.max.z, q.min.z, q.max.z)};
      }
      f.region = made;
      if (auto pl = drafting::planeOf(made, f.plane)) {
        const Vec3 z = pl->normal();
        if (std::abs(z.dot(f.plane.normal())) < 1 - 1e-9) pl->origin = f.plane.origin - z * (f.plane.origin - pl->origin).dot(z), f.plane = *pl;
        else f.plane.origin = f.plane.origin - z * (f.plane.origin - pl->origin).dot(z);
      }
      try {
        hatching::rebuild(doc, n);
      } catch (const std::exception&) {
        n.shape = made;
      }
      more.insert(h->id);
    }
    if (n.drafting != h->drafting) doc.replace(h->id, n);
  }
  changed.insert(more.begin(), more.end());

  // ---- dimensions
  PartsById kept;
  for (auto& s : *all) {
    if (!s->annotation || added.count(s->id)) continue;
    const Annotation& a = *s->annotation;
    auto* wasPtr = before.objects.get(s->id);
    const Annotation* was = wasPtr && (*wasPtr)->annotation ? &*(*wasPtr)->annotation : nullptr;
    if (was && changed.count(s->id) && ((*wasPtr)->space != 0) != (s->space != 0)) {
      Object n = *s;
      changeSpace(doc, n, *was);
      doc.replace(s->id, n);
      continue;
    }
    if (a.ties.empty()) continue;
    const bool moved = was && was->points != a.points;
    bool hit = moved || changed.count(a.through) > 0;
    for (auto& t : a.ties) hit |= changed.count(t.object) || changed.count(t.other);
    if (!hit) continue;
    Object n = *s;
    if (!followTies(doc, *n.annotation, moved, kept, changed)) continue;
    try {
      resolve(doc, *n.annotation);
      n.shape = drafting::build(*n.annotation);
    } catch (const std::exception&) {  // nothing left to measure: it stays as it was, on its own
      n = *s, n.annotation->ties.clear();
    }
    doc.replace(s->id, n);
    more.insert(s->id);
  }
  changed.insert(added.begin(), added.end());
  refresh(doc, facts ? std::set<ObjectId>{} : changed);
}

// ---- grips ----------------------------------------------------------------------------------------

std::vector<Vec3> grips(const Annotation& a) {
  if (a.kind == "Rotated" && a.points.size() > 3) {
    auto p = a.points;
    p.resize(3);
    p.push_back(a.textAt ? *a.textAt : a.textPoint);
    return p;
  }
  auto p = a.points;
  if (a.kind == "Ordinate" && p.size() > 3) p.resize(3);
  if (a.kind == "Text" || a.kind == "Table" || a.kind == "Dot" || a.kind == "CentreMark" || a.runs.empty()) {
    // The right-hand end of a text sets the width it is wrapped at.
    if (a.kind == "Text" && !a.runs.empty()) {
      const auto q = textBox(a);
      const Vec3 x = a.plane.xAxis;
      const double w = number(a, "WrapWidth") * number(a, "ModelScale") / sizeMm(a);
      p.push_back(w > 0 ? q[0] + x * w : q[1]);
    }
    return p;
  }
  const auto q = textBox(a);
  p.push_back((q[0] + q[2]) * 0.5);
  return p;
}

void moveGrip(Annotation& a, int i, const Vec3& to) {
  const auto g = grips(a);
  if (i < 0 || i >= int(g.size())) throw GeometryError("there is no such point");
  const Vec3 n = a.plane.normal(), by = to - g[std::size_t(i)], flat = by - n * by.dot(n);
  const bool dim = a.kind != "Text" && a.kind != "Table" && a.kind != "Dot";
  const int own = a.kind == "Rotated" || a.kind == "Ordinate" ? 3 : int(a.points.size());
  if (a.kind == "Text" && i == own) {
    const auto q = textBox(a);
    const double w = (to - q[0]).dot(a.plane.xAxis) * sizeMm(a) / number(a, "ModelScale");
    if (w <= 0) throw GeometryError("the text needs some width");
    char b[32];
    std::snprintf(b, sizeof b, "%.6g", w);
    override_(a, "WrapWidth", b);
  } else if (i < own) {
    a.points[std::size_t(i)] += dim ? flat : by;
    if (i == 0) {
      a.plane.origin += dim ? flat : by;
      if ((a.kind == "Rotated" || a.kind == "Ordinate") && a.points.size() > 3) a.points[3] += flat;
      if (a.kind == "CentreMark") a.points[1] += flat;
    }
    // Text moved by hand stays where it is; that of a leader goes with its end.
    if (a.textAt && a.kind == "Leader" && i == own - 1) *a.textAt += flat;
    std::set<int> gone{i};
    dropTies(a, gone);
  } else {
    a.textAt = g[std::size_t(i)] + flat;
  }
}

std::vector<Vec3> grips(const Object& o) {
  if (o.annotation) return grips(*o.annotation);
  return hatching::grips(o);
}

void moveGrips(const Document& doc, Object& o, const std::set<int>& picked, const std::function<Vec3(const Vec3&)>& f) {
  const auto was = grips(o);
  if (o.annotation) {
    Annotation& a = *o.annotation;
    const auto ties = a.ties;
    const auto points = a.points;
    for (int i : picked)
      if (i >= 0 && i < int(was.size())) moveGrip(a, i, f(was[std::size_t(i)]));
    if (a.points == points) a.ties = ties;
    else if (tying()) tie(doc, a);            // dragged to another corner, it follows that one
    resolve(doc, a);
    o.shape = drafting::build(a);
    return;
  }
  for (int i : picked)
    if (i >= 0 && i < int(was.size())) hatching::moveGrip(doc, o, i, f(was[std::size_t(i)]));
}

}  // namespace ak::annotation

namespace ak::hatching {

namespace {
// The corners of a hatch whose outlines are all straight; empty when they are not.
std::vector<std::vector<std::vector<Vec3>>> outlines(const TopoDS_Shape& region) {
  std::vector<std::vector<std::vector<Vec3>>> out;
  for (TopExp_Explorer f(region, TopAbs_FACE); f.More(); f.Next()) {
    const TopoDS_Face face = TopoDS::Face(f.Current());
    const TopoDS_Wire outer = BRepTools::OuterWire(face);
    auto& loops = out.emplace_back();
    for (int pass = 0; pass < 2; ++pass)
      for (TopExp_Explorer w(face, TopAbs_WIRE); w.More(); w.Next()) {
        if (w.Current().IsSame(outer) != (pass == 0)) continue;
        std::vector<Vec3> l;
        for (BRepTools_WireExplorer e(TopoDS::Wire(w.Current())); e.More(); e.Next()) {
          if (BRepAdaptor_Curve(e.Current()).GetType() != GeomAbs_Line) return {};
          l.push_back(occ::toVec(BRep_Tool::Pnt(e.CurrentVertex())));
        }
        if (l.size() < 3) return {};
        loops.push_back(std::move(l));
      }
  }
  return out;
}
}  // namespace

std::vector<Vec3> grips(const Object& o) {
  std::vector<Vec3> p;
  if (!isHatch(o) || !o.drafting->fill) return p;
  for (auto& f : outlines(o.drafting->fill->region))
    for (auto& l : f) p.insert(p.end(), l.begin(), l.end());
  if (auto& g = o.drafting->fill->gradient) p.push_back(g->from), p.push_back(g->to);
  return p;
}

void moveGrip(const Document& doc, Object& o, int i, const Vec3& to) {
  if (!isHatch(o) || !o.drafting->fill) throw GeometryError("that is not a hatch");
  HatchFill& f = *o.drafting->fill;
  auto faces = outlines(f.region);
  const Vec3 n = f.plane.normal(), at = to - n * (to - f.plane.origin).dot(n);
  int k = 0;
  bool done = false;
  for (auto& face : faces)
    for (auto& l : face)
      for (auto& p : l)
        if (k++ == i) p = at, done = true;
  if (!done) {
    if (!f.gradient || i < k || i > k + 1) throw GeometryError("there is no such point");
    (i == k ? f.gradient->from : f.gradient->to) = at;
    return;
  }
  std::vector<TopoDS_Shape> all;
  for (auto& face : faces) {
    std::vector<TopoDS_Shape> loops;
    for (auto& l : face) {
      BRepBuilderAPI_MakePolygon p;
      for (auto& q : l) p.Add(occ::P(q));
      p.Close();
      if (!p.IsDone()) throw GeometryError("two corners cannot lie on one another");
      loops.push_back(p.Wire());
    }
    for (auto& r : region(loops)) all.push_back(r);
  }
  if (all.empty()) throw GeometryError("the hatch has no area");
  f.region = joined(all);
  f.source.reset();
  rebuild(doc, o);
}

}  // namespace ak::hatching
