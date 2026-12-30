// A stroke that keeps clear of the polygroups it does not work on (contact.hpp).
#include "session_impl.hpp"

#include <mutex>
#include <tuple>

namespace ak::sculpt {
namespace session {

constexpr float kHold = 0.7f;   // friction on what stands still
constexpr float kPullHold = 3;  // and for what is pulled as one: it closes round it rather than climbing it

StillTree::StillTree(std::vector<StillFace> list) : faces(std::move(list)) {
  nodes_.reserve(faces.size() / 2 + 2);
  nodes_.emplace_back();
  struct Run {
    int node, a, b;
  };
  std::vector<Run> todo{{0, 0, int(faces.size())}};
  auto centre = [](const StillFace& f, int ax) { return f.a[ax] + f.b[ax] + f.c[ax]; };
  while (!todo.empty()) {
    const Run r = todo.back();
    todo.pop_back();
    Box3 box, mid;
    for (int i = r.a; i < r.b; ++i) {
      const StillFace& f = faces[std::size_t(i)];
      box.add(f.a), box.add(f.b), box.add(f.c);
      mid.add(V3{centre(f, 0), centre(f, 1), centre(f, 2)});
    }
    nodes_[std::size_t(r.node)].box = box;
    if (r.node == 0) box_ = box;
    if (r.b - r.a <= 4) {
      nodes_[std::size_t(r.node)].first = r.a, nodes_[std::size_t(r.node)].count = r.b - r.a;
      continue;
    }
    const V3 z = mid.size();
    const int ax = z.x >= z.y && z.x >= z.z ? 0 : z.y >= z.z ? 1 : 2, half = (r.a + r.b) / 2;
    std::nth_element(faces.begin() + r.a, faces.begin() + half, faces.begin() + r.b,
                     [&](const StillFace& x, const StillFace& y) { return centre(x, ax) < centre(y, ax); });
    const int first = int(nodes_.size());
    nodes_[std::size_t(r.node)].first = first;
    nodes_.emplace_back(), nodes_.emplace_back();
    todo.push_back({first, r.a, half}), todo.push_back({first + 1, half, r.b});
  }
}

namespace {
// Where the box is entered, as a part of the way d; false when it is missed before `most`.
bool enters(const Box3& b, const V3& p, const V3& inv, float most) {
  float t0 = 0, t1 = most;
  for (int a = 0; a < 3; ++a) {
    float x = (b.lo[a] - p[a]) * inv[a], y = (b.hi[a] - p[a]) * inv[a];
    if (x > y) std::swap(x, y);
    t0 = std::fmax(t0, x - std::abs(x) * 1e-5f), t1 = std::fmin(t1, y + std::abs(y) * 1e-5f);
  }
  return t0 <= t1;
}
V3 inverse(const V3& d) {
  auto one = [](float x) { return 1 / (std::abs(x) > 1e-30f ? x : 1e-30f); };
  return {one(d.x), one(d.y), one(d.z)};
}
// The way d from p through the triangle, its rim counted in.
bool through(const V3& p, const V3& d, const StillFace& f, float& t) {
  const V3 e1 = f.b - f.a, e2 = f.c - f.a, q = d.cross(e2);
  const float det = e1.dot(q);
  if (det == 0) return false;
  const V3 s = p - f.a;
  const float u = s.dot(q) / det;
  if (u < -1e-5f || u > 1 + 1e-5f) return false;
  const V3 r = s.cross(e1);
  const float v = d.dot(r) / det;
  if (v < -1e-5f || u + v > 1 + 1e-5f) return false;
  t = e2.dot(r) / det;
  return true;
}
}  // namespace

bool StillTree::crossed(const V3& p, const V3& d, float& t, int& face) const {
  const V3 inv = inverse(d);
  bool any = false;
  int todo[64], n = 0;
  todo[n++] = 0;
  while (n) {
    const Node& k = nodes_[std::size_t(todo[--n])];
    if (!enters(k.box, p, inv, t)) continue;
    if (!k.count) {
      todo[n++] = k.first, todo[n++] = k.first + 1;
      continue;
    }
    for (int i = k.first; i < k.first + k.count; ++i)
      if (float at = 0; through(p, d, faces[std::size_t(i)], at) && at >= 0 && at < t) {
        const StillFace& f = faces[std::size_t(i)];
        if (at < 1e-5f && (f.b - f.a).cross(f.c - f.a).dot(d) > 0) continue;  // on it already, and leaving
        t = at, face = i, any = true;
      }
  }
  return any;
}

int StillTree::outOf(const V3& p, const V3& d, const std::function<bool(int)>& takes) const {
  const V3 inv = inverse(d);
  int todo[64], n = 0, sum = 0;
  todo[n++] = 0;
  while (n) {
    const Node& k = nodes_[std::size_t(todo[--n])];
    if (!enters(k.box, p, inv, 1e30f)) continue;
    if (!k.count) {
      todo[n++] = k.first, todo[n++] = k.first + 1;
      continue;
    }
    for (int i = k.first; i < k.first + k.count; ++i) {
      const StillFace& f = faces[std::size_t(i)];
      if (float at = 0; takes(f.t[0]) && through(p, d, f, at) && at > 0) sum += (f.b - f.a).cross(f.c - f.a).dot(d) > 0 ? 1 : -1;
    }
  }
  return sum;
}

bool StillTree::any(const Box3& b) const {
  int todo[64], n = 0;
  todo[n++] = 0;
  while (n) {
    const Node& k = nodes_[std::size_t(todo[--n])];
    if (!meet(k.box, b)) continue;
    if (k.count) return true;
    todo[n++] = k.first, todo[n++] = k.first + 1;
  }
  return false;
}

bool StillTree::nearest(const V3& p, float& d2, V3& at, int& face) const {
  bool any = false;
  int todo[64], n = 0;
  todo[n++] = 0;
  while (n) {
    const Node& k = nodes_[std::size_t(todo[--n])];
    if (k.box.distance2(p) >= d2) continue;
    if (!k.count) {
      const bool first = nodes_[std::size_t(k.first)].box.distance2(p) <= nodes_[std::size_t(k.first + 1)].box.distance2(p);
      todo[n++] = k.first + (first ? 1 : 0), todo[n++] = k.first + (first ? 0 : 1);
      continue;
    }
    for (int i = k.first; i < k.first + k.count; ++i) {
      float u, v, w;
      const StillFace& f = faces[std::size_t(i)];
      const V3 q = nearestOnTriangle(p, f.a, f.b, f.c, u, v, w);
      if (const float d = (q - p).length2(); d < d2) d2 = d, at = q, face = i, any = true;
    }
  }
  return any;
}

namespace {
// Does the side p q go through the triangle, properly?
bool pierces(const V3& p, const V3& q, const V3 b[3]) {
  const V3 n = (b[1] - b[0]).cross(b[2] - b[0]);
  const float dp = n.dot(p - b[0]), dq = n.dot(q - b[0]);
  if ((dp > 0) == (dq > 0) || dp == 0 || dq == 0) return false;
  const V3 at = p + (q - p) * (dp / (dp - dq));
  for (int k = 0; k < 3; ++k)
    if (n.dot((b[(k + 1) % 3] - b[k]).cross(at - b[k])) <= 0) return false;
  return true;
}
}  // namespace

bool cutsThrough(const V3 a[3], const V3 b[3]) {
  for (int k = 0; k < 3; ++k)
    if (pierces(a[k], a[(k + 1) % 3], b) || pierces(b[k], b[(k + 1) % 3], a)) return true;
  return false;
}

}  // namespace session

// ---- the loose parts -----------------------------------------------------------------------------

// Which loose part each point is in, kept until faces are joined or parted.
void Session::Impl::findPieces() {
  if (piecesAt == joins && pieceOf.size() == tp.v.size()) return;
  piecesAt = joins;
  pieceOf.resize(tp.v.size());
  std::iota(pieceOf.begin(), pieceOf.end(), 0);
  auto root = [&](int a) {
    while (pieceOf[std::size_t(a)] != a) a = pieceOf[std::size_t(a)] = pieceOf[std::size_t(pieceOf[std::size_t(a)])];
    return a;
  };
  for (const Tri& t : tp.t) {
    if (t[0] < 0) continue;
    for (int k = 1; k < 3; ++k) {
      const int a = root(t[0]), b = root(t[k]);
      if (a != b) pieceOf[std::size_t(std::max(a, b))] = std::min(a, b);
    }
  }
  int count = 0;
  for (std::size_t p = 0; p < pieceOf.size(); ++p) pieceOf[p] = pieceOf[p] == int(p) ? count++ : pieceOf[std::size_t(pieceOf[p])];
  pieceCount = count;
}

bool Session::Impl::still(int f) const {
  return tp.alive(f) && !hidden[std::size_t(f)] &&
         std::find(groupsTaken.begin(), groupsTaken.end(), tp.group[std::size_t(f)]) == groupsTaken.end();
}

// As a stroke begins and it is known which polygroups it works on.
void Session::Impl::startContact() {
  contact.trees.clear();
  contact.trees.resize(leaves.size());
  contact.looked.assign(leaves.size(), 0);
  contact.any = false;
  // Which loose parts are closed as far as they stand still: only those have an inside. Each side of a
  // face counts one way and the other face on it the other way, so that a closed part comes to nothing.
  findPieces();
  std::vector<std::uint64_t> sum;
  std::vector<std::uint8_t> has;
  std::vector<Box3> boxes;
  std::mutex lock;
  parallelFor(tp.t.size(), 200000, [&](std::size_t a, std::size_t b) {
    std::vector<std::uint64_t> mine(std::size_t(pieceCount), 0);
    std::vector<std::uint8_t> seen(std::size_t(pieceCount), 0);
    std::vector<Box3> box{std::size_t(pieceCount)};
    auto side = [](int p, int q) {
      std::uint64_t k = edgeKey(p, q);
      k ^= k >> 33, k *= 0xff51afd7ed558ccdull, k ^= k >> 33, k *= 0xc4ceb9fe1a85ec53ull, k ^= k >> 33;
      return p < q ? k : 0 - k;
    };
    for (std::size_t f = a; f < b; ++f) {
      if (!still(int(f))) continue;
      const Tri& t = tp.t[f];
      const std::size_t piece = std::size_t(pieceOf[std::size_t(t[0])]);
      mine[piece] += side(t[0], t[1]) + side(t[1], t[2]) + side(t[2], t[0]), seen[piece] = 1;
      for (int p : t) box[piece].add(tp.v[std::size_t(p)]);
    }
    std::lock_guard hold(lock);
    if (sum.empty()) sum = std::move(mine), has = std::move(seen), boxes = std::move(box);
    else
      for (std::size_t i = 0; i < mine.size(); ++i) sum[i] += mine[i], has[i] |= seen[i], boxes[i].add(box[i]);
  });
  contact.closed.assign(std::size_t(pieceCount), 0);
  contact.closedOnes.clear();
  contact.inBox = std::move(boxes);
  for (std::size_t i = 0; i < has.size(); ++i) {
    contact.any = contact.any || has[i];
    contact.closed[i] = has[i] && sum[i] == 0;
    if (contact.closed[i]) contact.closedOnes.push_back(int(i));
  }
  if (!contact.any && barriers.empty()) return;
  if (contact.begun.size() < n.size()) contact.begun.resize(n.size(), 0);
  // The gap: as asked, or a part of the size of the faces that move.
  contact.gap = brush.gap;
  if (!(contact.gap > 0)) {
    double length = 0;
    std::size_t count = 0;
    const std::size_t step = std::max<std::size_t>(1, tp.t.size() / 40000);
    for (std::size_t f = 0; f < tp.t.size(); f += step) {
      if (!tp.alive(int(f)) || hidden[f] || still(int(f))) continue;
      length += double((tp.v[std::size_t(tp.t[f][0])] - tp.v[std::size_t(tp.t[f][1])]).length()), ++count;
    }
    contact.gap = count ? float(length / double(count)) * 0.2f : brush.radius * 0.01f;
  }
}

// Is something still within `reach` of p?
bool Session::Impl::besideStill(const V3& p, float reach) {
  Box3 b;
  b.add(p - V3{reach, reach, reach}), b.add(p + V3{reach, reach, reach});
  if (!readyStill(b)) return false;
  float d2 = reach * reach;
  V3 at;
  int face = -1;
  for (const StillTree* s : contact.near)
    if (s->nearest(p, d2, at, face)) return true;
  return false;
}

// The still faces near `box` made ready, and listed as those by the stamp when `near`.
bool Session::Impl::readyStill(const Box3& box, bool near) {
  std::vector<int> want;
  bool any = false;
  for (std::size_t i = 0; i < contact.trees.size() && i < leaves.size(); ++i) {
    if (contact.looked[i]) {
      any = any || (contact.trees[i] && StillTree::meet(contact.trees[i]->box(), box));
      continue;
    }
    if (leaves[i].faces.empty() || !StillTree::meet(leaves[i].box, box)) continue;
    want.push_back(int(i));
  }
  parallelFor(want.size(), 4, [&](std::size_t a, std::size_t b) {
    for (std::size_t k = a; k < b; ++k) {
      const std::size_t i = std::size_t(want[k]);
      std::vector<StillFace> list;
      for (int f : leaves[i].faces) {
        if (!still(f)) continue;
        const Tri& t = tp.t[std::size_t(f)];
        list.push_back({tp.v[std::size_t(t[0])], tp.v[std::size_t(t[1])], tp.v[std::size_t(t[2])], t});
      }
      if (!list.empty()) contact.trees[i] = std::make_unique<StillTree>(std::move(list));
      contact.looked[i] = 1;
    }
  });
  for (int i : want) any = any || (contact.trees[std::size_t(i)] && StillTree::meet(contact.trees[std::size_t(i)]->box(), box));
  if (!near) return any;
  contact.near.clear();
  if (any)
    for (auto& t : contact.trees)
      if (t && StillTree::meet(t->box(), box)) contact.near.push_back(t.get());
  return any;
}

// Inside a closed part that stands still? What was there as the stroke began is let move freely, so
// that it can be brought out.
bool Session::Impl::insideStill(int p, const V3& q) const {
  const V3 way{0.5773f, 0.5211f, 0.6284f};
  const int own = pieceOf[std::size_t(p)];
  if (!std::any_of(contact.closedOnes.begin(), contact.closedOnes.end(), [&](int i) { return i != own && contact.inBox[std::size_t(i)].distance2(q) == 0; })) return false;
  int sum = 0;
  auto takes = [&](int point) {
    const std::size_t i = std::size_t(point) < pieceOf.size() ? std::size_t(pieceOf[std::size_t(point)]) : std::size_t(own);
    return int(i) != own && contact.closed[i];
  };
  for (auto& t : contact.trees)
    if (t && t->box().hi.x >= q.x && t->box().hi.y >= q.y && t->box().hi.z >= q.z) sum += t->outOf(q, way, takes);
  return sum > 0;
}

// From a clear place towards another as far as the still faces let it: up to them, then on along them.
V3 Session::Impl::slide(const V3& from, const V3& to) const {
  const float gap = contact.gap;
  const Brush b_ = brush.brush;
  const float hold = grabbing || b_ == Brush::SnakeHook ? kPullHold : b_ == Brush::Smooth || b_ == Brush::Relax ? 0 : kHold;
  auto first = [&](const V3& p, const V3& d, float& t, V3& normal) {
    const StillTree* in = nullptr;
    int face = -1;
    Box3 b;
    b.add(p), b.add(p + d);
    for (const StillTree* s : contact.near)
      if (StillTree::meet(s->box(), b) && s->crossed(p, d, t, face)) in = s;
    if (!in) return false;
    const StillFace& f = in->faces[std::size_t(face)];
    normal = (f.b - f.a).cross(f.c - f.a).normalized();
    if (normal.dot(d) > 0) normal = -normal;
    return true;
  };
  // The nearest still place within the gap.
  auto close = [&](const V3& p, V3& at) {
    float d2 = gap * gap;
    int face = -1;
    bool any = false;
    for (const StillTree* s : contact.near)
      if (s->box().distance2(p) < d2) any = s->nearest(p, d2, at, face) || any;
    return any ? std::sqrt(d2) : gap;
  };
  V3 near0;
  const float room = std::min(gap, close(from, near0));  // never pushed farther off than it was
  // A step that stops short of what it meets.
  auto step = [&](V3& p, const V3& d, V3& normal) {
    float t = 1;
    if (!first(p, d, t, normal)) {
      p += d;
      return false;
    }
    const float length = d.length(), across = std::max(-normal.dot(d) / std::max(length, 1e-30f), 0.05f);
    p += d * std::max(0.0f, t - room / (across * std::max(length, 1e-30f)));
    return true;
  };
  V3 p = from;
  for (int round = 0; round < 6; ++round) {
    const V3 d = to - p;
    if (d.length2() < 1e-6f * gap * gap) break;
    V3 normal;
    if (!step(p, d, normal)) break;
    // It holds by friction where it is pressed on more than it is drawn along, so that the form closes
    // round what is in its way instead of streaming past it.
    V3 along = to - p;
    const float into = -along.dot(normal);
    along += normal * into;
    const float length = along.length(), slip = length - std::max(into, 0.0f) * hold;
    if (slip < 1e-2f * gap) break;
    along *= slip / length;
    V3 other;
    step(p, along, other);
  }
  // Out to the gap, where there is room for it.
  for (int round = 0; round < 3; ++round) {
    V3 at;
    const float d = close(p, at);
    if (d >= room * 0.999f || d <= 1e-3f * room) break;
    const V3 out = (p - at) * (room / d - 1);
    float t = 1;
    V3 normal;
    if (first(p, out * 1.5f, t, normal)) break;
    p += out;
  }
  // The way here is checked as a straight line, which is how faces judge it.
  return p;
}

// `moved` has the points a stamp moved and `was` where they stood. What would go through the still
// faces is stopped.
void Session::Impl::keepClear() {
  if ((!contact.any && barriers.empty()) || moved.empty()) return;
  const std::size_t count = moved.size();
  Box3 box;
  float far2 = 0;
  for (std::size_t i = 0; i < count; ++i) {
    const V3 p = tp.v[std::size_t(moved[i])];
    box.add(was[i]), box.add(p);
    far2 = std::max(far2, (p - was[i]).length2());
  }
  const float gap = contact.gap;
  box.lo -= V3{gap, gap, gap}, box.hi += V3{gap, gap, gap};
  if (!contact.any || !readyStill(box)) {
    for (std::size_t i = 0; i < count && !barriers.empty(); ++i) tp.v[std::size_t(moved[i])] = apart(was[i], tp.v[std::size_t(moved[i])]);
    return;
  }
  if (contact.begun.size() < n.size()) contact.begun.resize(n.size(), 0);

  // The first time a point moves in this stroke it is asked whether it was inside something already.
  // Asking takes the still faces that way as far as the part it may be in goes.
  Box3 ahead;
  for (std::size_t i = 0; i < count; ++i) {
    if (contact.begun[std::size_t(moved[i])] >> 1 == (stroke & 0x7fffffffu) || std::size_t(moved[i]) >= pieceOf.size()) continue;
    for (int k : contact.closedOnes)
      if (k != pieceOf[std::size_t(moved[i])] && contact.inBox[std::size_t(k)].distance2(was[i]) == 0) ahead.add(was[i]), ahead.add(contact.inBox[std::size_t(k)].hi);
  }
  if (ahead.valid()) readyStill(ahead, false);
  parallelFor(count, 512, [&](std::size_t a, std::size_t b) {
    for (std::size_t i = a; i < b; ++i) {
      auto& begun = contact.begun[std::size_t(moved[i])];
      if (begun >> 1 == (stroke & 0x7fffffffu)) continue;
      const bool in = std::size_t(moved[i]) < pieceOf.size() && insideStill(moved[i], was[i]);
      begun = (stroke & 0x7fffffffu) << 1 | std::uint32_t(in);
    }
  });
  auto free = [&](int p) { return (contact.begun[std::size_t(p)] >> 1 == (stroke & 0x7fffffffu)) && (contact.begun[std::size_t(p)] & 1); };

  // Most points go nowhere near anything: only the faces that might meet something, and their corners,
  // are looked at closer.
  auto anyNear = [&](Box3 b) {
    b.lo -= V3{gap, gap, gap}, b.hi += V3{gap, gap, gap};
    return std::any_of(contact.near.begin(), contact.near.end(), [&](const StillTree* t) { return t->any(b); });
  };
  if (contact.faceMark.size() < tp.t.size()) contact.faceMark.resize(tp.t.size() + tp.t.size() / 8, 0);
  if (contact.place.size() < n.size()) contact.place.resize(n.size(), -1);
  std::vector<int> all, faces;
  ++contact.facePass;
  for (std::size_t i = 0; i < count; ++i) {
    contact.place[std::size_t(moved[i])] = int(i);
    for (int f : tp.fan(moved[i]))
      if (contact.faceMark[std::size_t(f)] != contact.facePass) contact.faceMark[std::size_t(f)] = contact.facePass, all.push_back(f);
  }
  std::vector<std::uint8_t> meets(all.size());
  parallelFor(all.size(), 1024, [&](std::size_t a, std::size_t b) {
    for (std::size_t k = a; k < b; ++k) {
      Box3 fb;
      for (int p : tp.t[std::size_t(all[k])]) {
        fb.add(tp.v[std::size_t(p)]);
        if (const int i = contact.place[std::size_t(p)]; i >= 0) fb.add(was[std::size_t(i)]);
      }
      meets[k] = anyNear(fb);
    }
  });
  std::vector<int> points;                       // of `moved`, those looked at
  std::vector<std::uint8_t> close(count, 0);
  for (std::size_t k = 0; k < all.size(); ++k) {
    if (!meets[k]) continue;
    faces.push_back(all[k]);
    for (int p : tp.t[std::size_t(all[k])])
      if (const int i = contact.place[std::size_t(p)]; i >= 0 && !close[std::size_t(i)]) close[std::size_t(i)] = 1, points.push_back(i);
  }
  contact.goal.resize(count);
  for (std::size_t i = 0; i < count; ++i) {
    V3& p = tp.v[std::size_t(moved[i])];
    if (!barriers.empty() && !close[i]) p = apart(was[i], p);
    contact.goal[i] = p;
    if (close[i]) p = was[i];
  }
  // Far pulls go in steps no longer than a few faces.
  // Pulled points that are held up stay far from where they would go: there it is the pull that counts.
  const float far = grabbing ? std::min(std::sqrt(far2), std::max(pulledBy, gap)) : std::sqrt(far2);
  const int steps = std::clamp(int(std::ceil(far / (gap * 15))), 1, 6);

  std::vector<V3> from(count);
  for (std::size_t i = 0; i < count; ++i) from[i] = was[i];
  std::vector<std::uint8_t> bad(count), was_(count), badFace;
  auto before = [&](int p) {
    const int i = contact.place[std::size_t(p)];
    return i >= 0 ? from[std::size_t(i)] : tp.v[std::size_t(p)];
  };
  // What a face still cuts, or has passed over, raises its corners a little; where that is not enough they
  // go back, half way and then (at once when `whole`) all the way.
  constexpr int kRaise = 6;
  auto sendBack = [&](const std::vector<int>& faces, bool whole) {
    badFace.assign(faces.size(), 1);
    for (int round = 0; round < (whole ? 1000 : 40); ++round) {
      was_ = bad;
      std::fill(bad.begin(), bad.end(), std::uint8_t(0));
      parallelFor(faces.size(), 256, [&](std::size_t a, std::size_t b) {
        for (std::size_t k = a; k < b; ++k) {
          const Tri& t = tp.t[std::size_t(faces[k])];
          V3 now[3], old[3];
          bool skip = false, went = false, again = false;
          Box3 fb;
          for (int c = 0; c < 3; ++c) {
            now[c] = tp.v[std::size_t(t[c])], old[c] = before(t[c]);
            fb.add(now[c]), fb.add(old[c]);
            skip = skip || free(t[c]);
            went = went || !(now[c] == old[c]);
            // After the first round only what a corner was changed of can be different.
            again = again || (contact.place[std::size_t(t[c])] >= 0 && was_[std::size_t(contact.place[std::size_t(t[c])])]);
          }
          if (round && !again) {
            badFace[k] = 0;
            continue;
          }
          badFace[k] = 0;
          if (skip || !went) continue;
          bool hit = false;
          // What lies wholly on one side of the face, before and after, is neither cut nor passed over.
          const V3 n1 = (now[1] - now[0]).cross(now[2] - now[0]).normalized(), n0 = (old[1] - old[0]).cross(old[2] - old[0]).normalized();
          auto sideOf = [](const V3& n, const V3& at, const Box3& b) {
            const V3 half = (b.hi - b.lo) * 0.5f;
            const float d = n.dot(b.centre() - at), r = (std::abs(n.x) * half.x + std::abs(n.y) * half.y + std::abs(n.z) * half.z) * 1.001f;
            return d > r ? 1 : d < -r ? -1 : 0;
          };
          auto aside = [&](const Box3& b) {
            const int s1 = sideOf(n1, now[0], b);
            return s1 && s1 == sideOf(n0, old[0], b);
          };
          for (const StillTree* tree : contact.near) {
            if (hit) break;
            if (!StillTree::meet(tree->box(), fb)) continue;
            tree->touching(fb, [&](const StillFace& o) {
              if (hit || holds(t, o.t[0]) || holds(t, o.t[1]) || holds(t, o.t[2])) return;
              const V3 other[3] = {o.a, o.b, o.c};
              if (cutsThrough(now, other) && !cutsThrough(old, other)) {
                hit = true;
                return;
              }
              for (const V3& w : other)
                if (passed(old, now, w)) {
                  hit = true;
                  return;
                }
            }, aside);
          }
          badFace[k] = hit;
        }
      });
      bool any = false;
      for (std::size_t k = 0; k < faces.size(); ++k) {
        if (!badFace[k]) continue;
        for (int p : tp.t[std::size_t(faces[k])])
          if (const int i = contact.place[std::size_t(p)]; i >= 0 && !(tp.v[std::size_t(p)] == from[std::size_t(i)])) bad[std::size_t(i)] = 1, any = true;
      }
      if (!any) break;
      parallelFor(count, 2048, [&](std::size_t a, std::size_t b) {
      for (std::size_t i = a; i < b; ++i) {
        if (!bad[i]) continue;
        V3& p = tp.v[std::size_t(moved[i])];
        if (whole || round >= kRaise + 2) {
          p = from[i];
        } else if (round >= kRaise) {
          p = slide(from[i], (from[i] + p) * 0.5f);
        } else {  // a little farther off what it lies on is mostly enough, and keeps the surface even
          float d2 = 64 * gap * gap;
          V3 at;
          int face = -1;
          bool any_ = false;
          for (const StillTree* tree : contact.near)
            if (tree->box().distance2(p) < d2) any_ = tree->nearest(p, d2, at, face) || any_;
          const V3 off = p - at;
          if (any_ && d2 > 1e-6f * gap * gap) p = slide(p, p + off * (gap * 0.6f / std::sqrt(d2)));
        }
      }
      });
    }
  };
  for (int s = 0; s < steps; ++s) {
    parallelFor(points.size(), 128, [&](std::size_t a, std::size_t b) {
      for (std::size_t k = a; k < b; ++k) {
        const std::size_t i = std::size_t(points[k]);
        V3& p = tp.v[std::size_t(moved[i])];
        from[i] = p;
        const V3 to = p + (contact.goal[i] - p) / float(steps - s);
        p = free(moved[i]) ? to : slide(p, to);
        if (!barriers.empty()) p = apart(from[i], p);
      }
    });
    push(faces, from, free, steps > 2 ? 1 : 3);
    sendBack(faces, false);
  }
  // The faces round about, whose own way was clear, may have a corner that went aside.
  std::vector<int> round_;
  for (std::size_t k = 0; k < all.size(); ++k)
    if (std::any_of(tp.t[std::size_t(all[k])].begin(), tp.t[std::size_t(all[k])].end(), [&](int p) {
          const int i = contact.place[std::size_t(p)];
          return i >= 0 && close[std::size_t(i)];
        }))
      round_.push_back(all[k]);
  from = was;
  sendBack(round_, true);
  for (int p : moved) contact.place[std::size_t(p)] = -1;
}

// Two groups worked on at the same time, each on its side of a mirror, meet at the mirror and stop.
V3 Session::Impl::apart(const V3& from, V3 to) const {
  for (const Barrier& b : barriers) {
    const float side = from[b.axis] >= b.at ? 1.0f : -1.0f, room = std::min(contact.gap * 0.5f, (from[b.axis] - b.at) * side);
    if ((to[b.axis] - b.at) * side < room) to[b.axis] = b.at + side * room;
  }
  return to;
}

int Session::looseParts() const {
  d_->findPieces();
  std::vector<char> used(std::size_t(d_->pieceCount), 0);
  for (const Tri& t : d_->tp.t)
    if (t[0] >= 0) used[std::size_t(d_->pieceOf[std::size_t(t[0])])] = 1;
  return int(std::count(used.begin(), used.end(), 1));
}

std::size_t Session::liftClear(int group, float gap, std::size_t* left) {
  endStroke();
  Impl& d = *d_;
  if (left) *left = 0;
  d.barriers.clear();
  d.brush.gap = gap, d.brush.radius = d.brush.radius > 0 ? d.brush.radius : 1;
  d.groupsTaken = {std::uint16_t(std::clamp(group, 0, 65535))};
  std::vector<int> own;
  Box3 box;
  for (std::size_t p = 0; p < d.tp.v.size(); ++p) {
    bool mine = d.tp.fan(int(p)).size() > 0;
    for (int f : d.tp.fan(int(p))) mine = mine && !d.hidden[std::size_t(f)] && d.tp.group[std::size_t(f)] == d.groupsTaken[0];
    if (mine) own.push_back(int(p)), box.add(d.tp.v[p]);
  }
  if (own.empty()) return 0;
  d.startContact();
  if (!d.contact.any) return 0;
  const float room = d.contact.gap;
  Box3 ahead = box;
  for (int k : d.contact.closedOnes)
    if (StillTree::meet(d.contact.inBox[std::size_t(k)], box)) ahead.add(d.contact.inBox[std::size_t(k)].hi);
  d.readyStill(ahead, false);
  ahead = box;
  ahead.lo -= V3{room, room, room} * 4, ahead.hi += V3{room, room, room} * 4;
  if (!d.readyStill(ahead)) return 0;

  // The nearest still place, and which way is out of it there.
  auto outside = [&](const V3& p, V3& at, V3& out) {
    float d2 = 1e30f;
    int face = -1;
    const StillTree* in = nullptr;
    for (const StillTree* s : d.contact.near)
      if (s->box().distance2(p) < d2 && s->nearest(p, d2, at, face)) in = s;
    if (!in) return false;
    const StillFace& f = in->faces[std::size_t(face)];
    out = (f.b - f.a).cross(f.c - f.a).normalized();
    // Over a corner or a side the way from the surface to the point says it better than one face does.
    const V3 way = at - p;
    if (way.length() > room * 0.1f && std::abs(way.normalized().dot(out)) > 0.2f) out = way.normalized() * (way.dot(out) < 0 ? -1.0f : 1.0f);
    return true;
  };
  std::vector<V3> to(own.size());
  std::vector<std::uint8_t> go(own.size(), 0);
  std::vector<int> place(d.tp.v.size(), -1);
  for (std::size_t i = 0; i < own.size(); ++i) place[std::size_t(own[i])] = int(i), to[i] = d.tp.v[std::size_t(own[i])];
  parallelFor(own.size(), 256, [&](std::size_t a, std::size_t b) {
    for (std::size_t i = a; i < b; ++i) {
      V3 at, out;
      if (d.tp.mask[std::size_t(own[i])] > 0.5f || !d.insideStill(own[i], to[i]) || !outside(to[i], at, out)) continue;
      to[i] = at + out * room, go[i] = 1;
    }
  });
  // Faces that still cut through have their corners raised a little more, a few times over.
  std::vector<int> faces;
  for (std::size_t f = 0; f < d.tp.t.size(); ++f)
    if (d.tp.alive(int(f)) && !d.hidden[f] && d.tp.group[f] == d.groupsTaken[0]) faces.push_back(int(f));
  std::vector<std::uint8_t> bad(faces.size());
  auto corner = [&](int p) { return place[std::size_t(p)] >= 0 ? to[std::size_t(place[std::size_t(p)])] : d.tp.v[std::size_t(p)]; };
  std::size_t still_ = 0;
  for (int round = 0;; ++round) {
    parallelFor(faces.size(), 256, [&](std::size_t a, std::size_t b) {
      for (std::size_t k = a; k < b; ++k) {
        const Tri& t = d.tp.t[std::size_t(faces[k])];
        const V3 now[3] = {corner(t[0]), corner(t[1]), corner(t[2])};
        Box3 fb;
        for (const V3& p : now) fb.add(p);
        bool hit = false;
        for (const StillTree* s : d.contact.near)
          if (!hit && StillTree::meet(s->box(), fb))
            s->touching(fb, [&](const StillFace& o) {
              if (hit || holds(t, o.t[0]) || holds(t, o.t[1]) || holds(t, o.t[2])) return;
              const V3 other[3] = {o.a, o.b, o.c};
              hit = cutsThrough(now, other);
            });
        bad[k] = hit;
      }
    });
    still_ = std::size_t(std::count(bad.begin(), bad.end(), 1));
    if (!still_ || round == 24) break;
    std::vector<int> raise;
    for (std::size_t k = 0; k < faces.size(); ++k)
      if (bad[k])
        for (int p : d.tp.t[std::size_t(faces[k])])
          if (place[std::size_t(p)] >= 0 && d.tp.mask[std::size_t(p)] <= 0.5f) raise.push_back(place[std::size_t(p)]);
    std::sort(raise.begin(), raise.end());
    raise.erase(std::unique(raise.begin(), raise.end()), raise.end());
    parallelFor(raise.size(), 64, [&](std::size_t a, std::size_t b) {
      for (std::size_t k = a; k < b; ++k) {
        const std::size_t i = std::size_t(raise[k]);
        V3 at, out;
        if (outside(to[i], at, out)) to[i] = at + out * std::max(room * (1 + 0.5f * float(round + 1)), (to[i] - at).dot(out) + room * 0.5f), go[i] = 1;
      }
    });
  }
  if (still_) {  // it goes too deep, or right through: better as it was than half raised
    if (left) *left = still_;
    return 0;
  }
  std::size_t count = 0;
  d.edit([&] {
    d.moved.clear();
    for (std::size_t i = 0; i < own.size(); ++i)
      if (go[i]) d.saveVert(own[i]), d.tp.v[std::size_t(own[i])] = to[i], d.moved.push_back(own[i]), ++count;
    d.renormal(d.moved);
    d.moved.clear();
    d.refit();
  });
  return count;
}

// Did the triangle pass over w on its way from `old` to `now`? Each corner is taken to go straight.
bool Session::Impl::passed(const V3 old[3], const V3 now[3], const V3& w) {
  auto off = [&](const V3 t[3]) { return (t[1] - t[0]).cross(t[2] - t[0]).normalized().dot(w - t[0]); };
  const float a = off(old), b = off(now);
  if (a == 0 || b == 0 || (a > 0) == (b > 0)) return false;
  const float s = a / (a - b);
  V3 at[3];
  for (int k = 0; k < 3; ++k) at[k] = old[k] + (now[k] - old[k]) * s;
  const V3 n = (at[1] - at[0]).cross(at[2] - at[0]);
  for (int k = 0; k < 3; ++k)
    if (n.dot((at[(k + 1) % 3] - at[k]).cross(w - at[k])) < 0) return false;
  return true;
}

// Large faces over a finer still surface: its points push the faces off, so that they lie on it evenly.
template <class Free>
void Session::Impl::push(const std::vector<int>& faces, const std::vector<V3>& from, const Free& free, int rounds) {
  const float gap = contact.gap * 0.5f;
  struct Shove {
    int place;
    V3 by;
  };
  auto before = [&](int p) {
    const int i = contact.place[std::size_t(p)];
    return i >= 0 ? from[std::size_t(i)] : tp.v[std::size_t(p)];
  };
  std::mutex lock;
  for (int round = 0; round < rounds; ++round) {
    std::vector<Shove> all;
    parallelFor(faces.size(), 256, [&](std::size_t a, std::size_t b) {
      std::vector<Shove> mine;
      for (std::size_t k = a; k < b; ++k) {
        const Tri& t = tp.t[std::size_t(faces[k])];
        V3 now[3], old[3];
        Box3 fb;
        bool skip = false;
        for (int c = 0; c < 3; ++c) now[c] = tp.v[std::size_t(t[c])], old[c] = before(t[c]), fb.add(now[c]), skip = skip || free(t[c]);
        if (skip || (now[0] == old[0] && now[1] == old[1] && now[2] == old[2])) continue;
        fb.lo -= V3{gap, gap, gap}, fb.hi += V3{gap, gap, gap};
        const V3 n1 = (now[1] - now[0]).cross(now[2] - now[0]).normalized(), n0 = (old[1] - old[0]).cross(old[2] - old[0]).normalized();
        auto apartFrom = [&](const Box3& b) {    // farther from the face's plane than the gap
          const V3 half = (b.hi - b.lo) * 0.5f;
          return std::abs(n1.dot(b.centre() - now[0])) > (std::abs(n1.x) * half.x + std::abs(n1.y) * half.y + std::abs(n1.z) * half.z) * 1.001f + gap;
        };
        float worst = 0, bu = 0, bv = 0, bw = 0, side = 1;
        for (const StillTree* tree : contact.near) {
          if (!StillTree::meet(tree->box(), fb)) continue;
          tree->touching(fb, [&](const StillFace& o) {
            if (holds(t, o.t[0]) || holds(t, o.t[1]) || holds(t, o.t[2])) return;
            for (const V3& w : {o.a, o.b, o.c}) {
              float u, v, x;
              const V3 q = nearestOnTriangle(w, now[0], now[1], now[2], u, v, x);
              if (u <= 0 || v <= 0 || x <= 0) continue;  // beside it: another face's, or none's
              const float s = n0.dot(w - old[0]) >= 0 ? 1.0f : -1.0f, d = n1.dot(w - q) * s;
              if (gap - d > worst) worst = gap - d, bu = u, bv = v, bw = x, side = s;
            }
          }, apartFrom);
        }
        if (!(worst > 0)) continue;
        const float share = bu * bu + bv * bv + bw * bw;
        const float each[3] = {bu, bv, bw};
        for (int c = 0; c < 3; ++c)
          if (const int i = contact.place[std::size_t(t[c])]; i >= 0) mine.push_back({i, n1 * (-side * worst * each[c] / share)});
      }
      std::lock_guard hold(lock);
      all.insert(all.end(), mine.begin(), mine.end());
    });
    if (all.empty()) return;
    // The order the threads came in must not show in the result.
    std::sort(all.begin(), all.end(), [](const Shove& a, const Shove& b) {
      return std::tie(a.place, a.by.x, a.by.y, a.by.z) < std::tie(b.place, b.by.x, b.by.y, b.by.z);
    });
    for (std::size_t i = 0; i < all.size();) {
      const int at = all[i].place;
      V3 most;
      for (; i < all.size() && all[i].place == at; ++i)
        if (all[i].by.length2() > most.length2()) most = all[i].by;
      V3& p = tp.v[std::size_t(moved[std::size_t(at)])];
      if (most.length2() > (contact.gap * 20) * (contact.gap * 20)) most = most.normalized() * (contact.gap * 20);
      p = slide(from[std::size_t(at)], p + most);
    }
  }
}

}  // namespace ak::sculpt
