#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/hatch.hpp>

#include <algorithm>
#include <functional>
#include <numeric>

namespace ak::draft {

// Patterns are described from their geometry (angles and spacings in inches at
// scale 1), under the names drawings use.
const std::vector<HatchPattern>& hatchPatterns() {
  const double r3 = std::sqrt(3.0);
  static const std::vector<HatchPattern> p{
      {"SOLID", "Solid fill", {}},
      {"ANSI31", "45 degree lines: iron, brick, stone", {{45, {}, {0, 0.125}, {}}}},
      {"ANSI32", "Pairs of 45 degree lines: steel", {{45, {}, {0, 0.375}, {}}, {45, {0.176776695, 0}, {0, 0.375}, {}}}},
      {"ANSI33", "Solid and dashed 45 degree lines: bronze, brass", {{45, {}, {0, 0.25}, {}}, {45, {0.176776695, 0}, {0, 0.25}, {0.125, -0.0625}}}},
      {"ANSI37", "Crossed 45 degree lines: lead, insulation", {{45, {}, {0, 0.125}, {}}, {135, {}, {0, 0.125}, {}}}},
      {"LINE", "Level lines", {{0, {}, {0, 0.125}, {}}}},
      {"NET", "Square net", {{0, {}, {0, 0.125}, {}}, {90, {}, {0, 0.125}, {}}}},
      {"NET3", "Triangle net", {{0, {}, {0, 0.125}, {}}, {60, {}, {0, 0.125}, {}}, {120, {}, {0, 0.125}, {}}}},
      {"DASH", "Staggered dashes", {{0, {}, {0.125, 0.125}, {0.125, -0.125}}}},
      {"DOTS", "Dots", {{0, {}, {0.03125, 0.0625}, {0, -0.0625}}}},
      {"SQUARE", "Small squares", {{0, {}, {0, 0.125}, {0.125, -0.125}}, {90, {}, {0, 0.125}, {0.125, -0.125}}}},
      {"CROSS", "Small crosses", {{0, {}, {0.25, 0.25}, {0.125, -0.375}}, {90, {0.0625, -0.0625}, {0.25, 0.25}, {0.125, -0.375}}}},
      {"BRICK", "Brick courses", {{0, {}, {0, 0.25}, {}}, {90, {}, {0.25, 0.25}, {0.25, -0.25}}}},
      {"HONEY", "Honeycomb", {{0, {}, {0.1875, 0.0625 * r3}, {0.125, -0.25}}, {120, {}, {0.1875, 0.0625 * r3}, {0.125, -0.25}}, {60, {0.125, 0}, {0.1875, 0.0625 * r3}, {0.125, -0.25}}}},
      {"EARTH", "Earth", {{0, {}, {0.25, 0.25}, {0.25, -0.25}}, {0, {0, 0.09375}, {0.25, 0.25}, {0.25, -0.25}}, {0, {0, 0.1875}, {0.25, 0.25}, {0.25, -0.25}},
                          {90, {0.03125, 0.21875}, {0.25, 0.25}, {0.25, -0.25}}, {90, {0.125, 0.21875}, {0.25, 0.25}, {0.25, -0.25}}, {90, {0.21875, 0.21875}, {0.25, 0.25}, {0.25, -0.25}}}},
      {"WOOD", "Long grain", {{0, {}, {0.7, 0.18}, {2.4, -0.3, 1.1, -0.2}}, {0, {0.9, 0.07}, {-0.5, 0.36}, {0.8, -1.9}}}},
      {"CONC", "Concrete", {{0, {}, {0.31, 0.27}, {0, -0.43}}, {37, {0.1, 0.2}, {0.47, 0.39}, {0, -0.61}}, {71, {0.3, 0.1}, {0.83, 0.71}, {0.09, -1.13}}, {131, {0.3, 0.1}, {0.83, 0.71}, {0.09, -1.13}}, {11, {0.3, 0.1}, {0.83, 0.71}, {0.09, -1.13}}}},
      {"STEEL", "Close pairs of 45 degree lines", {{45, {}, {0, 0.125}, {}}, {45, {0, 0.0625}, {0, 0.125}, {}}}}};
  return p;
}
const HatchPattern* hatchPattern(const std::string& n) {
  for (auto& p : hatchPatterns()) if (sameName(p.name, n)) return &p;
  // Drawings may name the architectural concrete pattern this way.
  if (sameName(n, "AR-CONC")) return hatchPattern("CONC");
  return nullptr;
}
std::string hatchPatternList() {
  std::string s;
  for (auto& p : hatchPatterns()) s += (s.empty() ? "" : ", ") + p.name;
  return s;
}

namespace {

// ---- planar map around a point ---------------------------------------------------------------------

struct Edge { int a, b; double bulge; };        // between nodes, bulge as walked a to b
struct Map {
  std::vector<P2> node;
  std::vector<Edge> edge;                        // edge i walks a->b, its twin i^1 back
  std::vector<std::vector<int>> out;             // edges leaving a node, anticlockwise
  std::vector<P2> loose;                         // ends that touch nothing
};

Entity edgeCurve(P2 a, P2 b, double bulge) {
  Entity e;
  e.type = EType::Polyline;
  e.v = {{a, bulge}, {b}};
  return e;
}

Map buildMap(const std::vector<Entity>& pieces, double tol) {
  // 1. Cut every piece where the others meet it.
  const std::size_t n = pieces.size();
  std::vector<Box2> box(n);
  for (std::size_t i = 0; i < n; ++i) box[i] = bounds(pieces[i]).grown(tol);
  std::vector<std::size_t> ord(n);
  std::iota(ord.begin(), ord.end(), 0);
  std::sort(ord.begin(), ord.end(), [&](auto x, auto y) { return box[x].lo.x < box[y].lo.x; });
  std::vector<std::vector<double>> cut(n);
  for (std::size_t i = 0; i < n; ++i) {
    Range r = range(pieces[i]);
    cut[i] = {r.lo, r.hi};
  }
  for (std::size_t x = 0; x < n; ++x)
    for (std::size_t y = x + 1; y < n && box[ord[y]].lo.x <= box[ord[x]].hi.x; ++y) {
      std::size_t i = ord[x], j = ord[y];
      if (!box[i].overlaps(box[j])) continue;
      for (auto& h : intersect(pieces[i], pieces[j])) cut[i].push_back(h.t1), cut[j].push_back(h.t2);
      // An end that stops just at the other curve.
      for (auto [p, q] : {std::pair{i, j}, std::pair{j, i}})
        for (double t : {range(pieces[p]).lo, range(pieces[p]).hi}) {
          P2 e = pointAt(pieces[p], t);
          double c = closest(pieces[q], e);
          if (dist(pointAt(pieces[q], c), e) <= tol) cut[q].push_back(c);
        }
    }
  Map m;
  // Nodes closer than the tolerance are one.
  std::map<std::pair<long long, long long>, std::vector<int>> grid;
  auto nodeAt = [&](P2 p) {
    double g = tol * 2;
    long long cx = (long long)std::floor(p.x / g), cy = (long long)std::floor(p.y / g);
    for (long long dx = -1; dx <= 1; ++dx)
      for (long long dy = -1; dy <= 1; ++dy) {
        auto it = grid.find({cx + dx, cy + dy});
        if (it != grid.end()) for (int k : it->second) if (dist(m.node[k], p) <= tol) return k;
      }
    m.node.push_back(p);
    grid[{cx, cy}].push_back(int(m.node.size()) - 1);
    return int(m.node.size()) - 1;
  };
  std::map<std::tuple<int, int, long long>, bool> seen;  // drop exact duplicates
  for (std::size_t i = 0; i < n; ++i) {
    auto& c = cut[i];
    std::sort(c.begin(), c.end());
    const Entity& e = pieces[i];
    for (std::size_t k = 1; k < c.size(); ++k) {
      P2 a = pointAt(e, c[k - 1]), b = pointAt(e, c[k]);
      double len = lengthBetween(e, c[k - 1], c[k]);
      if (len <= tol) continue;
      double bulge = e.type == EType::Arc ? std::tan((c[k] - c[k - 1]) / 4) : 0;
      int na = nodeAt(a), nb = nodeAt(b);
      if (na == nb && bulge == 0) continue;
      long long q = std::llround(bulge * 1e6);
      if (seen.count({na, nb, q}) || seen.count({nb, na, -q})) continue;
      seen[{na, nb, q}] = true;
      m.edge.push_back({na, nb, bulge});
      m.edge.push_back({nb, na, -bulge});
    }
  }
  m.out.resize(m.node.size());
  for (int i = 0; i < int(m.edge.size()); ++i) m.out[m.edge[i].a].push_back(i);
  // Dead ends cannot bound an area.
  std::vector<int> deg(m.node.size());
  std::vector<bool> gone(m.edge.size(), false);
  std::vector<int> stack;
  for (std::size_t k = 0; k < m.node.size(); ++k) if ((deg[k] = int(m.out[k].size())) == 1) stack.push_back(int(k)), m.loose.push_back(m.node[k]);
  while (!stack.empty()) {
    int k = stack.back();
    stack.pop_back();
    if (deg[k] != 1) continue;
    for (int e : m.out[k])
      if (!gone[e]) {
        gone[e] = gone[e ^ 1] = true;
        --deg[k];
        int o = m.edge[e].b;
        if (--deg[o] == 1) stack.push_back(o);
      }
  }
  for (std::size_t k = 0; k < m.node.size(); ++k) {
    auto& o = m.out[k];
    std::erase_if(o, [&](int e) { return gone[e]; });
    // Directions are taken a little way along, so curves leaving on one tangent sort by how they bend.
    double step = 1e300;
    for (int e : o) step = std::min(step, length(edgeCurve(m.node[m.edge[e].a], m.node[m.edge[e].b], m.edge[e].bulge)));
    step *= 0.02;
    std::vector<std::pair<double, int>> g;
    for (int e : o) {
      Entity c = edgeCurve(m.node[m.edge[e].a], m.node[m.edge[e].b], m.edge[e].bulge);
      g.push_back({(pointAt(c, paramAtLength(c, step)) - m.node[k]).angle(), e});
    }
    std::sort(g.begin(), g.end());
    for (std::size_t i = 0; i < g.size(); ++i) o[i] = g[i].second;
  }
  return m;
}

double signedArea(const std::vector<Vertex>& l) {
  double A = 0;
  for (std::size_t i = 0; i < l.size(); ++i) {
    P2 a = l[i].p, b = l[(i + 1) % l.size()].p;
    A += a.cross(b);
    if (l[i].bulge != 0) {
      double w = 4 * std::atan(l[i].bulge), r = dist(a, b) * (1 + l[i].bulge * l[i].bulge) / (4 * std::fabs(l[i].bulge));
      A += r * r * (w - std::sin(w));
    }
  }
  return A / 2;
}

// Walk the face on the left of an edge.
std::vector<int> walk(const Map& m, int e0) {
  std::vector<int> f;
  int e = e0;
  do {
    f.push_back(e);
    int k = m.edge[e].b;
    auto& o = m.out[k];
    auto i = std::find(o.begin(), o.end(), e ^ 1);
    if (i == o.end()) return {};
    // Next edge clockwise from the one we came along.
    e = i == o.begin() ? o.back() : *(i - 1);
    if (f.size() > m.edge.size()) return {};
  } while (e != e0);
  return f;
}
std::vector<Vertex> toLoop(const Map& m, const std::vector<int>& f) {
  std::vector<Vertex> l;
  for (int e : f) l.push_back({m.node[m.edge[e].a], m.edge[e].bulge});
  // Straight runs need no middle points.
  std::vector<Vertex> r;
  for (std::size_t i = 0; i < l.size(); ++i) {
    const Vertex &a = l[(i + l.size() - 1) % l.size()], &b = l[i], &c = l[(i + 1) % l.size()];
    if (l.size() > 3 && a.bulge == 0 && b.bulge == 0) {
      P2 u = b.p - a.p, w = c.p - b.p;
      if (std::fabs(u.cross(w)) < 1e-12 * u.len() * w.len() && u.dot(w) > 0) continue;
    }
    r.push_back(b);
  }
  return r;
}

void addPieces(const Entity& e, const Box2& win, std::vector<Entity>& out) {
  switch (e.type) {
    case EType::Line:
    case EType::Arc: out.push_back(e); break;
    case EType::Circle: out.push_back(makeArc(e.p(), e.radius, 0, kPi)); out.push_back(makeArc(e.p(), e.radius, kPi, 2 * kPi)); break;
    case EType::Polyline: for (auto& q : explode(e)) out.push_back(q); break;
    case EType::Ellipse:
    case EType::Spline: {
      Box2 b = bounds(e);
      auto p = flatten(e, dist(b.lo, b.hi) * 1e-4);
      for (std::size_t i = 1; i < p.size(); ++i) out.push_back(makeLine(p[i - 1], p[i]));
      break;
    }
    case EType::XLine:
    case EType::Ray: {
      P2 u = tangentAt(e, 0).unit();
      double L = dist(win.lo, win.hi) * 2 + dist(e.p(), win.center());
      out.push_back(makeLine(e.type == EType::Ray ? e.p() : e.p() - u * L, e.p() + u * L));
      break;
    }
    default: break;
  }
}

}  // namespace

bool insideLoops(const Loops& loops, P2 p) {
  int n = 0;
  for (auto& l : loops) n += insideLoop(l, p);
  return n % 2 == 1;
}

std::optional<Loops> boundaryAround(const Db& db, P2 p, const AreaOptions& o) {
  std::vector<Id> ids;
  std::vector<double> d;
  double nearest = 1e300;
  Box2 all;
  for (Id id : db.order()) {
    if (!db.visible(id)) continue;
    const Entity* e = db.get(id);
    if (e->type == EType::Hatch || e->type == EType::Point || e->type == EType::Dimension || e->type == EType::Leader) continue;
    ids.push_back(id);
    const Box2& b = db.box(id);
    if (e->type != EType::XLine && e->type != EType::Ray) all.add(b);
    double dx = std::max({b.lo.x - p.x, p.x - b.hi.x, 0.0}), dy = std::max({b.lo.y - p.y, p.y - b.hi.y, 0.0});
    if (dx + dy < 1e200) nearest = std::min(nearest, std::max(std::hypot(dx, dy), e->isCurve() ? distanceTo(*e, p) : 0.0));
  }
  if (!all.valid()) return std::nullopt;
  double whole = dist(all.lo, all.hi) + dist(all.center(), p);
  double half = std::clamp(nearest * 4, whole * 1e-4, whole);
  for (;; half *= 4) {
    Box2 win{{p.x - half, p.y - half}, {p.x + half, p.y + half}};
    std::vector<Entity> pieces;
    std::vector<std::vector<Vertex>> textBoxes;
    std::size_t used = 0;
    for (Id id : ids) {
      if (!db.box(id).overlaps(win)) continue;
      if (++used > o.maxObjects) return std::nullopt;
      const Entity* e = db.get(id);
      std::vector<Entity> parts{*e};
      if (e->type == EType::Insert) parts = expand(*e, db.tables());
      for (auto& q : parts) {
        if (q.type == EType::Text || q.type == EType::MText) {
          // Text is an island: leave its box clear.
          Box2 b = bounds(q);
          double g = q.height * 0.3;
          b = b.grown(g);
          if (!b.contains(p)) textBoxes.push_back({{b.lo}, {{b.hi.x, b.lo.y}}, {b.hi}, {{b.lo.x, b.hi.y}}});
          continue;
        }
        if (e->type == EType::Insert && !bounds(q).overlaps(win)) continue;
        addPieces(q, win, pieces);
      }
    }
    const bool everything = half >= whole;
    double tol = std::max(half, 1.0) * 1e-7;
    Map m = buildMap(pieces, tol);
    if (o.gap > tol && !m.loose.empty()) {
      // Straight across each opening: from a loose end to the nearest other one, or to the nearest line.
      std::vector<Entity> across;
      std::vector<bool> done(m.loose.size(), false);
      for (std::size_t i = 0; i < m.loose.size(); ++i) {
        if (done[i]) continue;
        const P2 a = m.loose[i];
        double best = o.gap * (1 + 1e-9);
        std::size_t mate = i;
        for (std::size_t k = 0; k < m.loose.size(); ++k)
          if (k != i && !done[k] && dist(a, m.loose[k]) <= best) best = dist(a, m.loose[k]), mate = k;
        if (mate != i) {
          done[i] = done[mate] = true;
          across.push_back(makeLine(a, m.loose[mate]));
          continue;
        }
        std::optional<P2> to;
        for (auto& q : pieces) {
          const P2 c = pointAt(q, closest(q, a));
          const double d = dist(c, a);
          const Range r = range(q);
          if (d <= best && d > tol && dist(pointAt(q, r.lo), a) > tol && dist(pointAt(q, r.hi), a) > tol) best = d, to = c;
        }
        if (to) across.push_back(makeLine(a, *to));
      }
      if (!across.empty()) {
        pieces.insert(pieces.end(), across.begin(), across.end());
        m = buildMap(pieces, tol);
      }
    }
    // Shoot a ray to the right; the first edge met whose left face holds p is the boundary.
    struct Cross { double x; int e; };
    std::vector<Cross> xs;
    double y = p.y + tol * 0.37;  // miss the corners
    for (int i = 0; i < int(m.edge.size()); i += 2) {
      auto& e = m.edge[i];
      if (m.out[e.a].empty() || std::find(m.out[e.a].begin(), m.out[e.a].end(), i) == m.out[e.a].end()) continue;
      Entity c = edgeCurve(m.node[e.a], m.node[e.b], e.bulge);
      Box2 b = bounds(c);
      if (b.hi.y < y || b.lo.y > y || b.hi.x < p.x) continue;
      for (auto& h : intersect(c, makeLine({p.x, y}, {b.hi.x + 1 + tol, y}))) {
        // Going up at the crossing, the left side faces p.
        bool up = tangentAt(c, h.t1).y > 0;
        xs.push_back({h.p.x, up ? i : i + 1});
      }
    }
    std::sort(xs.begin(), xs.end(), [](auto& a, auto& b) { return a.x < b.x; });
    for (auto& x : xs) {
      auto f = walk(m, x.e);
      if (f.empty()) continue;
      auto outer = toLoop(m, f);
      if (signedArea(outer) <= 0 || !insideLoop(outer, p)) continue;
      Box2 ob;
      Entity pe;
      pe.type = EType::Polyline;
      pe.v = outer;
      pe.closed = true;
      ob = bounds(pe);
      if (!everything && !win.contains(ob)) break;  // look wider
      Loops out{outer};
      if (o.islands == Islands::Ignore) return out;
      // Islands: other connected groups lying inside, taken by their outside edge.
      std::vector<int> comp(m.node.size(), -1);
      int nc = 0;
      for (std::size_t s = 0; s < m.node.size(); ++s) {
        if (comp[s] >= 0 || m.out[s].empty()) continue;
        std::vector<int> st{int(s)};
        comp[s] = nc;
        while (!st.empty()) {
          int k = st.back();
          st.pop_back();
          for (int e : m.out[k]) if (comp[m.edge[e].b] < 0) comp[m.edge[e].b] = nc, st.push_back(m.edge[e].b);
        }
        ++nc;
      }
      std::vector<int> leftmost(nc, -1);
      for (std::size_t s = 0; s < m.node.size(); ++s)
        if (comp[s] >= 0 && (leftmost[comp[s]] < 0 || m.node[s].x < m.node[leftmost[comp[s]]].x)) leftmost[comp[s]] = int(s);
      int own = comp[m.edge[f[0]].a];
      Loops isl;
      for (int c = 0; c < nc; ++c) {
        if (c == own || !insideLoop(outer, m.node[leftmost[c]])) continue;
        // Among the faces at this node, the outside one runs clockwise.
        for (int e : m.out[leftmost[c]]) {
          auto g = walk(m, e);
          if (g.empty()) continue;
          auto l = toLoop(m, g);
          if (signedArea(l) < 0) { isl.push_back(l); break; }
        }
      }
      for (auto& t : textBoxes) {
        bool in = true;
        for (auto& v : t) in = in && insideLoop(outer, v.p);
        for (auto& l : isl) in = in && !insideLoop(l, t[0].p);
        if (in) isl.push_back(t);
      }
      // Islands within islands belong to another area.
      for (std::size_t i = 0; i < isl.size(); ++i) {
        bool nested = false;
        for (std::size_t j = 0; j < isl.size(); ++j) if (i != j && insideLoop(isl[j], isl[i][0].p)) nested = true;
        if (!nested || o.islands == Islands::Nested) out.push_back(isl[i]);
      }
      return out;
    }
    if (everything) {
      if (o.loose) {
        *o.loose = m.loose;
        std::sort(o.loose->begin(), o.loose->end(), [&](P2 a, P2 b) { return dist(a, p) < dist(b, p); });
        if (o.loose->size() > 24) o.loose->resize(24);
      }
      return std::nullopt;
    }
  }
}

Loops loopsFrom(const std::vector<Entity>& curves) {
  Loops out;
  std::vector<Entity> open;
  for (auto& c : curves) {
    if (isClosed(c)) {
      Box2 b = bounds(c);
      out.push_back(toPolyline(c, dist(b.lo, b.hi) * 1e-4).v);
    } else if (c.isCurve()) open.push_back(toPolyline(c, length(c) * 1e-4));
  }
  Box2 b;
  for (auto& c : open) b.add(bounds(c));
  if (b.valid()) for (auto& e : join(open, dist(b.lo, b.hi) * 1e-6, nullptr, false)) if (e.closed) out.push_back(e.v);
  std::sort(out.begin(), out.end(), [](auto& a, auto& c) { return std::fabs(signedArea(a)) > std::fabs(signedArea(c)); });
  return out;
}

namespace {
std::vector<HatchLine> familiesOf(const Entity& h) {
  if (!h.patternLines.empty()) return h.patternLines;
  std::vector<HatchLine> f;
  auto* p = hatchPattern(h.pattern);
  if (!p) p = hatchPattern("ANSI31");
  Xform r = Xform::rotate({}, h.patternAngle);
  for (auto l : p->lines) {
    l.angle += h.patternAngle * 180 / kPi;
    l.origin = r(l.origin * h.patternScale);
    l.step = l.step * h.patternScale;
    for (auto& d : l.dashes) d *= h.patternScale;
    f.push_back(l);
  }
  return f;
}
}  // namespace

double hatchLineCount(const Entity& h) {
  Box2 b = bounds(h);
  if (!b.valid()) return 0;
  const double D = dist(b.lo, b.hi);
  double filled = 0;                                       // at most: islands count as filled
  for (auto& l : h.loops) filled += std::fabs(signedArea(l));
  filled = std::min(filled, (b.hi.x - b.lo.x) * (b.hi.y - b.lo.y));
  double n = 0;
  for (auto& l : familiesOf(h)) {
    const double step = std::fabs(l.step.y);
    if (step <= 0) { n += 1; continue; }
    double per = 0;
    for (double d : l.dashes) per += std::fabs(d);
    n += D / step;
    if (per > 0) n += filled / step / per * std::max(1.0, double(l.dashes.size()) / 2);
  }
  return n;
}

void setPattern(Entity& h, const std::string& name, double scale, double angle, bool metric, P2 origin) {
  h.pattern = name;
  h.patternLines.clear();
  h.patternScale = scale * (metric ? 25.4 : 1);
  h.patternAngle = angle;
  if (!sameName(name, "SOLID")) h.patternLines = familiesOf(h);
  for (auto& l : h.patternLines) l.origin = l.origin + origin;
  h.patternScale = scale;
}

namespace {
constexpr const char* kEven = "_USER";                    // evenly spaced lines, by the name other programs give them
std::string xy(P2 p) { char b[80]; std::snprintf(b, sizeof b, "%.10g,%.10g", p.x, p.y); return b; }
// Where the pattern of a hatch starts from.
P2 originOf(const Entity& h, bool metric) {
  if (h.patternLines.empty()) return {};
  auto* k = sameName(h.pattern, kEven) ? nullptr : hatchPattern(h.pattern);
  if (!k || k->lines.empty()) return h.patternLines[0].origin;
  return h.patternLines[0].origin - Xform::rotate({}, h.patternAngle)(k->lines[0].origin * (h.patternScale * (metric ? 25.4 : 1)));
}
}  // namespace

std::optional<std::uint32_t> background(const Entity& h) {
  auto i = h.own.find("Background");
  int r, g, b;
  if (i == h.own.end() || std::sscanf(i->second.c_str(), "%d,%d,%d", &r, &g, &b) != 3) return std::nullopt;
  return std::uint32_t(r & 255) << 16 | std::uint32_t(g & 255) << 8 | std::uint32_t(b & 255);
}

HatchLook lookOf(const Entity& h, bool metric) {
  HatchLook k;
  k.angle = h.patternAngle;
  k.background = background(h);
  if (gradient(h)) k.kind = "gradient", k.gradient = h.block;
  else if (sameName(h.pattern, "SOLID") && h.patternLines.empty()) k.kind = "solid";
  else if (sameName(h.pattern, kEven) && !h.patternLines.empty()) {
    k.kind = "lines";
    k.spacing = std::fabs(h.patternLines[0].step.y);
    k.crossed = h.patternLines.size() > 1;
    k.angle = h.patternLines[0].angle * kPi / 180;
  } else k.pattern = h.pattern, k.scale = h.patternScale;
  if (const P2 at = originOf(h, metric); at.len() > 1e-9) k.origin = xy(at);
  return k;
}

void dress(Entity& h, const HatchLook& k, bool metric) {
  const Entity was = h;
  if (k.background && k.kind != "solid" && k.kind != "gradient") h.own["Background"] = std::to_string(*k.background >> 16 & 255) + "," + std::to_string(*k.background >> 8 & 255) + "," + std::to_string(*k.background & 255);
  else h.own.erase("Background");
  h.block.clear();
  if (k.kind == "gradient") {
    setPattern(h, "SOLID", 1, 0, metric);
    h.block = k.gradient.empty() ? Gradient{}.text() : k.gradient;
    h.patternAngle = k.angle;
    return;
  }
  if (k.kind == "solid") return setPattern(h, "SOLID", 1, 0, metric);
  P2 at;
  const Box2 b = bounds(h);
  if (k.origin == "corner") at = b.lo;
  else if (k.origin == "middle") at = b.center();
  else if (!k.origin.empty()) std::sscanf(k.origin.c_str(), "%lf,%lf", &at.x, &at.y);
  if (k.kind == "lines") {
    h.pattern = kEven;
    h.patternScale = 1;
    h.patternAngle = k.angle;
    const double deg = k.angle * 180 / kPi, step = k.spacing > 0 ? k.spacing : 1;
    h.patternLines = {{deg, at, {0, step}, {}}};
    if (k.crossed) h.patternLines.push_back({deg + 90, at, {0, step}, {}});
    return;
  }
  // The pattern it has already: its own lines are turned and scaled, as a file may define them its own way.
  if (sameName(was.pattern, k.pattern) && !was.patternLines.empty() && was.patternScale > 0) {
    const double f = k.scale / was.patternScale, turn = k.angle - was.patternAngle;
    const P2 from = originOf(was, metric);
    const Xform r = Xform::rotate({}, turn);
    for (auto& l : h.patternLines) {
      l.origin = at + r((l.origin - from) * f);
      l.angle += turn * 180 / kPi;
      l.step = l.step * f;
      for (auto& d : l.dashes) d *= f;
    }
    h.patternScale = k.scale;
    h.patternAngle = k.angle;
    return;
  }
  setPattern(h, hatchPattern(k.pattern) ? k.pattern : "ANSI31", k.scale, k.angle, metric, at);
}

std::vector<P2> hatchStrokes(const Entity& h, std::size_t limit) {
  std::vector<P2> out;
  if (sameName(h.pattern, "SOLID") && h.patternLines.empty()) return out;
  Box2 b = bounds(h);
  if (!b.valid()) return out;
  std::vector<std::vector<P2>> polys;
  double tol = dist(b.lo, b.hi) * 2e-4;
  for (auto& l : h.loops) polys.push_back(flattenLoop(l, true, tol));
  std::map<long long, std::vector<double>> rows;
  for (auto& f : familiesOf(h)) {
    double g = f.angle * kPi / 180, dy = f.step.y;
    if (std::fabs(dy) < 1e-12) continue;
    P2 u = polar({}, g, 1), n = u.perp();
    rows.clear();
    std::size_t total = 0;
    for (auto& q : polys)
      for (std::size_t i = 0; i < q.size(); ++i) {
        P2 a = q[i] - f.origin, c = q[(i + 1) % q.size()] - f.origin;
        double ya = a.dot(n) / dy, yc = c.dot(n) / dy, xa = a.dot(u), xc = c.dot(u);
        // Rows are nudged off the corners so each crossing counts once.
        const double e = 1e-7;
        ya += e;
        yc += e;
        if (ya == yc) continue;
        long long lo = (long long)std::ceil(std::min(ya, yc)), hi = (long long)std::floor(std::max(ya, yc));
        if (double(hi - lo) > double(limit)) return out;
        for (long long k = lo; k <= hi; ++k) {
          double t = (double(k) - ya) / (yc - ya);
          if (t < 0 || t > 1) continue;
          if (double(k) == std::max(ya, yc)) continue;
          rows[k].push_back(xa + (xc - xa) * t);
          if (++total > limit) return out;
        }
      }
    double per = 0;
    for (double d : f.dashes) per += std::fabs(d);
    for (auto& [k, x] : rows) {
      std::sort(x.begin(), x.end());
      P2 o = f.origin + n * (double(k) * dy);
      double shift = double(k) * f.step.x;
      for (std::size_t i = 0; i + 1 < x.size(); i += 2) {
        double x0 = x[i], x1 = x[i + 1];
        if (per <= 0) {
          out.push_back(o + u * x0);
          out.push_back(o + u * x1);
        } else {
          double s = shift + std::floor((x0 - shift) / per) * per;
          while (s < x1) {
            for (double d : f.dashes) {
              double e = s + std::fabs(d);
              if (d >= 0) {
                double lo = std::max(s, x0), hi = std::min(e, x1);
                if (hi > lo || (d == 0 && s >= x0 && s <= x1)) out.push_back(o + u * lo), out.push_back(o + u * std::max(lo, hi));
              }
              s = e;
            }
            if (out.size() > limit * 2) return out;
          }
        }
      }
    }
  }
  return out;
}

std::vector<Id> boundarySources(const Db& db, const Loops& loops, const std::vector<Id>* among) {
  Box2 all;
  for (auto& l : loops) for (auto& v : l) all.add(v.p);
  if (!all.valid()) return {};
  const double size = dist(all.lo, all.hi), tol = size * 1e-3;
  std::vector<Id> near = among ? *among : db.inBox(all.grown(tol)), out;
  std::erase_if(near, [&](Id i) { auto* e = db.get(i); return !e || e->type == EType::Hatch || e->type == EType::Dimension || e->type == EType::Leader || e->type == EType::Point || !db.box(i).overlaps(all.grown(tol)); });
  auto gap = [&](Id i, P2 p) {
    const Entity& e = *db.get(i);
    if (e.type != EType::Text && e.type != EType::MText) return pickDistance(e, db.tables(), p, tol * 2);
    const Box2 b = bounds(e).grown(e.height * 0.3);        // text counts by the box kept clear around it
    return distanceTo(makePolyline({b.lo, {b.hi.x, b.lo.y}, b.hi, {b.lo.x, b.hi.y}}, true), p);
  };
  Id before = 0;
  for (auto& l : loops)
    for (std::size_t k = 0; k < l.size(); ++k) {
      const P2 a = l[k].p, b = l[(k + 1) % l.size()].p;
      if (dist(a, b) < 1e-12 * (1 + size)) continue;
      const Entity c = edgeCurve(a, b, l[k].bulge);
      const Range g = range(c);
      const P2 mid = pointAt(c, g.lo + (g.hi - g.lo) * 0.47);
      Id best = 0;
      double least = tol;
      if (before && gap(before, mid) < tol * 1e-4) best = before;
      else for (Id i : near) if (double d = gap(i, mid); d < least) least = d, best = i;
      if (!best) return {};
      before = best;
      if (std::find(out.begin(), out.end(), best) == out.end()) out.push_back(best);
    }
  return out;
}

std::optional<Loops> refill(const Db& db, const Entity& h, const std::function<const Entity*(Id)>& was) {
  std::vector<Entity> now, old;
  for (Id i : h.sources) {
    auto* e = db.get(i);
    if (!e) return std::nullopt;
    now.push_back(*e);
    if (auto* q = was(i)) old.push_back(*q);
  }
  auto size = [](const Loops& ls) { double a = 0; for (auto& l : ls) { Entity p; p.type = EType::Polyline; p.closed = true; p.v = l; a += area(p); } return a; };
  auto curves = [](const std::vector<Entity>& es) { return std::all_of(es.begin(), es.end(), [](auto& e) { return e.isCurve(); }); };
  // Objects that make up the edge from end to end need no point to look from, so it does not matter where they go.
  bool whole = h.fit.empty();
  if (!whole && curves(old)) {
    const Loops a = loopsFrom(old);
    whole = a.size() == h.loops.size() && std::fabs(size(a) - size(h.loops)) <= 1e-4 * size(h.loops);
  }
  if (whole) {
    if (!curves(now)) return std::nullopt;
    Loops a = loopsFrom(now);
    if (a.size() < h.loops.size()) return std::nullopt;
    return a;
  }
  MemDb only;
  only.setTables(db.tables());
  for (auto& e : now) { e.space.clear(); only.add(e); }
  AreaOptions o;
  if (auto i = h.own.find("Islands"); i != h.own.end()) o.islands = i->second == "Ignore" ? Islands::Ignore : i->second == "Nested" ? Islands::Nested : Islands::Outer;
  Loops all;                                               // of every area it fills
  for (P2 p : h.fit) {
    auto l = boundaryAround(only, p, o);
    if (!l) return std::nullopt;
    all.insert(all.end(), l->begin(), l->end());
  }
  return all;
}

}  // namespace ak::draft
