#include <akriti/annotation.hpp>
#include <akriti/draft/dims.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/note.hpp>
#include <akriti/drafting.hpp>

#include <algorithm>

namespace ak::draft {

double measured(const Entity& d) {
  Tables plain;
  Entity e = d;
  e.style.clear(), e.own.clear();
  const double v = drafting::measure(noteOf(e, plain));
  return d.dim == "Angular" ? v * kPi / 180 : v;
}

std::string dimensionText(const Entity& d, const Tables& t) {
  try {
    Annotation a = noteOf(d, t);
    drafting::draw(a);
    std::string s = a.display;
    std::replace(s.begin(), s.end(), '\n', ' ');
    return s;
  } catch (const std::exception&) {
    return d.text;
  }
}

void faceLegs(Entity& d) {
  if (d.dim != "Angular" || d.v.size() < 4) return;
  const P2 c = d.p(0), at = d.p(3) - c, a = (d.p(1) - c).unit(), b = (d.p(2) - c).unit();
  const double k = a.cross(b);
  if (std::fabs(k) < 1e-12) return;
  // Along each leg, how far the place lies on it: below nothing means the other half of the line.
  const double u = at.cross(b) / k, w = a.cross(at) / k;
  if (u < 0) d.v[1].p = c - a * 1e-3;
  if (w < 0) d.v[2].p = c - b * 1e-3;
}

namespace {
P2 flat(const Vec3& p) { return {p.x, p.y}; }

// What drafting::draw made, as objects of the drawing.
std::vector<Entity> drawn(const Entity& e, const Tables& t) {
  std::vector<Entity> out;
  if (e.v.size() < 2) return out;
  Annotation a = noteOf(e, t);
  std::vector<drafting::Stroke> strokes;
  try {
    strokes = drafting::draw(a);
  } catch (const std::exception&) {
    return out;
  }
  auto put = [&](Entity k) {
    k.props = e.props;
    k.props.linetype = "Continuous";
    out.push_back(std::move(k));
  };
  auto fill = [&](const AnnotationFill& f) {
    Entity h;
    std::optional<std::uint32_t> colour;
    if (f.color) colour = std::uint32_t(f.color->r) << 16 | std::uint32_t(f.color->g) << 8 | f.color->b;
    if (f.mask && !f.color) {
      h.type = EType::Wipeout, h.closed = true;
      for (auto& p : f.loop) h.v.push_back({flat(p)});
    } else if (f.loop.size() == 3 || f.loop.size() == 4) {
      h.type = EType::Solid;
      for (auto& p : f.loop) h.v.push_back({flat(p)});
      if (h.v.size() == 4) std::swap(h.v[2], h.v[3]);            // corners of a filled area cross over
    } else {
      h.type = EType::Hatch;
      h.loops.emplace_back();
      for (auto& p : f.loop) h.loops[0].push_back({flat(p)});
    }
    put(h);
    if (colour) out.back().props.trueColor = colour;
  };
  for (auto& s : strokes) {
    if (s.kind == drafting::Stroke::Line) put(makeLine(flat(s.a), flat(s.b)));
    if (s.kind == drafting::Stroke::Arc) {
      const double a0 = (flat(s.a) - flat(s.centre)).angle();
      put(makeArc(flat(s.centre), dist(flat(s.a), flat(s.centre)), a0, a0 + s.sweep * kPi / 180));
    }
    if (s.kind == drafting::Stroke::Curve) {
      std::vector<P2> p;
      for (auto& q : s.through) p.push_back(flat(q));
      put(splineThrough(p));
    }
  }
  for (auto& f : a.fills) if (f.mask) fill(f);
  for (auto& f : a.fills) if (!f.mask) fill(f);
  std::string style = t.dimStyleDef(e.style).textStyle;
  if (e.own.count("Font") || e.own.count("Bold") || e.own.count("Italic")) {
    Tables k = t;
    DimStyleDef d = t.dimStyleDef(e.style);
    for (const char* w : {"Font", "Bold", "Italic"}) if (auto i = e.own.find(w); i != e.own.end()) setDimSetting(k, d, w, i->second);
    // A font of its own that no text style has yet: the letters carry it themselves.
    if (t.textStyleDef(d.textStyle)) style = d.textStyle;
    else if (auto* f = k.textStyleDef(d.textStyle)) style = "\x02" + f->font + "|" + std::to_string(f->oblique);
  }
  for (auto& r : a.runs) {
    Entity m;
    m.type = EType::MText;
    const P2 dir = flat(r.dir).unit();
    const double w = annotation::textWidth(a, r.text) * r.height;
    m.v = {{flat(r.at) - dir * (w / 2 * r.align) + dir.perp() * (r.height / 2)}};
    m.text = r.text;
    m.height = r.height;
    m.rotation = dir.angle();
    m.attach = 5;
    m.style = style;
    put(m);
  }
  return out;
}
}  // namespace

// Entity::fit holds pairs of places: the lines are left out between them.
std::vector<Entity> drawDimension(const Entity& d, const Tables& t) {
  auto all = drawn(d, t);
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

std::vector<Entity> drawLeader(const Entity& l, const Tables& t) {
  auto out = drawn(l, t);
  for (auto& other : l.loops) {                          // the other lines of a multileader share its note
    Entity q = l;
    q.v = other, q.loops.clear(), q.text.clear(), q.raw.clear();
    for (auto& e : drawn(q, t)) out.push_back(std::move(e));
  }
  return out;
}

}  // namespace ak::draft
