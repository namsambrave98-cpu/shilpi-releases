#include <akriti/draft/display.hpp>

#include <akriti/draft/dims.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/hatch.hpp>

#include <algorithm>
#include <utility>
#include <filesystem>

namespace ak::draft {

std::uint32_t displayColor(const Props& p, const Tables& t, const DisplayOptions& o) {
  int i = p.color;
  std::optional<std::uint32_t> c = p.trueColor;
  if (!c && i == kByLayer) {
    if (auto* l = t.layer(p.layer)) i = l->color, c = l->trueColor;
    else i = 7;
  }
  if (!c && i == kByBlock) i = 7;
  std::uint32_t v = c ? *c : indexColor(i);
  auto lum = [](std::uint32_t q) { return 0.299 * (q >> 16 & 255) + 0.587 * (q >> 8 & 255) + 0.114 * (q & 255); };
  if (!c && i == 7) v = lum(o.background) > 128 ? 0x000000 : 0xFFFFFF;
  if (o.mono) v = 0x000000;
  else if (o.grey) { auto g = std::uint32_t(lum(v)); v = g << 16 | g << 8 | g; }
  std::uint32_t a = 255;
  int through = p.transparency;
  if (auto* l = through < 0 ? t.layer(p.layer) : nullptr) through = l->transparency;
  if (through > 0) a = std::uint32_t(255 * (100 - std::min(through, 90)) / 100);
  return a << 24 | (v & 255) << 16 | (v & 0xFF00) | (v >> 16 & 255);
}

void dashed(const std::vector<P2>& path, const std::vector<double>& pat, double scale, double pixel, const std::function<void(P2, P2)>& piece) {
  auto whole = [&] { for (std::size_t i = 0; i + 1 < path.size(); ++i) piece(path[i], path[i + 1]); };
  double period = 0, L = 0;
  for (double d : pat) period += std::fabs(d) * scale;
  for (std::size_t i = 0; i + 1 < path.size(); ++i) L += dist(path[i], path[i + 1]);
  if (pat.size() < 2 || period < pixel * 3 || period > L * 1.2 || L / period > 20000) return whole();
  const double first = std::max(pat[0], 0.0) * scale;
  double n = std::floor((L - first) / period);
  if (n < 1) return whole();
  // The odd length goes half to each end, onto the end dashes.
  double end = first + (L - first - n * period) / 2;
  std::size_t seg = 0;
  double at = 0;                                          // along the current segment
  auto walk = [&](double d, bool pen) {
    while (seg + 1 < path.size()) {
      double s = dist(path[seg], path[seg + 1]);
      double step = std::min(d, s - at);
      P2 u = s > 0 ? (path[seg + 1] - path[seg]) / s : P2{};
      if (pen) piece(path[seg] + u * at, path[seg] + u * (at + step));
      at += step;
      d -= step;
      if (at >= s - 1e-12 * L) ++seg, at = 0;
      if (d <= 1e-12 * L) return;
    }
  };
  walk(end, true);
  for (std::size_t k = 1; seg + 1 < path.size(); ++k) {
    double d = pat[k % pat.size()] * scale;
    bool last = double(k / pat.size()) >= n && k % pat.size() == 0;
    if (last) { walk(1e300, true); break; }
    if (d == 0) {
      double s = dist(path[seg], path[seg + 1]);
      P2 u = s > 0 ? (path[seg + 1] - path[seg]) / s : P2{};
      P2 p = path[seg] + u * at;
      piece(p - u * (pixel * 0.6), p + u * (pixel * 0.6));
    } else walk(std::fabs(d), d > 0);
  }
}

namespace {
struct Draw {
  const Tables& t;
  const DisplayOptions& o;
  std::vector<Piece>& out;
  std::vector<Picture>* pics = nullptr;
  std::uint32_t rgba = 0xFFFFFFFF;
  float width = 1;
  std::vector<std::vector<std::array<P2, 4>>> cuts{};     // clip areas we are inside of

  void line(P2 a, P2 b) {
    a = a - o.origin;
    b = b - o.origin;
    out.push_back({float(a.x), float(a.y), float(b.x), float(b.y), 0, 0, 0, 0, rgba, width});
  }
  void quad(P2 a, P2 b, P2 c, P2 d) {
    a = a - o.origin, b = b - o.origin, c = c - o.origin, d = d - o.origin;
    out.push_back({float(a.x), float(a.y), float(b.x), float(b.y), float(c.x), float(c.y), float(d.x), float(d.y), rgba, 0});
  }
  void path(const std::vector<P2>& p, const Entity& e) {
    const LinetypeDef* lt = type(e);
    if (!lt || lt->dashes.empty()) { for (std::size_t i = 0; i + 1 < p.size(); ++i) line(p[i], p[i + 1]); return; }
    dashed(p, lt->dashes, t.ltscale * e.props.ltscale * o.ltscale, o.pixel, [&](P2 a, P2 b) { line(a, b); });
  }
  const LinetypeDef* type(const Entity& e) const {
    std::string n = e.props.linetype;
    if (sameName(n, "ByLayer")) { auto* l = t.layer(e.props.layer); n = l ? l->linetype : ""; }
    if (n.empty() || sameName(n, "Continuous") || sameName(n, "ByBlock")) return nullptr;
    return t.linetype(n);
  }
  void area(const std::vector<std::vector<P2>>& loops) { for (auto& q : fillPieces(loops, false)) quad(q[0], q[1], q[2], q[3]); }

  void text(const Entity& e) {
    auto L = layoutText(e, t);
    const double h = L.height, px = h / o.pixel;
    if (px < 2.5) {                                       // too small to read: a faint bar
      std::uint32_t keep = rgba;
      rgba = (rgba & 0xFFFFFF) | 0x60000000;
      for (auto& l : L.lines) if (l.w > 0) {
        P2 a = L.place(P2{l.x, l.y}), b = L.place(P2{l.x + l.w, l.y}), u = polar({}, e.rotation + kPi / 2, h);
        quad(a, b, b + u, a + u);
      }
      rgba = keep;
      return;
    }
    const std::uint32_t own = rgba;
    // Letters with a colour of their own keep it.
    auto ink = [&](int color, const std::optional<std::uint32_t>& exact) {
      if (color < 0 && !exact) return own;
      Props p = e.props;
      p.trueColor = exact;
      if (color == kByBlock) p.color = e.props.color, p.trueColor = e.props.trueColor;
      else if (color >= 0) p.color = color;
      return displayColor(p, t, o);
    };
    L.letters([&](const TextLayout::Run& r, char32_t c, auto at) {
      if (c == ' ') return;
      rgba = ink(r.color, r.trueColor);
      const double size = r.height / o.pixel;
      const int detail = size < 14 ? 0 : size < 70 ? 1 : 2;
      if (r.font->stroke()) for (auto& s : r.font->strokes(c, detail)) for (std::size_t i = 0; i + 1 < s.size(); ++i) line(at(s[i]), at(s[i + 1]));
      else for (auto& q : r.font->fill(c, detail)) quad(at(q[0]), at(q[1]), at(q[2]), at(q[3]));
    });
    for (auto& r : L.rules) rgba = ink(r.color, r.trueColor), line(L.place(r.a), L.place(r.b));
    rgba = own;
  }

  void wide(const Entity& e) {
    // Each segment as pieces square to its path; neighbours share the slanted joint.
    const std::size_t n = e.v.size(), segs = e.closed ? n : n - 1;
    struct Sta { P2 a, b; double w0, w1; };
    std::vector<Sta> st;
    for (std::size_t i = 0; i < segs; ++i) {
      auto &a = e.v[i], &b = e.v[(i + 1) % n];
      auto p = flattenLoop({a, b}, false, o.pixel * 0.25);
      double L = 0, x = 0;
      for (std::size_t k = 0; k + 1 < p.size(); ++k) L += dist(p[k], p[k + 1]);
      for (std::size_t k = 0; k + 1 < p.size(); ++k) {
        double d = dist(p[k], p[k + 1]);
        if (d <= 0) continue;
        double u0 = L > 0 ? x / L : 0, u1 = L > 0 ? (x + d) / L : 1;
        st.push_back({p[k], p[k + 1], a.w0 + (a.w1 - a.w0) * u0, a.w0 + (a.w1 - a.w0) * u1});
        x += d;
      }
    }
    auto joint = [&](std::size_t i, bool start) {
      P2 d = (st[i].b - st[i].a).unit(), n0 = d.perp();
      std::size_t j;
      if (start) { if (i == 0 && !e.closed) return n0; j = i ? i - 1 : st.size() - 1; }
      else { if (i + 1 == st.size() && !e.closed) return n0; j = i + 1 < st.size() ? i + 1 : 0; }
      double w0 = start ? st[i].w0 : st[i].w1, w1 = start ? st[j].w1 : st[j].w0;
      P2 m = (n0 + (st[j].b - st[j].a).unit().perp());
      double k = m.dot(m) / 2;
      if (std::fabs(w0 - w1) > 1e-9 * (w0 + w1) || k < 0.35) return n0;
      return m / k;
    };
    for (std::size_t i = 0; i < st.size(); ++i) {
      P2 a = joint(i, true) * (st[i].w0 / 2), b = joint(i, false) * (st[i].w1 / 2);
      if (std::max(st[i].w0, st[i].w1) < o.pixel) line(st[i].a, st[i].b);
      else quad(st[i].a + a, st[i].a - a, st[i].b - b, st[i].b + b);
    }
  }

  void endless(const Entity& e) {
    P2 d = (e.p(1) - e.p(0)).unit();
    if (d.len() < 0.5) return;
    double far = o.clip.valid() ? dist(o.clip.lo, o.clip.hi) + dist(o.clip.center(), e.p(0)) : 1e5 * o.pixel;
    double t0 = e.type == EType::Ray ? 0 : -far, t1 = far;
    if (o.clip.valid()) {                                 // cut to the box: keeps the numbers small
      auto cut = [&](double p, double v, double lo, double hi) {
        if (std::fabs(v) < 1e-14) { if (p < lo || p > hi) t1 = t0 - 1; return; }
        double a = (lo - p) / v, b = (hi - p) / v;
        t0 = std::max(t0, std::min(a, b));
        t1 = std::min(t1, std::max(a, b));
      };
      cut(e.p(0).x, d.x, o.clip.lo.x, o.clip.hi.x);
      cut(e.p(0).y, d.y, o.clip.lo.y, o.clip.hi.y);
    }
    if (t1 > t0) path({e.p(0) + d * t0, e.p(0) + d * t1}, e);
  }

  // The part of a four-sided piece on the inner side of each side of another one.
  static std::vector<P2> overlap(std::vector<P2> p, const std::array<P2, 4>& c) {
    double turn = 0;
    for (int i = 0; i < 4; ++i) turn += c[std::size_t(i)].cross(c[std::size_t((i + 1) % 4)]);
    for (int i = 0; i < 4 && !p.empty(); ++i) {
      P2 a = c[std::size_t(i)], u = c[std::size_t((i + 1) % 4)] - a;
      if (u.dot(u) == 0) continue;
      if (turn < 0) u = -u;
      std::vector<P2> q;
      for (std::size_t k = 0; k < p.size(); ++k) {
        P2 s = p[k], e = p[(k + 1) % p.size()];
        double ds = u.cross(s - a), de = u.cross(e - a);
        if (ds >= 0) q.push_back(s);
        if ((ds > 0 && de < 0) || (ds < 0 && de > 0)) q.push_back(s + (e - s) * (ds / (ds - de)));
      }
      p = std::move(q);
    }
    return p.size() > 2 ? p : std::vector<P2>{};
  }
  // Everything drawn since `from` cut to a polygon.
  void cut(std::size_t from, const std::vector<P2>& poly) {
    std::vector<P2> c;
    for (P2 p : poly) c.push_back(p - o.origin);
    const auto pieces = fillPieces({c}, false);
    Box2 box;
    for (P2 p : c) box.add(p);
    std::vector<Piece> kept(out.begin() + std::ptrdiff_t(from), out.end());
    out.resize(from);
    for (auto& k : kept) {
      P2 a{double(k.x0), double(k.y0)}, b{double(k.x1), double(k.y1)};
      if (k.width > 0) {
        Box2 s;
        s.add(a);
        s.add(b);
        if (!s.overlaps(box)) continue;
        std::vector<double> t{0, 1};
        for (std::size_t i = 0; i < c.size(); ++i) {
          P2 p = c[i], u = c[(i + 1) % c.size()] - p, d = b - a;
          double x = d.cross(u);
          if (x == 0) continue;
          double f = (p - a).cross(u) / x, g = (p - a).cross(d) / x;
          if (f > 0 && f < 1 && g >= 0 && g <= 1) t.push_back(f);
        }
        std::sort(t.begin(), t.end());
        for (std::size_t i = 0; i + 1 < t.size(); ++i) {
          if (t[i + 1] - t[i] < 1e-9 || !insidePolygon(c, a + (b - a) * ((t[i] + t[i + 1]) / 2))) continue;
          P2 p = a + (b - a) * t[i], q = a + (b - a) * t[i + 1];
          out.push_back({float(p.x), float(p.y), float(q.x), float(q.y), 0, 0, 0, 0, k.rgba, k.width});
        }
        continue;
      }
      std::vector<P2> q{a, b, {double(k.x2), double(k.y2)}, {double(k.x3), double(k.y3)}};
      for (auto& f : pieces) fan(overlap(q, f), k.rgba);
    }
  }
  void fan(const std::vector<P2>& r, std::uint32_t color) {
    for (std::size_t i = 1; i + 1 < r.size(); i += 2) {
      P2 z = i + 2 < r.size() ? r[i + 2] : r[i + 1];
      out.push_back({float(r[0].x), float(r[0].y), float(r[i].x), float(r[i].y), float(r[i + 1].x), float(r[i + 1].y), float(z.x), float(z.y), color, 0});
    }
  }

  void image(const Entity& e) {
    if (e.v.size() < 3) return;
    auto edge = imageOutline(e);
    if (pics) {
      const P2 a = e.p(0), u = e.p(1) - a, w = e.p(2) - a;
      const double x = u.cross(w);
      if (x != 0) {
        std::vector<std::vector<P2>> parts;
        for (auto& f : fillPieces({edge}, false)) parts.push_back({f[0], f[1], f[2], f[3]});
        for (auto& c : cuts) {
          std::vector<std::vector<P2>> next;
          for (auto& p : parts) for (auto& f : c) if (auto r = overlap(p, f); !r.empty()) next.push_back(r);
          parts = std::move(next);
        }
        Picture pic;
        pic.file = e.text;
        pic.corner = a - o.origin;
        pic.across = u;
        pic.up = w;
        auto uv = [&](P2 p) { p = p - a; return P2{p.cross(w) / x, 1 - u.cross(p) / x}; };
        for (auto& r : parts) for (std::size_t i = 1; i + 1 < r.size(); i += 2) {
          std::array<P2, 4> q{r[0], r[i], r[i + 1], i + 2 < r.size() ? r[i + 2] : r[i + 1]};
          pic.uv.push_back({uv(q[0]), uv(q[1]), uv(q[2]), uv(q[3])});
          for (P2& p : q) p = p - o.origin;
          pic.at.push_back(q);
        }
        pic.after = out.size();
        if (!pic.at.empty()) pics->push_back(std::move(pic));
      }
    }
    if (!o.plotting && !e.closed) for (std::size_t i = 0; i < edge.size(); ++i) line(edge[i], edge[(i + 1) % edge.size()]);
    if (pics && findFile(e.text, o.folder).empty()) {     // cannot be found: its name stands in its place
      const std::string name = e.text.substr(e.text.find_last_of("/\\") + 1);
      const P2 u = e.p(1) - e.p(0);
      Box2 b;
      for (P2 p : edge) b.add(p);
      Entity x = makeText(b.center(), name, u.len() / std::max<double>(12, double(name.size())), u.angle());
      x.attach = 5;
      text(x);
    }
  }

  // Two colours running into each other: bands or rings, each a little further along.
  void shade(const Entity& e, const Gradient& g) {
    std::vector<std::vector<P2>> loops;
    Box2 b;
    for (auto& l : e.loops) { loops.push_back(flattenLoop(l, true, o.pixel * 0.25)); for (P2 p : loops.back()) b.add(p); }
    if (!b.valid()) return;
    const auto parts = fillPieces(loops, false);
    const bool inverse = g.name.rfind("INV", 0) == 0;
    const std::string kind = inverse ? g.name.substr(3) : g.name;
    std::uint32_t c0 = g.from, c1 = g.to;
    if (inverse) std::swap(c0, c1);
    if (o.mono) c0 = c1 = 0;
    auto lum = [](std::uint32_t q) { return std::uint32_t(0.299 * (q >> 16 & 255) + 0.587 * (q >> 8 & 255) + 0.114 * (q & 255)) * 0x10101u; };
    if (o.grey) c0 = lum(c0), c1 = lum(c1);
    auto ink = [&](double t) {
      t = std::clamp(t, 0.0, 1.0);
      auto m = [&](int s) { double x = c0 >> s & 255, y = c1 >> s & 255; return std::uint32_t(std::lround(x + (y - x) * t)); };
      return (rgba & 0xFF000000) | m(0) << 16 | m(8) << 8 | m(16);
    };
    const double size = std::max(b.hi.x - b.lo.x, b.hi.y - b.lo.y) / o.pixel;
    const int n = std::clamp(int(size / 6), 2, parts.size() > 400 ? 24 : 64);
    auto put = [&](const std::array<P2, 4>& zone, std::uint32_t color) {
      Box2 z;
      for (P2 p : zone) z.add(p);
      for (auto& f : parts) {
        Box2 q;
        for (P2 p : f) q.add(p);
        if (!q.overlaps(z)) continue;
        auto r = overlap({f[0], f[1], f[2], f[3]}, zone);
        for (P2& p : r) p = p - o.origin;
        fan(r, color);
      }
    };
    const P2 mid = b.center();
    const P2 u = polar({}, e.patternAngle, 1), w = u.perp();
    double hu = 0, hw = 0;
    for (P2 p : {b.lo, P2{b.hi.x, b.lo.y}, b.hi, P2{b.lo.x, b.hi.y}}) hu = std::max(hu, std::fabs((p - mid).dot(u))), hw = std::max(hw, std::fabs((p - mid).dot(w)));
    if (hu <= 0 || hw <= 0) return;
    if (kind == "LINEAR" || kind == "CYLINDER") {
      const double off = kind == "CYLINDER" ? g.shift * 0.5 : g.shift * 0.5;
      for (int i = 0; i < n; ++i) {
        double x0 = -hu + 2 * hu * i / n, x1 = -hu + 2 * hu * (i + 1) / n, t = (i + 0.5) / n;
        t = kind == "LINEAR" ? t - off : 1 - std::fabs(2 * t - 1 - off);
        put({mid + u * x0 - w * hw * 1.01, mid + u * x1 - w * hw * 1.01, mid + u * x1 + w * hw * 1.01, mid + u * x0 + w * hw * 1.01}, ink(t));
      }
      return;
    }
    // Round ones: from the outside in, each ring over the last. The middle sits high for the half-sphere kinds.
    P2 c = mid + P2{-g.shift, g.shift} * (std::min(b.hi.x - b.lo.x, b.hi.y - b.lo.y) / 4);
    if (kind == "HEMISPHERICAL" || kind == "CURVED") c = mid - w * hw;
    double far = 0;
    for (P2 p : {b.lo, P2{b.hi.x, b.lo.y}, b.hi, P2{b.lo.x, b.hi.y}}) far = std::max(far, dist(p, c));
    for (auto& f : parts) { std::vector<P2> r; for (P2 p : f) r.push_back(p - o.origin); fan(r, ink(0)); }
    constexpr int kSides = 40;
    for (int i = 1; i < n; ++i) {
      const double r = far * (n - i) / n;
      const std::uint32_t color = ink(double(i) / n);
      for (int k = 0; k < kSides; k += 2) {
        auto at = [&](int j) { return polar(c, 2 * kPi * j / kSides, r); };
        put({c, at(k), at(k + 1), at(k + 2)}, color);
      }
    }
  }

  void hatch(const Entity& e) {
    if (auto g = gradient(e)) return shade(e, *g);
    if (auto b = background(e)) {
      std::vector<std::vector<P2>> loops;
      for (auto& l : e.loops) loops.push_back(flattenLoop(l, true, o.pixel * 0.25));
      Props p = e.props;
      p.trueColor = b;
      const std::uint32_t keep = std::exchange(rgba, displayColor(p, t, o));
      if (!o.mono) area(loops);
      rgba = keep;
    }
    if (sameName(e.pattern, "SOLID") && e.patternLines.empty()) {
      std::vector<std::vector<P2>> loops;
      for (auto& l : e.loops) loops.push_back(flattenLoop(l, true, o.pixel * 0.25));
      area(loops);
      return;
    }
    Box2 b = bounds(e);
    double n = hatchLineCount(e), size = std::max(b.hi.x - b.lo.x, b.hi.y - b.lo.y) / o.pixel;
    if (size < 3) return;
    // Lines a pixel or two apart: a tint. Where a file does not say how far apart they are, by how many there are.
    double cover = 0;
    for (auto& l : e.patternLines) {
      double on = 0, per = 0;
      for (double d : l.dashes) per += std::fabs(d), on += std::max(d, 0.0);
      if (std::fabs(l.step.y) > 0) cover += o.pixel / std::fabs(l.step.y) * (per > 0 ? std::max(on / per, std::min(1.0, o.pixel * double(l.dashes.size()) / 2 / per)) : 1);
    }
    if ((e.patternLines.empty() ? n > size * 1.5 : cover > 0.45) || n > 100000) {
      std::vector<std::vector<P2>> loops;
      for (auto& l : e.loops) loops.push_back(flattenLoop(l, true, o.pixel * 0.5));
      std::uint32_t keep = rgba;
      rgba = (rgba & 0xFFFFFF) | ((rgba >> 24) * 0x70 / 255) << 24;
      area(loops);
      rgba = keep;
      return;
    }
    auto s = hatchStrokes(e);
    for (std::size_t i = 0; i + 1 < s.size(); i += 2) {
      if (dist(s[i], s[i + 1]) < o.pixel * 0.5) line(s[i] - P2{o.pixel * 0.5, 0}, s[i] + P2{o.pixel * 0.5, 0});
      else line(s[i], s[i + 1]);
    }
  }

  void point(const Entity& e) {
    P2 p = e.p();
    double r = (t.pointSize > 0 ? t.pointSize : (t.pointSize < 0 ? -t.pointSize / 100 : 0.03) * 400 * o.pixel) / 2;
    int m = t.pointMode & 31;
    if (m == 0) quad(p + P2{-o.pixel, -o.pixel}, p + P2{o.pixel, -o.pixel}, p + P2{o.pixel, o.pixel}, p + P2{-o.pixel, o.pixel});
    if (m == 2) line(p - P2{r, 0}, p + P2{r, 0}), line(p - P2{0, r}, p + P2{0, r});
    if (m == 3) line(p - P2{r, r}, p + P2{r, r}), line(p + P2{-r, r}, p + P2{r, -r});
    if (m == 4) line(p, p + P2{0, r});
    double q = r * 0.7;
    if (t.pointMode & 32) { auto c = flatten(makeCircle(p, q), q / 30); for (std::size_t i = 0; i + 1 < c.size(); ++i) line(c[i], c[i + 1]); }
    if (t.pointMode & 64) line(p + P2{-q, -q}, p + P2{q, -q}), line(p + P2{q, -q}, p + P2{q, q}), line(p + P2{q, q}, p + P2{-q, q}), line(p + P2{-q, q}, p + P2{-q, -q});
  }

  // Colour and width as the plot style table has them for this object's colour number.
  void styled(const Props& p) {
    if (p.trueColor) return;                               // a colour of its own prints as it is
    int i = p.color;
    if (i == kByLayer) {
      auto* l = t.layer(p.layer);
      if (l && l->trueColor) return;
      i = l ? l->color : 7;
    }
    const plotstyles::Style& s = o.styles->at(i == kByBlock ? 7 : i);
    const std::uint32_t own = (rgba & 255) << 16 | (rgba & 0xFF00) | (rgba >> 16 & 255);
    // Black stands for colour 7, which shows white on a dark ground.
    const std::uint32_t c = plotstyles::printed(s, own == 0xFFFFFF && i == 7 ? 0 : own);
    rgba = (rgba & 0xFF000000) | (c & 255) << 16 | (c & 0xFF00) | (c >> 16 & 255);
    if (s.width >= 0) width = float(std::max(o.plotting ? 0.5 : 1.0, s.width * o.pixelsPerMm));
  }

  void put(const Entity& e) {
    if (e.type == EType::Insert || e.type == EType::Dimension || e.type == EType::Leader) {
      const auto edge = clipPolygon(e, t);
      const std::size_t from = out.size();
      if (!edge.empty()) cuts.push_back(fillPieces({edge}, false));
      for (auto& q : expand(e, t)) {
        auto* l = t.layer(q.props.layer);
        if (l && (l->frozen || !l->on || (o.plotting && !l->plot))) continue;
        if (!o.frozen.empty() && o.off(q.props.layer)) continue;
        put(q);
      }
      if (!edge.empty()) cuts.pop_back(), cut(from, edge);
      return;
    }
    rgba = displayColor(e.props, t, o);
    width = 1;
    if (o.lineweights || o.plotting) {
      int w = e.props.lineweight;
      if (w == kLwByLayer) { auto* l = t.layer(e.props.layer); w = l ? l->lineweight : kLwDefault; }
      if (w < 0) w = o.plotting ? 25 : kLwDefault;
      if (w >= 0) width = float(std::max(o.plotting ? 0.5 : 1.0, w / 100.0 * o.pixelsPerMm));
    }
    if (o.styles) styled(e.props);
    switch (e.type) {
      case EType::Point: if (!o.plotting || t.pointMode) point(e); break;
      case EType::XLine:
      case EType::Ray: endless(e); break;
      case EType::Line: path({e.p(0), e.p(1)}, e); break;
      case EType::Polyline: {
        bool w = false;
        for (auto& q : e.v) w |= q.w0 > 0 || q.w1 > 0;
        if (w && e.v.size() > 1) { wide(e); break; }
        [[fallthrough]];
      }
      case EType::Circle:
      case EType::Arc:
      case EType::Ellipse:
      case EType::Spline: path(flatten(e, o.pixel * 0.25), e); break;
      case EType::Solid:
        if (e.v.size() > 3) quad(e.p(0), e.p(1), e.p(3), e.p(2));
        else if (e.v.size() == 3) quad(e.p(0), e.p(1), e.p(2), e.p(2));
        break;
      case EType::Hatch: hatch(e); break;
      case EType::Text:
      case EType::MText:
        if (!e.field.empty() && !o.plotting) {             // a grey ground says that it works itself out
          const double g = e.height * 0.2;
          const auto q = layoutText(e, t).box.grown(g);
          const Xform at = Xform::move(e.p()) * Xform::rotate({}, e.rotation);
          const std::uint32_t keep = rgba;
          rgba = (o.background & 255) > 128 ? 0xFFE2E5E9 : 0xFF4A443E;
          quad(at(q.lo), at({q.hi.x, q.lo.y}), at(q.hi), at({q.lo.x, q.hi.y}));
          rgba = keep;
        }
        [[fallthrough]];
      case EType::AttDef: text(e); break;
      case EType::Wipeout: {
        std::vector<P2> p;
        for (auto& q : e.v) p.push_back(q.p);
        std::uint32_t keep = rgba, b = o.background;
        rgba = 0xFF000000 | (b & 255) << 16 | (b & 0xFF00) | (b >> 16 & 255);
        area({p});
        rgba = keep;
        if (!p.empty() && !o.plotting && !e.closed) { p.push_back(p.front()); for (std::size_t i = 0; i + 1 < p.size(); ++i) line(p[i], p[i + 1]); }
        break;
      }
      case EType::Image: image(e); break;
      case EType::Viewport: {
        if (o.plotting) break;
        const auto q = viewportOutline(e);
        for (std::size_t i = 0; i < q.size(); ++i) line(q[i], q[(i + 1) % q.size()]);
        break;
      }
      default: break;
    }
  }
};
}  // namespace

std::vector<std::string> frozenIn(const Entity& e) {
  std::vector<std::string> v;
  std::string s;
  for (char c : e.text) if (c == '\n') { if (!s.empty()) v.push_back(s); s.clear(); } else s += c;
  if (!s.empty()) v.push_back(s);
  return v;
}

std::string findFile(const std::string& written, const std::string& folder) {
  namespace fs = std::filesystem;
  auto path = [](const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); };
  auto text = [](const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); };
  if (written.empty()) return "";
  // One page of a PDF: "plan.pdf|3".
  if (const auto page = written.find_last_of('|'); page != std::string::npos) {
    const std::string f = findFile(written.substr(0, page), folder);
    return f.empty() ? f : f + written.substr(page);
  }
  std::string slash = written;
#if !defined(_WIN32)
  std::replace(slash.begin(), slash.end(), '\\', '/');
#endif
  std::error_code ec;
  const fs::path w = path(slash), here = path(folder), name = path(slash.substr(slash.find_last_of("/\\") + 1));
  std::vector<fs::path> tries;
  if (w.is_absolute()) tries = {w, here / name};
  else tries = {here / w, here / name};
  for (auto& p : tries) if (fs::is_regular_file(p, ec)) return text(p.lexically_normal());
  return "";
}

void display(const Entity& e, const Tables& t, const DisplayOptions& o, std::vector<Piece>& out, std::vector<Picture>* pictures) {
  auto* l = t.layer(e.props.layer);
  if ((l && o.plotting && !l->plot) || (!o.frozen.empty() && o.off(e.props.layer))) return;
  Draw d{t, o, out};
  d.pics = pictures;
  d.put(e);
}

std::vector<std::pair<std::size_t, std::size_t>> changedRuns(const std::vector<Span>& was, const std::vector<Span>& now) {
  std::vector<std::pair<std::size_t, std::size_t>> out;
  std::size_t j = 0;
  for (const Span& s : now) {
    if (!s.n) continue;
    while (j < was.size() && (was[j].at < s.at || !was[j].n)) ++j;
    if (j < was.size() && was[j] == s) continue;
    if (!out.empty() && out.back().first + out.back().second == s.at) out.back().second += s.n;
    else out.emplace_back(s.at, s.n);
  }
  return out;
}

}  // namespace ak::draft
