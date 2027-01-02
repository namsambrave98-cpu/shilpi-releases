// The less common tools: text along arcs and behind masks, trimming to a shape, several edits in one go, areas in a table,
// layers that choose themselves, settings by name, recorded steps.
#include <akriti/draft/dims.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/hatch.hpp>
#include <akriti/draft/text.hpp>

#include <algorithm>
#include <map>
#include <set>

namespace ak::draft {

namespace {
using Strs = std::vector<std::string>;
using Ents = std::vector<Entity>;
using Ids = std::vector<Id>;

std::string freeGroup(Session& s, const std::string& name) {
  int n = 1;
  for (Id i : s.db.order()) if (auto& g = s.db.get(i)->group; g.rfind(name, 0) == 0) n = std::max(n, std::atoi(g.c_str() + name.size()) + 1);
  return name + std::to_string(n);
}
bool written(const Entity& e) { return e.type == EType::Text || e.type == EType::MText; }
const TextStyleDef& styleOf(const Session& s, const std::string& name) {
  static const TextStyleDef plain;
  auto* st = s.tables().textStyleDef(name);
  return st ? *st : plain;
}
// The corners of a text, `room` wider all round.
std::vector<P2> frame(const Entity& e, const Tables& t, double room) {
  const auto l = layoutText(e, t);
  const Box2 b = l.box.grown(room);
  return {l.place(b.lo), l.place({b.hi.x, b.lo.y}), l.place(b.hi), l.place({b.lo.x, b.hi.y})};
}

// ---- text ----------------------------------------------------------------------------------------------------------

Task<> cmdTextfit(Session& s) {
  for (;;) {
    Reply r = co_await s.askEntity("Select text to stretch or shrink");
    if (r.kind == Reply::Enter) co_return;
    if (!r.id || s.db.get(r.id)->type != EType::Text) { s.print("Pick a single-line text."); continue; }
    const Id id = r.id;
    const Entity e = *s.db.get(id);
    const P2 u = polar({}, e.rotation, 1);
    const auto c = frame(e, s.tables(), 0);
    P2 from = c[0];
    Preview pv;
    // The same text between two places.
    auto fitted = [e, c, u](P2 a, P2 b) {
      Entity k = e;
      const double now = (c[1] - c[0]).dot(u), want = (b - a).dot(u);
      if (now <= 0 || want <= now * 0.01) return e;
      k.widthFactor = e.widthFactor * want / now;
      transform(k, Xform::move(a - c[0] - u * ((e.p() - c[0]).dot(u) * (1 - want / now))));
      return k;
    };
    for (;;) {
      pv = [fitted, from](P2 q, Ents& out) { out.push_back(fitted(from, q)); };
      r = co_await s.askPoint("Specify end point", {"Start point"}, from, pv);
      if (!r.key("Start point")) break;
      r = co_await s.askPoint("Specify new starting point");
      if (r.kind == Reply::Point) from = r.p;
    }
    if (r.kind == Reply::Point) s.db.set(id, fitted(from, r.p));
  }
}

Task<> cmdTextmask(Session& s) {
  double off = s.remembered("maskoffset", 0.35);
  s.print("Current settings: Offset factor = " + formatLength(off, 2, 4));
  Reply k = co_await s.askNumber("Enter offset factor relative to text height", {}, formatLength(off, 2, 4));
  if (k.kind == Reply::Number && k.n >= 0) s.num["maskoffset"] = off = k.n;
  const auto ids = co_await s.select("Select text objects to mask");
  int n = 0;
  for (Id i : ids) {
    Entity e = *s.db.get(i);
    if (!written(e)) continue;
    Entity w;
    w.type = EType::Wipeout;
    for (P2 p : frame(e, s.tables(), e.height * off)) w.v.push_back({p});
    w.props = e.props;
    w.group = e.group = freeGroup(s, "Textmask");
    const Id mask = s.add(w, false);
    s.db.set(i, e);
    // Just behind its text, in front of everything the text was in front of.
    auto order = s.db.order();
    std::erase(order, mask);
    order.insert(std::find(order.begin(), order.end(), i), mask);
    s.db.setOrder(order);
    ++n;
  }
  s.print(std::to_string(n) + (n == 1 ? " text masked." : " texts masked."));
}
Task<> cmdTextunmask(Session& s) {
  const auto ids = co_await s.select("Select text or masks to unmask");
  std::set<std::string> gs;
  for (Id i : ids) if (auto& g = s.db.get(i)->group; g.rfind("Textmask", 0) == 0) gs.insert(g);
  for (Id i : Ids(s.db.order())) {
    Entity e = *s.db.get(i);
    if (!gs.count(e.group)) continue;
    if (e.type == EType::Wipeout) { s.db.erase(i); continue; }
    e.group.clear();
    s.db.set(i, e);
  }
}

Task<> cmdTxtexp(Session& s) {
  const auto ids = co_await s.select("Select text to be turned into lines");
  int n = 0;
  for (Id i : ids) {
    const Entity e = *s.db.get(i);
    if (!written(e)) continue;
    std::vector<Piece> ps;
    DisplayOptions o;
    o.origin = e.p();
    o.pixel = e.height / 200;
    display(e, s.tables(), o, ps);
    Ents lines, out;
    for (auto& p : ps) {
      const P2 a = o.origin + P2{p.x0, p.y0}, b = o.origin + P2{p.x1, p.y1};
      if (p.width > 0) { if (dist(a, b) > e.height * 1e-6) lines.push_back(makeLine(a, b)); continue; }
      Entity q;                                            // letters of a filled font come out as filled pieces
      q.type = EType::Solid;
      q.v = {{a}, {b}, {o.origin + P2{p.x3, p.y3}}, {o.origin + P2{p.x2, p.y2}}};
      out.push_back(q);
    }
    for (auto& q : join(lines, e.height * 1e-5, nullptr, false)) out.push_back(q);
    if (out.empty()) continue;
    const std::string g = freeGroup(s, "Letters");
    s.db.erase(i);
    for (auto& q : out) { q.props = e.props; q.group = g; s.add(q, false); }
    ++n;
  }
  s.print(std::to_string(n) + (n == 1 ? " text turned into lines." : " texts turned into lines."));
}

Task<> cmdArctext(Session& s) {
  Reply r = co_await s.askEntity("Select an arc or a circle");
  if (!r.id) co_return;
  const Entity c = *s.db.get(r.id);
  if (c.type != EType::Arc && c.type != EType::Circle) throw Fail("That is not an arc.");
  Reply t = co_await s.askText("Enter text");
  if (t.kind != Reply::Text) co_return;
  double h = s.tables().textHeight, off = s.remembered("arctextoffset", -1);
  if (off < 0) off = h * 0.5;
  Reply k = co_await s.askDistance("Specify height", {}, {}, s.len(h));
  if (k.kind == Reply::Number && k.n > 0) h = k.n;
  k = co_await s.askDistance("Specify distance from the arc", {}, {}, s.len(off));
  if (k.kind == Reply::Number) s.num["arctextoffset"] = off = k.n;
  Reply side = co_await s.askKey("Which side of the arc should the text stand on?", {"Outside", "Inside"}, "Outside");
  const bool in = side.key("Inside");
  const auto& st = styleOf(s, s.tables().textStyle);
  const Font& f = fontNamed(st.font);
  // Reading left to right means clockwise on the outside at the top, anticlockwise on the inside at the bottom.
  const double mid = c.type == EType::Circle ? (in ? -kPi / 2 : kPi / 2) : (c.a0 + c.a1) / 2;
  const bool below = std::sin(mid) < -1e-9;
  const bool clockwise = !below;
  const double base = in ? (clockwise ? c.radius - off - h : c.radius - off) : (clockwise ? c.radius + off : c.radius + off + h);
  if (base <= 0) throw Fail("The arc is too small for that text.");
  const auto chars = decode(t.s);
  double total = 0;
  for (char32_t q : chars) total += f.advance(q) * h * st.widthFactor;
  const std::string g = freeGroup(s, "Arctext");
  double at = -total / 2;
  for (char32_t q : chars) {
    const double w = f.advance(q) * h * st.widthFactor, turn = (at + w / 2) / base;
    at += w;
    if (q == U' ') continue;
    const double a = clockwise ? mid - turn : mid + turn;
    const double rot = clockwise ? a - kPi / 2 : a + kPi / 2;
    Entity e = makeText(polar(c.p(), a, base) - polar({}, rot, w / 2), encode(q), h, std::remainder(rot, 2 * kPi));
    e.style = s.tables().textStyle;
    e.widthFactor = st.widthFactor;
    e.group = g;
    s.add(e);
  }
}

// ---- editing -------------------------------------------------------------------------------------------------------

// Everything that crosses a curve loses the part on one side of it.
Task<> cmdExtrim(Session& s) {
  s.print("Pick a polyline, line, circle, arc or ellipse as the cutting edge...");
  Reply r = co_await s.askEntity("Select object");
  if (!r.id) co_return;
  const Id cutter = r.id;
  const Entity c = *s.db.get(cutter);
  if (!c.isCurve()) throw Fail("Only a curve can cut.");
  r = co_await s.askPoint("Specify the side to trim on");
  if (r.kind != Reply::Point) co_return;
  std::vector<Vertex> loop;
  if (isClosed(c)) for (P2 p : flatten(c, length(c) * 1e-6)) loop.push_back({p});
  auto side = [&](P2 p) {
    if (!loop.empty()) return insideLoop(loop, p);
    const double t = closest(c, p);
    return tangentAt(c, t).cross(p - pointAt(c, t)) > 0;
  };
  const bool gone = side(r.p);
  Box2 near = bounds(c);
  int n = 0;
  for (Id i : s.db.inBox(near)) {
    if (i == cutter || !s.db.editable(i)) continue;
    const Entity e = *s.db.get(i);
    if (!e.isCurve()) continue;
    std::vector<double> at;
    for (auto& h : intersect(e, c)) at.push_back(h.t1);
    std::sort(at.begin(), at.end());
    const Range g = range(e);
    const double small = (g.hi - g.lo) * 1e-9;
    at.erase(std::unique(at.begin(), at.end(), [&](double a, double b) { return b - a < small; }), at.end());
    const bool closed = isClosed(e);
    std::vector<std::pair<double, double>> parts;
    if (e.type == EType::XLine || e.type == EType::Ray) {
      if (at.empty()) continue;
      // Endless ones are cut as very long lines.
      const double far = dist(near.lo, near.hi) * 1000 + 1;
      const P2 u = (e.p(1) - e.p(0)).unit();
      Entity l = makeLine(e.type == EType::Ray ? e.p(0) : pointAt(e, at.front()) - u * far, pointAt(e, at.back()) + u * far);
      l.props = e.props;
      std::vector<double> q;
      for (auto& h : intersect(l, c)) q.push_back(h.t1);
      std::sort(q.begin(), q.end());
      q.insert(q.begin(), 0), q.push_back(1);
      Ents keep;
      for (std::size_t k = 0; k + 1 < q.size(); ++k) if (q[k + 1] - q[k] > 1e-12 && side(pointAt(l, (q[k] + q[k + 1]) / 2)) != gone) {
        const bool open0 = k == 0 && e.type == EType::XLine, open1 = k + 2 == q.size();
        Entity p = makeLine(pointAt(l, q[k]), pointAt(l, q[k + 1]));
        if (open0 != open1) { p.type = EType::Ray; if (open0) std::swap(p.v[0], p.v[1]); }
        p.props = e.props;
        keep.push_back(p);
      }
      s.db.erase(i);
      for (auto& p : keep) s.add(p, false);
      ++n;
      continue;
    }
    if (closed) {
      if (at.size() < 2) continue;
      for (std::size_t k = 0; k < at.size(); ++k) parts.push_back({at[k], at[(k + 1) % at.size()]});
    } else {
      if (at.empty()) continue;
      if (at.front() - g.lo > small) at.insert(at.begin(), g.lo);
      if (g.hi - at.back() > small) at.push_back(g.hi);
      for (std::size_t k = 0; k + 1 < at.size(); ++k) parts.push_back({at[k], at[k + 1]});
    }
    Ents keep;
    bool cut = false;
    std::vector<std::pair<double, double>> runs;
    for (auto& [a, b] : parts) {
      const Entity q = subcurve(e, a, b);
      const Range m = range(q);
      if (side(pointAt(q, m.lo + (m.hi - m.lo) * 0.5)) == gone) { cut = true; continue; }
      if (!runs.empty() && runs.back().second == a) runs.back().second = b; else runs.push_back({a, b});
    }
    if (!cut) continue;
    if (closed && runs.size() > 1 && runs.back().second == runs.front().first) { runs.front().first = runs.back().first; runs.pop_back(); }
    for (auto& [a, b] : runs) keep.push_back(subcurve(e, a, b));
    if (keep.empty()) { s.db.erase(i); ++n; continue; }
    for (std::size_t k = 0; k < keep.size(); ++k) {
      keep[k].props = e.props;
      if (k == 0) { keep[k].handle = e.handle; s.db.set(i, keep[k]); } else s.add(keep[k], false);
    }
    ++n;
  }
  s.print(std::to_string(n) + (n == 1 ? " object trimmed." : " objects trimmed."));
}

Task<> cmdMocoro(Session& s) {
  auto ids = co_await s.select();
  if (ids.empty()) co_return;
  Reply r = co_await s.askPoint("Specify base point");
  if (r.kind != Reply::Point) co_return;
  P2 base = r.p;
  std::vector<std::vector<Entity>> before;                 // for Undo
  std::vector<P2> bases;
  auto keep = [&] { Ents b; for (Id i : ids) b.push_back(*s.db.get(i)); before.push_back(b); bases.push_back(base); };
  auto apply = [&](const Xform& m) { for (Id i : ids) { Entity e = *s.db.get(i); transform(e, m); s.db.set(i, e); } base = m(base); };
  auto shown = [&](std::function<Xform(P2)> f) {
    Ents g;
    for (Id i : ids) if (g.size() < 3000) g.push_back(*s.db.get(i));
    return Preview([g, f](P2 c, Ents& out) { const Xform m = f(c); for (Entity e : g) { transform(e, m); out.push_back(std::move(e)); } });
  };
  for (;;) {
    Reply k = co_await s.askKey("Select option", {"Move", "Copy", "Rotate", "Scale", "Base pt", "Undo", "eXit"}, "eXit");
    if (k.key("eXit") || k.kind == Reply::Enter) co_return;
    if (k.key("Undo")) {
      if (before.empty()) { s.print("Nothing to undo."); continue; }
      for (std::size_t i = 0; i < ids.size(); ++i) s.db.set(ids[i], before.back()[i]);
      base = bases.back();
      before.pop_back(), bases.pop_back();
      continue;
    }
    const P2 b = base;
    if (k.key("Base pt")) {
      Reply p = co_await s.askPoint("Specify base point", {}, b);
      if (p.kind == Reply::Point) base = p.p;
    } else if (k.key("Move") || k.key("Copy")) {
      const bool copy = k.key("Copy");
      Preview pv = shown([b](P2 c) { return Xform::move(c - b); });
      Reply p = co_await s.askPoint("Specify second point of displacement", {}, b, pv);
      if (p.kind != Reply::Point) continue;
      if (copy) for (Id i : ids) { Entity e = *s.db.get(i); transform(e, Xform::move(p.p - b)); s.add(e, false); }
      else keep(), apply(Xform::move(p.p - b));
    } else if (k.key("Rotate")) {
      Preview pv = shown([b](P2 c) { return Xform::rotate(b, (c - b).angle()); });
      Reply a = co_await s.askAngle("Specify rotation angle", {}, b, "", pv);
      if (a.kind == Reply::Number) keep(), apply(Xform::rotate(b, a.n));
    } else if (k.key("Scale")) {
      Reply f = co_await s.askDistance("Specify scale factor", {}, b);
      if (f.kind == Reply::Number && f.n > 0) keep(), apply(Xform::scale(b, f.n, f.n));
    }
  }
}

Task<> cmdMstretch(Session& s) {
  s.print("Define crossing windows or crossing polygons...");
  std::vector<std::vector<P2>> wins;
  Reply r;
  for (;;) {
    const std::string def = wins.empty() ? "" : "done";
    r = co_await s.askPoint("Specify first point of a crossing window", {"CPolygon", "Undo"}, {}, {}, def);
    if (r.kind == Reply::Enter) break;
    if (r.key("Undo")) { if (!wins.empty()) wins.pop_back(); continue; }
    if (r.key("CPolygon")) {
      std::vector<P2> q;
      for (;;) {
        std::optional<P2> last;
        if (!q.empty()) last = q.back();
        Reply p = co_await s.askPoint("Specify a point of the polygon", {}, last, [q](P2 c, Ents& out) { auto k = q; k.push_back(c); if (k.size() > 1) out.push_back(makePolyline(k, k.size() > 2)); });
        if (p.kind != Reply::Point) break;
        q.push_back(p.p);
      }
      if (q.size() > 2) wins.push_back(q);
      continue;
    }
    if (r.kind != Reply::Point) continue;
    const P2 a = r.p;
    Reply c = co_await s.askPoint("Specify opposite corner", {}, a, [a](P2 q, Ents& out) { out.push_back(makePolyline({a, {q.x, a.y}, q, {a.x, q.y}}, true)); }, "", Session::Corner);
    if (c.kind == Reply::Point) wins.push_back({a, {c.p.x, a.y}, c.p, {a.x, c.p.y}});
  }
  std::set<Id> set;
  for (auto& w : wins) for (Id i : s.pickWindow(w, true)) if (s.db.editable(i)) set.insert(i);
  if (set.empty()) co_return;
  s.print(std::to_string(set.size()) + " found");
  Ents g;
  for (Id i : set) if (g.size() < 3000) g.push_back(*s.db.get(i));
  Reply b = co_await s.askPoint("Specify base point");
  if (b.kind != Reply::Point) co_return;
  const P2 a = b.p;
  Reply to = co_await s.askPoint("Specify second base point", {}, a, [g, wins, a](P2 c, Ents& out) { for (Entity e : g) { stretch(e, wins, c - a); out.push_back(std::move(e)); } });
  if (to.kind != Reply::Point) co_return;
  for (Id i : set) { Entity e = *s.db.get(i); if (stretch(e, wins, to.p - a)) s.db.set(i, e); }
}

Task<> cmdXplode(Session& s) {
  const auto ids = co_await s.select("Select objects to XPlode");
  if (ids.empty()) co_return;
  Props now = s.tables().current;
  bool color = false, layer = false, type = false, inherit = false;
  for (;;) {
    Reply k = co_await s.askKey("Enter an option", {"All", "Color", "LAyer", "LType", "Inherit from parent block", "Explode"}, "Explode");
    if (k.key("Inherit from parent block")) { inherit = true; break; }
    if (k.key("Explode") || k.kind == Reply::Enter) break;
    const bool all = k.key("All");
    if (all || k.key("Color")) {
      Reply c = co_await s.askText("New color for exploded objects", colorName(now));
      if (c.kind == Reply::Text && !parseColor(c.s, now.color, now.trueColor)) { s.print("That is not a colour."); continue; }
      color = true;
    }
    if (all || k.key("LType")) {
      Reply c = co_await s.askText("Enter new linetype name for exploded objects", now.linetype);
      if (c.kind == Reply::Text) {
        if (!sameName(c.s, "ByLayer") && !sameName(c.s, "ByBlock") && !s.tables().linetype(c.s)) { s.print("There is no line type of that name."); continue; }
        now.linetype = c.s;
      }
      type = true;
    }
    if (all || k.key("LAyer")) {
      Reply c = co_await s.askText("Enter new layer name for exploded objects", now.layer);
      if (c.kind == Reply::Text) {
        auto* l = s.tables().layer(c.s);
        if (!l) { s.print("There is no layer of that name."); continue; }
        now.layer = l->name;
      }
      layer = true;
    }
    break;
  }
  int n = 0, no = 0;
  for (Id i : ids) {
    const Entity e = *s.db.get(i);
    Ents parts = brokenUp(s, e);
    if (parts.empty()) { ++no; continue; }
    s.db.erase(i);
    for (auto& p : parts) {
      if (color) p.props.color = now.color, p.props.trueColor = now.trueColor;
      if (type) p.props.linetype = now.linetype;
      if (layer) p.props.layer = now.layer;
      if (inherit) {
        if (p.props.layer == "0") p.props.layer = e.props.layer;
        if (p.props.color == kByBlock) p.props.color = e.props.color, p.props.trueColor = e.props.trueColor;
        if (sameName(p.props.linetype, "ByBlock")) p.props.linetype = e.props.linetype;
        if (p.props.lineweight == kLwByBlock) p.props.lineweight = e.props.lineweight;
      }
      s.add(p, false);
    }
    ++n;
  }
  s.print(std::to_string(n) + (n == 1 ? " object exploded." : " objects exploded.") + (no ? " " + std::to_string(no) + " could not be." : ""));
}

// Two open ends brought together: lines meet at their corner, parallel ones get a round end.
Task<> cmdCloseline(Session& s) {
  auto fits = [](const Entity& e) { return e.type == EType::Line || e.type == EType::Arc || (e.type == EType::Polyline && !isClosed(e)); };
  for (;;) {
    Reply a = co_await s.askEntity("Select the first line, arc or open polyline");
    if (a.kind == Reply::Enter) co_return;
    if (!a.id) continue;
    if (!fits(*s.db.get(a.id))) { s.print("The line segment you selected was invalid. Please select it again."); continue; }
    const Id ia = a.id;
    Id ib = 0;
    Reply b;
    while (!ib) {
      b = co_await s.askEntity("Select the second one");
      if (b.kind == Reply::Enter) co_return;
      if (!b.id) continue;
      if (!fits(*s.db.get(b.id))) { s.print("The line segment you selected was invalid. Please select it again."); continue; }
      ib = b.id;
    }
    Entity A = *s.db.get(ia);
    if (ia == ib) {
      if (A.type != EType::Polyline) { s.print("Pick two different objects."); continue; }
      A.closed = true;
      s.db.set(ia, A);
      continue;
    }
    const Entity B = *s.db.get(ib);
    auto end = [](const Entity& e, P2 p) { const Range g = range(e); const P2 q = pointAt(e, g.lo), w = pointAt(e, g.hi); return dist(q, p) < dist(w, p) ? q : w; };
    if (A.type == EType::Line && B.type == EType::Line) {
      const P2 u = (A.p(1) - A.p(0)).unit(), v = (B.p(1) - B.p(0)).unit();
      if (std::fabs(u.cross(v)) < 1e-9) {
        const P2 p = end(A, a.p), q = end(B, b.p), out = p == A.p(1) ? u : -u;
        // Square across from the end that reaches further.
        const P2 far = (q - p).dot(out) > 0 ? q : p;
        const P2 pa = p + out * (far - p).dot(out), qa = q + out * (far - q).dot(out);
        if (dist(pa, qa) < 1e-9 * (1 + dist(A.p(0), B.p(0)))) {  // one behind the other: a single line from end to end
          double lo = 0, hi = 0;
          for (P2 w : {A.p(1), B.p(0), B.p(1)}) lo = std::min(lo, (w - A.p(0)).dot(u)), hi = std::max(hi, (w - A.p(0)).dot(u));
          const P2 o = A.p(0);
          A.v[0].p = o + u * lo, A.v[1].p = o + u * hi;
          s.db.set(ia, A);
          s.db.erase(ib);
          continue;
        }
        Entity A2 = A, B2 = B;
        (p == A.p(1) ? A2.v[1].p : A2.v[0].p) = pa;
        (q == B.p(1) ? B2.v[1].p : B2.v[0].p) = qa;
        s.db.set(ia, A2);
        s.db.set(ib, B2);
        const P2 mid = (pa + qa) / 2;
        const bool left = (qa - pa).cross(out) < 0;        // anticlockwise from pa to qa bulges to the right of that way
        Entity arc = left ? makeArc(mid, dist(pa, qa) / 2, (pa - mid).angle(), (qa - mid).angle()) : makeArc(mid, dist(pa, qa) / 2, (qa - mid).angle(), (pa - mid).angle());
        if (arc.a1 <= arc.a0) arc.a1 += 2 * kPi;
        arc.props = A.props;
        s.add(arc, false);
        continue;
      }
    }
    const auto f = fillet(A, a.p, B, b.p, 0, true);
    if (!f) { s.print("Those two do not meet."); continue; }
    Entity x = f->first, y = f->second;
    x.props = A.props, x.handle = A.handle;
    s.db.set(ia, x);
    if (f->joined) { s.db.erase(ib); continue; }
    y.props = B.props, y.handle = B.handle;
    s.db.set(ib, y);
  }
}

Task<> cmdFlatten(Session& s) {
  const auto ids = co_await s.select("Select objects to convert to 2D");
  if (ids.empty()) co_return;
  int n = 0;
  double most = 0;
  for (Id i : ids) if (Entity e = *s.db.get(i); e.lift != 0) {
    most = std::max(most, std::fabs(e.lift));
    e.lift = 0;
    s.db.set(i, std::move(e));
    ++n;
  }
  const int flat = int(ids.size()) - n;
  if (n) s.print(std::to_string(n) + (n == 1 ? " object" : " objects") + " brought down to the paper, from up to " + s.len(most) + " above or below it.");
  if (flat) s.print(std::to_string(flat) + (flat == 1 ? " object lies" : " objects lie") + " flat already.");
}

// ---- filling an area with a block or a picture -----------------------------------------------------------------------

// An outline with its holes as one line round, going in to each hole and back the same way.
std::vector<P2> inOneGo(const Loops& area, double tol) {
  std::vector<std::vector<P2>> ls;
  for (auto& l : area) {
    auto q = flattenLoop(l, true, tol);
    if (q.size() > 1 && dist(q.front(), q.back()) < tol) q.pop_back();
    double a = 0;
    for (std::size_t i = 0; i < q.size(); ++i) a += q[i].cross(q[(i + 1) % q.size()]);
    if ((a > 0) != ls.empty()) std::reverse(q.begin(), q.end());
    if (q.size() > 2) ls.push_back(q);
  }
  if (ls.empty()) return {};
  auto out = ls[0];
  for (std::size_t k = 1; k < ls.size(); ++k) {
    std::size_t bi = 0, bj = 0;
    double best = 1e300;
    for (std::size_t i = 0; i < out.size(); ++i) for (std::size_t j = 0; j < ls[k].size(); ++j) if (double d = dist(out[i], ls[k][j]); d < best) best = d, bi = i, bj = j;
    std::vector<P2> in;
    for (std::size_t j = 0; j <= ls[k].size(); ++j) in.push_back(ls[k][(bj + j) % ls[k].size()]);
    in.push_back(out[bi]);
    out.insert(out.begin() + std::ptrdiff_t(bi) + 1, in.begin(), in.end());
  }
  return out;
}

Task<> cmdSuperhatch(Session& s) {
  Reply k = co_await s.askKey("Fill the area with", {"Block", "Image", "Wipeout"}, "Block");
  Entity cell;                                             // one tile, its lower left corner at 0,0
  P2 size;
  if (k.key("Wipeout")) cell.type = EType::Wipeout;
  else if (k.key("Image")) {
    Reply f = co_await s.askText("Enter the picture's file name", s.str["superimage"]);
    const std::string file = f.kind == Reply::Text ? f.s : s.str["superimage"];
    if (file.empty()) co_return;
    s.str["superimage"] = file;
    cell.type = EType::Image;
    cell.text = file;
    Reply w = co_await s.askDistance("Specify the width of one picture", {}, {}, s.len(s.remembered("superwidth", 100)));
    const double wide = w.kind == Reply::Number && w.n > 0 ? w.n : s.remembered("superwidth", 100);
    s.num["superwidth"] = wide;
    Reply h = co_await s.askDistance("Specify its height", {}, {}, s.len(wide));
    const double high = h.kind == Reply::Number && h.n > 0 ? h.n : wide;
    size = {wide, high};
    cell.v = {{{0, 0}}, {{wide, 0}}, {{0, high}}};
  } else {
    Reply n = co_await s.askText("Enter block name", s.str["superblock"]);
    const std::string name = n.kind == Reply::Text ? n.s : s.str["superblock"];
    auto* b = s.tables().block(name);
    if (!b) throw Fail("There is no block called \"" + name + "\".");
    s.str["superblock"] = b->name;
    double sc = s.remembered("superscale", 1);
    Reply q = co_await s.askNumber("Enter its scale", {}, formatLength(sc, 2, 4));
    if (q.kind == Reply::Number && q.n > 0) s.num["superscale"] = sc = q.n;
    cell.type = EType::Insert;
    cell.block = b->name;
    cell.v = {{{0, 0}}};
    cell.sx = cell.sy = sc;
    const Box2 box = boundsIn(cell, s.tables());
    if (!box.valid()) throw Fail("That block is empty.");
    size = box.hi - box.lo;
    if (!(size.x > 0) || !(size.y > 0)) throw Fail("That block has no width or no height to repeat.");
    Reply g = co_await s.askDistance("Specify distance between the blocks", {}, {}, s.len(s.remembered("supergap", 0)));
    if (g.kind == Reply::Number && g.n >= 0) s.num["supergap"] = g.n;
    size = size + P2{s.remembered("supergap", 0), s.remembered("supergap", 0)};
    cell.v[0].p = -box.lo;
  }
  for (;;) {
    Reply r = co_await s.askPoint("Pick internal point");
    if (r.kind != Reply::Point) co_return;
    const auto area = boundaryAround(s.db, r.p);
    if (!area) { s.print("Valid boundary not found."); continue; }
    Box2 all;
    for (auto& v : area->front()) all.add(v.p);
    const auto edge = inOneGo(*area, dist(all.lo, all.hi) * 1e-4);
    if (edge.size() < 3) continue;
    all = {};
    for (P2 p : edge) all.add(p);
    const std::string g = freeGroup(s, "Superhatch");
    if (cell.type == EType::Wipeout) {
      Entity w = cell;
      for (P2 p : edge) w.v.push_back({p});
      s.add(w);
      continue;
    }
    const long nx = long(std::ceil((all.hi.x - all.lo.x) / size.x - 1e-9)), ny = long(std::ceil((all.hi.y - all.lo.y) / size.y - 1e-9));
    if (double(nx) * double(ny) > 20000) { s.print("That would take " + std::to_string(nx * ny) + " copies. Use a larger size."); continue; }
    const Entity rim = makePolyline(edge, true);
    for (long y = 0; y < ny; ++y) for (long x = 0; x < nx; ++x) {
      const P2 at = all.lo + P2{double(x) * size.x, double(y) * size.y};
      const std::vector<P2> tile{at, at + P2{size.x, 0}, at + size, at + P2{0, size.y}};
      const bool cut = crossed(rim, tile);
      if (!cut && !insidePolygon(edge, at + size / 2)) continue;
      Entity e = cell;
      transform(e, Xform::move(at));
      if (cut) {
        std::vector<Vertex> l;
        if (e.type == EType::Insert) {
          const P2 o = e.p();
          const P2 base = s.tables().block(e.block)->base;
          for (P2 p : edge) l.push_back({base + (p - o) / e.sx});
        } else for (P2 p : edge) l.push_back({{(p.x - at.x) / size.x, (p.y - at.y) / size.y}});
        e.loops = {l};
      }
      e.group = g;
      s.add(e);
    }
  }
}

// ---- measuring ---------------------------------------------------------------------------------------------------------

// Distances from the crosshair to what lies left, right, above and below, as it moves.
Task<> cmdRapiddist(Session& s) {
  for (;;) {
    Session* q = &s;
    const Tables* t = &s.tables();
    Preview pv = [q, t](P2 c, Ents& out) {
      const double px = q->pickRadius > 0 ? q->pickRadius / 5 : 1, far = px * 4000, h = px * 13;
      std::array<std::optional<P2>, 4> hit;
      const P2 way[4] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
      for (int k = 0; k < 4; ++k) {
        const Entity ray = makeLine(c, c + way[k] * far);
        Box2 b = bounds(ray);
        double best = far;
        for (Id i : q->db.inBox(b)) {
          const Entity& e = *q->db.get(i);
          auto each = [&](const Entity& p) { if (p.isCurve()) for (auto& m : intersect(ray, p)) if (double d = dist(m.p, c); d > px && d < best) best = d, hit[std::size_t(k)] = m.p; };
          if (e.isCurve()) each(e);
          else if (e.type == EType::Insert) partsIn(e, *t, b, each);
        }
      }
      auto show = [&](P2 a, P2 b, bool across) {
        out.push_back(makeLine(a, b));
        const P2 end = dist(a, c) > dist(b, c) ? a : b;       // clear of the crosshair
        Entity x = makeText(c + (end - c) * 0.55 + (across ? P2{0, px * 4} : P2{px * 4, 0}), q->len(dist(a, b)), h);
        out.push_back(x);
      };
      for (int k = 0; k < 2; ++k) {
        const auto &a = hit[std::size_t(k)], &b = hit[std::size_t(k + 2)];
        if (a && b) show(*b, *a, k == 0);                  // the whole gap between two things
        else if (a) show(c, *a, k == 0);
        else if (b) show(*b, c, k == 0);
      }
    };
    Reply r = co_await s.askPoint("Move the cursor to see distances, click to write them down", {"eXit"}, {}, pv, "eXit");
    if (r.kind != Reply::Point) co_return;
    Ents seen;
    pv(r.p, seen);
    std::string all;
    for (auto& e : seen) if (e.type == EType::Text) all += (all.empty() ? "" : ",  ") + e.text;
    s.print(all.empty() ? "Nothing in line with that place." : "Distances: " + all);
  }
}

Task<> cmdAreatable(Session& s) {
  Reply k = co_await s.askKey("Create a table?", {"Yes", "No"}, "Yes");
  const bool table = !k.key("No");
  k = co_await s.askKey("Calculate the sum of the areas?", {"Yes", "No"}, "Yes");
  const bool sum = !k.key("No");
  std::string cells = "No.\tArea\tPerimeter\n";
  double total = 0;
  int n = 0;
  const std::string g = freeGroup(s, "Areas");
  bool objects = false;
  for (;;) {
    Reply r;
    Loops loops;
    if (objects) {
      r = co_await s.askEntity("Select a closed object", {"Point inside"});
      if (r.key("Point inside")) { objects = false; continue; }
      if (r.kind == Reply::Enter) break;
      if (!r.id) continue;
      const Entity e = *s.db.get(r.id);
      if (e.type == EType::Hatch) loops = e.loops;
      else if (e.isCurve() && isClosed(e)) loops = {e.type == EType::Polyline ? e.v : toPolyline(e, length(e) * 1e-6).v};
      else { s.print("That object does not enclose an area."); continue; }
    } else {
      r = co_await s.askPoint("Pick internal point", {"Object"});
      if (r.key("Object")) { objects = true; continue; }
      if (r.kind != Reply::Point) break;
      auto b = boundaryAround(s.db, r.p);
      if (!b) { s.print("Valid boundary not found."); continue; }
      loops = *b;
    }
    Entity h;
    h.type = EType::Hatch;
    h.loops = loops;
    double round = 0;
    P2 c;
    double A = 0;
    for (auto& l : loops) { Entity p; p.type = EType::Polyline; p.closed = true; p.v = l; round += length(p); }
    const auto q = flattenLoop(loops[0], true, dist(bounds(h).lo, bounds(h).hi) * 1e-3);
    const P2 o = q[0];
    for (std::size_t i = 0; i < q.size(); ++i) { const P2 a = q[i] - o, b = q[(i + 1) % q.size()] - o; const double w = a.cross(b); A += w; c = c + (a + b) * w; }
    c = std::fabs(A) > 0 ? o + c / (3 * A) : r.p;
    if (!insideLoop(loops[0], c)) c = r.p;
    const double a = area(h);
    total += a;
    ++n;
    Entity t = makeText(c, std::to_string(n), s.tables().textHeight);
    t.type = EType::MText;
    t.attach = 5;
    t.style = s.tables().textStyle;
    t.group = g;
    s.add(t);
    cells += std::to_string(n) + "\t" + s.len(a) + "\t" + s.len(round) + "\n";
    s.print(std::to_string(n) + ": Area = " + s.len(a) + ", Perimeter = " + s.len(round));
  }
  if (!n) co_return;
  if (sum) cells += "Total\t" + s.len(total) + "\n", s.print("Total area = " + s.len(total));
  if (table) co_await placeTable(s, cells);
}

// Blocks and their attributes, or everything by kind, counted into a table or a file.
Task<> cmdDataextraction(Session& s) {
  Reply k = co_await s.askKey("List", {"Blocks", "Every kind of object"}, "Blocks");
  std::string cells;
  if (k.key("Every kind of object")) {
    struct Sum { int n = 0; double len = 0, area = 0; };
    std::map<std::pair<std::string, std::string>, Sum> all;
    for (Id i : s.db.order()) {
      const Entity& e = *s.db.get(i);
      if (!s.db.visible(i)) continue;
      auto& q = all[{typeName(e.type), e.props.layer}];
      ++q.n;
      if (e.isCurve() && e.type != EType::XLine && e.type != EType::Ray) q.len += length(e);
      if (e.type == EType::Hatch || (e.isCurve() && isClosed(e))) q.area += area(e);
    }
    cells = "Kind\tLayer\tCount\tLength\tArea\n";
    for (auto& [w, q] : all) {
      std::string name = w.first.substr(0, 1);
      for (std::size_t i = 1; i < w.first.size(); ++i) name += char(std::tolower((unsigned char)w.first[i]));
      cells += name + "\t" + w.second + "\t" + std::to_string(q.n) + "\t" + (q.len > 0 ? s.len(q.len) : "") + "\t" + (q.area > 0 ? s.len(q.area) : "") + "\n";
    }
  } else {
    std::map<Strs, int> rows;
    Strs tags;
    for (Id i : s.db.order()) if (auto& e = *s.db.get(i); e.type == EType::Insert && s.db.visible(i)) for (auto& a : e.attribs) if (std::find(tags.begin(), tags.end(), a.tag) == tags.end()) tags.push_back(a.tag);
    for (Id i : s.db.order()) {
      const Entity& e = *s.db.get(i);
      if (e.type != EType::Insert || !s.db.visible(i) || e.block.empty() || e.block[0] == '*') continue;
      Strs row{e.block};
      for (auto& t : tags) { row.push_back(""); for (auto& a : e.attribs) if (a.tag == t) row.back() = a.value; }
      ++rows[row];
    }
    if (rows.empty()) throw Fail("There are no blocks in this drawing.");
    cells = "Block";
    for (auto& t : tags) cells += "\t" + t;
    cells += "\tCount\n";
    for (auto& [r, n] : rows) { for (auto& c : r) cells += c + "\t"; cells += std::to_string(n) + "\n"; }
  }
  Reply to = co_await s.askKey("Put the list in", {"Table", "File"}, "Table");
  if (to.key("File")) { s.ui({"savelist", cells, {}}); co_return; }
  co_await placeTable(s, cells);
}

// ---- tolerances ------------------------------------------------------------------------------------------------------

const Strs& toleranceKinds() {
  static const Strs k{"POsition", "COncentricity", "SYmmetry", "PArallelism", "PErpendicularity", "ANgularity", "CYlindricity", "FLatness", "CIrcularity", "STraightness", "SUrface profile", "LIne profile", "CR circular runout", "TR total runout"};
  return k;
}
// Signs one unit high, around 0,0.
Ents toleranceSign(const std::string& k) {
  auto l = [](double a, double b, double c, double d) { return makeLine({a, b}, {c, d}); };
  auto arrow = [&](double x) { return Ents{l(x - 0.35, -0.45, x + 0.25, 0.45), l(x + 0.25, 0.45, x + 0.18, 0.18), l(x + 0.25, 0.45, x + 0.02, 0.3)}; };
  if (k == "POsition") return {makeCircle({}, 0.3), l(-0.5, 0, 0.5, 0), l(0, -0.5, 0, 0.5)};
  if (k == "COncentricity") return {makeCircle({}, 0.25), makeCircle({}, 0.48)};
  if (k == "SYmmetry") return {l(-0.5, 0, 0.5, 0), l(-0.3, 0.25, 0.3, 0.25), l(-0.3, -0.25, 0.3, -0.25)};
  if (k == "PArallelism") return {l(-0.4, -0.45, -0.05, 0.45), l(0.05, -0.45, 0.4, 0.45)};
  if (k == "PErpendicularity") return {l(-0.5, -0.45, 0.5, -0.45), l(0, -0.45, 0, 0.45)};
  if (k == "ANgularity") return {l(-0.5, -0.4, 0.5, -0.4), l(-0.5, -0.4, 0.4, 0.4)};
  if (k == "CYlindricity") return {makeCircle({}, 0.28), l(-0.5, -0.45, -0.12, 0.45), l(0.12, -0.45, 0.5, 0.45)};
  if (k == "FLatness") return {makePolyline({{-0.5, -0.3}, {0.2, -0.3}, {0.5, 0.3}, {-0.2, 0.3}}, true)};
  if (k == "CIrcularity") return {makeCircle({}, 0.4)};
  if (k == "STraightness") return {l(-0.5, 0, 0.5, 0)};
  if (k == "SUrface profile") return {makeArc({0, -0.25}, 0.5, 0, kPi), l(-0.5, -0.25, 0.5, -0.25)};
  if (k == "LIne profile") return {makeArc({0, -0.25}, 0.5, 0, kPi)};
  if (k == "CR circular runout") return arrow(0);
  Ents a = arrow(-0.2), b = arrow(0.25);
  a.insert(a.end(), b.begin(), b.end());
  a.push_back(l(-0.55, -0.45, -0.1, -0.45));
  return a;
}
Task<> cmdTolerance(Session& s) {
  Strs kinds = toleranceKinds();
  Reply k = co_await s.askKey("Enter the kind of tolerance", kinds, "POsition");
  const std::string kind = k.s.empty() ? "POsition" : k.s;
  Reply v = co_await s.askText("Enter the tolerance, with D in front for a diameter", "0.1");
  std::string val = v.kind == Reply::Text ? v.s : "0.1";
  if (!val.empty() && (val[0] == 'D' || val[0] == 'd')) val = "\xC3\x98" + val.substr(1);
  Strs boxes{val};
  for (const char* q : {"Enter first datum", "Enter second datum", "Enter third datum"}) {
    Reply d = co_await s.askText(q, "none");
    if (d.kind != Reply::Text || d.s.empty()) break;
    boxes.push_back(d.s);
  }
  const auto& ds = s.tables().dimStyleDef(s.tables().dimStyle);
  const double h = ds.text * ds.scale, H = h * 2;
  const auto& st = styleOf(s, ds.textStyle);
  auto build = [=](P2 o) {
    Ents out;
    double x = 0;
    auto box = [&](double w) { out.push_back(makePolyline({o + P2{x, -H / 2}, o + P2{x + w, -H / 2}, o + P2{x + w, H / 2}, o + P2{x, H / 2}}, true)); x += w; };
    for (Entity e : toleranceSign(kind)) { transform(e, Xform::move(o + P2{H / 2, 0}) * Xform::scale({}, h * 1.2, h * 1.2)); out.push_back(e); }
    box(H);
    for (auto& b : boxes) {
      const double w = std::max(H, textWidth(b, st, h) + h);
      Entity t = makeText(o + P2{x + w / 2, 0}, b, h);
      t.type = EType::MText;
      t.attach = 5;
      t.style = st.name;
      out.push_back(t);
      box(w);
    }
    return out;
  };
  Reply p = co_await s.askPoint("Specify tolerance location", {}, {}, [build](P2 c, Ents& out) { for (auto& e : build(c)) out.push_back(e); });
  if (p.kind != Reply::Point) co_return;
  const std::string g = freeGroup(s, "Tolerance");
  for (auto& e : build(p.p)) { e.group = g; s.add(e); }
}

// ---- sheets ----------------------------------------------------------------------------------------------------------

Task<> cmdViewports(Session& s) {
  auto* m = dynamic_cast<MemDb*>(&s.db);
  if (!m || m->space.empty()) throw Fail("Viewports go on a layout. Click a layout tab first.");
  Reply c = co_await s.askKey("How many viewports?", {"1", "2", "3", "4"}, "4");
  const int n = c.kind == Reply::Key ? std::atoi(c.s.c_str()) : 4;
  bool side = true;
  if (n == 2 || n == 3) {
    Reply k = co_await s.askKey("Divide it", {"Vertical", "Horizontal"}, "Vertical");
    side = !k.key("Horizontal");
  }
  Box2 b;
  Reply a = co_await s.askPoint("Specify first corner", {"Fit"}, {}, {}, "Fit");
  if (a.kind == Reply::Point) {
    const P2 o = a.p;
    Reply q = co_await s.askPoint("Specify opposite corner", {}, o, [o](P2 w, Ents& out) { out.push_back(makePolyline({o, {w.x, o.y}, w, {o.x, w.y}}, true)); }, "", Session::Corner);
    if (q.kind != Reply::Point) co_return;
    b.add(o), b.add(q.p);
  } else for (auto& l : s.tables().layouts) if (l.name == m->space) b = l.sheet(l.margin);
  const P2 z = b.hi - b.lo;
  if (z.x < 0.05 || z.y < 0.05) throw Fail("That is too small.");
  std::vector<Box2> at;
  auto part = [&](double x0, double y0, double x1, double y1) { at.push_back({b.lo + P2{z.x * x0, z.y * y0}, b.lo + P2{z.x * x1, z.y * y1}}); };
  if (n == 1) part(0, 0, 1, 1);
  else if (n == 2) { if (side) part(0, 0, .5, 1), part(.5, 0, 1, 1); else part(0, .5, 1, 1), part(0, 0, 1, .5); }
  else if (n == 3) { if (side) part(0, 0, .5, 1), part(.5, .5, 1, 1), part(.5, 0, 1, .5); else part(0, .5, 1, 1), part(0, 0, .5, .5), part(.5, 0, 1, .5); }
  else part(0, .5, .5, 1), part(.5, .5, 1, 1), part(0, 0, .5, .5), part(.5, 0, 1, .5);
  Box2 all;
  for (Id i : m->orderOf("")) if (auto t = s.db.get(i)->type; t != EType::XLine && t != EType::Ray) all.add(s.db.box(i));
  for (auto& q : at) {
    Entity e;
    e.type = EType::Viewport;
    e.sx = q.hi.x - q.lo.x;
    e.sy = q.hi.y - q.lo.y;
    P2 mid;
    if (all.valid()) mid = all.center();
    e.v = {{q.center()}, {mid}};
    if (all.valid()) e.patternScale = std::min(e.sx / std::max(1e-9, all.hi.x - all.lo.x), e.sy / std::max(1e-9, all.hi.y - all.lo.y)) * 0.95;
    s.add(e);
  }
}

// ---- layers that choose themselves, short forms, settings, recording -----------------------------------------------------

Task<> cmdAutolayer(Session& s) {
  if (s.autoLayers.empty()) s.autoLayers = {{"DIM", "Dimensions"}, {"TEXT", "Text"}, {"HATCH", "Hatch"}};
  for (;;) {
    s.print(std::string("Automatic layers are ") + (s.autoLayer ? "on." : "off."));
    for (auto& [what, to] : s.autoLayers) s.print("  " + what + "  ->  " + to);
    const std::string def = s.autoLayer ? "exit" : "ON";
    Reply k = co_await s.askKey("Enter an option", {"ON", "OFf", "Add", "Remove", "Clear"}, def);
    if (k.key("exit")) co_return;
    if (k.key("ON")) { s.autoLayer = true; co_return; }
    if (k.key("OFf")) { s.autoLayer = false; co_return; }
    if (k.key("Clear")) { s.autoLayers.clear(); continue; }
    if (k.kind != Reply::Key) co_return;
    Reply w = co_await s.askText("Enter a command, or DIM, TEXT or HATCH");
    if (w.kind != Reply::Text) continue;
    std::string what = w.s;
    std::transform(what.begin(), what.end(), what.begin(), [](unsigned char c) { return char(std::toupper(c)); });
    if (what != "DIM" && what != "TEXT" && what != "HATCH") {
      auto* c = Commands::instance().find(what);
      if (!c) { s.print("There is no command called \"" + w.s + "\"."); continue; }
      what = c->name;
    }
    if (k.key("Remove")) { if (!s.autoLayers.erase(what)) s.print("That one is not in the list."); continue; }
    Reply l = co_await s.askText("Enter the layer it draws on", s.tables().current.layer);
    s.autoLayers[what] = l.kind == Reply::Text ? l.s : s.tables().current.layer;
  }
}

Task<> cmdAliasedit(Session& s) {
  auto& c = Commands::instance();
  for (;;) {
    Reply k = co_await s.askKey("Short forms", {"Add", "Remove", "List"}, "exit");
    if (k.key("List")) {
      if (c.own.empty()) s.print("You have none of your own. The built-in ones are listed under HELP.");
      for (auto& [a, n] : c.own) s.print("  " + a + "  ->  " + n);
      continue;
    }
    if (k.key("Remove")) {
      Reply a = co_await s.askText("Enter the short form to remove");
      if (a.kind == Reply::Text) s.print(c.alias(a.s, "") ? "Removed." : "That is not one of yours.");
    } else if (k.key("Add")) {
      Reply a = co_await s.askText("Enter the short form");
      if (a.kind != Reply::Text) continue;
      Reply n = co_await s.askText("Enter the command it stands for");
      if (n.kind != Reply::Text) continue;
      auto* to = c.find(n.s);
      if (!to || !c.alias(a.s, to->name)) { s.print("There is no command called \"" + n.s + "\"."); continue; }
      s.print(a.s + "  ->  " + to->name);
    } else break;
    s.ui({"saveprefs", "", {}});
  }
}

Task<> cmdSetvar(Session& s) {
  std::string name = std::exchange(s.str["setvar"], "");
  if (name.empty()) {
    Strs q{"?"};
    Reply n = co_await s.askText("Enter variable name", "?", q);
    name = n.kind == Reply::Text ? n.s : "?";
  }
  if (name == "?") {
    for (auto& v : variables()) s.print("  " + v.name + "  =  " + v.get(s) + "    " + v.help);
    co_return;
  }
  auto* v = variable(name);
  if (!v) throw Fail("Unknown variable name \"" + name + "\". SETVAR ? lists them.");
  Reply r = co_await s.askText("Enter new value for " + v->name, v->get(s));
  if (r.kind == Reply::Text && !v->set(s, r.s)) throw Fail("That is not a value it takes. It stays " + v->get(s) + ".");
}

Task<> cmdActrecord(Session& s) {
  if (s.recording) throw Fail("Recording is on already. ACTSTOP ends it.");
  s.recording = "";
  s.print("Recording. ACTSTOP ends it and asks where to keep the steps.");
  co_return;
}
Task<> cmdActstop(Session& s) {
  if (!s.recording) throw Fail("Nothing is being recorded.");
  const std::string all = *s.recording;
  s.recording.reset();
  if (all.empty()) { s.print("Nothing was done while recording."); co_return; }
  s.ui({"savescript", all, {}});
}

CommandFn ask(const char* what) {
  return [what](Session& s) -> Task<void> {
    s.ui({what, "", {}});
    co_return;
  };
}
}  // namespace

const std::vector<Variable>& variables() {
  using Get = std::function<double(Session&)>;
  using Put = std::function<void(Session&, double)>;
  static const std::vector<Variable> all = [] {
    std::vector<Variable> v;
    auto value = [](double d) { return formatLength(d, 2, 8); };
    auto number = [&](const char* n, const char* h, Get g, Put p, double lo, double hi, bool whole = false) {
      v.push_back({n, h, [g, value](Session& s) { return value(g(s)); }, [=](Session& s, const std::string& t) {
        auto d = parseLength(t);
        if (!d || *d < lo || *d > hi || (whole && *d != std::floor(*d))) return false;
        p(s, *d);
        return true;
      }});
    };
    auto held = [&](const char* n, const char* h, const char* key, double def, double lo, double hi, double unit = 1) {
      number(n, h, [=](Session& s) { return s.remembered(key, def) / unit; }, [=](Session& s, double d) { s.num[key] = d * unit; }, lo, hi);
    };
    // One of the drawing's own settings.
    auto table = [&](const char* n, const char* h, std::function<double&(Tables&)> at, double lo, double hi) {
      number(n, h, [=](Session& s) { Tables t = s.tables(); return at(t); }, [=](Session& s, double d) { Tables t = s.tables(); at(t) = d; s.db.setTables(t); }, lo, hi);
    };
    auto count = [&](const char* n, const char* h, std::function<int&(Tables&)> at, double lo, double hi) {
      number(n, h, [=](Session& s) { Tables t = s.tables(); return double(at(t)); }, [=](Session& s, double d) { Tables t = s.tables(); at(t) = int(d); s.db.setTables(t); }, lo, hi, true);
    };
    const double big = 1e12;
    count("AUNITS", "How angles are shown: 0 degrees, 1 degrees and minutes, 3 radians", [](Tables& t) -> int& { return t.aunits; }, 0, 4);
    count("AUPREC", "Places shown for angles", [](Tables& t) -> int& { return t.auprec; }, 0, 8);
    v.push_back({"CECOLOR", "Colour of new objects", [](Session& s) { return colorName(s.tables().current); }, [](Session& s, const std::string& t) { Tables q = s.tables(); if (!parseColor(t, q.current.color, q.current.trueColor)) return false; s.db.setTables(q); return true; }});
    table("CELTSCALE", "Line type scale of new objects", [](Tables& t) -> double& { return t.current.ltscale; }, 1e-9, big);
    v.push_back({"CELTYPE", "Line type of new objects", [](Session& s) { return s.tables().current.linetype; }, [](Session& s, const std::string& t) { if (!sameName(t, "ByLayer") && !sameName(t, "ByBlock") && !s.tables().linetype(t)) return false; Tables q = s.tables(); q.current.linetype = t; s.db.setTables(q); return true; }});
    held("CHAMFERA", "First chamfer distance", "chamfera", 0, 0, big);
    held("CHAMFERB", "Second chamfer distance", "chamferb", 0, 0, big);
    held("CIRCLERAD", "Radius offered for the next circle", "circlerad", 0, 0, big);
    v.push_back({"CLAYER", "Current layer", [](Session& s) { return s.tables().current.layer; }, [](Session& s, const std::string& t) { auto* l = s.tables().layer(t); if (!l || l->frozen) return false; Tables q = s.tables(); q.current.layer = l->name; s.db.setTables(q); return true; }});
    held("CMLSCALE", "Scale of double lines", "mlscale", 1, -big, big);
    v.push_back({"CMLSTYLE", "Style of double lines", [](Session& s) { return s.tables().mlineStyle; }, [](Session& s, const std::string& t) { for (auto& m : s.tables().mlineStyles) if (sameName(m.name, t)) { Tables q = s.tables(); q.mlineStyle = m.name; s.db.setTables(q); return true; } return false; }});
    number("DIMSCALE", "Overall size of dimensions in the current style", [](Session& s) { return s.tables().dimStyleDef(s.tables().dimStyle).scale; }, [](Session& s, double d) { Tables t = s.tables(); for (auto& q : t.dimStyles) if (sameName(q.name, t.dimStyle)) q.scale = d; s.db.setTables(t); }, 1e-9, big);
    v.push_back({"DIMSTYLE", "Current dimension style", [](Session& s) { return s.tables().dimStyle; }, [](Session& s, const std::string& t) { for (auto& m : s.tables().dimStyles) if (sameName(m.name, t)) { Tables q = s.tables(); q.dimStyle = m.name; s.db.setTables(q); return true; } return false; }});
    held("EDGEMODE", "Trim and extend also to where edges would meet if longer: 0 or 1", "edgemode", 0, 0, 1);
    held("FILLETRAD", "Fillet radius", "filletrad", 0, 0, big);
    held("HPANG", "Hatch angle", "hpang", 0, -360, 360, kPi / 180);
    held("HPASSOC", "New hatches follow the objects around them: 0 or 1", "hpassoc", 1, 0, 1);
    v.push_back({"HPNAME", "Hatch pattern", [](Session& s) { return s.str.count("hpname") ? s.str["hpname"] : std::string("ANSI31"); }, [](Session& s, const std::string& t) { auto* p = hatchPattern(t); if (!p) return false; s.str["hpname"] = p->name; return true; }});
    held("HPSCALE", "Hatch scale", "hpscale", 1, 1e-9, big);
    table("LTSCALE", "Scale of all line types", [](Tables& t) -> double& { return t.ltscale; }, 1e-9, big);
    count("LUNITS", "How lengths are shown: 1 scientific, 2 decimal, 3 engineering, 4 feet and inches, 5 fractions", [](Tables& t) -> int& { return t.lunits; }, 1, 5);
    count("LUPREC", "Places shown for lengths", [](Tables& t) -> int& { return t.luprec; }, 0, 8);
    number("MEASUREMENT", "Hatch patterns and line types in inches (0) or millimetres (1)", [](Session& s) { return s.tables().metric ? 1. : 0.; }, [](Session& s, double d) { Tables t = s.tables(); t.metric = d != 0; s.db.setTables(t); }, 0, 1, true);
    held("OFFSETDIST", "Offset distance; below 0 asks for a point", "offset", -1, -1, big);
    count("PDMODE", "How points look", [](Tables& t) -> int& { return t.pointMode; }, 0, 100);
    table("PDSIZE", "Size of points; 0 is 5% of the screen", [](Tables& t) -> double& { return t.pointSize; }, -100, big);
    held("PLINEWID", "Width of new polylines", "plinewid", 0, 0, big);
    held("POLYSIDES", "Number of sides offered for polygons", "polysides", 4, 3, 1024);
    number("TABLEOBJECTS", "Save tables in a DWG as real tables (1) or as lines and text (0). Try one in your other program first", [](Session& s) { return s.tables().tableObjects ? 1. : 0.; }, [](Session& s, double d) { Tables t = s.tables(); t.tableObjects = d != 0; s.db.setTables(t); }, 0, 1, true);
    table("TEXTSIZE", "Height of new texts", [](Tables& t) -> double& { return t.textHeight; }, 1e-9, big);
    v.push_back({"TEXTSTYLE", "Current text style", [](Session& s) { return s.tables().textStyle; }, [](Session& s, const std::string& t) { auto* q = s.tables().textStyleDef(t); if (!q) return false; Tables w = s.tables(); w.textStyle = q->name; s.db.setTables(w); return true; }});
    held("TRIMMODE", "Fillet and chamfer trim the lines: 0 or 1", "trimmode", 1, 0, 1);
    return v;
  }();
  return all;
}
const Variable* variable(const std::string& name) {
  for (auto& v : variables()) if (sameName(v.name, name)) return &v;
  return nullptr;
}

std::pair<std::size_t, std::size_t> compareDrawings(MemDb& out, const MemDb& a, const MemDb& b) {
  Tables t = a.tables();
  auto plain = [](Entity e) {
    e.handle.clear(), e.group.clear(), e.sources.clear(), e.raw.clear(), e.lift = 0;
    if (e.type == EType::Dimension) e.block.clear();
    return e;
  };
  Ents eb;
  // What a drawing hides stays out.
  auto hidden = [](const Tables& x, const Entity& e) { auto* l = x.layer(e.props.layer); return e.type == EType::Viewport || (l && (!l->on || l->frozen)); };
  for (Id i : b.orderOf("")) if (!hidden(b.tables(), *b.get(i))) eb.push_back(plain(*b.get(i)));
  // A block of the same name with other contents, its own or in a block inside it, goes by another name here so that both show.
  Tables tb = b.tables();
  std::set<std::string> other;
  auto name = [](std::string n) { for (char& c : n) c = char(std::toupper((unsigned char)c)); return n; };
  for (bool more = true; more;) {
    more = false;
    for (auto& [n, d] : tb.blocks) {
      const BlockDef& q = *d;
      auto* p = a.tables().block(q.name);
      if (!p || other.count(name(q.name))) continue;
      bool same = p->entities.size() == q.entities.size();
      for (std::size_t i = 0; same && i < q.entities.size(); ++i) same = plain(p->entities[i]) == plain(q.entities[i]) && !(q.entities[i].type == EType::Insert && other.count(name(q.entities[i].block)));
      if (!same) other.insert(name(q.name)), more = true;
    }
  }
  auto rename = [&](Entity& e) { if (e.type == EType::Insert && other.count(name(e.block))) e.block += " (other)"; };
  for (auto& e : eb) rename(e);
  decltype(tb.blocks) named;
  for (auto& [n, d] : tb.blocks) {
    BlockDef q = *d;
    for (auto& e : q.entities) rename(e);
    if (other.count(name(q.name))) q.name += " (other)";
    std::string key = q.name;
    named[key] = std::make_shared<const BlockDef>(std::move(q));
  }
  tb.blocks = std::move(named);
  adoptTables(t, tb, eb);
  // The parts of a block take the colour of the whole.
  for (auto& [n, d] : t.blocks) {
    BlockDef q = *d;
    std::erase_if(q.entities, [&](const Entity& e) { return e.props.layer != "0" && hidden(t, e); });
    for (auto& e : q.entities) {
      if (auto* l = t.layer(e.props.layer); l && sameName(e.props.linetype, "ByLayer")) e.props.linetype = l->linetype;
      e.props.layer = "0", e.props.color = kByBlock, e.props.trueColor.reset();
    }
    d = std::make_shared<const BlockDef>(std::move(q));
  }
  auto layer = [&](const char* n, int color) { if (!t.layer(n)) { LayerDef l; l.name = n; t.layers.push_back(l); } t.layer(n)->color = color; };
  layer("Same", 8), layer("Only in this", 1), layer("Only in the other", 3), layer("Differences", 2);
  std::multimap<std::pair<int, long long>, std::size_t> look;
  auto key = [](const Entity& e) { const P2 p = e.p(); return std::pair{int(e.type), (long long)(std::llround((std::fabs(p.x) < 1e12 ? p.x : 0) * 16) * 1000003 + std::llround((std::fabs(p.y) < 1e12 ? p.y : 0) * 16))}; };
  for (std::size_t i = 0; i < eb.size(); ++i) look.emplace(key(eb[i]), i);
  std::vector<char> used(eb.size(), 0);
  std::vector<std::pair<Entity, const char*>> all;
  std::size_t na = 0, nb = 0;
  std::vector<Box2> spots;
  Box2 whole;
  for (Id i : a.orderOf("")) {
    if (hidden(a.tables(), *a.get(i))) continue;
    Entity e = plain(*a.get(i));
    if (e.type != EType::XLine && e.type != EType::Ray) whole.add(a.box(i));
    bool same = false;
    for (auto [k, end] = look.equal_range(key(e)); k != end && !same; ++k) if (!used[k->second] && eb[k->second] == e) used[k->second] = 1, same = true;
    if (!same) ++na, spots.push_back(a.box(i));
    all.push_back({std::move(e), same ? "Same" : "Only in this"});
  }
  for (std::size_t i = 0; i < eb.size(); ++i) if (!used[i]) { ++nb; const Box2 q = boundsIn(eb[i], tb); spots.push_back(q); if (std::fabs(q.lo.x) < 1e200) whole.add(q); all.push_back({eb[i], "Only in the other"}); }
  out.setTables(t);
  // What differs lies on top.
  std::stable_sort(all.begin(), all.end(), [](auto& x, auto& y) { return (x.second[0] == 'S') > (y.second[0] == 'S'); });
  for (auto& [e, l] : all) { e.props.layer = l; e.props.color = kByLayer; e.props.trueColor.reset(); e.space.clear(); out.add(std::move(e)); }
  // One box for changes that lie together.
  const double room = whole.valid() ? dist(whole.lo, whole.hi) * 0.006 : 1;
  std::vector<Box2> boxes;
  for (auto q : spots) {
    if (!q.valid() || std::fabs(q.lo.x) > 1e200) continue;
    q = q.grown(room);
    for (bool grew = true; grew;) {
      grew = false;
      for (std::size_t i = 0; i < boxes.size(); ++i) if (boxes[i].overlaps(q)) { q.add(boxes[i]); boxes.erase(boxes.begin() + std::ptrdiff_t(i)); grew = true; break; }
    }
    boxes.push_back(q);
  }
  for (auto& q : boxes) { Entity e = makePolyline({q.lo, {q.hi.x, q.lo.y}, q.hi, {q.lo.x, q.hi.y}}, true); e.props.layer = "Differences"; out.add(e); }
  return {na, nb};
}

void registerExtras(Commands& c) {
  auto add = [&](const char* n, Strs a, const char* g, const char* h, CommandFn f, bool edits = true, bool first = true) { c.add({n, std::move(a), g, h, std::move(f), edits, first}); };
  add("TEXTFIT", {}, "Annotate", "Stretch or shrink a text between two points", cmdTextfit, true, false);
  add("TEXTMASK", {}, "Annotate", "Hide what lies behind a text", cmdTextmask);
  add("TEXTUNMASK", {}, "Annotate", "Take the mask from a text", cmdTextunmask);
  add("TXTEXP", {}, "Annotate", "Turn text into lines", cmdTxtexp);
  add("ARCTEXT", {}, "Annotate", "Text along an arc", cmdArctext, true, false);
  add("EXTRIM", {}, "Modify", "Trim everything on one side of a curve", cmdExtrim, true, false);
  add("MOCORO", {}, "Modify", "Move, copy, turn and scale in one go", cmdMocoro);
  add("MSTRETCH", {}, "Modify", "Stretch with several crossing windows", cmdMstretch, true, false);
  add("XPLODE", {"XP"}, "Modify", "Explode and choose the parts' colour, layer and line type", cmdXplode);
  add("CLOSELINE", {}, "Modify", "Bring two open ends together", cmdCloseline, true, false);
  add("FLATTEN", {}, "Modify", "Make objects lie flat", cmdFlatten);
  add("SUPERHATCH", {}, "Draw", "Fill an area with a block, a picture or a mask", cmdSuperhatch, true, false);
  add("RAPIDDIST", {}, "Inquiry", "Distances around the cursor as it moves", cmdRapiddist, false, false);
  add("AREATABLE", {}, "Inquiry", "Number areas and list them in a table", cmdAreatable, true, false);
  add("DATAEXTRACTION", {"DX", "EATTEXT"}, "Inquiry", "Count blocks or objects into a table or a file", cmdDataextraction, true, false);
  add("TOLERANCE", {"TOL"}, "Annotate", "Geometric tolerance", cmdTolerance, true, false);
  add("VIEWPORTS", {}, "Layout", "One to four viewports at once", cmdViewports, true, false);
  add("AUTOLAYER", {}, "Layers", "New dimensions, texts and hatches choose their own layer", cmdAutolayer, false, false);
  add("ALIASEDIT", {}, "Settings", "Your own short forms for commands", cmdAliasedit, false, false);
  add("SETVAR", {"SET"}, "Settings", "Read or change a setting by name", cmdSetvar, true, false);
  add("SYSVDLG", {}, "Windows", "All settings by name", ask("sysvars"), false, false);
  add("ACTRECORD", {"ARR"}, "File", "Record steps to play again with SCRIPT", cmdActrecord, false, false);
  add("ACTSTOP", {"ARS"}, "File", "Stop recording and keep the steps", cmdActstop, false, false);
  add("COMPARE", {}, "File", "Show what differs from another drawing", ask("compare"), false, false);
  add("ADCENTER", {"ADC", "DC"}, "Windows", "Take blocks, layers and styles from other drawings", ask("adcenter"), false, false);
  add("TOOLPALETTES", {"TP"}, "Windows", "Blocks and hatches ready to click", ask("palettes"), false, false);
}

}  // namespace ak::draft
