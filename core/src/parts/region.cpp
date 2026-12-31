#include <akriti/parts/region.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>

namespace ak::parts {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kEps = 1e-7;

P2 operator-(const P2& a, const P2& b) { return {a.x - b.x, a.y - b.y}; }
double cross(const P2& a, const P2& b) { return a.x * b.y - a.y * b.x; }
double cross(const P2& o, const P2& a, const P2& b) { return cross(a - o, b - o); }
double dot(const P2& a, const P2& b) { return a.x * b.x + a.y * b.y; }

struct Box {
  double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
  void add(const P2& p) { x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y); }
  bool touches(const Box& o, double t = 1e-6) const { return x0 <= o.x1 + t && o.x0 <= x1 + t && y0 <= o.y1 + t && o.y0 <= y1 + t; }
};
Box boxOf(const Loop& l) {
  Box b;
  for (auto& p : l) b.add(p);
  return b;
}

// Where the segments a-b and c-d meet, as places along a-b in (0, 1). Both ends of an
// overlap are reported when they run along one another.
void meet(const P2& a, const P2& b, const P2& c, const P2& d, std::vector<double>& ta) {
  const P2 r = b - a, s = d - c;
  const double den = cross(r, s), len2 = dot(r, r);
  if (len2 < kEps * kEps) return;
  if (std::fabs(den) > 1e-9 * std::sqrt(len2 * dot(s, s))) {
    const double t = cross(c - a, s) / den, u = cross(c - a, r) / den;
    if (t > kEps && t < 1 - kEps && u > -kEps && u < 1 + kEps) ta.push_back(t);
    return;
  }
  if (std::fabs(cross(c - a, r)) / std::sqrt(len2) > 1e-6) return;  // parallel, apart
  for (const P2& p : {c, d}) {
    const double t = dot(p - a, r) / len2;
    if (t > kEps && t < 1 - kEps) ta.push_back(t);
  }
}

bool onBoundary(const Loop& l, const P2& p) {
  for (std::size_t i = 0; i < l.size(); ++i) {
    const P2 a = l[i], b = l[(i + 1) % l.size()], r = b - a;
    const double len = std::sqrt(dot(r, r));
    if (len < kEps) continue;
    const double t = dot(p - a, r) / (len * len);
    if (t >= -1e-9 && t <= 1 + 1e-9 && std::fabs(cross(a, b, p)) / len < 1e-6) return true;
  }
  return false;
}
}  // namespace

double area(const Loop& l) {
  double s = 0;
  for (std::size_t i = 0; i < l.size(); ++i) s += cross(l[i], l[(i + 1) % l.size()]);
  return s / 2;
}

bool inside(const Loop& l, const P2& p) {
  bool in = false;
  for (std::size_t i = 0, j = l.size() - 1; i < l.size(); j = i++) {
    if ((l[i].y > p.y) != (l[j].y > p.y) && p.x < (l[j].x - l[i].x) * (p.y - l[i].y) / (l[j].y - l[i].y) + l[i].x) in = !in;
  }
  return in;
}

Loop circle(P2 c, double r, int sides) {
  Loop l;
  for (int i = 0; i < sides; ++i) {
    const double a = 2 * kPi * (i + 0.5) / sides;
    l.push_back({c.x + r * std::cos(a), c.y + r * std::sin(a)});
  }
  return l;
}

Loop slot(P2 c, double r, double length, double angle, int sides) {
  Loop l;
  const P2 d{std::cos(angle) * length / 2, std::sin(angle) * length / 2};
  const int half = std::max(sides / 2, 4);
  for (int end : {1, -1}) {
    const double start = angle + (end > 0 ? -kPi / 2 : kPi / 2);
    for (int i = 0; i <= half; ++i) {
      const double a = start + kPi * i / half;
      l.push_back({c.x + end * d.x + r * std::cos(a), c.y + end * d.y + r * std::sin(a)});
    }
  }
  return l;
}

Loop clipHalfPlane(const Loop& l, double a, double b, double c) {
  Loop out;
  const std::size_t n = l.size();
  auto f = [&](const P2& p) { return a * p.x + b * p.y - c; };
  for (std::size_t i = 0; i < n; ++i) {
    const P2 p = l[i], q = l[(i + 1) % n];
    const double fp = f(p), fq = f(q);
    if (fp <= 1e-9) out.push_back(p);
    if ((fp < -1e-9 && fq > 1e-9) || (fp > 1e-9 && fq < -1e-9)) {
      const double t = fp / (fp - fq);
      out.push_back({p.x + t * (q.x - p.x), p.y + t * (q.y - p.y)});
    }
  }
  return out.size() >= 3 ? out : Loop{};
}

namespace {
// The general boolean: cut every edge where it meets another, keep the pieces with the
// result on one side only, and walk them back into loops.
std::vector<Loop> boundaryLoops(const Loop& subject, const std::vector<Loop>& away) {
  struct E {
    P2 a, b;
  };
  std::vector<const Loop*> all{&subject};
  for (auto& l : away) all.push_back(&l);
  std::vector<E> edges;
  for (const Loop* l : all)
    for (std::size_t i = 0; i < l->size(); ++i) edges.push_back({(*l)[i], (*l)[(i + 1) % l->size()]});

  auto in = [&](const P2& p) {
    if (!inside(subject, p)) return false;
    for (auto& l : away)
      if (inside(l, p)) return false;
    return true;
  };

  // Points are snapped to a 0.0001 mm grid so that pieces from different edges join up.
  auto key = [](const P2& p) { return std::pair<long long, long long>{std::llround(p.x * 1e4), std::llround(p.y * 1e4)}; };
  std::map<std::pair<long long, long long>, int> index;
  std::vector<P2> pts;
  auto id = [&](const P2& p) {
    const auto k = key(p);
    for (long long dx = -1; dx <= 1; ++dx)
      for (long long dy = -1; dy <= 1; ++dy) {
        auto it = index.find({k.first + dx, k.second + dy});
        if (it != index.end()) return it->second;
      }
    index[k] = int(pts.size());
    pts.push_back(p);
    return int(pts.size()) - 1;
  };

  std::map<std::pair<int, int>, bool> kept;  // directed, the result on its left
  std::vector<double> t;
  for (std::size_t i = 0; i < edges.size(); ++i) {
    t = {0, 1};
    for (std::size_t j = 0; j < edges.size(); ++j)
      if (i != j) meet(edges[i].a, edges[i].b, edges[j].a, edges[j].b, t);
    std::sort(t.begin(), t.end());
    const P2 a = edges[i].a, r = edges[i].b - edges[i].a;
    for (std::size_t k = 0; k + 1 < t.size(); ++k) {
      if (t[k + 1] - t[k] < 1e-9) continue;
      const P2 p{a.x + r.x * t[k], a.y + r.y * t[k]}, q{a.x + r.x * t[k + 1], a.y + r.y * t[k + 1]};
      const int ip = id(p), iq = id(q);
      if (ip == iq) continue;
      const P2 d = q - p;
      const double len = std::sqrt(dot(d, d));
      const P2 n{-d.y / len * 2e-5, d.x / len * 2e-5};
      const P2 m{(p.x + q.x) / 2, (p.y + q.y) / 2};
      const bool left = in({m.x + n.x, m.y + n.y}), right = in({m.x - n.x, m.y - n.y});
      if (left == right) continue;
      if (left) kept[{ip, iq}] = true;
      else kept[{iq, ip}] = true;
    }
  }

  std::map<int, std::vector<int>> next;
  for (auto& [e, _] : kept) next[e.first].push_back(e.second);
  std::vector<Loop> loops;
  while (!next.empty()) {
    const int start = next.begin()->first;
    std::vector<int> walk{start};
    int at = start;
    int from = -1;
    for (std::size_t guard = 0; guard < kept.size() + 2; ++guard) {
      auto it = next.find(at);
      if (it == next.end() || it->second.empty()) break;
      // Where two loops touch at a point, turn as far left as possible.
      std::size_t pick = 0;
      if (from >= 0 && it->second.size() > 1) {
        const P2 back = pts[from] - pts[at];
        double best = 1e9;
        for (std::size_t c = 0; c < it->second.size(); ++c) {
          const P2 out = pts[it->second[c]] - pts[at];
          double turn = std::atan2(cross(out, back), dot(out, back));  // clockwise angle from out to back
          if (turn <= 1e-12) turn += 2 * kPi;
          if (turn < best) best = turn, pick = c;
        }
      }
      const int to = it->second[pick];
      it->second.erase(it->second.begin() + long(pick));
      if (it->second.empty()) next.erase(it);
      from = at, at = to;
      if (at == start) break;
      walk.push_back(at);
    }
    if (at != start || walk.size() < 3) continue;
    Loop l;
    for (int i : walk) l.push_back(pts[i]);
    // Drop points in the middle of a straight run.
    for (std::size_t i = 0; i < l.size() && l.size() > 3;) {
      const P2 a = l[(i + l.size() - 1) % l.size()], b = l[i], c = l[(i + 1) % l.size()];
      const P2 u = b - a, v = c - b;
      if (std::fabs(cross(u, v)) < 1e-7 * std::sqrt(dot(u, u) * dot(v, v)) && dot(u, v) > 0) l.erase(l.begin() + long(i));
      else ++i;
    }
    if (std::fabs(area(l)) > 1e-4) loops.push_back(std::move(l));
  }
  return loops;
}
}  // namespace

std::vector<Piece> subtract(const Loop& subjectIn, const std::vector<Loop>& cutters, const std::vector<Loop>& holes) {
  std::vector<Piece> pieces;
  if (subjectIn.size() < 3 || std::fabs(area(subjectIn)) < 1e-6) return pieces;
  Loop subject = subjectIn;
  if (area(subject) < 0) std::reverse(subject.begin(), subject.end());
  const Box sb = boxOf(subject);

  // Holes clear of every edge are kept aside; the rest join the boolean.
  std::vector<Box> cutterBoxes, holeBoxes;
  for (auto& c : cutters) cutterBoxes.push_back(boxOf(c));
  for (auto& h : holes) holeBoxes.push_back(boxOf(h));
  std::vector<Loop> away;
  std::vector<std::size_t> free;
  for (std::size_t i = 0; i < cutters.size(); ++i)
    if (cutters[i].size() >= 3 && cutterBoxes[i].touches(sb)) away.push_back(cutters[i]);
  for (std::size_t i = 0; i < holes.size(); ++i) {
    const Box& hb = holeBoxes[i];
    if (!hb.touches(sb)) continue;
    bool clear = true;
    for (std::size_t j = 0; j < holes.size() && clear; ++j)
      if (j != i && hb.touches(holeBoxes[j], 0.01)) clear = false;
    for (std::size_t j = 0; j < cutters.size() && clear; ++j)
      if (hb.touches(cutterBoxes[j], 0.01)) clear = false;
    for (std::size_t k = 0; k < subject.size() && clear; ++k) {
      Box eb;
      eb.add(subject[k]), eb.add(subject[(k + 1) % subject.size()]);
      if (!hb.touches(eb, 0.01)) continue;
      // Its box touches an edge's box: clear only if no point of the hole is near or past the edge.
      for (auto& p : holes[i])
        if (!inside(subject, p) || onBoundary({subject[k], subject[(k + 1) % subject.size()]}, p)) clear = false;
      std::vector<double> t;
      for (std::size_t m = 0; m < holes[i].size(); ++m) meet(holes[i][m], holes[i][(m + 1) % holes[i].size()], subject[k], subject[(k + 1) % subject.size()], t);
      if (!t.empty()) clear = false;
    }
    if (clear) {
      if (inside(subject, holes[i][0])) free.push_back(i);
    } else {
      away.push_back(holes[i]);
    }
  }

  if (away.empty()) {
    pieces.push_back({subject, {}, {}});
  } else {
    auto loops = boundaryLoops(subject, away);
    std::vector<Loop> inner;
    for (auto& l : loops) {
      if (area(l) > 0) pieces.push_back({std::move(l), {}, {}});
      else inner.push_back(std::move(l));
    }
    for (auto& h : inner) {
      Piece* best = nullptr;
      const P2 mid{(h[0].x + h[1].x) / 2, (h[0].y + h[1].y) / 2};
      for (auto& p : pieces)
        if (inside(p.outer, mid) && (!best || area(p.outer) < area(best->outer))) best = &p;
      if (best) best->holes.push_back(std::move(h)), best->round.push_back(0);
    }
  }
  for (std::size_t i : free) {
    for (auto& p : pieces)
      if (inside(p.outer, holes[i][0])) {
        Loop h = holes[i];
        if (area(h) > 0) std::reverse(h.begin(), h.end());
        p.holes.push_back(std::move(h));
        p.round.push_back(1);
        break;
      }
  }
  return pieces;
}

// ---- triangles ---------------------------------------------------------------------------------
// The holes are joined to the outline by bridges, then ears are cut off a ring of corners.
namespace {
struct Node {
  int i;          // the point
  P2 p;
  Node *prev = nullptr, *next = nullptr;
};

struct Ring {
  std::vector<std::unique_ptr<Node>> all;
  Node* make(int i, const P2& p) {
    all.push_back(std::make_unique<Node>(Node{i, p}));
    return all.back().get();
  }
  Node* insert(int i, const P2& p, Node* last) {
    Node* n = make(i, p);
    if (!last) {
      n->prev = n->next = n;
    } else {
      n->next = last->next, n->prev = last;
      last->next->prev = n, last->next = n;
    }
    return n;
  }
  static void remove(Node* n) { n->next->prev = n->prev, n->prev->next = n->next; }
};

// Twice the area of p, q, r; negative when they turn left (anticlockwise).
double turn(const P2& p, const P2& q, const P2& r) { return (q.y - p.y) * (r.x - q.x) - (q.x - p.x) * (r.y - q.y); }
bool same(const P2& a, const P2& b) { return std::fabs(a.x - b.x) < 1e-9 && std::fabs(a.y - b.y) < 1e-9; }
bool inTri(const P2& a, const P2& b, const P2& c, const P2& p) {
  return (c.x - p.x) * (a.y - p.y) - (a.x - p.x) * (c.y - p.y) >= -1e-9 && (a.x - p.x) * (b.y - p.y) - (b.x - p.x) * (a.y - p.y) >= -1e-9 &&
         (b.x - p.x) * (c.y - p.y) - (c.x - p.x) * (b.y - p.y) >= -1e-9;
}
bool locallyInside(const Node* a, const Node* b) {
  return turn(a->prev->p, a->p, a->next->p) < 0 ? turn(a->p, b->p, a->next->p) >= 0 && turn(a->p, a->prev->p, b->p) >= 0
                                                : turn(a->p, b->p, a->prev->p) < 0 || turn(a->p, a->next->p, b->p) < 0;
}

// Drops corners that are doubled or lie on a straight run.
Node* filtered(Node* start, Node* end = nullptr) {
  if (!end) end = start;
  Node* n = start;
  bool again;
  do {
    again = false;
    if (same(n->p, n->next->p) || std::fabs(turn(n->prev->p, n->p, n->next->p)) < 1e-9) {
      Ring::remove(n);
      n = end = n->prev;
      if (n == n->next) break;
      again = true;
    } else {
      n = n->next;
    }
  } while (again || n != end);
  return end;
}

// A corner of the outline that the leftmost point of a hole can see.
Node* bridgeFor(Node* hole, Node* outer) {
  Node* p = outer;
  const double hx = hole->p.x, hy = hole->p.y;
  double qx = -1e300;
  Node* m = nullptr;
  do {
    if (hy <= p->p.y && hy >= p->next->p.y && p->next->p.y != p->p.y) {
      const double x = p->p.x + (hy - p->p.y) * (p->next->p.x - p->p.x) / (p->next->p.y - p->p.y);
      if (x <= hx + 1e-9 && x > qx) {
        qx = x;
        m = p->p.x < p->next->p.x ? p : p->next;
        if (std::fabs(x - hx) < 1e-9) return m;
      }
    }
    p = p->next;
  } while (p != outer);
  if (!m) return nullptr;
  // Among the corners inside the triangle of the hole point, the meeting point and that end,
  // take the one at the smallest angle to the ray.
  const Node* stop = m;
  const P2 mp = m->p;
  double best = 1e300;
  p = m;
  do {
    if (hx >= p->p.x && p->p.x >= mp.x && hx != p->p.x &&
        inTri({hy < mp.y ? hx : qx, hy}, mp, {hy < mp.y ? qx : hx, hy}, p->p)) {
      const double slope = std::fabs(hy - p->p.y) / (hx - p->p.x);
      if (locallyInside(p, hole) && (slope < best || (slope == best && p->p.x > m->p.x))) m = p, best = slope;
    }
    p = p->next;
  } while (p != stop);
  return m;
}

void cutEars(Node* ear, std::vector<std::array<int, 3>>& out, int pass) {
  if (!ear) return;
  Node* stop = ear;
  while (ear->prev != ear->next) {
    Node *a = ear->prev, *b = ear, *c = ear->next;
    bool isEar = turn(a->p, b->p, c->p) < -1e-9;
    if (isEar) {
      for (Node* p = c->next; p != a; p = p->next) {
        if (same(p->p, a->p) || same(p->p, b->p) || same(p->p, c->p)) continue;
        if (inTri(a->p, b->p, c->p, p->p) && turn(p->prev->p, p->p, p->next->p) >= -1e-9) {
          isEar = false;
          break;
        }
      }
    }
    if (isEar) {
      out.push_back({a->i, b->i, c->i});
      Ring::remove(ear);
      ear = c->next;
      stop = c->next;
      continue;
    }
    ear = c;
    if (ear == stop) {
      if (pass == 0) return cutEars(filtered(ear), out, 1);
      // Stuck on touching corners: take any corner that turns the right way.
      Node* p = ear;
      do {
        if (turn(p->prev->p, p->p, p->next->p) < 0) {
          out.push_back({p->prev->i, p->i, p->next->i});
          Ring::remove(p);
          return cutEars(filtered(p->next), out, pass);
        }
        p = p->next;
      } while (p != ear);
      return;
    }
  }
}
}  // namespace

Triangles triangulate(const Piece& piece) {
  Triangles out;
  Ring ring;
  auto add = [&](const Loop& l, bool anticlockwise) {
    std::vector<int> ids;
    for (auto& p : l) ids.push_back(int(out.points.size())), out.points.push_back(p);
    out.loops.push_back(ids);
    std::vector<int> order = ids;
    if ((area(l) > 0) != anticlockwise) std::reverse(order.begin(), order.end());
    Node* last = nullptr;
    for (int i : order) last = ring.insert(i, out.points[std::size_t(i)], last);
    return last;
  };
  if (piece.outer.size() < 3) return out;
  Node* outer = add(piece.outer, true);
  std::vector<Node*> holes;
  for (auto& h : piece.holes) {
    Node* n = add(h, false);
    if (!n) continue;
    Node* left = n;
    for (Node* p = n->next; p != n; p = p->next)
      if (p->p.x < left->p.x || (p->p.x == left->p.x && p->p.y < left->p.y)) left = p;
    holes.push_back(left);
  }
  std::sort(holes.begin(), holes.end(), [](Node* a, Node* b) { return a->p.x < b->p.x; });
  for (Node* h : holes) {
    Node* at = bridgeFor(h, outer);
    if (!at) continue;
    // Two new corners make the way there and back.
    Node* b = ring.make(h->i, h->p);
    Node* a2 = ring.make(at->i, at->p);
    Node *an = at->next, *hp = h->prev;
    at->next = h, h->prev = at;
    a2->next = an, an->prev = a2;
    b->next = a2, a2->prev = b;
    hp->next = b, b->prev = hp;
    outer = at;
  }
  cutEars(filtered(outer), out.tris, 0);
  return out;
}

}  // namespace ak::parts
