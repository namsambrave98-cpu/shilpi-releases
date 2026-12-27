#include "icon_art.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>

namespace ak::app::art {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr Rgb3 hex(unsigned v) { return {double((v >> 16) & 255) / 255, double((v >> 8) & 255) / 255, double(v & 255) / 255}; }
Rgb3 mix(Rgb3 a, Rgb3 b, double t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
double len(V3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
V3 unit(V3 a) { const double l = len(a); return l > 0 ? V3{a.x / l, a.y / l, a.z / l} : a; }
double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

struct P2 { double x = 0, y = 0; };
enum class Cap { Butt, Round, Square };

// ---- a sheet of paper, several samples to a pixel ---------------------------------------------------------

class Sheet {
 public:
  explicit Sheet(int px) : px_(px), k_(px <= 40 ? 6 : px <= 72 ? 4 : 3), n_(px * k_), dot_(std::size_t(n_) * std::size_t(n_)), seen_(dot_.size(), 0) {}

  void fill(const std::vector<P2>& p, Rgb3 c, double a = 1) { ++stamp_; polygon(p, c, a); }
  // Several outlines at once, so that one inside another is a hole; `c` gives the colour of a place.
  void fill(const std::vector<std::vector<P2>>& p, const std::function<Rgb3(P2)>& c) { ++stamp_; area(p, c, 1); }

  void stroke(std::vector<P2> p, bool closed, double w, Rgb3 c, double a, Cap cap, bool miter) {
    p.erase(std::unique(p.begin(), p.end(), [](P2 a, P2 b) { return std::hypot(a.x - b.x, a.y - b.y) < 1e-6; }), p.end());
    if (closed && p.size() > 2 && std::hypot(p[0].x - p.back().x, p[0].y - p.back().y) < 1e-6) p.pop_back();
    if (p.size() < 2) return;
    ++stamp_;
    const double r = w / 2;
    const std::size_t n = p.size(), legs = closed ? n : n - 1;
    for (std::size_t i = 0; i < legs; ++i) {
      P2 a0 = p[i], b0 = p[(i + 1) % n];
      const double l = std::hypot(b0.x - a0.x, b0.y - a0.y);
      const P2 d{(b0.x - a0.x) / l, (b0.y - a0.y) / l};
      if (!closed && cap == Cap::Square) {
        if (i == 0) a0.x -= d.x * r, a0.y -= d.y * r;
        if (i + 1 == legs) b0.x += d.x * r, b0.y += d.y * r;
      }
      polygon({{a0.x - d.y * r, a0.y + d.x * r}, {b0.x - d.y * r, b0.y + d.x * r}, {b0.x + d.y * r, b0.y - d.x * r}, {a0.x + d.y * r, a0.y - d.x * r}}, c, a);
    }
    for (std::size_t i = 0; i < n; ++i) {
      const bool end = !closed && (i == 0 || i + 1 == n);
      if (end) {
        if (cap == Cap::Round) disc(p[i], r, c, a);
        continue;
      }
      const P2 q = p[i], f = p[(i + n - 1) % n], g = p[(i + 1) % n];
      P2 u{q.x - f.x, q.y - f.y}, v{g.x - q.x, g.y - q.y};
      const double lu = std::hypot(u.x, u.y), lv = std::hypot(v.x, v.y);
      u = {u.x / lu, u.y / lu}, v = {v.x / lv, v.y / lv};
      const double turn = u.x * v.y - u.y * v.x, along = u.x * v.x + u.y * v.y;
      if (!miter || along < -0.6 || along > 0.9) { disc(q, r, c, a); continue; }
      const double s = turn > 0 ? -1 : 1;                 // the outer side of the corner
      const P2 a0{q.x - u.y * r * s, q.y + u.x * r * s}, b0{q.x - v.y * r * s, q.y + v.x * r * s};
      const double t = std::fabs(turn) > 1e-6 ? r * (1 - along) / std::fabs(turn) : 0;
      polygon({q, a0, {a0.x + u.x * t, a0.y + u.y * t}, b0}, c, a);
    }
  }
  void dashes(const std::vector<P2>& p, bool closed, double w, Rgb3 c, double a, std::vector<double> step) {
    std::vector<P2> q = p;
    if (closed && !q.empty()) q.push_back(q.front());
    double all = 0;
    for (std::size_t i = 0; i + 1 < q.size(); ++i) all += std::hypot(q[i + 1].x - q[i].x, q[i + 1].y - q[i].y);
    double round = 0;
    for (double s : step) round += s;
    if (all <= 0 || round <= 0) return;
    // As many whole rounds as fit, so that both ends show a dash.
    const double fit = all / ((std::max(1.0, std::floor((all + step[1]) / round + 0.5))) * round - step.back());
    for (double& s : step) s *= fit;
    std::size_t k = 0;
    double left = step[0];
    std::vector<P2> run{q.empty() ? P2{} : q[0]};
    for (std::size_t i = 0; i + 1 < q.size(); ++i) {
      P2 at = q[i];
      double l = std::hypot(q[i + 1].x - at.x, q[i + 1].y - at.y);
      while (l > 1e-9) {
        const double go = std::min(left, l), t = go / l;
        at = {at.x + (q[i + 1].x - at.x) * t, at.y + (q[i + 1].y - at.y) * t};
        l -= go, left -= go;
        run.push_back(at);
        if (left <= 1e-9) {
          if (k % 2 == 0) stroke(run, false, w, c, a, Cap::Butt, false);
          run = {at};
          k = (k + 1) % step.size(), left = step[k];
        }
      }
    }
    if (k % 2 == 0 && run.size() > 1) stroke(run, false, w, c, a, Cap::Butt, false);
  }
  void circle(P2 m, double r, Rgb3 c, double a = 1) { ++stamp_; disc(m, r, c, a); }

  std::vector<std::uint32_t> pixels() const {
    std::vector<std::uint32_t> out(std::size_t(px_) * std::size_t(px_));
    for (int y = 0; y < px_; ++y)
      for (int x = 0; x < px_; ++x) {
        double r = 0, g = 0, b = 0, a = 0;
        for (int j = 0; j < k_; ++j)
          for (int i = 0; i < k_; ++i) {
            const Dot& d = dot_[std::size_t(y * k_ + j) * std::size_t(n_) + std::size_t(x * k_ + i)];
            r += d.r, g += d.g, b += d.b, a += d.a;
          }
        if (a <= 0) continue;
        auto byte = [](double v) { return std::uint32_t(std::clamp(v, 0.0, 1.0) * 255 + 0.5); };
        out[std::size_t(y) * std::size_t(px_) + std::size_t(x)] = byte(r / a) | byte(g / a) << 8 | byte(b / a) << 16 | byte(a / (k_ * k_)) << 24;
      }
    return out;
  }

 private:
  struct Dot { float r = 0, g = 0, b = 0, a = 0; };    // colour times cover

  void put(int x, int y, Rgb3 c, double a) {
    const std::size_t i = std::size_t(y) * std::size_t(n_) + std::size_t(x);
    if (seen_[i] == stamp_) return;                    // one stroke covers a place once, also where its parts overlap
    seen_[i] = stamp_;
    Dot& d = dot_[i];
    const float k = float(a), l = 1 - k;
    d = {float(c.r) * k + d.r * l, float(c.g) * k + d.g * l, float(c.b) * k + d.b * l, k + d.a * l};
  }
  void polygon(const std::vector<P2>& p, Rgb3 c, double a) {
    span(&p, 1, [&](int x, int y) { put(x, y, c, a); });
  }
  void area(const std::vector<std::vector<P2>>& p, const std::function<Rgb3(P2)>& c, double a) {
    span(p.data(), p.size(), [&](int x, int y) { put(x, y, c({(x + 0.5) / k_, (y + 0.5) / k_}), a); });
  }
  template <class F>
  void span(const std::vector<P2>* outlines, std::size_t count, F&& at) {
    double lo = 1e9, hi = -1e9;
    for (std::size_t o = 0; o < count; ++o) for (auto& q : outlines[o]) lo = std::min(lo, q.y), hi = std::max(hi, q.y);
    const int y0 = std::max(0, int(std::floor(lo * k_ - 0.5))), y1 = std::min(n_ - 1, int(std::ceil(hi * k_)));
    for (int y = y0; y <= y1; ++y) {
      const double h = (y + 0.5) / k_;
      cross_.clear();
      for (std::size_t o = 0; o < count; ++o) {
        const std::vector<P2>& p = outlines[o];
        for (std::size_t i = 0; i < p.size(); ++i) {
          const P2 u = p[i], v = p[(i + 1) % p.size()];
          if ((u.y <= h) != (v.y <= h)) cross_.push_back(u.x + (h - u.y) / (v.y - u.y) * (v.x - u.x));
        }
      }
      std::sort(cross_.begin(), cross_.end());
      for (std::size_t i = 0; i + 1 < cross_.size(); i += 2)
        for (int x = std::max(0, int(std::ceil(cross_[i] * k_ - 0.5))); x < n_ && x + 0.5 < cross_[i + 1] * k_; ++x) at(x, y);
    }
  }
  void disc(P2 m, double r, Rgb3 c, double a) {
    for (int y = std::max(0, int((m.y - r) * k_) - 1); y <= std::min(n_ - 1, int((m.y + r) * k_) + 1); ++y)
      for (int x = std::max(0, int((m.x - r) * k_) - 1); x <= std::min(n_ - 1, int((m.x + r) * k_) + 1); ++x)
        if (std::hypot((x + 0.5) / k_ - m.x, (y + 0.5) / k_ - m.y) <= r) put(x, y, c, a);
  }

  int px_, k_, n_;
  std::vector<Dot> dot_;
  std::vector<unsigned> seen_;
  std::vector<double> cross_;
  unsigned stamp_ = 0;
};

void head(Sheet& s, P2 tip, double angle, double h, double w, Rgb3 c) {
  const double ux = std::cos(angle), uy = std::sin(angle), bx = tip.x - ux * h, by = tip.y - uy * h;
  s.fill({tip, {bx - uy * w, by + ux * w}, {bx + uy * w, by - ux * w}}, c);
}

// ---- letter drawings ------------------------------------------------------------------------------------------
//
// Colours: ! what the tool makes, ~ what it takes away, . what is there.  - dashed on, = off.
// l line, z closed, Z closed and tinted, f filled, t thin line, q or w curve, c circle, C tinted, e ellipse, E tinted,
// r box, R tinted, W box that covers what is behind it, U circle that does, b filled box, a arc (degrees), o or d dot,
// g grip, A arrow, D arrow at both ends, H an arrowhead alone (x y degrees), K the pointer of a selection.
void letterDrawing(Sheet& s, const char* t, int px, const Palette& pal, bool old) {
  const double k = px / 24.0;
  const bool small = px <= 22;
  const double fine = std::max(1.0, px / 32.0), lw = (small ? 1.25 : 1.5) * fine, hd = (small ? 4.0 : 5.4) * fine, hw = (small ? 1.65 : 2.15) * fine;
  enum { Ink, New, Cut } col = Ink;
  bool dash = false;
  auto line = [&] { return col == New ? pal.accent : col == Cut ? pal.cut : pal.edge; };
  auto pale = [&] { return col == New ? pal.paleNew : col == Cut ? pal.paleCut : pal.paleInk; };
  auto draw = [&](const std::vector<P2>& p, bool closed, double w = 1) {
    if (dash) s.dashes(p, closed, lw * w, line(), 1, {(small ? 2.0 : 2.6) * fine, (small ? 1.4 : 1.8) * fine});
    else s.stroke(p, closed, lw * w, line(), 1, old ? Cap::Round : Cap::Square, true);
  };
  auto ring = [&](double x, double y, double a, double b, double from = 0, double to = 360) {
    const int n = std::max(8, int(std::fabs(to - from) / 6));
    std::vector<P2> p;
    for (int i = 0; i <= n; ++i) {
      const double w = (from + (to - from) * i / n) * kPi / 180;
      p.push_back({(x + a * std::cos(w)) * k, (y + b * std::sin(w)) * k});
    }
    return p;
  };
  while (*t) {
    const char c = *t++;
    if (c == ' ') continue;
    if (c == '!') { col = New; continue; }
    if (c == '.') { col = Ink; continue; }
    if (c == '~') { col = Cut; continue; }
    if (c == '-') { dash = true; continue; }
    if (c == '=') { dash = false; continue; }
    std::vector<double> n;
    for (;;) {
      while (*t == ' ') ++t;
      if (!(*t >= '0' && *t <= '9') && !(*t == '-' && t[1] >= '0' && t[1] <= '9')) break;
      char* e;
      n.push_back(std::strtod(t, &e));
      t = e;
    }
    std::vector<P2> p;
    for (std::size_t i = 0; i + 1 < n.size(); i += 2) p.push_back({n[i] * k, n[i + 1] * k});
    std::vector<P2> box;
    if (n.size() > 3) box = {{n[0] * k, n[1] * k}, {n[2] * k, n[1] * k}, {n[2] * k, n[3] * k}, {n[0] * k, n[3] * k}};
    const bool tinted = c == 'Z' || c == 'C' || c == 'E' || c == 'R' || (old && !dash && (c == 'z' || c == 'c' || c == 'e' || c == 'r'));
    switch (c) {
      case 'l': draw(p, false); break;
      case 't': draw(p, false, 0.68); break;
      case 'z': case 'Z': if (tinted) s.fill(p, pale()); draw(p, true); break;
      case 'f': s.fill(p, line()); break;
      case 'r': case 'R': if (tinted) s.fill(box, pale()); draw(box, true); break;
      case 'W': s.fill(box, pal.back); draw(box, true); break;
      case 'b': s.fill(box, line()); break;
      case 'U': if (n.size() > 2) s.circle(p[0], n[2] * k, pal.back); break;
      case 'c': case 'C':
        if (n.size() < 3) break;
        if (tinted && n[2] > 2.4) s.circle(p[0], n[2] * k, pale());
        draw(ring(n[0], n[1], n[2], n[2]), true);
        break;
      case 'e': case 'E':
        if (n.size() < 4) break;
        if (tinted) s.fill(ring(n[0], n[1], n[2], n[3]), pale());
        draw(ring(n[0], n[1], n[2], n[3]), true);
        break;
      case 'o': if (n.size() > 2) s.circle(p[0], std::max(n[2] * k, 0.95), line()); break;
      case 'd':
        if (n.size() < 3) break;
        if (old && n[2] >= 1.5) { p.resize(1); goto grip; }
        s.circle(p[0], std::max(n[2] * k, 0.95), line());
        break;
      case 'g': grip: {
        const double r = (small ? 1.35 : 1.7) * fine;
        const std::vector<P2> q{{p[0].x - r, p[0].y - r}, {p[0].x + r, p[0].y - r}, {p[0].x + r, p[0].y + r}, {p[0].x - r, p[0].y + r}};
        s.fill(q, pal.back);
        s.stroke(q, true, (small ? 1.0 : 1.15) * fine, line(), 1, Cap::Butt, true);
        break;
      }
      case 'q': case 'w': {
        std::vector<P2> b;
        for (std::size_t i = 0; i + 3 < p.size(); i += 3)
          for (int j = i ? 1 : 0; j <= 20; ++j) {
            const double v = j / 20.0, w = 1 - v;
            b.push_back({w * w * w * p[i].x + 3 * w * w * v * p[i + 1].x + 3 * w * v * v * p[i + 2].x + v * v * v * p[i + 3].x,
                         w * w * w * p[i].y + 3 * w * w * v * p[i + 1].y + 3 * w * v * v * p[i + 2].y + v * v * v * p[i + 3].y});
          }
        draw(b, false);
        break;
      }
      case 'a': {
        if (n.size() < 5) break;
        double to = n[4];
        if (to < n[3]) to += 360;
        draw(ring(n[0], n[1], n[2], n[2], n[3], to), false);
        break;
      }
      case 'A': case 'D': {
        if (p.size() < 2) break;
        const double a = std::atan2(p[1].y - p[0].y, p[1].x - p[0].x), ux = std::cos(a) * hd * 0.8, uy = std::sin(a) * hd * 0.8;
        const bool both = c == 'D';
        std::vector<P2> q{{p[0].x + (both ? ux : 0), p[0].y + (both ? uy : 0)}, {p[1].x - ux, p[1].y - uy}};
        if (dash) draw(q, false);
        else s.stroke(q, false, lw, line(), 1, Cap::Butt, true);
        head(s, p[1], a, hd, hw, line());
        if (both) head(s, p[0], a + kPi, hd, hw, line());
        break;
      }
      case 'H': if (n.size() > 2) head(s, p[0], n[2] * kPi / 180, hd, hw, line()); break;
      case 'K': {                                       // the mouse pointer
        if (p.empty()) break;
        std::vector<P2> q;
        for (P2 d : {P2{0, 0}, {0, 10.2}, {2.6, 7.9}, {4.6, 12}, {6.6, 11}, {4.7, 7.1}, {8, 6.8}}) q.push_back({p[0].x + d.x * k, p[0].y + d.y * k});
        s.stroke(q, true, lw + 2.2 * fine, pal.back, 1, Cap::Butt, true);
        s.fill(q, pal.dark ? pal.edge : pal.back);
        s.stroke(q, true, lw * 0.85, pal.dark ? pal.back : pal.edge, 1, Cap::Butt, true);
        break;
      }
      default: break;
    }
  }
}

// ---- path drawings: styles 1 to 5 -----------------------------------------------------------------------------------
//
// Parts are split by "|": a letter that says what the part is, "-" for dashes, then a path as in SVG (or, for rings, their
// middles). k line, n line of what the tool makes, x of what it takes away, q dot; K N closed shapes; i j lines inside a
// shape (j new); F a new shape without an outline; b bold bands; o p rings (p at what is new).
struct Outline { std::vector<P2> p; bool closed = false; };
struct Part { char role = 'k'; bool dash = false; std::vector<Outline> lines; };

std::vector<Outline> readPath(const char* t) {
  std::vector<Outline> out;
  P2 at, from, ctrl;
  char cmd = 0, before = 0;
  auto more = [&] { while (*t == ' ' || *t == ',') ++t; return (*t >= '0' && *t <= '9') || *t == '-' || *t == '.' || *t == '+'; };
  auto num = [&] {                                     // "8.5.7" is two numbers, as in SVG
    while (*t == ' ' || *t == ',') ++t;
    double sign = 1, v = 0, f = 0.1;
    if (*t == '-' || *t == '+') sign = *t++ == '-' ? -1 : 1;
    while (*t >= '0' && *t <= '9') v = v * 10 + (*t++ - '0');
    if (*t == '.') for (++t; *t >= '0' && *t <= '9'; f /= 10) v += (*t++ - '0') * f;
    return v * sign;
  };
  auto flag = [&] { while (*t == ' ' || *t == ',') ++t; return *t++ == '1'; };   // may stand against the next number
  auto line = [&](P2 q) { if (out.empty() || out.back().closed) out.push_back({{at}, false}); out.back().p.push_back(q); at = q; };
  while (*t) {
    if (!more()) {
      if (!*t) break;
      cmd = *t++;
      if (cmd == 'z' || cmd == 'Z') { if (!out.empty()) out.back().closed = true; at = from; before = cmd; continue; }
    }
    const bool rel = cmd >= 'a';
    const P2 o = rel ? at : P2{};
    switch (cmd & ~32) {
      case 'M': {
        const double x = num(), y = num();
        at = from = {o.x + x, o.y + y};
        out.push_back({{at}, false});
        cmd = rel ? 'l' : 'L';                          // further pairs are lines
        break;
      }
      case 'L': { const double x = num(), y = num(); line({o.x + x, o.y + y}); break; }
      case 'H': { const double x = num(); line({o.x + x, at.y}); break; }
      case 'V': { const double y = num(); line({at.x, o.y + y}); break; }
      case 'C': case 'S': {
        P2 a = at;
        if ((cmd & ~32) == 'C') { const double x = num(), y = num(); a = {o.x + x, o.y + y}; }
        else if ((before & ~32) == 'C' || (before & ~32) == 'S') a = {2 * at.x - ctrl.x, 2 * at.y - ctrl.y};
        const double bx = num(), by = num(), ex = num(), ey = num();
        const P2 b{o.x + bx, o.y + by}, e{o.x + ex, o.y + ey}, s = at;
        for (int i = 1; i <= 14; ++i) {
          const double v = i / 14.0, w = 1 - v;
          line({w * w * w * s.x + 3 * w * w * v * a.x + 3 * w * v * v * b.x + v * v * v * e.x, w * w * w * s.y + 3 * w * w * v * a.y + 3 * w * v * v * b.y + v * v * v * e.y});
        }
        ctrl = b;
        break;
      }
      case 'A': {
        double rx = std::fabs(num()), ry = std::fabs(num());
        const double turn = num() * kPi / 180;
        const bool big = flag(), sweep = flag();
        const double x = num(), y = num();
        const P2 s = at, e{o.x + x, o.y + y};
        if (rx < 1e-9 || ry < 1e-9) { line(e); break; }
        const double ct = std::cos(turn), st = std::sin(turn), dx = (s.x - e.x) / 2, dy = (s.y - e.y) / 2;
        const double ux = ct * dx + st * dy, uy = -st * dx + ct * dy, l = ux * ux / (rx * rx) + uy * uy / (ry * ry);
        if (l > 1) rx *= std::sqrt(l), ry *= std::sqrt(l);
        const double d = rx * rx * uy * uy + ry * ry * ux * ux, q = d > 0 ? std::sqrt(std::max(0.0, (rx * rx * ry * ry - d) / d)) * (big == sweep ? -1 : 1) : 0;
        const double cx = q * rx * uy / ry, cy = -q * ry * ux / rx;
        const double mx = ct * cx - st * cy + (s.x + e.x) / 2, my = st * cx + ct * cy + (s.y + e.y) / 2;
        const double a0 = std::atan2((uy - cy) / ry, (ux - cx) / rx);
        double a1 = std::atan2((-uy - cy) / ry, (-ux - cx) / rx);
        if (sweep && a1 <= a0) a1 += 2 * kPi;
        if (!sweep && a1 >= a0) a1 -= 2 * kPi;
        const int n = std::max(3, int(std::ceil(std::fabs(a1 - a0) / 0.2)));
        for (int i = 1; i <= n; ++i) {
          const double w = a0 + (a1 - a0) * i / n, px = rx * std::cos(w), py = ry * std::sin(w);
          line(i == n ? e : P2{ct * px - st * py + mx, st * px + ct * py + my});
        }
        break;
      }
      default: return out;                              // nothing this reads
    }
    before = cmd;
  }
  std::erase_if(out, [](auto& l) { return l.p.size() < 2; });
  return out;
}

std::vector<Part> readParts(const char* t) {
  std::vector<Part> out;
  for (const char* e; *t; t = *e ? e + 1 : e) {
    e = t;
    while (*e && *e != '|') ++e;
    std::string s(t, e);
    Part p;
    p.role = s[0];
    std::size_t i = 1;
    if (s.size() > 1 && s[1] == '-') p.dash = true, i = 2;
    if (p.role == 'o' || p.role == 'p') {
      Outline mids;
      char* q = s.data() + i;
      for (;;) {
        char* r;
        const double x = std::strtod(q, &r);
        if (r == q) break;
        const double y = std::strtod(r, &q);
        mids.p.push_back({x, y});
      }
      p.lines = {mids};
    } else p.lines = readPath(s.c_str() + i);
    out.push_back(std::move(p));
  }
  return out;
}

bool inside(const std::vector<P2>& p, P2 q) {
  bool in = false;
  for (std::size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
    if ((p[i].y > q.y) != (p[j].y > q.y) && q.x < (p[j].x - p[i].x) * (q.y - p[i].y) / (p[j].y - p[i].y) + p[i].x) in = !in;
  return in;
}

// Corners of a straight-sided outline, rounded as the Sketch icons have them.
std::vector<P2> softened(const std::vector<P2>& p, bool closed, double radius) {
  std::vector<P2> out;
  const std::size_t n = p.size();
  for (std::size_t i = 0; i < n; ++i) {
    if (!closed && (i == 0 || i + 1 == n)) { out.push_back(p[i]); continue; }
    const P2 a = p[(i + n - 1) % n], b = p[i], c = p[(i + 1) % n];
    const double la = std::hypot(a.x - b.x, a.y - b.y), lc = std::hypot(c.x - b.x, c.y - b.y), r = std::min(radius, 0.4 * std::min(la, lc));
    if (r < 0.2) { out.push_back(b); continue; }
    const P2 s{b.x + (a.x - b.x) / la * r, b.y + (a.y - b.y) / la * r}, e{b.x + (c.x - b.x) / lc * r, b.y + (c.y - b.y) / lc * r};
    for (int k = 0; k <= 5; ++k) {
      const double v = k / 5.0, w = 1 - v;
      out.push_back({w * w * s.x + 2 * w * v * b.x + v * v * e.x, w * w * s.y + 2 * w * v * b.y + v * v * e.y});
    }
  }
  return out;
}

// An older letter drawing as parts, so that it takes the pen of the chosen style.
std::vector<Part> oldParts(const char* t) {
  std::vector<Part> out;
  bool made = false, dash = false;
  auto add = [&](char ink, char fresh, std::vector<P2> p, bool closed) {
    if (p.size() < 2) return;
    char role = made ? fresh : ink;
    // A line that runs inside a shape already drawn is a line of that shape.
    if (role == 'k' || role == 'n')
      for (auto& k : out)
        if (k.role == 'K' || k.role == 'N') {
          int in = 0, of = 0;
          for (std::size_t i = 0; i + 1 < p.size(); ++i)
            for (double v : {0.3, 0.7}) in += inside(k.lines[0].p, {p[i].x + (p[i + 1].x - p[i].x) * v, p[i].y + (p[i + 1].y - p[i].y) * v}), ++of;
          if (in * 10 > of * 8) { role = role == 'k' ? 'i' : 'j'; break; }
        }
    out.push_back({role, dash, {{std::move(p), closed}}});
  };
  auto ring = [](double x, double y, double a, double b, double from, double to) {
    std::vector<P2> p;
    const int n = std::max(10, int(std::fabs(to - from) / 8));
    for (int i = 0; i <= n; ++i) { const double w = (from + (to - from) * i / n) * kPi / 180; p.push_back({x + a * std::cos(w), y + b * std::sin(w)}); }
    return p;
  };
  while (*t) {
    const char c = *t++;
    if (c == ' ') continue;
    if (c == '!') { made = true; continue; }
    if (c == '.') { made = false; continue; }
    if (c == '-') { dash = true; continue; }
    if (c == '=') { dash = false; continue; }
    std::vector<double> n;
    for (;;) {
      while (*t == ' ') ++t;
      if (!(*t >= '0' && *t <= '9') && !(*t == '-' && t[1] >= '0' && t[1] <= '9')) break;
      char* e;
      n.push_back(std::strtod(t, &e));
      t = e;
    }
    std::vector<P2> p;
    for (std::size_t i = 0; i + 1 < n.size(); i += 2) p.push_back({n[i], n[i + 1]});
    if (c == 'l') add('k', 'n', p.size() > 3 ? softened(p, false, 0.9) : p, false);
    else if (c == 'z' && p.size() > 2) add('K', 'N', softened(p, true, 1.1), true);
    else if (c == 'f' && p.size() > 2) add('q', 'Q', softened(p, true, 0.6), true);
    else if ((c == 'r' || c == 'b') && n.size() > 3) {
      const std::vector<P2> b{{n[0], n[1]}, {n[2], n[1]}, {n[2], n[3]}, {n[0], n[3]}};
      if (c == 'r') add('K', 'N', softened(b, true, 1.6), true);
      else add('q', 'Q', softened(b, true, 0.7), true);
    } else if (c == 'c' && n.size() > 2) add('K', 'N', ring(n[0], n[1], n[2], n[2], 0, 360), true);
    else if (c == 'e' && n.size() > 3) add('K', 'N', ring(n[0], n[1], n[2], n[3], 0, 360), true);
    else if (c == 'a' && n.size() > 4) add('k', 'n', ring(n[0], n[1], n[2], n[2], n[3], n[4] < n[3] ? n[4] + 360 : n[4]), false);
    else if (c == 'd' && n.size() > 2) {
      if (n[2] < 1.5) add('q', 'Q', ring(n[0], n[1], n[2], n[2], 0, 360), true);
      else out.push_back({made ? 'p' : 'o', false, {{{p[0]}, false}}});
    } else if (c == 'q' && p.size() > 3) {
      std::vector<P2> b;
      for (int j = 0; j <= 18; ++j) {
        const double v = j / 18.0, w = 1 - v;
        b.push_back({w * w * w * p[0].x + 3 * w * w * v * p[1].x + 3 * w * v * v * p[2].x + v * v * v * p[3].x, w * w * w * p[0].y + 3 * w * w * v * p[1].y + 3 * w * v * v * p[2].y + v * v * v * p[3].y});
      }
      add('k', 'n', b, false);
    }
  }
  return out;
}

struct Pens { Rgb3 ink, made, cut, back, paleInk, paleMade, oldLight, oldDark, newLight, newDark, solid; };
Pens pens(bool dark, std::uint32_t accent) {
  Pens p = dark ? Pens{hex(0xeceef2), hex(0x6db0ff), hex(0xff8b82), hex(0x2c333d), hex(0x4a525e), hex(0x2f5686), hex(0x8d97a5), hex(0x4b5461), hex(0x8fc3ff), hex(0x2b62a6), hex(0xd6dae1)}
                : Pens{hex(0x1a1c22), hex(0x1f6fd0), hex(0xc8322b), hex(0xffffff), hex(0xe6e9ee), hex(0xcfe1fa), hex(0xfafbfc), hex(0xc3cad3), hex(0xdcebfd), hex(0x5c9ae6), hex(0x3b414c)};
  if (accent) {
    const Rgb3 c = hex(accent), white{1, 1, 1};
    p.made = c, p.paleMade = mix(c, p.back, dark ? 0.55 : 0.78);
    p.newLight = mix(c, white, dark ? 0.3 : 0.82), p.newDark = mix(c, dark ? p.back : white, dark ? 0.4 : 0.3);
  }
  return p;
}

void pathDrawing(Sheet& s, const std::vector<Part>& parts, int px, Style style, const Pens& c) {
  const double k = px / 24.0;
  const bool small = px <= 20, solid = style == Style::Solid;
  const double w = (style == Style::Shade ? (small ? 1.5 : 1.35) : small ? 1.7 : 1.6) * k;
  const bool plain = style == Style::Line || style == Style::Soft;
  const Rgb3 made = plain ? c.ink : c.made, cut = style == Style::Line ? c.ink : c.cut;
  auto scaled = [&](const Outline& l) { std::vector<P2> p = l.p; for (auto& q : p) q.x *= k, q.y *= k; return p; };
  auto pen = [&](const Part& t, double width, Rgb3 col) {
    for (auto& l : t.lines) {
      if (t.dash) s.dashes(scaled(l), l.closed, width, col, 1, {2.9 * k, 2.4 * k});
      else s.stroke(scaled(l), l.closed, width, col, 1, Cap::Round, false);
    }
  };
  for (auto& t : parts) {
    if (t.role == 'o' || t.role == 'p') {
      for (P2 q : t.lines[0].p) {
        q = {q.x * k, q.y * k};
        if (solid) s.circle(q, 2.8 * k, c.back), s.circle(q, 1.9 * k, t.role == 'o' ? c.ink : c.solid);
        else s.circle(q, 1.8 * k + w / 2, c.ink), s.circle(q, 1.8 * k - w / 2, c.back);
      }
      continue;
    }
    std::vector<std::vector<P2>> shape;
    for (auto& l : t.lines) shape.push_back(scaled(l));
    if (t.role == 'q' || t.role == 'Q') { const Rgb3 f = t.role == 'q' ? c.ink : made; s.fill(shape, [&](P2) { return f; }); continue; }
    if (t.role == 'K' || t.role == 'N' || t.role == 'F') {
      const bool old = t.role == 'K';
      if (solid) {
        const Rgb3 f = old ? c.solid : c.made;
        if (t.dash) { pen(t, 1.8 * k, f); continue; }
        pen(t, 1.1 * k, c.back);
        s.fill(shape, [&](P2) { return f; });
        for (auto& l : t.lines) s.stroke(scaled(l), l.closed, 0.5 * k, c.back, 1, Cap::Round, false);
        continue;
      }
      if (style == Style::Shade) {                      // light from the upper left
        const Rgb3 a = old ? c.oldLight : c.newLight, b = old ? c.oldDark : c.newDark;
        s.fill(shape, [&](P2 q) { return mix(a, b, std::clamp(((q.x / k - 5) * 12 + (q.y / k - 3) * 18) / (12 * 12 + 18 * 18), 0.0, 1.0)); });
      } else if (style == Style::Soft) s.fill(shape, [&](P2) { return old ? c.paleInk : c.paleMade; });
      else if (t.role != 'F') s.fill(shape, [&](P2) { return c.back; });     // it hides what is behind it
      if (t.role != 'F') pen(t, w, style == Style::Colour && !old ? c.made : c.ink);
      continue;
    }
    if (t.role == 'b') { pen(t, 2 * k, solid ? c.back : plain ? c.ink : c.made); continue; }
    const bool within = t.role == 'i' || t.role == 'j';
    if (solid) { pen(t, (within ? 1.4 : 2.1) * k, within ? c.back : t.role == 'n' ? c.made : t.role == 'x' ? c.cut : c.solid); continue; }
    pen(t, within && style == Style::Shade ? w * 0.8 : w, t.role == 'n' || t.role == 'j' ? made : t.role == 'x' ? cut : c.ink);
  }
}

// ---- models -----------------------------------------------------------------------------------------------------

const V3 kLight = unit({-0.55, -0.62, 0.95});
const V3 kView{std::sin(kAz) * std::cos(kEl), -std::cos(kAz) * std::cos(kEl), std::sin(kEl)};

void modelDrawing(Sheet& s, const Model& g, int px, const Palette& pal) {
  const bool small = px <= 22;
  const double fine = std::max(1.0, px / 32.0);
  double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
  auto see = [&](V3 p) { const V3 q = project(p); x0 = std::min(x0, q.x), x1 = std::max(x1, q.x), y0 = std::min(y0, q.y), y1 = std::max(y1, q.y); };
  for (auto& it : g.items) {
    if (it.kind == Model::Item::Surf) for (int i = 0; i <= 12; ++i) for (int j = 0; j <= 8; ++j) see(it.f(i / 12.0, j / 8.0));
    double fat = it.kind == Model::Item::Tube ? it.w / 2 : 0;
    for (auto& p : it.p) {
      const V3 q = project(p);
      x0 = std::min(x0, q.x - fat), x1 = std::max(x1, q.x + fat), y0 = std::min(y0, q.y - fat), y1 = std::max(y1, q.y + fat);
    }
  }
  for (auto& p : g.extra) see(p);
  const double m = (small ? 1.3 : 1.9) * fine, u = px / 24.0;
  const double bx = g.box[0] * u, by = g.box[1] * u, bw = (g.box[2] - g.box[0]) * u, bh = (g.box[3] - g.box[1]) * u;
  const double k = std::min((bw - 2 * m) / std::max(x1 - x0, 1e-6), (bh - 2 * m) / std::max(y1 - y0, 1e-6));
  // Low, wide models are seen a little more from above.
  const double ky = x1 - x0 > 1.2 * (y1 - y0) ? std::min(k * 1.38, (bh - 2 * m) / std::max(y1 - y0, 1e-6)) : k;
  const double ox = bx + bw / 2 - (x0 + x1) / 2 * k, oy = by + bh / 2 - (y0 + y1) / 2 * ky;
  auto at = [&](V3 p) { const V3 q = project(p); return P2{ox + q.x * k, oy + q.y * ky}; };
  auto all = [&](const std::vector<V3>& p) { std::vector<P2> q; for (auto& v : p) q.push_back(at(v)); return q; };
  const double lw = (small ? 1.05 : 1.2) * fine;
  const std::vector<double> dash{(small ? 2.2 : 2.6) * fine, (small ? 1.6 : 1.9) * fine};

  for (auto& it : g.items) switch (it.kind) {
    case Model::Item::Surf: {
      const auto& l = it.look;
      int nu = l.nu, nv = l.nv;
      if (small) nu = std::max(1, int(std::lround(nu * 0.7))), nv = std::max(1, int(std::lround(nv * 0.7)));
      const Rgb3 edge = l.t == Tone::New ? pal.newEdge : l.t == Tone::Cut ? pal.cut : pal.edge;
      if (l.t != Tone::Cut || l.band) {
        struct Facet { double away; std::vector<P2> p; Rgb3 c; };
        std::vector<Facet> fs;
        for (int i = 0; i < nu; ++i)
          for (int j = 0; j < nv; ++j) {
            const V3 c[4] = {it.f(double(i) / nu, double(j) / nv), it.f(double(i + 1) / nu, double(j) / nv), it.f(double(i + 1) / nu, double(j + 1) / nv), it.f(double(i) / nu, double(j + 1) / nv)};
            const V3 a{c[2].x - c[0].x, c[2].y - c[0].y, c[2].z - c[0].z}, b{c[3].x - c[1].x, c[3].y - c[1].y, c[3].z - c[1].z};
            V3 n = unit({a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x});
            if (dot(n, kView) < 0) n = {-n.x, -n.y, -n.z};
            const double sh = 0.06 + 0.94 * std::pow(std::max(0.0, dot(n, kLight)), 1.15);
            double away = 0;
            for (auto& q : c) away += project(q).z / 4;
            fs.push_back({away, all({c[0], c[1], c[2], c[3]}), l.band ? l.band((i + 0.5) / nu, (j + 0.5) / nv, sh, pal) : pal.shade(l.t, sh)});
          }
        std::stable_sort(fs.begin(), fs.end(), [](auto& a, auto& b) { return a.away > b.away; });
        for (auto& f : fs) {
          s.fill(f.p, f.c, l.see);
          if (l.see >= 1) s.stroke(f.p, true, 0.35, f.c, 1, Cap::Butt, false);      // no seams between them
        }
      }
      if (!small || std::max(l.iu, l.iv) >= 3)
        for (int way = 0; way < 2; ++way) {
          const int cells = small ? std::min(way ? l.iv : l.iu, 3) : way ? l.iv : l.iu;
          for (int r = 1; r < cells; ++r) {
            std::vector<V3> p;
            for (int j = 0; j <= 16; ++j) p.push_back(way ? it.f(j / 16.0, double(r) / cells) : it.f(double(r) / cells, j / 16.0));
            s.stroke(all(p), false, lw * 0.62, edge, 0.75, Cap::Round, false);
          }
        }
      for (const char* e = l.edges; *e; ++e) {
        std::vector<V3> p;
        const int n = *e == '0' || *e == '2' ? 24 : 16;
        for (int j = 0; j <= n; ++j) {
          const double t = double(j) / n;
          p.push_back(*e == '0' ? it.f(t, 0) : *e == '1' ? it.f(1, t) : *e == '2' ? it.f(t, 1) : it.f(0, t));
        }
        if (l.dash) s.dashes(all(p), false, lw, edge, 1, dash);
        else s.stroke(all(p), false, lw, edge, 1, Cap::Round, false);
      }
      break;
    }
    case Model::Item::Path:
      if (it.dash) s.dashes(all(it.p), false, lw * 1.45 * it.w, pal.line(it.line), 1, {2.4 * fine, 1.8 * fine});
      else s.stroke(all(it.p), false, lw * 1.45 * it.w, pal.line(it.line), 1, Cap::Round, false);
      break;
    case Model::Item::Points: {
      const double r = (small ? 1.45 : 1.75) * fine;
      for (auto& v : it.p) {
        const P2 q = at(v);
        const std::vector<P2> b{{q.x - r, q.y - r}, {q.x + r, q.y - r}, {q.x + r, q.y + r}, {q.x - r, q.y + r}};
        s.fill(b, pal.back);
        s.stroke(b, true, (small ? 1.05 : 1.2) * fine, pal.line(it.line), 1, Cap::Butt, true);
      }
      break;
    }
    case Model::Item::Arrow: case Model::Item::Bow: {
      std::vector<P2> p = all(it.p);
      const double h = (small ? 3.9 : 5.0) * fine, w = (small ? 1.6 : 2.0) * fine;
      const Rgb3 c = pal.line(it.line);
      auto end = [&](bool last) {
        const P2 tip = last ? p.back() : p.front();
        // Back along the line to where the arrowhead starts.
        while (p.size() > 2) {
          const P2 q = last ? p[p.size() - 2] : p[1];
          if (std::hypot(q.x - tip.x, q.y - tip.y) >= h * 0.9) break;
          last ? p.pop_back() : void(p.erase(p.begin()));
        }
        const P2 q = last ? p[p.size() - 2] : p[1];
        const double a = std::atan2(tip.y - q.y, tip.x - q.x);
        (last ? p.back() : p.front()) = {tip.x - std::cos(a) * h * 0.8, tip.y - std::sin(a) * h * 0.8};
        return std::pair{tip, a};
      };
      const auto a = end(true);
      std::pair<P2, double> b;
      if (it.both) b = end(false);
      s.stroke(p, false, lw * 1.3 * it.w, c, 1, Cap::Butt, false);
      head(s, a.first, a.second, h, w, c);
      if (it.both) head(s, b.first, b.second, h, w, c);
      break;
    }
    case Model::Item::Tube: {
      const std::vector<P2> p = all(it.p);
      const double w = std::max(it.w * k, 3 * lw);
      s.stroke(p, false, w + lw, it.look.t == Tone::New ? pal.newEdge : pal.edge, 1, Cap::Butt, false);
      constexpr int rings = 5;
      for (int i = 0; i < rings; ++i) {                 // lighter towards the light, up and to the left
        const double t = double(i) / (rings - 1), r = (w - lw) * (1 - 0.8 * t), d = w * 0.17 * t;
        std::vector<P2> q = p;
        for (auto& v : q) v.x -= d * 0.6, v.y -= d;
        s.stroke(q, false, r, pal.shade(it.look.t, 0.22 + 0.62 * t), 1, Cap::Butt, false);
      }
      break;
    }
    case Model::Item::Mark: {
      const double r = (small ? 2.4 : 3.2) * fine, x = px - r - 1.2 * fine, y = r + 1.2 * fine, w = lw * 1.5;
      s.fill({{x - r - fine, y - r - fine}, {x + r + fine, y - r - fine}, {x + r + fine, y + r + fine}, {x - r - fine, y + r + fine}}, pal.back);
      const Rgb3 c = pal.line(it.line);
      if (it.what == 'x') {
        const double q = r * 0.78;
        s.stroke({{x - q, y - q}, {x + q, y + q}}, false, w, c, 1, Cap::Butt, false);
        s.stroke({{x - q, y + q}, {x + q, y - q}}, false, w, c, 1, Cap::Butt, false);
        break;
      }
      s.stroke({{x - r, y}, {x + r, y}}, false, w, c, 1, Cap::Butt, false);
      if (it.what == '+') s.stroke({{x, y - r}, {x, y + r}}, false, w, c, 1, Cap::Butt, false);
      break;
    }
    case Model::Item::Letters: letterDrawing(s, it.text.c_str(), px, pal, false); break;
  }
}

}  // namespace

Rgb3 Palette::line(Line k) const {
  switch (k) {
    case Line::Edge: return edge;
    case Line::NewEdge: return newEdge;
    case Line::Accent: return accent;
    case Line::Cut: return cut;
    default: return pick;
  }
}
Rgb3 Palette::shade(Tone t, double s) const {
  const Rgb3* c = t == Tone::New ? made : t == Tone::Cut ? cut3 : old;
  s = std::clamp(s, 0.0, 1.0);
  return s < 0.5 ? mix(c[0], c[1], s * 2) : mix(c[1], c[2], s * 2 - 1);
}
const Palette& palette(bool dark) {
  static const Palette light{{hex(0x8b949e), hex(0xc0c7ce), hex(0xeef1f3)}, {hex(0x2c5f8f), hex(0x6d9fca), hex(0xcfe2f2)}, {hex(0x9c3a2e), hex(0xd9897d), hex(0xf6dcd7)},
                             hex(0x2a3036), hex(0x1d4a75), hex(0x1b1f23), hex(0x1f66a8), hex(0xb23a2c), hex(0xffffff), hex(0xe2e6ea), hex(0xc9deef), hex(0xf3dcd8), false};
  static const Palette night{{hex(0x59636e), hex(0x8f9aa5), hex(0xccd3da)}, {hex(0x2f6ea6), hex(0x69a7dc), hex(0xbfe0fb)}, {hex(0x8a3a30), hex(0xc9766a), hex(0xf0b7ae)},
                             hex(0xdfe5ea), hex(0x9fd0f8), hex(0xffffff), hex(0x74b8f2), hex(0xf0897a), hex(0x2c333d), hex(0x454f5b), hex(0x2a567f), hex(0x5b3532), true};
  return dark ? night : light;
}

V3 project(V3 p) {
  const double y = p.y * 1.18, z = p.z * 1.12;
  const double x = p.x * std::cos(kAz) + y * std::sin(kAz), d = -p.x * std::sin(kAz) + y * std::cos(kAz);
  return {x, -(z * std::cos(kEl) + d * std::sin(kEl)), d * std::cos(kEl) - z * std::sin(kEl)};
}

Model& Model::surf(Surface f, SurfaceLook k) { Item i{.kind = Item::Surf, .f = std::move(f), .look = std::move(k)}; items.push_back(std::move(i)); return *this; }
Model& Model::curve(Curve f, Line k, double w, bool dash, int n) {
  std::vector<V3> p;
  for (int i = 0; i <= n; ++i) p.push_back(f(double(i) / n));
  return path(std::move(p), k, w, dash);
}
Model& Model::path(std::vector<V3> p, Line k, double w, bool dash) { Item i{.kind = Item::Path, .p = std::move(p)}; i.line = k, i.w = w, i.dash = dash; items.push_back(std::move(i)); return *this; }
Model& Model::points(std::vector<V3> p, Line k) { Item i{.kind = Item::Points, .p = std::move(p)}; i.line = k; items.push_back(std::move(i)); return *this; }
Model& Model::arrow(V3 a, V3 b, Line k, double w, bool both) { Item i{.kind = Item::Arrow, .p = {a, b}}; i.line = k, i.w = w, i.both = both; items.push_back(std::move(i)); return *this; }
Model& Model::bow(Curve f, Line k, double w, bool both) {
  Item i{.kind = Item::Bow};
  for (int j = 0; j <= 24; ++j) i.p.push_back(f(j / 24.0));
  i.line = k, i.w = w, i.both = both;
  items.push_back(std::move(i));
  return *this;
}
Model& Model::tube(Curve f, double width, Tone t, int n) {
  Item i{.kind = Item::Tube};
  for (int j = 0; j <= n; ++j) i.p.push_back(f(double(j) / n));
  i.w = width, i.look.t = t;
  items.push_back(std::move(i));
  return *this;
}
Model& Model::mark(char what, Line k) { Item i{.kind = Item::Mark}; i.what = what, i.line = k; items.push_back(std::move(i)); return *this; }
Model& Model::letters(std::string s) { Item i{.kind = Item::Letters}; i.text = std::move(s); items.push_back(std::move(i)); return *this; }
Model& Model::fit(double x0, double y0, double x1, double y1) { box[0] = x0, box[1] = y0, box[2] = x1, box[3] = y1; return *this; }
Model& Model::reach(std::vector<V3> p) { extra.insert(extra.end(), p.begin(), p.end()); return *this; }

const char* styleName(Style s) {
  static const char* n[] = {"Sketch line", "Line and colour", "Soft fill", "Sketch and shade", "Solid", "Shaded shapes"};
  return n[std::clamp(int(s), 0, kStyles - 1)];
}
const char* styleTip(Style s) {
  static const char* n[] = {"One line, the same as the Sketch screen", "The Sketch line, with colour for what a tool makes and red for what it takes away",
                            "The Sketch line with a pale tint inside the shapes", "The Sketch shapes with light and dark inside", "Filled shapes with no outline",
                            "Small models under one light, and fine drafting lines"};
  return n[std::clamp(int(s), 0, kStyles - 1)];
}

std::string draftDrawing(const std::string& name) {
  static const std::unordered_map<std::string, const char*> m = {
      {"LINE", "Line"}, {"PLINE", "Polyline"}, {"CIRCLE", "Circle"}, {"ARC", "Arc"}, {"RECTANG", "Rectangle"}, {"POLYGON", "Polygon"},
      {"ELLIPSE", "Ellipse"}, {"SPLINE", "Spline"}, {"POINT", "Point"}, {"XLINE", "XLine"}, {"RAY", "Ray"}, {"DONUT", "Donut"},
      {"REVCLOUD", "RevCloud"}, {"WIPEOUT", "Wipeout"}, {"HATCH", "Hatch"}, {"MLINE", "MLine"}, {"NEST", "Nest"}, {"DIVIDE", "Divide"},
      {"MEASURE", "MeasureAlong"}, {"ERASE", "Erase"}, {"MOVE", "Move"}, {"COPY", "Copy"}, {"MIRROR", "Mirror"}, {"ROTATE", "Rotate"},
      {"SCALE", "Scale"}, {"STRETCH", "Stretch"}, {"OFFSET", "Offset"}, {"TRIM", "Trim"}, {"FILLET", "Fillet"}, {"BREAK", "Break"},
      {"JOIN", "Join"}, {"EXPLODE", "Explode"}, {"ARRAY", "Array"}, {"MATCHPROP", "MatchProp"}, {"TEXT", "Text"}, {"MTEXT", "Text"},
      {"DIM", "Dim"}, {"DIMLINEAR", "DimLinear"}, {"MLEADER", "Leader"}, {"TABLE", "Table"}, {"LAYER", "Layers"}, {"LAYOFF", "LayerOff"},
      {"LAYISO", "LayerIso"}, {"LAYFRZ", "LayerFreeze"}, {"LAYLCK", "LayerLock"}, {"LAYMCUR", "LayerCurrent"}, {"LAYMCH", "LayerMatch"},
      {"BLOCK", "Block"}, {"INSERT", "Insert"}, {"ATTDEF", "Attribute"}, {"REFEDIT", "RefEdit"}, {"DIST", "Measure"}, {"FIND", "FindText"},
      {"QSELECT", "QuickSelect"}, {"SELECTALL", "SelectAll"}, {"PASTECLIP", "Paste"}, {"NEW", "New"}, {"OPEN", "Open"}, {"SAVE", "Save"},
      {"PLOT", "Print"}, {"UNDO", "Undo"}, {"REDO", "Redo"},
      // Only in the drafting sheet of the sixth style.
      {"BREAKATPOINT", "BreakAt"}, {"LENGTHEN", "Lengthen"}, {"ALIGN", "Align"}, {"PEDIT", "EditPoly"}, {"REVERSE", "Reverse"},
      {"OVERKILL", "Overkill"}, {"DRAWORDER", "DrawOrder"}, {"GROUP", "Group"}, {"UNGROUP", "Ungroup"}, {"CUTCLIP", "Cut"}, {"COPYCLIP", "CopyBase"}};
  const auto it = m.find(name);
  return it == m.end() ? name : it->second;
}

bool drawn(const std::string& name) { return paths(name) != nullptr; }

std::vector<std::uint32_t> picture(const Ask& a) {
  const int px = std::clamp(a.px, 8, 256);
  Sheet s(px);
  if (a.style == Style::Shapes) {
    Palette pal = palette(a.dark);
    if (a.accent) {
      const Pens p = pens(a.dark, a.accent);
      const Rgb3 deep = mix(p.made, a.dark ? Rgb3{1, 1, 1} : Rgb3{}, 0.35);
      pal.made[0] = mix(p.made, Rgb3{}, 0.25), pal.made[1] = mix(p.made, Rgb3{1, 1, 1}, 0.3), pal.made[2] = mix(p.made, Rgb3{1, 1, 1}, 0.8);
      pal.newEdge = deep, pal.accent = p.made, pal.paleNew = p.paleMade;
    }
    if (auto* m = model(a.name)) modelDrawing(s, (*m)(), px, pal);
    else if (auto* l = letters(a.name)) letterDrawing(s, l, px, pal, false);
    else if (a.old) letterDrawing(s, a.old, px, pal, true);
    else return {};
    return s.pixels();
  }
  if (auto* p = paths(a.name)) pathDrawing(s, readParts(p), px, a.style, pens(a.dark, a.accent));
  else if (a.old) pathDrawing(s, oldParts(a.old), px, a.style, pens(a.dark, a.accent));
  else return {};
  return s.pixels();
}

}  // namespace ak::app::art
