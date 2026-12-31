// Strongly bent strips cut in two, so that a nest gets tighter. The joint is the one laser shops weld: a
// right-angled arrow, its tip on the middle line, that fits a notch of the same shape.
//
// Where to cut: at every section across the strip the two pieces are looked at. What a bend costs a nest
// is the pocket behind it that no other strip gets into, so a cut saves as much pocket as it opens.
#include <akriti/draft/nest_job.hpp>

#include <akriti/draft/geom2d.hpp>

#include "../nest_threads.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numeric>
#include <set>
#include <thread>

namespace ak::draft::nesting {
namespace {

constexpr double kBall = 120, kCell = 8;    // mm: a pocket is where a disc of this radius does not get in
constexpr double kStep = 40, kFine = 12;    // mm along the outline between sections looked at
constexpr double kTip = 1.05;               // how far the tip is ahead, in half widths

using Pts = std::vector<P2>;

double areaOf(const Pts& p) {
  double a = 0;
  for (std::size_t i = 0; i < p.size(); ++i) a += p[i].cross(p[(i + 1) % p.size()]);
  return a / 2;
}
double around(const Pts& p) {
  double l = 0;
  for (std::size_t i = 0; i < p.size(); ++i) l += dist(p[i], p[(i + 1) % p.size()]);
  return l;
}
bool isIn(const Pts& p, P2 q) {
  bool in = false;
  for (std::size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
    if ((p[i].y > q.y) != (p[j].y > q.y) && q.x < p[i].x + (q.y - p[i].y) / (p[j].y - p[i].y) * (p[j].x - p[i].x)) in = !in;
  return in;
}
double toLine(P2 q, P2 a, P2 b) {
  const P2 d = b - a;
  const double l = d.dot(d), t = l > 0 ? std::clamp((q - a).dot(d) / l, 0.0, 1.0) : 0;
  return dist(q, a + d * t);
}
double toOutline(const Pts& p, P2 q) {
  double d = 1e300;
  for (std::size_t i = 0; i < p.size(); ++i) d = std::min(d, toLine(q, p[i], p[(i + 1) % p.size()]));
  return d;
}
// Where the way from a by d (d of any length) crosses the outline: the least part of d beyond `from`, or 1e300. `side`: which one.
double hit(const Pts& p, P2 a, P2 d, double from, std::size_t* side = nullptr) {
  double best = 1e300;
  for (std::size_t i = 0; i < p.size(); ++i) {
    const P2 u = p[i], e = p[(i + 1) % p.size()] - u;
    const double k = d.cross(e);
    if (std::abs(k) < 1e-12) continue;
    const double t = (u - a).cross(e) / k, s = (u - a).cross(d) / k;
    if (t > from && t < best && s >= 0 && s <= 1) best = t, side ? void(*side = i) : void();
  }
  return best;
}
P2 along(const Pts& p, const std::vector<double>& at, double s) {      // at: length up to each point, and all of it
  s = std::fmod(s, at.back());
  if (s < 0) s += at.back();
  const std::size_t i = std::min<std::size_t>(p.size() - 1, static_cast<std::size_t>(std::upper_bound(at.begin(), at.end(), s) - at.begin()) - 1);
  const double l = at[i + 1] - at[i];
  return p[i] + (p[(i + 1) % p.size()] - p[i]) * (l > 0 ? (s - at[i]) / l : 0);
}

// The mean width of a strip, and how long it runs along its middle.
double widthOf(const Pts& p) {
  const double a = std::abs(areaOf(p)), l = around(p);
  double w = 2 * a / l;
  for (int i = 0; i < 4; ++i) w = 2 * a / std::max(l - 2 * w, w);
  return w;
}
double runOf(const Pts& p, double width) { return around(p) / 2 - width; }

struct Section {                            // across the strip
  P2 a, b, way;                             // both sides of it; along the strip
  std::size_t onA = 0, onB = 0;             // sides of the outline that a and b lie on
  double sA = 0, bend = 0;                  // where a is, along the outline; how far the two sides are from parallel, degrees
};
class Strip {
 public:
  explicit Strip(Pts p) : p_(std::move(p)) {
    if (areaOf(p_) < 0) std::reverse(p_.begin(), p_.end());
    at_.push_back(0);
    for (std::size_t i = 0; i < p_.size(); ++i) at_.push_back(at_.back() + dist(p_[i], p_[(i + 1) % p_.size()]));
    width_ = widthOf(p_);
  }
  const Pts& pts() const { return p_; }
  double width() const { return width_; }
  double run() const { return runOf(p_, width_); }
  double length() const { return at_.back(); }

  bool section(double s, Section& out) const {
    constexpr double kAside = 6;
    const P2 a = along(p_, at_, s), d = along(p_, at_, s + kAside) - along(p_, at_, s - kAside);
    if (d.len() < 1.5 * kAside) return false;                                    // a corner
    const P2 t = d.unit(), n = t.perp();                                         // inwards
    std::size_t side = 0;
    const double w = hit(p_, a, n, 0.01, &side);
    if (!(w > 0.6 * width_ && w < 1.5 * width_) || !isIn(p_, a + n * (w / 2))) return false;
    const P2 b = a + n * w;
    const double sB = at_[side] + dist(p_[side], b);
    const P2 e = along(p_, at_, sB - kAside) - along(p_, at_, sB + kAside);
    if (e.len() < 1.5 * kAside) return false;
    out = {a, b, t, 0, side, std::fmod(std::fmod(s, at_.back()) + at_.back(), at_.back()), std::acos(std::clamp(t.dot(e.unit()), -1.0, 1.0)) * 180 / kPi};
    out.onA = std::min<std::size_t>(p_.size() - 1, static_cast<std::size_t>(std::upper_bound(at_.begin(), at_.end(), out.sA) - at_.begin()) - 1);
    return out.bend < 25;
  }
  // The two pieces, the one with the tip first.
  bool cut(const Section& c, bool forward, Pts& tipped, Pts& notched) const {
    const P2 way = forward ? c.way : -c.way;
    const double h = dist(c.a, c.b) / 2;
    const P2 tip = (c.a + c.b) / 2 + way * (h * kTip);
    if (!isIn(p_, tip) || toOutline(p_, tip) < 0.4 * h) return false;
    for (P2 q : {c.a, c.b})                                                       // the two cuts stay inside
      if (hit(p_, tip, q - tip, 0) < 1 - 1e-6) return false;
    // Anticlockwise from a the outline goes the way of c.way: from a to b lies what is ahead.
    Pts ahead{c.a}, behind{c.b};
    const std::size_t n = p_.size();
    auto put = [](Pts& o, P2 q) {
      if (dist(o.back(), q) > 1e-3) o.push_back(q);
    };
    for (std::size_t i = (c.onA + 1) % n; ; i = (i + 1) % n) {
      put(ahead, p_[i]);
      if (i == c.onB) break;
    }
    put(ahead, c.b), put(ahead, tip);
    for (std::size_t i = (c.onB + 1) % n; ; i = (i + 1) % n) {
      put(behind, p_[i]);
      if (i == c.onA) break;
    }
    put(behind, c.a), put(behind, tip);
    tipped = forward ? behind : ahead, notched = forward ? ahead : behind;
    return true;
  }

 private:
  Pts p_;
  std::vector<double> at_;
  double width_ = 1;
};

// The area of p with its pockets, and that of its hull. The cells lie the same for a strip and its pieces.
class Pockets {
 public:
  double closed(const Pts& p) {
    Box2 b;
    for (P2 q : p) b.add(q);
    const double pad = kBall + 2 * kCell;
    const double x0 = std::floor((b.lo.x - pad) / kCell) * kCell, y0 = std::floor((b.lo.y - pad) / kCell) * kCell;
    w_ = static_cast<int>((b.hi.x + pad - x0) / kCell) + 2, h_ = static_cast<int>((b.hi.y + pad - y0) / kCell) + 2;
    const std::size_t n = static_cast<std::size_t>(w_) * h_;
    d_.assign(n, kFar);
    std::vector<double> xs;
    for (int j = 0; j < h_; ++j) {
      const double y = y0 + j * kCell;
      xs.clear();
      for (std::size_t i = 0; i < p.size(); ++i) {
        const P2 u = p[i], v = p[(i + 1) % p.size()];
        if ((u.y > y) != (v.y > y)) xs.push_back(u.x + (y - u.y) / (v.y - u.y) * (v.x - u.x));
      }
      std::sort(xs.begin(), xs.end());
      for (std::size_t k = 0; k + 1 < xs.size(); k += 2)
        for (int i = std::max(0, static_cast<int>(std::ceil((xs[k] - x0) / kCell))); i < w_ && x0 + i * kCell <= xs[k + 1]; ++i) d_[static_cast<std::size_t>(j) * w_ + i] = 0;
    }
    distances();
    const float r = static_cast<float>(kBall * kBall / (kCell * kCell));
    for (float& v : d_) v = v <= r ? kFar : 0;                                   // from what lies outside all balls
    distances();
    std::size_t in = 0;
    for (float v : d_) in += v > r;
    return static_cast<double>(in) * kCell * kCell;
  }

 private:
  static constexpr float kFar = 1e12f;
  int w_ = 0, h_ = 0;
  std::vector<float> d_, f_, z_;
  std::vector<int> v_;

  void line(float* p, int n, int step) {      // squared distances along one line (Felzenszwalb and Huttenlocher)
    f_.resize(static_cast<std::size_t>(n)), z_.resize(static_cast<std::size_t>(n) + 1), v_.resize(static_cast<std::size_t>(n));
    int k = -1;
    for (int q = 0; q < n; ++q) f_[static_cast<std::size_t>(q)] = p[static_cast<std::ptrdiff_t>(q) * step];
    for (int q = 0; q < n; ++q) {
      const float fq = f_[static_cast<std::size_t>(q)];
      if (fq >= kFar) continue;
      float s = -1e18f;
      while (k >= 0) {
        const int o = v_[static_cast<std::size_t>(k)];
        s = ((fq + static_cast<float>(q) * static_cast<float>(q)) - (f_[static_cast<std::size_t>(o)] + static_cast<float>(o) * static_cast<float>(o))) / static_cast<float>(2 * (q - o));
        if (s > z_[static_cast<std::size_t>(k)]) break;
        --k;
      }
      if (k < 0) s = -1e18f;
      v_[static_cast<std::size_t>(++k)] = q, z_[static_cast<std::size_t>(k)] = s;
    }
    if (k < 0) return;
    for (int q = 0, at = 0; q < n; ++q) {
      while (at < k && z_[static_cast<std::size_t>(at) + 1] < static_cast<float>(q)) ++at;
      const int o = v_[static_cast<std::size_t>(at)];
      p[static_cast<std::ptrdiff_t>(q) * step] = static_cast<float>(q - o) * static_cast<float>(q - o) + f_[static_cast<std::size_t>(o)];
    }
  }
  void distances() {
    for (int i = 0; i < w_; ++i) line(&d_[static_cast<std::size_t>(i)], h_, w_);
    for (int j = 0; j < h_; ++j) line(&d_[static_cast<std::size_t>(j) * w_], w_, 1);
  }
};
double hullOf(Pts p) {
  std::sort(p.begin(), p.end(), [](P2 a, P2 b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
  Pts k(2 * p.size() + 2);
  std::size_t m = 0;
  auto put = [&](P2 q, std::size_t least) {
    while (m >= least && (k[m - 1] - k[m - 2]).cross(q - k[m - 2]) <= 0) --m;
    k[m++] = q;
  };
  for (P2 q : p) put(q, 2);
  const std::size_t low = m + 1;
  for (std::size_t i = p.size() - 1; i-- > 0;) put(p[i], low);
  k.resize(m > 1 ? m - 1 : m);
  return areaOf(k);
}

// Slots that other parts are pushed into: a part of a frame, not a strip to be cut.
bool slotted(const Pts& p) {
  const std::size_t n = p.size();
  for (std::size_t i = 0; i < n; ++i) {
    const P2 a = p[(i + 1) % n] - p[i], b = p[(i + 2) % n] - p[(i + 1) % n], c = p[(i + 3) % n] - p[(i + 2) % n];
    if (a.len() >= 15 && c.len() >= 15 && b.len() <= 13 && a.cross(b) < 0 && b.cross(c) < 0 && a.unit().dot(c.unit()) < -0.98) return true;
  }
  return false;
}

struct Cut {
  double saves = 0;                         // mm2 of pocket
  Pts tipped, notched;
};
Cut bestCut(const Strip& s, double least, Pockets& k) {
  Cut best;
  const double all = k.closed(s.pts()), hull = hullOf(s.pts());
  auto look = [&](double at, bool half) {
    Section c;
    if (!s.section(at, c)) return -1e300;
    // Each section is found from both its sides: once is enough.
    if (half && c.onB < c.onA) return -1e300;
    Pts a, b;
    if (!s.cut(c, true, a, b) && !s.cut(c, false, a, b)) return -1e300;
    if (std::min(runOf(a, s.width()), runOf(b, s.width())) < least) return -1e300;
    const double saves = (all - k.closed(a) - k.closed(b) + 0.05 * (hull - hullOf(a) - hullOf(b))) * (1 - c.bend / 100);
    if (saves > best.saves) best = {saves, a, b};
    return saves;
  };
  double most = -1e300, where = 0;
  for (double at = 0; at < s.length(); at += kStep)
    if (const double v = look(at, true); v > most) most = v, where = at;
  if (most > -1e300)
    for (double at = where - kStep + kFine; at < where + kStep; at += kFine) look(at, false);
  return best;
}

bool isWords(const Entity& e) { return e.type == EType::Text || e.type == EType::MText; }

// Writes the words along the piece, where there is most room for them.
void label(Entity& e, const Strip& s, const std::string& words) {
  double h = e.height, room = -1;
  P2 middle = s.pts()[0], way{1, 0};
  for (int small = 0; small < 5 && room < 0; ++small, h *= room < 0 ? 0.75 : 1) {
    const P2 half{0.36 * h * static_cast<double>(words.size()), 0.6 * h};
    for (double at = 0; at < s.length(); at += kFine) {
      Section c;
      if (!s.section(at, c)) continue;
      const P2 m = (c.a + c.b) / 2, up = c.way.perp();
      double least = 1e300;
      for (int i = -4; i <= 4 && least > room; ++i)
        for (int j = -1; j <= 1; j += 2) {
          const P2 q = m + c.way * (half.x * i / 4) + up * (half.y * j);
          least = std::min(least, isIn(s.pts(), q) ? toOutline(s.pts(), q) : -1.0);
        }
      if (least > room) room = least, middle = m, way = c.way;
    }
    if (room >= 0) break;
  }
  if (way.x < -1e-9 || (std::abs(way.x) <= 1e-9 && way.y < 0)) way = -way;
  const P2 at = middle - way * (0.33 * h * static_cast<double>(words.size())) - way.perp() * (h / 2);
  Entity t = makeText(at, words, h, way.angle());
  t.props = e.props, t.style = e.style, t.widthFactor = e.widthFactor;
  e = std::move(t);
}

}  // namespace

std::vector<BentSplit> splitBent(Job& job, const SplitOptions& o) {
  struct Choice {
    int part;
    Cut cut;
  };
  std::vector<Choice> found;
  for (int i = 0; i < static_cast<int>(job.parts.size()); ++i) {
    const Part& p = job.parts[static_cast<std::size_t>(i)];
    if ((o.only.empty() || o.only.count(i)) && p.holes.empty() && p.outline.size() >= 4) found.push_back({i, {}});
  }
  const double least = std::max(1.0, o.shortest);
  {
    std::atomic<std::size_t> next{0};
    const std::size_t threads = std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, 16);
    nest::onThreads(std::min(threads, std::max<std::size_t>(1, found.size())), [&](std::size_t) {
      Pockets k;
      for (std::size_t i; (i = next++) < found.size();) {
        Pts q;
        for (nest::V v : job.parts[static_cast<std::size_t>(found[i].part)].outline) q.push_back({v.x, v.y});
        const Strip s(q);
        // A strip is much longer than wide.
        if (s.run() < 2 * least || s.run() < 5 * s.width() || (o.widest > 0 && s.width() > o.widest) || slotted(s.pts())) continue;
        found[i].cut = bestCut(s, least, k);
      }
    });
  }
  std::stable_sort(found.begin(), found.end(), [](const Choice& a, const Choice& b) { return a.cut.saves > b.cut.saves; });
  std::set<std::string> names;
  for (const Part& p : job.parts) names.insert(p.name);
  std::vector<BentSplit> out;
  std::map<int, std::pair<Part, Part>> made;
  int cuts = 0;
  for (Choice& f : found) {
    const Part& p = job.parts[static_cast<std::size_t>(f.part)];
    if (f.cut.saves < 2000) break;                                               // 20 cm2 are not worth a weld
    if (cuts + p.quantity > o.most) continue;
    cuts += p.quantity;
    // A5 becomes A5a and A5b. One that ends in a letter already, A5a, becomes A5a1 and A5a2.
    std::string one, two;
    for (int k = 0;; ++k) {
      const bool letter = !p.name.empty() && std::isalpha(static_cast<unsigned char>(p.name.back()));
      const std::string more = k ? "-" + std::to_string(k) : "";
      one = p.name + more + (letter ? "1" : "a"), two = p.name + more + (letter ? "2" : "b");
      if (!names.count(one) && !names.count(two)) break;
    }
    names.insert(one), names.insert(two);
    Part piece[2] = {p, p};
    const Pts* shape[2] = {&f.cut.tipped, &f.cut.notched};
    Pts whole;
    for (nest::V v : p.outline) whole.push_back({v.x, v.y});
    for (int k = 0; k < 2; ++k) {
      Part& q = piece[k];
      const Strip s(*shape[k]);
      q.name = k ? two : one;
      q.outline.clear(), q.objects.clear();
      for (P2 v : *shape[k]) q.outline.push_back({v.x, v.y});
      bool drawn = false;
      for (const Entity& e : p.objects) {
        Entity c = e;
        if (isWords(e)) {
          if (e.text.substr(0, e.text.find('\n')) == p.name) {
            label(c, s, q.name);
            q.objects.push_back(std::move(c));
            continue;
          }
        } else if (e.isCurve()) {
          // What lies along the outline is the outline.
          const Pts w = flatten(e, 0.05);
          if (!w.empty() && std::all_of(w.begin(), w.end(), [&](P2 v) { return toOutline(whole, v) < 0.2; })) {
            if (!drawn) c = makePolyline(*shape[k], true), c.props = e.props, q.objects.insert(q.objects.begin(), std::move(c));
            drawn = true;
            continue;
          }
        }
        P2 m = e.p();
        if (e.isCurve()) {
          const Pts w = flatten(e, 0.5);
          if (!w.empty()) m = w.size() == 2 ? (w[0] + w[1]) / 2 : w[w.size() / 2];
        }
        auto off = [&](int i) { return isIn(*shape[i], m) ? 0 : toOutline(*shape[i], m); };
        if ((off(0) <= off(1)) == (k == 0)) q.objects.push_back(std::move(c));
      }
      if (!drawn) q.objects.insert(q.objects.begin(), makePolyline(*shape[k], true));
      Box2 b;
      for (P2 v : *shape[k]) b.add(v);
      for (nest::V& v : q.outline) v.x -= b.lo.x, v.y -= b.lo.y;
      for (Entity& e : q.objects) transform(e, Xform::move({-b.lo.x, -b.lo.y}));
      out.push_back({q.name, p.name, runOf(*shape[k], s.width()), k ? 0 : f.cut.saves * p.quantity});
    }
    made.emplace(f.part, std::pair{std::move(piece[0]), std::move(piece[1])});
  }
  std::vector<Part> parts;
  for (int i = 0; i < static_cast<int>(job.parts.size()); ++i) {
    const auto it = made.find(i);
    if (it == made.end()) parts.push_back(std::move(job.parts[static_cast<std::size_t>(i)]));
    else parts.push_back(std::move(it->second.first)), parts.push_back(std::move(it->second.second));
  }
  job.parts = std::move(parts);
  return out;
}

}  // namespace ak::draft::nesting
