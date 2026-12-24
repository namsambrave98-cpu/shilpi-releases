#include <akriti/draft/constrain.hpp>
#include <akriti/draft/dims.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace ak::draft {

namespace {
using Get = std::function<const Entity*(Id)>;
bool round(const Entity& e) { return e.type == EType::Circle || e.type == EType::Arc; }
double turnOf(double a) { return std::remainder(a, 2 * kPi); }
}  // namespace

const std::vector<ConstraintKind>& constraintKinds() {
  static const std::vector<ConstraintKind> k{
      {"Coincident", "Coincident", "Two points stay together, or a point stays on a curve", 2, false},
      {"Collinear", "coLlinear", "Two lines stay in line", 2, false},
      {"Concentric", "conceNtric", "Circles and arcs keep one centre", 2, false},
      {"Fix", "Fix", "A point or object stays where it is", 1, false},
      {"Parallel", "Parallel", "Two lines stay parallel", 2, false},
      {"Perpendicular", "pErpendicular", "Two lines stay square to each other", 2, false},
      {"Horizontal", "Horizontal", "A line stays level", 1, false},
      {"Vertical", "Vertical", "A line stays upright", 1, false},
      {"Tangent", "Tangent", "Two curves keep touching", 2, false},
      {"Symmetric", "Symmetric", "Two objects mirror each other about a line", 3, false},
      {"Equal", "eQual", "Lines keep the same length, circles the same radius", 2, false},
      {"Aligned", "Aligned", "A distance", 2, true},
      {"HorizontalDistance", "Horizontal", "A distance across", 2, true},
      {"VerticalDistance", "Vertical", "A distance up", 2, true},
      {"Angle", "ANgular", "An angle between two lines", 2, true},
      {"Radius", "Radius", "A radius", 1, true},
      {"Diameter", "Diameter", "A diameter", 1, true}};
  return k;
}

int pointsOf(const Entity& e) {
  switch (e.type) {
    case EType::Line: return 3;
    case EType::Arc: return 3;
    case EType::Spline: return isClosed(e) ? 0 : 2;
    case EType::Polyline: return int(e.v.size());
    case EType::Circle: case EType::Ellipse: case EType::Text: case EType::MText: case EType::Insert: case EType::Point: case EType::AttDef: return 1;
    default: return 0;
  }
}
std::optional<P2> placeOf(const Entity& e, int part) {
  if (part < 0 || part >= pointsOf(e)) return {};
  switch (e.type) {
    case EType::Line: return part == 2 ? (e.p(0) + e.p(1)) * 0.5 : e.p(std::size_t(part));
    case EType::Arc: return part == 0 ? e.p() : e.p() + polar({}, part == 1 ? e.a0 : e.a1, e.radius);
    case EType::Spline: { auto r = range(e); return pointAt(e, part ? r.hi : r.lo); }
    case EType::Polyline: return e.v[std::size_t(part)].p;
    default: return e.p();
  }
}
int nearestPoint(const Entity& e, P2 p) {
  int best = -1;
  double d = 1e300;
  for (int i = 0; i < pointsOf(e); ++i) if (auto q = placeOf(e, i); q && dist(*q, p) < d) d = dist(*q, p), best = i;
  return best;
}
std::optional<std::pair<P2, P2>> sideAt(const Entity& e, int part) {
  if (e.type == EType::Line && part == kWhole) return std::pair{e.p(0), e.p(1)};
  if (e.type == EType::Ellipse && part == kWhole) return std::pair{e.p() - e.major, e.p() + e.major};
  if (e.type != EType::Polyline || part > -2) return {};
  const std::size_t i = std::size_t(-2 - part), n = e.v.size();
  if (i >= n || (i + 1 == n && !e.closed) || e.v[i].bulge != 0) return {};
  return std::pair{e.v[i].p, e.v[(i + 1) % n].p};
}
int nearestSide(const Entity& e, P2 p) {
  if (e.type != EType::Polyline) return kWhole;
  int best = kWhole;
  double d = 1e300;
  for (std::size_t i = 0; i < e.v.size(); ++i) if (auto s = sideAt(e, sideOf(int(i)))) { double q = distanceTo(makeLine(s->first, s->second), p); if (q < d) d = q, best = sideOf(int(i)); }
  return best;
}

double sizeNow(const Constraint& c, const Get& get) {
  const Entity* a = c.at.empty() ? nullptr : get(c.at[0].id);
  const Entity* b = c.at.size() < 2 ? nullptr : get(c.at[1].id);
  if (!a) return 0;
  if (c.kind == "Radius") return a->radius;
  if (c.kind == "Diameter") return a->radius * 2;
  if (!b) return 0;
  if (c.kind == "Angle") {
    auto u = sideAt(*a, c.at[0].part), v = sideAt(*b, c.at[1].part);
    if (!u || !v || c.extra.size() < 2) return 0;
    const double t = turnOf((v->second - v->first).angle() - (u->second - u->first).angle());
    double r = turnOf((t - c.extra[1]) * c.extra[0]);
    return (r < 0 ? r + 2 * kPi : r) * 180 / kPi;
  }
  auto p = placeOf(*a, c.at[0].part), q = placeOf(*b, c.at[1].part);
  if (!p || !q) {                                          // from a point to a line: square to it
    auto s = q ? sideAt(*a, c.at[0].part) : p ? sideAt(*b, c.at[1].part) : std::nullopt;
    if (!s) return 0;
    const P2 at = p ? *p : *q, u = (s->second - s->first).unit();
    return std::fabs(u.cross(at - s->first));
  }
  if (c.kind == "HorizontalDistance") return std::fabs(q->x - p->x);
  if (c.kind == "VerticalDistance") return std::fabs(q->y - p->y);
  return dist(*p, *q);
}

std::vector<double> offBy(const Constraint& c, const Get& get, const Constraint* sides) {
  std::vector<const Entity*> e;
  for (auto& r : c.at) { auto* q = get(r.id); if (!q) return {}; e.push_back(q); }
  if (e.empty()) return {};
  auto point = [&](std::size_t i) { return i < e.size() ? placeOf(*e[i], c.at[i].part) : std::nullopt; };
  auto side = [&](std::size_t i) { return i < e.size() ? sideAt(*e[i], c.at[i].part) : std::nullopt; };
  auto dir = [](const std::pair<P2, P2>& s) { return (s.second - s.first).unit(); };
  const std::string& k = c.kind;
  // Which of two ways it could be met: the way it is met where the search began.
  const double way = sides && !sides->extra.empty() && c.kind != "Fix" && c.kind != "Angle" ? sides->extra[0] : 1;
  if (k == "Fix") {
    std::vector<double> o;
    if (auto p = point(0)) { if (c.extra.size() < 2) return {}; return {p->x - c.extra[0], p->y - c.extra[1]}; }
    int n = pointsOf(*e[0]);
    if (e[0]->type == EType::Line) n = 2;
    for (int i = 0; i < n; ++i) if (std::size_t(i) * 2 + 1 < c.extra.size()) { auto p = *placeOf(*e[0], i); o.push_back(p.x - c.extra[std::size_t(i) * 2]); o.push_back(p.y - c.extra[std::size_t(i) * 2 + 1]); }
    if (round(*e[0]) && c.extra.size() > std::size_t(n) * 2) o.push_back(e[0]->radius - c.extra[std::size_t(n) * 2]);
    return o;
  }
  if (k == "Horizontal" || k == "Vertical") {
    if (auto s = side(0)) { P2 u = s->second - s->first; return {k == "Vertical" ? u.x : u.y}; }
    auto p = point(0), q = point(1);
    if (!p || !q) return {};
    return {k == "Vertical" ? p->x - q->x : p->y - q->y};
  }
  if (k == "Radius" || k == "Diameter") return round(*e[0]) ? std::vector<double>{e[0]->radius - (k == "Radius" ? c.value : c.value / 2)} : std::vector<double>{};
  if (e.size() < 2) return {};
  if (k == "Coincident") {
    auto p = point(0), q = point(1);
    if (p && q) return {p->x - q->x, p->y - q->y};
    const std::size_t line = p ? 1 : 0;
    const P2 at = p ? *p : q ? *q : P2{};
    if (!p && !q) return {};
    if (auto s = side(line)) return {dir(*s).cross(at - s->first)};
    if (round(*e[line])) return {dist(at, e[line]->p()) - e[line]->radius};
    if (e[line]->isCurve()) return {distanceTo(*e[line], at)};
    return {};
  }
  if (k == "Concentric") return {e[0]->p().x - e[1]->p().x, e[0]->p().y - e[1]->p().y};
  if (k == "Parallel" || k == "Perpendicular" || k == "Collinear" || k == "Angle") {
    auto a = side(0), b = side(1);
    if (!a || !b) return {};
    const P2 u = dir(*a), v = dir(*b);
    if (k == "Parallel") return {u.cross(v)};
    if (k == "Perpendicular") return {u.dot(v)};
    if (k == "Collinear") return {u.cross(b->first - a->first), u.cross(b->second - a->first)};
    if (c.extra.size() < 2) return {};
    return {turnOf(v.angle() - u.angle() - c.extra[1] - c.extra[0] * c.value * kPi / 180)};
  }
  if (k == "Tangent") {
    if (round(*e[0]) && round(*e[1])) {
      const double d = dist(e[0]->p(), e[1]->p());
      return {way > 0 ? d - e[0]->radius - e[1]->radius : d - std::fabs(e[0]->radius - e[1]->radius)};
    }
    const std::size_t line = round(*e[0]) ? 1 : 0;
    auto s = side(line);
    if (!s || !round(*e[1 - line])) return {};
    return {dir(*s).cross(e[1 - line]->p() - s->first) * way - e[1 - line]->radius};
  }
  if (k == "Equal") {
    if (round(*e[0]) && round(*e[1])) return {e[0]->radius - e[1]->radius};
    auto a = side(0), b = side(1);
    if (!a || !b) return {};
    return {dist(a->first, a->second) - dist(b->first, b->second)};
  }
  if (k == "Symmetric") {
    auto axis = side(2);
    if (!axis) return {};
    const P2 u = dir(*axis);
    std::vector<double> o;
    auto mirrored = [&](P2 p, P2 q) { o.push_back(u.cross((p + q) * 0.5 - axis->first)); o.push_back(u.dot(q - p)); };
    if (auto p = point(0), q = point(1); p && q) mirrored(*p, *q);
    else if (round(*e[0]) && round(*e[1])) mirrored(e[0]->p(), e[1]->p()), o.push_back(e[0]->radius - e[1]->radius);
    else if (auto a = side(0), b = side(1); a && b) { if (way > 0) mirrored(a->first, b->first), mirrored(a->second, b->second); else mirrored(a->first, b->second), mirrored(a->second, b->first); }
    return o;
  }
  if (k == "Aligned" || k == "HorizontalDistance" || k == "VerticalDistance") {
    auto p = point(0), q = point(1);
    if (!p || !q) {
      auto s = q ? side(0) : p ? side(1) : std::nullopt;
      if (!s) return {};
      return {dir(*s).cross((p ? *p : *q) - s->first) * way - c.value};
    }
    if (k == "Aligned") return {dist(*p, *q) - c.value};
    return {(k == "HorizontalDistance" ? q->x - p->x : q->y - p->y) * way - c.value};
  }
  return {};
}

namespace {
// Which way round a rule is met now, to stay with it during the search.
double wayNow(Constraint c, const Get& get) {
  double best = 1e300, way = 1;
  for (double w : {1.0, -1.0}) {
    Constraint s;
    s.extra = {w};
    double sum = 0;
    for (double x : offBy(c, get, &s)) sum += x * x;
    if (sum < best * (1 - 1e-9)) best = sum, way = w;
  }
  return way;
}

// How an object may change: slide, turn, and its own shape.
struct Part {
  Id id = 0;
  Entity e;
  double size = 1;
  P2 centre;
  std::vector<double> ease;                                // per number: how readily it gives, 1 = first of all
  std::size_t first = 0;                                   // its numbers begin here
  bool corners = false;                                    // the numbers move its corners one by one
};
constexpr double kTurn = 1e-4, kShape = 1e-8;

// Levels: 0 slide, 1 turn as well, 2 its shape too but for the first corner, 3 everything.
// With `ends` only the corners the person did not just move.
Part partOf(Id id, const Entity& e, int level, double held, const std::vector<bool>* ends = nullptr) {
  Part p;
  p.id = id;
  p.e = e;
  Box2 b;
  const int n = pointsOf(e);
  for (int i = 0; i < n; ++i) b.add(*placeOf(e, i));
  if (round(e)) b.add(e.p() - P2{e.radius, e.radius}), b.add(e.p() + P2{e.radius, e.radius});
  p.centre = b.valid() ? b.center() : e.p();
  p.size = b.valid() ? std::max(dist(b.lo, b.hi) / 2, 1e-9) : 1;
  if (ends) {
    p.corners = true;
    for (std::size_t i = 0; i < e.v.size(); ++i) { const double k = i < ends->size() && (*ends)[i] ? 0 : 1; p.ease.push_back(k); p.ease.push_back(k); }
    return p;
  }
  p.ease = {1, 1};
  const bool turns = e.type == EType::Line || e.type == EType::Polyline || e.type == EType::Arc || e.type == EType::Spline || e.type == EType::Ellipse;
  if (level > 0) p.ease.push_back(turns ? kTurn : 0);
  if (level > 1) {
    const double first = level > 2 ? kShape : 0;
    if (e.type == EType::Line) p.ease.insert(p.ease.end(), {first, kShape});
    else if (e.type == EType::Circle) p.ease.push_back(kShape);
    else if (e.type == EType::Arc) p.ease.insert(p.ease.end(), {kShape, kShape, kShape});
    else if (e.type == EType::Polyline) for (std::size_t i = 0; i < e.v.size(); ++i) { const double k = i ? kShape : first; p.ease.push_back(k); p.ease.push_back(k); }
  }
  for (double& k : p.ease) k *= held;
  return p;
}
Entity changed(const Part& p, const double* x) {
  Entity e = p.e;
  if (p.corners) {
    for (std::size_t i = 0; i < e.v.size(); ++i) e.v[i].p = e.v[i].p + P2{x[i * 2], x[1 + i * 2]};
    return e;
  }
  const std::size_t n = p.ease.size();
  if (n > 3) {
    if (e.type == EType::Line) { P2 u = (e.p(1) - e.p(0)).unit(); if (u.len() == 0) u = {1, 0}; e.v[0].p = e.p(0) - u * x[3]; e.v[1].p = e.p(1) + u * x[4]; }
    else if (e.type == EType::Circle) e.radius += x[3];
    else if (e.type == EType::Arc) { e.radius += x[3]; e.a0 += x[4] / p.size; e.a1 += x[5] / p.size; }
    else if (e.type == EType::Polyline) for (std::size_t i = 0; i < e.v.size(); ++i) e.v[i].p = e.v[i].p + P2{x[3 + i * 2], x[4 + i * 2]};
  }
  if (n > 2 && x[2] != 0) transform(e, Xform::rotate(p.centre, x[2] / p.size));
  if (x[0] != 0 || x[1] != 0) transform(e, Xform::move({x[0], x[1]}));
  return e;
}

// Solve A y = b for a symmetric positive matrix, rows scaled alike, tolerant of rules that say the same twice.
bool symmetric(std::vector<double>& A, std::vector<double>& b, std::size_t m) {
  std::vector<double> d(m);
  for (std::size_t i = 0; i < m; ++i) d[i] = A[i * m + i] > 0 ? 1 / std::sqrt(A[i * m + i]) : 0;
  for (std::size_t i = 0; i < m; ++i) { b[i] *= d[i]; for (std::size_t j = 0; j < m; ++j) A[i * m + j] *= d[i] * d[j]; A[i * m + i] = d[i] > 0 ? 1 + 1e-14 : 1; }
  for (std::size_t j = 0; j < m; ++j) {
    double s = A[j * m + j];
    for (std::size_t k = 0; k < j; ++k) s -= A[j * m + k] * A[j * m + k];
    const double l = std::sqrt(std::max(s, 1e-14));
    A[j * m + j] = l;
    for (std::size_t i = j + 1; i < m; ++i) {
      double t = A[i * m + j];
      for (std::size_t k = 0; k < j; ++k) t -= A[i * m + k] * A[j * m + k];
      A[i * m + j] = t / l;
    }
  }
  for (std::size_t i = 0; i < m; ++i) { double t = b[i]; for (std::size_t k = 0; k < i; ++k) t -= A[i * m + k] * b[k]; b[i] = t / A[i * m + i]; }
  for (std::size_t i = m; i-- > 0;) { double t = b[i]; for (std::size_t k = i + 1; k < m; ++k) t -= A[k * m + i] * b[k]; b[i] = t / A[i * m + i]; }
  for (std::size_t i = 0; i < m; ++i) { b[i] *= d[i]; if (!std::isfinite(b[i])) return false; }
  return true;
}
bool angular(const Constraint& c) { return c.kind == "Parallel" || c.kind == "Perpendicular" || c.kind == "Angle"; }
}  // namespace

Solved solve(const std::vector<Constraint>& all, const Get& get, const std::vector<Id>& start, const std::vector<Id>& hold, const Get& was) {
  Solved out;
  // Everything the changed objects are tied to.
  std::set<Id> in(start.begin(), start.end());
  std::vector<const Constraint*> use;
  std::vector<bool> taken(all.size());
  for (bool more = true; more;) {
    more = false;
    for (std::size_t i = 0; i < all.size(); ++i) {
      if (taken[i] || std::none_of(all[i].at.begin(), all[i].at.end(), [&](auto& r) { return in.count(r.id); })) continue;
      if (std::any_of(all[i].at.begin(), all[i].at.end(), [&](auto& r) { return !get(r.id); })) { taken[i] = true; continue; }
      taken[i] = more = true;
      use.push_back(&all[i]);
      for (auto& r : all[i].at) in.insert(r.id);
    }
  }
  if (use.empty()) { out.ok = true; return out; }
  std::set<Id> tied;
  for (auto* c : use) for (auto& r : c->at) tied.insert(r.id);
  Box2 room;
  for (Id i : tied) { const Entity& e = *get(i); for (int k = 0; k < pointsOf(e); ++k) room.add(*placeOf(e, k)); if (round(e)) room.add(e.p() + P2{e.radius, e.radius}); }
  const double reach = std::max({dist(room.lo, room.hi), 1e-6});
  double sizes = reach;
  for (auto* c : use) if (!c->name.empty() && c->kind != "Angle") sizes = std::max(sizes, std::fabs(c->value));
  const double fine = 1e-9;
  std::vector<Constraint> ways(use.size());
  std::vector<double> unit(use.size());
  for (std::size_t i = 0; i < use.size(); ++i) ways[i].extra = {wayNow(*use[i], get)}, unit[i] = angular(*use[i]) ? 1 : reach;

  auto worst = [&](const std::map<Id, Entity>& now) {
    double w = 0;
    const Get g = [&](Id i) -> const Entity* { auto k = now.find(i); return k == now.end() ? get(i) : &k->second; };
    for (std::size_t i = 0; i < use.size(); ++i) for (double x : offBy(*use[i], g, &ways[i])) w = std::max(w, std::isfinite(x) ? std::fabs(x) / unit[i] : 1e300);
    return w;
  };
  std::map<Id, Entity> best;
  if (worst(best) < fine) { out.ok = true; return out; }
  const std::set<Id> held(hold.begin(), hold.end());
  std::map<Id, std::vector<bool>> placed;                  // corners the person just moved, some but not all of them
  for (Id i : hold) {
    const Entity *a = was ? was(i) : nullptr, *b = get(i);
    if (!a || !b || a->type != b->type || a->v.size() != b->v.size() || (b->type != EType::Line && b->type != EType::Polyline)) continue;
    std::vector<bool> m;
    for (std::size_t k = 0; k < b->v.size(); ++k) m.push_back(dist(a->v[k].p, b->v[k].p) > reach * 1e-12);
    if (std::count(m.begin(), m.end(), true) && std::count(m.begin(), m.end(), false)) placed[i] = m;
  }
  bool loose = false;
  for (Id i : tied) loose |= !held.count(i);
  // Others give way first, then the changed objects themselves, each time as little of them as will do.
  std::vector<int> order{0, 1, 2, 3, 4, 5, 6, 7, 8};
  if (!placed.empty()) order = {4, 0, 1, 2, 3, 5, 6, 7, 8};
  for (int stage : order) {
    if (out.ok) break;
    if ((stage < 4 && !loose) || (stage == 4 && placed.empty())) continue;
    if (stage > 4 && !std::any_of(tied.begin(), tied.end(), [&](Id i) { return held.count(i) != 0; })) break;
    std::map<Id, Entity> now;
    double before = 0;
    auto refine = [&] {
      before = worst(now);
      for (int round = 0; round < 80; ++round) {
        std::vector<Part> parts;
        std::map<Id, std::size_t> which;
        std::size_t n = 0;
        for (Id i : tied) {
          const bool keep = held.count(i) != 0;
          if (keep && stage < 4) continue;
          auto put = placed.find(i);
          if (keep && stage == 4 && put == placed.end()) continue;
          auto k = now.find(i);
          // A dragged corner pulls the ends of its neighbours along, rather than all of them.
        static const std::vector<bool> any;
        const bool cornered = get(i)->type == EType::Line || get(i)->type == EType::Polyline;
        Part p = partOf(i, k == now.end() ? *get(i) : k->second, stage > 4 ? stage - 5 : std::min(stage, 3), keep ? 1e-3 : 1, stage != 4 ? nullptr : keep ? &put->second : cornered ? &any : nullptr);
          p.first = n;
          n += p.ease.size();
          which[i] = parts.size();
          parts.push_back(std::move(p));
        }
        if (parts.empty()) break;
        // How every rule answers to every number, by trying a little of each.
        std::vector<double> off;
        std::vector<std::vector<std::pair<std::size_t, double>>> rows;
        for (std::size_t i = 0; i < use.size(); ++i) {
          const Get g = [&](Id q) -> const Entity* { auto k = now.find(q); return k == now.end() ? get(q) : &k->second; };
          const auto r0 = offBy(*use[i], g, &ways[i]);
          const std::size_t at = off.size();
          for (double x : r0) off.push_back(x / unit[i]), rows.push_back({});
          std::set<Id> of;
          for (auto& r : use[i]->at) of.insert(r.id);
          for (Id id : of) {
            auto w = which.find(id);
            if (w == which.end()) continue;
            const Part& p = parts[w->second];
            std::vector<double> x(p.ease.size(), 0);
            for (std::size_t c = 0; c < x.size(); ++c) {
              if (p.ease[c] <= 0) continue;
              const double h = std::max(p.size, reach * 1e-3) * 1e-6;
              std::vector<double> a, b;
              for (int s = 0; s < 2; ++s) {
                x[c] = s ? -h : h;
                const Entity k = changed(p, x.data());
                const Get t = [&](Id q) -> const Entity* { return q == id ? &k : g(q); };
                (s ? b : a) = offBy(*use[i], t, &ways[i]);
              }
              x[c] = 0;
              for (std::size_t r = 0; r < r0.size() && r < a.size() && r < b.size(); ++r)
                // What is left of rounding would let the wrong numbers give a little.
                if (const double d = (a[r] - b[r]) / (2 * h); std::fabs(d) * (unit[i] == 1 ? p.size : 1) > 1e-6) rows[at + r].push_back({p.first + c, d / unit[i] * std::sqrt(p.ease[c])});
            }
          }
        }
        const std::size_t m = off.size();
        if (!m || m > 1500) break;
        std::vector<double> A(m * m, 0), y(m), dense(n);
        for (std::size_t i = 0; i < m; ++i) {
          for (auto& [c, v] : rows[i]) dense[c] += v;
          for (std::size_t j = i; j < m; ++j) { double s = 0; for (auto& [c, v] : rows[j]) s += v * dense[c]; A[i * m + j] = A[j * m + i] = s; }
          for (auto& [c, v] : rows[i]) dense[c] = 0;
          y[i] = -off[i];
        }
        if (!symmetric(A, y, m)) break;
        std::vector<double> dx(n, 0);
        for (std::size_t i = 0; i < m; ++i) for (auto& [c, v] : rows[i]) dx[c] += v * y[i];
        double far = 0;
        for (auto& p : parts) for (std::size_t c = 0; c < p.ease.size(); ++c) {
          double& v = dx[p.first + c];
          v *= std::sqrt(p.ease[c]);
          far = std::max(far, std::fabs(v) / (c == 2 && !p.corners ? p.size * 0.6 : sizes * 3));
        }
        double step = far > 1 ? 1 / far : 1;
        std::map<Id, Entity> next;
        double after = 1e300;
        for (int half = 0; half < 6; ++half, step /= 2) {
          next = now;
          std::vector<double> x;
          for (auto& p : parts) {
            x.assign(p.ease.size(), 0);
            for (std::size_t c = 0; c < x.size(); ++c) x[c] = dx[p.first + c] * step;
            next[p.id] = changed(p, x.data());
          }
          after = worst(next);
          if (after < before * 1.5) break;
        }
        const bool stuck = !(after < before * 0.999999) && round > 8;
        now = std::move(next);
        before = after;
        if (after < fine || stuck) break;
      }
      return before < fine;
    };
    refine();
    if (before < fine) {
      out.ok = true;
      // Corners a hair away from where they were go back there, when the rules agree.
      std::map<Id, Entity> neat = now;
      for (auto& [id, e] : neat) for (std::size_t i = 0; i < e.v.size(); ++i) {
        const P2 o = get(id)->v[i].p;
        if (std::fabs(e.v[i].p.x - o.x) < reach * 1e-6) e.v[i].p.x = o.x;
        if (std::fabs(e.v[i].p.y - o.y) < reach * 1e-6) e.v[i].p.y = o.y;
      }
      std::swap(now, neat);
      if (!(worst(now) < fine) && !refine()) std::swap(now, neat);
      for (auto& [id, e] : now) {
        const Entity& old = *get(id);
        // Ends within a hair of where they were did not move.
        double d = std::fabs(e.radius - old.radius) + std::fabs(turnOf(e.a0 - old.a0)) + std::fabs(turnOf(e.a1 - old.a1));
        for (std::size_t i = 0; i < e.v.size(); ++i) d = std::max(d, dist(e.v[i].p, old.v[i].p));
        if (d > reach * 1e-12) out.moved.push_back({id, e});
      }
      for (auto& [id, e] : out.moved) if (e.radius < 0 || ((e.type == EType::Circle || e.type == EType::Arc) && e.radius < reach * 1e-9)) out.ok = false;
      // A side shrunk to nothing is level and upright and square to everything, but no answer.
      for (auto* c : use) for (auto& r : c->at) {
        auto k = now.find(r.id);
        if (k == now.end()) continue;
        auto is = sideAt(k->second, r.part), old = sideAt(*get(r.id), r.part);
        if (is && old && dist(is->first, is->second) < 1e-4 * dist(old->first, old->second)) out.ok = false;
      }
      if (!out.ok) out.moved.clear();
    }
  }
  return out;
}

// ---- named sizes ----------------------------------------------------------------------------------------------------------
std::string freeName(const Tables& t, const std::string& stem) {
  for (int n = 1;; ++n) {
    const std::string s = stem + std::to_string(n);
    if (std::none_of(t.parameters.begin(), t.parameters.end(), [&](auto& p) { return sameName(p.name, s); }) && std::none_of(t.constraints.begin(), t.constraints.end(), [&](auto& p) { return sameName(p.name, s); })) return s;
  }
}
bool workOutSizes(Tables& t, std::string& why) {
  struct Named { std::string name, worth; double* value; int state = 0; };
  std::vector<Named> all;
  for (auto& p : t.parameters) all.push_back({p.name, p.worth, &p.value});
  for (auto& c : t.constraints) if (!c.name.empty()) all.push_back({c.name, c.worth, &c.value});
  std::function<std::optional<double>(const std::string&)> value = [&](const std::string& n) -> std::optional<double> {
    for (auto& a : all) if (sameName(a.name, n)) {
      if (a.state == 2) return *a.value;
      if (a.state == 1) { why = "\"" + a.name + "\" depends on itself."; return {}; }
      a.state = 1;
      auto v = workOutSum(a.worth, value);
      if (!v) { if (why.empty()) why = a.name + " = " + a.worth + " does not work out."; return {}; }
      a.state = 2;
      *a.value = *v;
      return v;
    }
    return {};
  };
  for (auto& a : all) if (!value(a.name)) return false;
  for (auto& c : t.constraints) if (!c.name.empty() && !(c.value > 0) && !(c.value == 0 && (c.kind == "HorizontalDistance" || c.kind == "VerticalDistance"))) { why = c.name + " has to be more than 0."; return false; }
  return true;
}

// ---- while the drawing changes ----------------------------------------------------------------------------------------------
bool MemDb::followConstraints() {
  if (tables().constraints.empty()) return true;
  std::vector<Id> touched;
  for (auto& [id, was] : before_) {
    auto i = items_.find(id);
    if (was != (i == items_.end() ? nullptr : i->second.e)) touched.push_back(id);
  }
  auto told = [&](std::vector<Constraint>& c) { Tables t = tables(); t.constraints = std::move(c); setTables(std::move(t)); };
  const Get here = [this](Id i) { return get(i); };
  std::vector<Constraint> keep = tables().constraints;
  bool other = false;
  // Rules of copied objects among themselves come along with the copies.
  if (!copies.empty()) {
    std::map<Id, Id> to;
    const std::vector<Constraint> from = keep;
    auto bring = [&] {
      if (to.empty()) return;
      for (const Constraint& o : from) {
        Constraint c = o;
        bool whole = true;
        for (auto& r : c.at) { auto k = to.find(r.id); if (k == to.end() || !get(k->second)) { whole = false; break; } r.id = k->second; }
        if (!whole || c.kind == "Fix" || !get(o.at[0].id)) continue;
        if (!c.name.empty()) {
          Tables t;
          t.parameters = tables().parameters;
          t.constraints = keep;
          c.name = freeName(t, c.kind == "Angle" ? "ang" : c.kind == "Radius" ? "rad" : c.kind == "Diameter" ? "dia" : "d");
          c.where = c.where + get(c.at[0].id)->p() - get(o.at[0].id)->p();
        }
        Constraint w;
        w.extra = {wayNow(c, here)};
        double off = 0;
        for (double x : offBy(c, here, &w)) off = std::max(off, std::fabs(x));
        if (off < 1e-6 * (1 + std::fabs(c.value))) keep.push_back(c), other = true;   // a mirrored angle runs the other way
      }
      to.clear();
    };
    for (auto& [a, b] : copies) { if (to.count(a)) bring(); to[a] = b; }
    bring();
    copies.clear();
  }
  const std::size_t had = keep.size();
  std::erase_if(keep, [&](const Constraint& c) { return std::any_of(c.at.begin(), c.at.end(), [&](auto& r) { return !get(r.id); }) || offBy(c, here).empty(); });
  // Cutting a corner or trimming means that some rules no longer apply.
  static const std::set<std::string> cuts{"TRIM", "EXTEND", "FILLET", "CHAMFER", "BREAK", "BREAKATPOINT", "JOIN", "LENGTHEN", "PEDIT", "EXTRIM", "EXPLODE", "REVERSE", "CLOSELINE"};
  if (cuts.count(now_.label)) std::erase_if(keep, [&](const Constraint& c) {
    if (std::none_of(c.at.begin(), c.at.end(), [&](auto& r) { return std::find(touched.begin(), touched.end(), r.id) != touched.end(); })) return false;
    Constraint w;
    w.extra = {wayNow(c, here)};
    for (double x : offBy(c, here, &w)) if (std::fabs(x) > 1e-6) return true;
    return false;
  });
  if (keep.size() < had) {
    const std::size_t n = had - keep.size();
    notice = std::to_string(n) + (n == 1 ? " constraint" : " constraints") + " removed with what it was about.";
  }
  if (keep.size() != tables().constraints.size() || other) told(keep);
  if (touched.empty() || keep.empty()) return true;
  auto s = solve(tables().constraints, here, touched, touched, [this](Id i) -> const Entity* { auto k = before_.find(i); return k == before_.end() ? nullptr : k->second.get(); });
  if (s.ok) {
    for (auto& [id, e] : s.moved) set(id, e);
    return true;
  }
  for (Id id : touched) if (auto w = before_.find(id); w != before_.end() && w->second && get(id)) {
    bool ruled = false;
    for (auto& c : keep) for (auto& r : c.at) ruled |= r.id == id;
    if (ruled) set(id, *w->second);
  }
  notice = "The constraints do not allow that, so it stays as it was.";
  return false;
}

// ---- how a size is shown --------------------------------------------------------------------------------------------------
std::string sizeText(const Constraint& c, const Tables& t) {
  const std::string v = c.kind == "Angle" ? formatLength(c.value, 2, 2) + "\xC2\xB0" : formatLength(c.value, t.lunits, std::min(t.luprec, 3));
  return c.name + " = " + v;
}
std::vector<Entity> sizeShape(const Constraint& c, const MemDb& db, double h) {
  const Entity* a = c.at.empty() ? nullptr : db.get(c.at[0].id);
  const Entity* b = c.at.size() > 1 ? db.get(c.at[1].id) : nullptr;
  if (!a) return {};
  Entity e;
  e.type = EType::Dimension;
  e.text = sizeText(c, db.tables());
  if (c.kind == "Radius" || c.kind == "Diameter") {
    e.dim = c.kind;
    P2 u = (c.where - a->p()).unit();
    if (u.len() == 0) u = {1, 0};
    e.v = {{a->p()}, {a->p() + u * a->radius}, {c.where}};
  } else if (!b) return {};
  else if (c.kind == "Angle") {
    auto u = sideAt(*a, c.at[0].part), v = sideAt(*b, c.at[1].part);
    if (!u || !v) return {};
    const P2 d1 = u->second - u->first, d2 = v->second - v->first;
    const double x = d1.cross(d2);
    if (std::fabs(x) < 1e-12) return {};
    const P2 o = u->first + d1 * ((v->first - u->first).cross(d2) / x);
    // The two arms on the sides the angle was asked for.
    const P2 p = c.extra.size() > 2 && c.extra[2] < 0 ? u->first : u->second, q = c.extra.size() > 3 && c.extra[3] < 0 ? v->first : v->second;
    e.dim = "Angular";
    e.v = {{o}, {dist(p, o) > 1e-9 ? p : u->second}, {dist(q, o) > 1e-9 ? q : v->second}, {c.where}};
    faceLegs(e);
  } else {
    auto p = placeOf(*a, c.at[0].part), q = placeOf(*b, c.at[1].part);
    if (!p || !q) {
      auto s = q ? sideAt(*a, c.at[0].part) : p ? sideAt(*b, c.at[1].part) : std::nullopt;
      if (!s) return {};
      const P2 at = p ? *p : *q, u = (s->second - s->first).unit(), foot = s->first + u * u.dot(at - s->first);
      p = at, q = foot;
    }
    e.dim = c.kind == "Aligned" ? "Aligned" : "Linear";
    e.rotation = c.kind == "VerticalDistance" ? kPi / 2 : 0;
    e.v = {{*p}, {*q}, {c.where}};
  }
  Tables t;                                                // plain settings at the size asked for
  t.dimStyles[0].text = t.dimStyles[0].arrow = h;
  t.dimStyles[0].gap = t.dimStyles[0].extOffset = h / 4;
  t.dimStyles[0].extBeyond = h / 2;
  return drawDimension(e, t);
}

}  // namespace ak::draft
