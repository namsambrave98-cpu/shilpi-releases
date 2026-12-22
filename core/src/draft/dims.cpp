#include <akriti/draft/dims.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/text.hpp>

#include <algorithm>

namespace ak::draft {

double measured(const Entity& d) {
  if (d.dim == "Aligned") return dist(d.p(0), d.p(1));
  if (d.dim == "Linear") return std::fabs((d.p(1) - d.p(0)).dot(polar({}, d.rotation, 1)));
  if (d.dim == "Radius" || d.dim == "Jogged") return dist(d.p(0), d.p(1));
  if (d.dim == "Diameter") return 2 * dist(d.p(0), d.p(1));
  if (d.dim == "Angular") {
    double a = (d.p(1) - d.p()).angle(), b = (d.p(2) - d.p()).angle(), c = (d.p(3) - d.p()).angle();
    // The angle that holds the arc location: between the lines or their extensions.
    double best = norm2pi(b - a);
    for (int i = 0; i < 2; ++i)
      for (int j = 0; j < 2; ++j) {
        double s = a + i * kPi, e = b + j * kPi, w = norm2pi(e - s);
        if (w <= kPi + 1e-12 && norm2pi(c - s) <= w) return w;
        w = norm2pi(s - e);
        if (w <= kPi + 1e-12 && norm2pi(c - e) <= w) return w;
      }
    return best;
  }
  if (d.dim == "Ordinate") {
    const Xform own = Xform::rotate({}, -d.rotation);
    P2 k = own(d.p(1) - d.p(0)), v = own(d.p(0) - d.p(2));
    return std::fabs(k.x) >= std::fabs(k.y) ? v.y : v.x;
  }
  if (d.dim == "ArcLength") return dist(d.p(0), d.p(1)) * norm2pi((d.p(2) - d.p()).angle() - (d.p(1) - d.p()).angle());
  return 0;
}

std::string dimensionText(const Entity& d, const Tables& t) {
  const auto& s = t.dimStyleDef(d.style);
  double v = measured(d);
  std::string m = d.dim == "Angular" ? formatAngle(v, 0, std::min(s.precision, 4)) : formatLength(v * s.lfac, s.units, s.precision, s.zeroTrail);
  if (d.dim == "Radius" || d.dim == "Jogged") m = "R" + m;
  if (d.dim == "Diameter") m = "\xC3\x98" + m;
  m = s.prefix + m + s.suffix;
  if (d.text.empty()) return m;
  auto i = d.text.find("<>");
  return i == std::string::npos ? d.text : d.text.substr(0, i) + m + d.text.substr(i + 2);
}

namespace {
struct Pen {
  std::vector<Entity>& out;
  const Props& props;
  const DimStyleDef& s;
  double k;
  Entity& put(Entity e) {
    e.props = props;
    e.props.linetype = "Continuous";
    out.push_back(std::move(e));
    return out.back();
  }
  void line(P2 a, P2 b) { if (dist(a, b) > 1e-9) put(makeLine(a, b)); }
  // Arrowhead with its tip at p, lying back along dir.
  void arrow(P2 p, P2 dir) {
    P2 u = dir.unit(), n = u.perp();
    double a = s.arrow * k;
    if (s.arrowType == "None" || a <= 0) return;
    if (s.arrowType == "Tick") {
      P2 w = (u + n).unit() * (a / 2);
      line(p - w, p + w);
    } else if (s.arrowType == "Dot") {
      Entity h;
      h.type = EType::Hatch;
      h.loops = {{{p + u * (a / 4), 1}, {p - u * (a / 4), 1}}};
      put(h);
    } else if (s.arrowType == "Open") {
      line(p, p + u * a + n * (a / 6));
      line(p, p + u * a - n * (a / 6));
    } else {
      Entity h;
      h.type = EType::Solid;
      h.v = {{p}, {p + u * a + n * (a / 6)}, {p + u * a - n * (a / 6)}};
      put(h);
    }
  }
  void text(P2 mid, const std::string& str, double rot) {
    Entity e;
    e.type = EType::MText;
    e.v = {{mid}};
    e.text = str;
    e.height = s.text * k;
    e.rotation = rot;
    e.attach = 5;
    e.style = s.textStyle;
    put(e);
  }
};
// Text reads from the bottom or the right.
double readable(double a) {
  a = std::remainder(a, 2 * kPi);
  if (a > kPi / 2 + 1e-6 || a <= -kPi / 2 + 1e-6) a += kPi;
  return std::remainder(a, 2 * kPi);
}
}  // namespace

static std::vector<Entity> whole(const Entity& d, const Tables& t);

// Entity::fit holds pairs of places: the lines are left out between them.
std::vector<Entity> drawDimension(const Entity& d, const Tables& t) {
  auto all = whole(d, t);
  if (d.fit.size() < 2) return all;
  std::vector<Entity> out;
  for (auto& e : all) {
    if (e.type != EType::Line && e.type != EType::Arc) { out.push_back(e); continue; }
    const double L = length(e), near = 1e-6 * (L + 1);
    const Range g = range(e);
    std::vector<std::pair<double, double>> gaps;
    for (std::size_t i = 0; i + 1 < d.fit.size(); i += 2) {
      if (distanceTo(e, d.fit[i]) > near || distanceTo(e, d.fit[i + 1]) > near) continue;
      double a = lengthBetween(e, g.lo, closest(e, d.fit[i])), b = lengthBetween(e, g.lo, closest(e, d.fit[i + 1]));
      gaps.push_back({std::min(a, b), std::max(a, b)});
    }
    if (gaps.empty()) { out.push_back(e); continue; }
    std::sort(gaps.begin(), gaps.end());
    gaps.push_back({L, L});
    double from = 0;
    for (auto [a, b] : gaps) {
      if (a - from > near) { Entity q = subcurve(e, paramAtLength(e, from), paramAtLength(e, a)); q.props = e.props; out.push_back(q); }
      from = std::max(from, b);
    }
  }
  return out;
}

static std::vector<Entity> whole(const Entity& d, const Tables& t) {
  std::vector<Entity> out;
  const auto& s = t.dimStyleDef(d.style);
  const double k = s.scale > 0 ? s.scale : 1, H = s.text * k, A = s.arrow * k;
  Pen pen{out, d.props, s, k};
  const std::string str = dimensionText(d, t);
  static const TextStyleDef plain;
  auto* ts = t.textStyleDef(s.textStyle);
  const double W = textWidth(str, ts ? *ts : plain, H);

  if (d.dim == "Linear" || d.dim == "Aligned") {
    if (d.v.size() < 3) return out;
    P2 a = d.p(0), b = d.p(1), u = d.dim == "Aligned" ? (b - a).unit() : polar({}, d.rotation, 1);
    if (u.len() < 0.5) return out;
    P2 n = u.perp();
    double h = (d.p(2) - a).dot(n);
    P2 A1 = a + n * h, B1 = b + n * (d.p(2) - b).dot(n);
    if ((B1 - A1).dot(u) < 0) u = -u;
    auto ext = [&](P2 from, P2 to) {
      P2 w = to - from;
      if (w.len() < 1e-9) return;
      P2 q = w.unit();
      if (w.len() > s.extOffset * k) pen.line(from + q * (s.extOffset * k), to + q * (s.extBeyond * k));
    };
    ext(a, A1);
    ext(b, B1);
    double L = dist(A1, B1);
    bool inside = L >= 2 * A + W * (s.textAbove ? 0 : 1) + (s.textAbove ? 0 : 2 * s.gap * k);
    if (inside || s.arrowType == "Tick") pen.arrow(A1, u), pen.arrow(B1, -u);
    else {
      pen.arrow(A1, -u);
      pen.arrow(B1, u);
      pen.line(A1 - u * (2 * A), A1);
      pen.line(B1, B1 + u * (2 * A));
    }
    double rot = s.textAligned ? readable(u.angle()) : 0;
    P2 up = polar({}, rot + kPi / 2, 1), mid = (A1 + B1) * 0.5;
    bool fits = L >= W + 2 * s.gap * k;
    P2 c = mid;
    if (d.v.size() > 3) c = d.p(3);
    else if (s.textAbove && s.textAligned) c = mid + up * (H / 2 + s.gap * k);
    else if (!fits) c = B1 + u * (2 * A + W / 2 + s.gap * k);
    if (d.v.size() <= 3 && s.textAbove && s.textAligned && !fits && !inside) c = B1 + u * (2 * A + W / 2 + s.gap * k) + up * (H / 2 + s.gap * k);
    if (s.textAbove || !fits || d.v.size() > 3) pen.line(A1, B1);
    else {
      double cut = W / 2 + s.gap * k;
      if (!s.textAligned) cut = (std::fabs(u.x) * W + std::fabs(u.y) * H) / 2 + s.gap * k;
      pen.line(A1, mid - u * cut);
      pen.line(mid + u * cut, B1);
    }
    pen.text(c, str, rot);
    return out;
  }
  if (d.dim == "Jogged") {
    if (d.v.size() < 5) return out;
    const P2 c = d.p(0), n0 = d.p(2) - c;
    const double r = dist(c, d.p(1));
    P2 u = n0.unit();
    if (u.len() < 0.5) u = (d.p(1) - c).unit();
    const P2 n = u.perp(), rim = c + u * r;
    // Along the radius from the curve, across at the jog, then on to the stand-in centre.
    const double side = (d.p(3) - c).dot(n), half = std::max(std::fabs(side) / 2, A / 2), from = (d.p(3) - c).dot(u);
    double at = (d.p(4) - c).dot(u);
    at = std::clamp(at, std::min(from, r) + half, std::max(std::min(from, r) + half, std::max(from, r) - half - A));
    const P2 j1 = c + u * (at + half), j2 = c + u * (at - half) + n * side;
    pen.arrow(rim, dist(c, d.p(2)) > r ? u : -u);
    pen.line(rim, j1);
    if (std::fabs(side) < A) { const P2 z = n * (A / 2); pen.line(j1, (j1 + j2) * 0.5 + u * (half / 2) + z); pen.line((j1 + j2) * 0.5 + u * (half / 2) + z, (j1 + j2) * 0.5 - u * (half / 2) - z); pen.line((j1 + j2) * 0.5 - u * (half / 2) - z, j2); }
    else pen.line(j1, j2);
    pen.line(j2, d.p(3));
    const double rot = s.textAligned ? readable(u.angle()) : 0;
    if (dist(c, d.p(2)) > r) pen.line(rim, d.p(2));
    pen.text(d.p(2) + polar({}, rot + kPi / 2, 1) * (H / 2 + s.gap * k), str, rot);
    return out;
  }
  if (d.dim == "Radius" || d.dim == "Diameter") {
    P2 c = d.p(0);
    double r = dist(c, d.p(1));
    P2 at = d.v.size() > 2 ? d.p(2) : d.p(1);
    P2 u = (at - c).unit();
    if (u.len() < 0.5) u = (d.p(1) - c).unit();
    double td = dist(at, c);
    bool in = td < r;
    P2 rim = c + u * r;
    pen.arrow(rim, in ? -u : u);
    if (d.dim == "Diameter" && in) {
      pen.line(c - u * r, rim);
      pen.arrow(c - u * r, u);
    } else pen.line(in ? c : rim, in ? rim : at);
    if (!in && td > r + A) {}
    double side = u.x >= 0 ? 1 : -1;
    P2 tx;
    double rot = 0;
    if (in) rot = s.textAligned ? readable(u.angle()) : 0, tx = at + polar({}, rot + kPi / 2, 1) * (H / 2 + s.gap * k);
    else {
      // A short landing, then the text.
      P2 e = at + P2{side * A, 0};
      pen.line(at, e);
      tx = e + P2{side * (s.gap * k + W / 2), 0};
    }
    pen.text(tx, str, rot);
    return out;
  }
  if (d.dim == "Angular") {
    if (d.v.size() < 4) return out;
    P2 c = d.p(0);
    double r = dist(c, d.p(3)), w = measured(d), loc = (d.p(3) - c).angle(), a0 = 0;
    double a = (d.p(1) - c).angle(), b = (d.p(2) - c).angle();
    for (double q : {a, a + kPi, b, b + kPi}) {
      double e = q + w;
      bool ends = std::fabs(std::remainder(e - a, kPi)) < 1e-6 || std::fabs(std::remainder(e - b, kPi)) < 1e-6;
      if (ends && norm2pi(loc - q) <= w + 1e-9) a0 = q;
    }
    for (auto [leg, ang] : {std::pair{d.p(1), a0}, std::pair{d.p(2), a0 + w}}) {
      (void)leg;
      double reach = 0;
      for (P2 q : {d.p(1), d.p(2)}) if (std::fabs(std::remainder((q - c).angle() - ang, 2 * kPi)) < 1e-6) reach = std::max(reach, dist(q, c));
      if (reach > 0 && reach + s.extOffset * k < r) pen.line(polar(c, ang, reach + s.extOffset * k), polar(c, ang, r + s.extBeyond * k));
      else if (reach == 0) pen.line(c, polar(c, ang, r + s.extBeyond * k));
    }
    pen.put(makeArc(c, r, a0, a0 + w));
    pen.arrow(polar(c, a0, r), polar({}, a0 + kPi / 2 + A / (2 * r), 1));
    pen.arrow(polar(c, a0 + w, r), polar({}, a0 + w - kPi / 2 - A / (2 * r), 1));
    double m = a0 + w / 2;
    double rot = readable(m - kPi / 2);
    bool out1 = std::cos(rot - (m - kPi / 2)) > 0;
    pen.text(polar(c, m, r + (out1 ? 1 : -1) * (H / 2 + s.gap * k)), str, rot);
    return out;
  }
  if (d.dim == "ArcLength") {
    if (d.v.size() < 4) return out;
    P2 c = d.p(0);
    double r = dist(c, d.p(3)), a0 = (d.p(1) - c).angle(), w = norm2pi((d.p(2) - c).angle() - a0), r0 = dist(c, d.p(1));
    for (double g : {a0, a0 + w}) pen.line(polar(c, g, r0 + s.extOffset * k * (r > r0 ? 1 : -1)), polar(c, g, r + s.extBeyond * k * (r > r0 ? 1 : -1)));
    pen.put(makeArc(c, r, a0, a0 + w));
    pen.arrow(polar(c, a0, r), polar({}, a0 + kPi / 2, 1));
    pen.arrow(polar(c, a0 + w, r), polar({}, a0 + w - kPi / 2, 1));
    double m = a0 + w / 2, rot = readable(m - kPi / 2);
    pen.text(polar(c, m, r + (H / 2 + s.gap * k)), "\xE2\x8C\x92" + str, rot);
    return out;
  }
  if (d.dim == "Ordinate") {
    // Worked out along its own X and Y, then turned back.
    const Xform own = Xform::rotate({}, -d.rotation), back = Xform::rotate({}, d.rotation);
    P2 a = own(d.p(0)), e = own(d.p(1)), w = e - a;
    bool horiz = std::fabs(w.x) >= std::fabs(w.y);
    P2 u = horiz ? P2{w.x >= 0 ? 1.0 : -1.0, 0} : P2{0, w.y >= 0 ? 1.0 : -1.0};
    P2 knee = horiz ? P2{e.x - u.x * A, a.y} : P2{a.x, e.y - u.y * A};
    pen.line(back(a + u * (s.extOffset * k)), back(knee));
    pen.line(back(knee), back(e));
    pen.text(back(e + u * (s.gap * k + W / 2)), str, readable((horiz ? 0 : kPi / 2) + d.rotation));
  }
  return out;
}

std::vector<Entity> drawLeader(const Entity& l, const Tables& t) {
  std::vector<Entity> out;
  const auto& s = t.dimStyleDef(l.style);
  const double k = s.scale > 0 ? s.scale : 1;
  Pen pen{out, l.props, s, k};
  if (l.v.size() < 2) return out;
  double len0 = dist(l.p(0), l.p(1));
  if (len0 > 2 * s.arrow * k) pen.arrow(l.p(0), l.p(1) - l.p(0));
  for (std::size_t i = 1; i < l.v.size(); ++i) pen.line(l.p(i - 1), l.p(i));
  if (!l.text.empty()) {
    P2 e = l.v.back().p, w = e - l.v[l.v.size() - 2].p;
    double side = w.x >= 0 ? 1 : -1;
    P2 q = e + P2{side * s.arrow * k, 0};
    pen.line(e, q);
    Entity x;
    x.type = EType::MText;
    x.v = {{q + P2{side * s.gap * k, 0}}};
    x.text = l.text;
    x.height = l.height > 0 ? l.height : s.text * k;
    x.attach = side > 0 ? 4 : 6;
    x.style = s.textStyle;
    pen.put(x);
  }
  return out;
}

}  // namespace ak::draft
