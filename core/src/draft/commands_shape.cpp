// Areas joined and cut from each other, colour fades, double line styles, spline editing, and the finer dimension tools.
#include <akriti/annotation.hpp>
#include <akriti/draft/dims.hpp>
#include <akriti/draft/note.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/hatch.hpp>

#include <algorithm>

namespace ak::draft {

namespace {
using Strs = std::vector<std::string>;
using Ents = std::vector<Entity>;
using Loop = std::vector<Vertex>;

// ---- areas: closed outlines, with other outlines inside them as holes ----
std::optional<Loop> outline(const Entity& e) {
  if (!e.isCurve() || e.type == EType::XLine || e.type == EType::Ray || !isClosed(e)) return std::nullopt;
  if (e.type == EType::Circle) return Loop{{e.p() + P2{e.radius, 0}, 1}, {e.p() - P2{e.radius, 0}, 1}};
  Entity q = e.type == EType::Polyline ? e : toPolyline(e, length(e) * 1e-5);
  Loop l = q.v;
  for (auto& v : l) v.w0 = v.w1 = 0;
  if (l.size() > 2 && dist(l.front().p, l.back().p) < 1e-9 && std::fabs(l.back().bulge) < 1e-12) l.pop_back();
  if (l.size() < 2) return std::nullopt;
  return l;
}
bool inside(const Loops& area, P2 p) {
  bool in = false;
  for (auto& l : area) if (insideLoop(l, p)) in = !in;
  return in;
}
Entity ring(const Loop& l) {
  Entity e;
  e.type = EType::Polyline;
  e.v = l;
  e.closed = true;
  return e;
}
// The outlines of whatever `keep` says is inside, told which of the areas a place lies in.
Loops combine(const std::vector<Loops>& areas, const std::function<bool(const std::vector<bool>&)>& keep) {
  Ents edges;
  Box2 all;
  for (auto& a : areas) for (auto& l : a) for (auto& q : explode(ring(l))) if (length(q) > 1e-12) edges.push_back(q), all.add(bounds(q));
  if (!all.valid()) return {};
  const double size = dist(all.lo, all.hi), same = size * 1e-9;
  // Cut every edge where others meet it.
  Ents bits;
  std::vector<Box2> boxes;
  for (auto& e : edges) boxes.push_back(bounds(e).grown(same));
  for (std::size_t i = 0; i < edges.size(); ++i) {
    const Entity& e = edges[i];
    const Range g = range(e);
    const double L = length(e);
    std::vector<double> at;
    auto cut = [&](double t) {
      if (lengthBetween(e, g.lo, t) > same && lengthBetween(e, t, g.hi) > same) at.push_back(t);
    };
    for (std::size_t j = 0; j < edges.size(); ++j) {
      if (i == j || !boxes[i].overlaps(boxes[j])) continue;
      for (auto& h : intersect(e, edges[j])) cut(h.t1);
      // Edges lying on each other meet nowhere in particular: their ends do.
      const Range o = range(edges[j]);
      for (double t : {o.lo, o.hi}) { P2 p = pointAt(edges[j], t); double c = closest(e, p); if (dist(pointAt(e, c), p) < same * 10) cut(c); }
    }
    std::sort(at.begin(), at.end());
    double from = g.lo;
    at.push_back(g.hi);
    for (double t : at) {
      if (t != g.hi && lengthBetween(e, from, t) <= same) continue;
      Entity b = at.size() == 1 ? e : subcurve(e, from, t);
      if (length(b) > same && length(b) <= L * (1 + 1e-9)) bits.push_back(b);
      from = t;
    }
  }
  // A bit stays when the result lies on one side of it only.
  Ents left;
  std::vector<P2> mids;
  for (auto& b : bits) {
    const Range g = range(b);
    const double L = length(b), off = std::min(size * 1e-6, L * 1e-2);
    const double t = (g.lo + g.hi) / 2;
    const P2 m = pointAt(b, t), n = tangentAt(b, t).unit().perp() * off;
    auto in = [&](P2 p) { std::vector<bool> w; for (auto& a : areas) w.push_back(inside(a, p)); return keep(w); };
    if (in(m + n) == in(m - n)) continue;
    bool twice = false;
    for (std::size_t k = 0; k < left.size() && !twice; ++k) twice = dist(mids[k], m) < same * 10 && std::fabs(length(left[k]) - L) < same * 100;
    if (twice) continue;
    left.push_back(b);
    mids.push_back(m);
  }
  Loops out;
  for (auto& e : join(left, size * 1e-7, nullptr, false)) if (auto l = outline(e)) {
    // Straight runs come back as one edge.
    for (std::size_t i = 0; i < l->size() && l->size() > 3;) {
      auto& p = (*l)[(i + l->size() - 1) % l->size()];
      auto& q = (*l)[i];
      auto& r = (*l)[(i + 1) % l->size()];
      if (p.bulge == 0 && q.bulge == 0 && std::fabs((q.p - p.p).unit().cross((r.p - q.p).unit())) < 1e-9 && (q.p - p.p).dot(r.p - q.p) > 0) l->erase(l->begin() + std::ptrdiff_t(i));
      else ++i;
    }
    if (area(ring(*l)) > size * size * 1e-14) out.push_back(*l);
  }
  return out;
}

struct Area { Loops loops; std::vector<Id> ids; Props props; };
std::vector<Area> areasOf(Session& s, const std::vector<Id>& ids) {
  std::vector<Area> out;
  std::map<std::string, std::size_t> groups;
  int bad = 0;
  for (Id i : ids) {
    const Entity e = *s.db.get(i);
    auto l = outline(e);
    if (!l) { ++bad; continue; }
    if (!e.group.empty() && groups.count(e.group)) { auto& a = out[groups[e.group]]; a.loops.push_back(*l); a.ids.push_back(i); continue; }
    if (!e.group.empty()) groups[e.group] = out.size();
    out.push_back({{*l}, {i}, e.props});
  }
  if (bad) s.print(std::to_string(bad) + " object(s) are not closed, so they were left out.");
  return out;
}
std::string freeGroup(Session& s) {
  std::set<std::string> have;
  for (Id i : s.db.order()) if (auto& g = s.db.get(i)->group; !g.empty()) have.insert(g);
  for (int n = 1;; ++n) if (std::string g = "Region" + std::to_string(n); !have.count(g)) return g;
}
void place(Session& s, const Loops& l, const Props& p) {
  const std::string g = l.size() > 1 ? freeGroup(s) : "";
  for (auto& q : l) { Entity e = ring(q); e.props = p; e.group = g; s.add(e, false); }
}
double areaOf(const Loops& l) {
  double a = 0;
  for (std::size_t i = 0; i < l.size(); ++i) {
    int in = 0;
    for (std::size_t j = 0; j < l.size(); ++j) if (i != j && insideLoop(l[j], pointAt(ring(l[i]), 0.5))) ++in;
    a += (in % 2 ? -1 : 1) * area(ring(l[i]));
  }
  return a;
}

Task<> cmdRegion(Session& s) {
  auto ids = co_await s.select();
  Ents in;
  std::vector<Id> from;
  for (Id i : ids) { auto* e = s.db.get(i); if (e->isCurve() && e->type != EType::XLine && e->type != EType::Ray) in.push_back(*e), from.push_back(i); }
  std::vector<int> used;
  const Ents out = join(in, 1e-6, &used, false);
  int n = 0;
  for (std::size_t k = 0; k < out.size(); ++k) {
    auto l = outline(out[k]);
    if (!l) continue;
    std::size_t first = in.size();
    for (std::size_t i = 0; i < in.size(); ++i) if (used[i] == int(k)) { if (first == in.size()) first = i; s.db.erase(from[i]); }
    Entity e = ring(*l);
    if (first < in.size()) e.props = in[first].props;
    s.add(e, false);
    ++n;
  }
  s.print(std::to_string(n) + (n == 1 ? " region created." : " regions created."));
  if (n) s.print("Regions are closed polylines, so every editing command works on them.");
}
Task<> merge(Session& s, bool all) {
  auto ids = co_await s.select();
  auto a = areasOf(s, ids);
  if (a.size() < 2) throw Fail("At least 2 closed objects must be selected.");
  std::vector<Loops> l;
  for (auto& q : a) l.push_back(q.loops);
  auto r = combine(l, [all](const std::vector<bool>& w) { return all ? std::all_of(w.begin(), w.end(), [](bool b) { return b; }) : std::any_of(w.begin(), w.end(), [](bool b) { return b; }); });
  if (r.empty()) throw Fail(all ? "They do not overlap, so nothing would be left." : "Nothing to join.");
  for (auto& q : a) for (Id i : q.ids) s.db.erase(i);
  place(s, r, a[0].props);
  s.print("Area = " + s.len(areaOf(r)));
}
Task<> cmdUnion(Session& s) { co_await merge(s, false); }
Task<> cmdIntersect(Session& s) { co_await merge(s, true); }
Task<> cmdSubtract(Session& s) {
  auto ids = co_await s.select("Select objects to subtract from");
  auto a = areasOf(s, ids);
  if (a.empty()) throw Fail("Select closed objects to cut from first.");
  auto more = co_await s.select("Select objects to subtract", false);
  std::erase_if(more, [&](Id i) { return std::find(ids.begin(), ids.end(), i) != ids.end(); });
  auto b = areasOf(s, more);
  if (b.empty()) throw Fail("No closed objects to subtract.");
  std::vector<Loops> l;
  for (auto& q : a) l.push_back(q.loops);
  for (auto& q : b) l.push_back(q.loops);
  const std::size_t n = a.size();
  auto r = combine(l, [n](const std::vector<bool>& w) {
    bool in = false;
    for (std::size_t i = 0; i < n; ++i) in |= w[i];
    for (std::size_t i = n; i < w.size(); ++i) if (w[i]) return false;
    return in;
  });
  for (auto& q : a) for (Id i : q.ids) s.db.erase(i);
  for (auto& q : b) for (Id i : q.ids) s.db.erase(i);
  if (r.empty()) { s.print("Nothing is left."); co_return; }
  place(s, r, a[0].props);
  s.print("Area = " + s.len(areaOf(r)));
}

// ---- double lines ----
Ents mline(const std::vector<P2>& path, bool closed, const MlineStyleDef& st, double scale, int just) {
  Ents out;
  if (path.size() < 2 || scale == 0 || st.lines.empty()) return out;
  double hi = -1e300, lo = 1e300;
  for (auto& l : st.lines) hi = std::max(hi, l.offset), lo = std::min(lo, l.offset);
  // Offsets count to the left of the way it is drawn. Top: the picked line is the upper one when drawn to the right.
  const double shift = just == 0 ? -hi : just == 1 ? 0 : -lo;
  const std::size_t n = path.size(), segs = closed ? n : n - 1;
  auto along = [&](double d) {
    std::vector<P2> q;
    for (std::size_t i = 0; i < n; ++i) {
      const bool in = closed || i > 0, on = closed || i < segs;
      P2 u = in ? (path[i] - path[(i + n - 1) % n]).unit() : P2{}, w = on ? (path[(i + 1) % n] - path[i]).unit() : P2{};
      if (!in) u = w;
      if (!on) w = u;
      P2 m = u.perp() + w.perp();
      double k = m.dot(m) / 2;
      q.push_back(path[i] + (k > 0.05 ? m / k : u.perp()) * d);
    }
    return q;
  };
  for (auto& l : st.lines) {
    Entity e = makePolyline(along((l.offset + shift) * scale), closed);
    e.props.color = l.color;
    e.props.linetype = l.linetype;
    out.push_back(e);
  }
  if (st.caps && !closed && hi > lo) {
    const auto a = along((hi + shift) * scale), b = along((lo + shift) * scale);
    out.push_back(makeLine(a.front(), b.front()));
    out.push_back(makeLine(a.back(), b.back()));
  }
  return out;
}
const MlineStyleDef& mlineStyle(const Tables& t, const std::string& n) {
  for (auto& m : t.mlineStyles) if (sameName(m.name, n)) return m;
  static const MlineStyleDef plain;
  return t.mlineStyles.empty() ? plain : t.mlineStyles.front();
}
Task<> cmdMline(Session& s) {
  static const char* names[] = {"Top", "Zero", "Bottom"};
  int just = int(s.remembered("mljust", 1));
  double scale = s.remembered("mlscale", s.tables().metric ? 150 : 6);
  MlineStyleDef st = mlineStyle(s.tables(), s.tables().mlineStyle);
  std::vector<P2> pts;
  bool closed = false, stopped = false;
  s.print(std::string("Current settings: Justification = ") + names[just] + ", Scale = " + s.len(scale) + ", Style = " + st.name);
  for (;;) {
    Preview pv;
    if (!pts.empty()) pv = [=](P2 c, Ents& out) { auto p = pts; if (dist(c, p.back()) > 0) p.push_back(c); for (auto& e : mline(p, false, st, scale, just)) out.push_back(e); };
    Strs keys;
    if (pts.empty()) keys = {"Justification", "Scale", "STyle"};
    else if (pts.size() > 2) keys = {"Close", "Undo"};
    else keys = {"Undo"};
    std::optional<P2> base;
    if (!pts.empty()) base = pts.back();
    Reply r;
    try { r = co_await s.askPoint(pts.empty() ? "Specify start point" : "Specify next point", keys, base, pv); }
    catch (const Cancelled&) { stopped = true; }            // Esc keeps what was drawn, as with LINE
    if (stopped) break;
    if (r.kind == Reply::Point) { if (pts.empty() || dist(pts.back(), r.p) > 1e-12) pts.push_back(r.p); continue; }
    if (r.key("Justification")) {
      Reply k = co_await s.askKey("Enter justification type", {"Top", "Zero", "Bottom"}, names[just]);
      for (int i = 0; i < 3; ++i) if (k.key(names[i])) just = i;
      s.num["mljust"] = just;
      continue;
    }
    if (r.key("Scale")) {
      Reply k = co_await s.askDistance("Enter mline scale", {}, {}, s.len(scale));
      if (k.kind == Reply::Number && k.n > 0) s.num["mlscale"] = scale = k.n;
      continue;
    }
    if (r.key("STyle")) {
      Reply k = co_await s.askText("Enter mline style name", st.name, {"?"});
      if (k.key("?")) { for (auto& m : s.tables().mlineStyles) s.print("\"" + m.name + "\"  " + std::to_string(m.lines.size()) + " lines  " + m.description); continue; }
      if (k.kind != Reply::Text) continue;
      const MlineStyleDef& w = mlineStyle(s.tables(), k.s);
      if (!sameName(w.name, k.s)) { s.print("There is no mline style \"" + k.s + "\"."); continue; }
      st = w;
      Tables t = s.tables();
      t.mlineStyle = st.name;
      s.db.setTables(t);
      continue;
    }
    if (r.key("Undo")) { if (!pts.empty()) pts.pop_back(); continue; }
    if (r.key("Close")) closed = true;
    break;
  }
  for (auto& e : mline(pts, closed, st, scale, just)) {
    Entity q = e;
    q.props = s.tables().current;
    if (e.props.color != kByLayer) q.props.color = e.props.color, q.props.trueColor.reset();
    if (!sameName(e.props.linetype, "ByLayer") && s.tables().linetype(e.props.linetype)) q.props.linetype = e.props.linetype;
    s.add(q, false);
  }
  if (stopped) throw Cancelled{};
}
Task<> cmdMlstyle(Session& s) {
  Tables t = s.tables();
  s.print("Current mline style: " + mlineStyle(t, t.mlineStyle).name);
  Reply k = co_await s.askKey("Enter an option", {"?", "Set current", "New", "Modify", "Rename", "Delete"}, "Set current");
  if (k.key("?")) {
    for (auto& m : t.mlineStyles) {
      std::string l;
      for (auto& q : m.lines) l += (l.empty() ? "" : ", ") + formatLength(q.offset, 2, 4);
      s.print("\"" + m.name + "\"  lines at " + l + (m.caps ? "  ends closed" : ""));
    }
    co_return;
  }
  Reply n = co_await s.askText("Enter style name", t.mlineStyle);
  const std::string name = n.kind == Reply::Text ? n.s : t.mlineStyle;
  auto had = std::find_if(t.mlineStyles.begin(), t.mlineStyles.end(), [&](auto& m) { return sameName(m.name, name); });
  if (k.key("New")) {
    if (had != t.mlineStyles.end()) throw Fail("There is already a style \"" + name + "\".");
    MlineStyleDef d = mlineStyle(t, t.mlineStyle);
    d.name = name;
    d.description.clear();
    t.mlineStyles.push_back(d);
    had = std::prev(t.mlineStyles.end());
  }
  if (had == t.mlineStyles.end()) throw Fail("There is no mline style \"" + name + "\".");
  if (k.key("Set current")) t.mlineStyle = had->name;
  else if (k.key("Rename")) {
    Reply m = co_await s.askText("Enter new name");
    if (m.kind != Reply::Text) co_return;
    if (sameName(t.mlineStyle, had->name)) t.mlineStyle = m.s;
    had->name = m.s;
  } else if (k.key("Delete")) {
    if (sameName(had->name, "STANDARD")) throw Fail("STANDARD has to stay.");
    if (sameName(t.mlineStyle, had->name)) t.mlineStyle = "STANDARD";
    t.mlineStyles.erase(had);
  } else {
    const std::size_t at = std::size_t(had - t.mlineStyles.begin());
    if (k.key("New")) t.mlineStyle = had->name;
    for (;;) {
      MlineStyleDef& d = t.mlineStyles[at];
      std::string l;
      for (auto& q : d.lines) l += (l.empty() ? "" : ", ") + formatLength(q.offset, 2, 4);
      s.print("\"" + d.name + "\"  lines at " + l + (d.caps ? "  ends closed" : "  ends open"));
      Reply o = co_await s.askKey("Change", {"Add line", "Remove line", "Color", "Linetype", "Ends", "eXit"}, "eXit");
      if (o.key("eXit")) break;
      if (o.key("Ends")) { d.caps = !d.caps; continue; }
      Reply v = co_await s.askNumber(o.key("Add line") ? "Offset of the new line" : "Offset of the line");
      if (v.kind != Reply::Number) continue;
      if (o.key("Add line")) { d.lines.push_back({v.n, kByLayer, "ByLayer"}); std::stable_sort(d.lines.begin(), d.lines.end(), [](auto& a, auto& b) { return a.offset > b.offset; }); continue; }
      auto q = std::find_if(d.lines.begin(), d.lines.end(), [&](auto& x) { return std::fabs(x.offset - v.n) < 1e-9; });
      if (q == d.lines.end()) { s.print("There is no line at that offset."); continue; }
      if (o.key("Remove line")) { if (d.lines.size() > 1) d.lines.erase(q); else s.print("One line has to stay."); }
      else if (o.key("Color")) {
        Reply c = co_await s.askText("Enter colour", "ByLayer");
        std::optional<std::uint32_t> rgb;
        int ix = kByLayer;
        if (c.kind == Reply::Text && !parseColor(c.s, ix, rgb)) { s.print("That is not a colour."); continue; }
        q->color = ix;
      } else {
        Reply c = co_await s.askText("Enter linetype name", "ByLayer");
        if (c.kind == Reply::Text && !sameName(c.s, "ByLayer") && !t.linetype(c.s)) { s.print("There is no line type \"" + c.s + "\"."); continue; }
        q->linetype = c.kind == Reply::Text && !sameName(c.s, "ByLayer") ? t.linetype(c.s)->name : "ByLayer";
      }
    }
  }
  s.db.setTables(t);
}

// ---- SPLINEDIT ----
std::vector<P2> through(const Entity& e) {
  if (e.fit.size() > 1) return e.fit;
  std::vector<P2> q;
  std::vector<double> t;
  const Range g = range(e);
  for (double k : e.knots) if (k >= g.lo && k <= g.hi && (t.empty() || k > t.back() + 1e-12)) t.push_back(k);
  // Two places per piece keep the shape when the curve is worked out again from them.
  for (std::size_t i = 0; i < t.size(); ++i) { q.push_back(pointAt(e, t[i])); if (i + 1 < t.size()) q.push_back(pointAt(e, (t[i] + t[i + 1]) / 2)); }
  return q;
}
Task<> cmdSplinedit(Session& s) {
  Id id = 0;
  while (!id) {
    Reply r = s.picked();
    if (!r) r = co_await s.askEntity("Select spline");
    if (r.kind == Reply::Enter) co_return;
    if (!r.id) continue;
    const Entity e = *s.db.get(r.id);
    if (e.type == EType::Spline) id = r.id;
    else if (e.type == EType::Polyline && e.v.size() > 2) {
      Strs yn{"Yes", "No"};
      Reply y = co_await s.askKey("That is a polyline. Turn it into a spline?", yn, "No");
      if (!y.key("Yes")) continue;
      std::vector<P2> q;
      for (auto& v : e.v) q.push_back(v.p);
      Entity k = splineThrough(q, e.closed);
      k.props = e.props;
      s.db.set(r.id, k);
      id = r.id;
    } else s.print("Object selected is not a spline.");
  }
  Ents undo;
  auto put = [&](Entity n) { const Entity o = *s.db.get(id); undo.push_back(o); n.props = o.props; n.handle = o.handle; n.space = o.space; n.group = o.group; s.db.set(id, n); };
  auto nearest = [](const std::vector<P2>& q, P2 p) { std::size_t b = 0; for (std::size_t i = 1; i < q.size(); ++i) if (dist(q[i], p) < dist(q[b], p)) b = i; return b; };
  auto mark = [](const std::vector<P2>& q, double size) {
    return [q, size](P2, Ents& out) { for (P2 p : q) { out.push_back(makeLine(p + P2{-size, -size}, p + P2{size, size})); out.push_back(makeLine(p + P2{-size, size}, p + P2{size, -size})); } };
  };
  for (;;) {
    const Entity e = *s.db.get(id);
    const bool closed = isClosed(e);
    const double size = length(e) / 200;
    Strs keys{"Close", "Join", "Fit data", "Edit vertex", "convert to Polyline", "Reverse", "Undo"};
    if (closed) keys[0] = "Open";
    Reply k = co_await s.askKey("Enter an option", keys, "exit");
    if (k.key("exit")) co_return;
    if (k.key("Undo")) { if (undo.empty()) s.print("Nothing to undo."); else s.db.set(id, undo.back()), undo.pop_back(); continue; }
    if (k.key("Close")) put(splineThrough(through(e), true));
    else if (k.key("Open")) {
      auto q = through(e);
      if (q.size() > 3 && dist(q.front(), q.back()) < 1e-9 * (1 + size)) q.pop_back();
      put(splineThrough(q, false));
    } else if (k.key("Reverse")) put(reversed(e));
    else if (k.key("convert to Polyline")) {
      Reply p = co_await s.askNumber("Specify a precision", {}, "10");
      const double pr = p.kind == Reply::Number ? std::clamp(p.n, 0.0, 99.0) : 10;
      put(toPolyline(e, length(e) * std::pow(10, -2 - pr / 10)));
      co_return;
    } else if (k.key("Join")) {
      auto more = co_await s.select("Select any open curves to join", false);
      auto q = through(e);
      bool grew = true;
      int n = 0;
      undo.clear();                                      // the joined ones are gone
      while (grew) {
        grew = false;
        for (Id i : more) {
          auto* o = s.db.get(i);
          if (!o || i == id || !o->isCurve() || isClosed(*o) || o->type == EType::XLine || o->type == EType::Ray) continue;
          std::vector<P2> w;
          if (o->type == EType::Spline) w = through(*o);
          else { const Range g = range(*o); const int parts = o->type == EType::Polyline ? int(o->v.size() - 1) * 4 : o->type == EType::Line ? 2 : 8; for (int j = 0; j <= parts; ++j) w.push_back(pointAt(*o, g.lo + (g.hi - g.lo) * j / parts)); }
          const double near = 1e-6 * (1 + size);
          if (dist(q.back(), w.back()) < near || dist(q.front(), w.front()) < near) std::reverse(w.begin(), w.end());
          if (dist(q.back(), w.front()) < near) q.insert(q.end(), w.begin() + 1, w.end());
          else if (dist(q.front(), w.back()) < near) q.insert(q.begin(), w.begin(), w.end() - 1);
          else continue;
          s.db.erase(i);
          grew = true;
          ++n;
        }
      }
      if (n) { Entity w = splineThrough(q, dist(q.front(), q.back()) < 1e-9); const Entity o = *s.db.get(id); w.props = o.props; s.db.set(id, w); }
      s.print(std::to_string(n) + (n == 1 ? " object joined." : " objects joined."));
    } else if (k.key("Fit data")) {
      for (;;) {
        const Entity now = *s.db.get(id);
        const bool shut = isClosed(now);
        auto q = through(now);
        if (shut && q.size() > 3 && dist(q.front(), q.back()) < 1e-9 * (1 + size)) q.pop_back();
        Reply f = co_await s.askKey("Enter a fit data option", {"Add", "Delete", "Move", "Purge", "eXit"}, "eXit");
        if (f.key("eXit")) break;
        if (f.key("Purge")) { Entity w = now; w.fit.clear(); put(w); break; }
        Reply a = co_await s.askPoint(f.key("Add") ? "Specify new fit point" : "Specify fit point", {}, {}, mark(q, size));
        if (a.kind != Reply::Point) continue;
        if (f.key("Add")) {
          // Between the two it lies closest to, or beyond an end.
          double best = 1e300;
          std::size_t at = q.size();
          for (std::size_t i = 0; i + 1 < q.size(); ++i) { double d = dist(q[i], a.p) + dist(q[i + 1], a.p) - dist(q[i], q[i + 1]); if (d < best) best = d, at = i + 1; }
          if (!shut && dist(q.back(), a.p) < best) at = q.size(), best = dist(q.back(), a.p);
          if (!shut && dist(q.front(), a.p) < best) at = 0;
          q.insert(q.begin() + std::ptrdiff_t(at), a.p);
        } else {
          const std::size_t at = nearest(q, a.p);
          if (f.key("Delete")) { if (q.size() < 3) { s.print("A spline needs two points."); continue; } q.erase(q.begin() + std::ptrdiff_t(at)); }
          else {
            Reply b = co_await s.askPoint("Specify new location", {}, q[at], [q, at, shut](P2 c, Ents& out) { auto w = q; w[at] = c; out.push_back(splineThrough(w, shut)); });
            if (b.kind != Reply::Point) continue;
            q[at] = b.p;
          }
        }
        put(splineThrough(q, shut));
      }
    } else if (k.key("Edit vertex")) {
      for (;;) {
        const Entity now = *s.db.get(id);
        std::vector<P2> q;
        for (auto& v : now.v) q.push_back(v.p);
        Reply f = co_await s.askKey("Enter a vertex editing option", {"Add", "Delete", "Move", "Weight", "eXit"}, "eXit");
        if (f.key("eXit")) break;
        Reply a = co_await s.askPoint(f.key("Add") ? "Specify a point on the spline" : "Specify control vertex", {}, {}, mark(q, size));
        if (a.kind != Reply::Point) continue;
        Entity w = now;
        w.fit.clear();
        const std::size_t at = nearest(q, a.p);
        if (f.key("Move")) {
          Reply b = co_await s.askPoint("Specify new location", {}, q[at], [w, at](P2 c, Ents& out) { Entity x = w; x.v[at].p = c; out.push_back(x); });
          if (b.kind != Reply::Point) continue;
          w.v[at].p = b.p;
        } else if (f.key("Weight")) {
          Reply b = co_await s.askNumber("Enter new weight", {}, at < w.weights.size() ? formatLength(w.weights[at], 2, 4) : "1");
          if (b.kind != Reply::Number || b.n <= 0) continue;
          if (w.weights.size() != w.v.size()) w.weights.assign(w.v.size(), 1);
          w.weights[at] = b.n;
        } else if (f.key("Delete")) {
          // Without this vertex, and one knot fewer beside it.
          if (int(w.v.size()) <= w.degree + 1) { s.print("The spline needs all of its vertices."); continue; }
          w.v.erase(w.v.begin() + std::ptrdiff_t(at));
          if (at < w.weights.size()) w.weights.erase(w.weights.begin() + std::ptrdiff_t(at));
          const std::size_t kn = std::clamp(at + std::size_t(w.degree + 1) / 2, std::size_t(w.degree) + 1, w.knots.size() - std::size_t(w.degree) - 2);
          w.knots.erase(w.knots.begin() + std::ptrdiff_t(kn));
        } else {
          // One more knot there; the shape stays as it is.
          const double t = closest(now, a.p);
          const int p = w.degree;
          std::size_t span = std::size_t(p);
          while (span + 1 < w.v.size() && w.knots[span + 1] <= t) ++span;
          const bool rational = w.weights.size() == w.v.size();
          std::vector<Vertex> v;
          std::vector<double> wt;
          for (std::size_t i = 0; i <= w.v.size(); ++i) {
            double al = i + std::size_t(p) <= span ? 1 : i > span ? 0 : (t - w.knots[i]) / (w.knots[i + std::size_t(p)] - w.knots[i]);
            if (al == 1) { v.push_back(w.v[i]); if (rational) wt.push_back(w.weights[i]); continue; }
            if (al == 0) { v.push_back(w.v[i - 1]); if (rational) wt.push_back(w.weights[i - 1]); continue; }
            const double w0 = rational ? w.weights[i - 1] : 1, w1 = rational ? w.weights[i] : 1, ww = w0 * (1 - al) + w1 * al;
            v.push_back({(w.v[i - 1].p * (w0 * (1 - al)) + w.v[i].p * (w1 * al)) / ww});
            if (rational) wt.push_back(ww);
          }
          w.knots.insert(w.knots.begin() + std::ptrdiff_t(span) + 1, t);
          w.v = v;
          w.weights = wt;
        }
        put(w);
      }
    }
  }
}

// ---- DIMBREAK ----
double breakGap(const Entity& d, const Tables& t) {
  return 1.5 * dimNumber(d, t, "ArrowSize") * dimNumber(d, t, "ModelScale") / (d.space.empty() ? drawingMm(t) : 1);
}
// Where other objects cross the lines of a dimension.
std::vector<P2> crossings(Session& s, const Entity& d, const std::vector<Id>& with) {
  std::vector<P2> out;
  Entity bare = d;
  bare.fit.clear();
  const double gap = breakGap(d, s.tables());
  for (auto& l : drawDimension(bare, s.tables())) {
    if (l.type != EType::Line && l.type != EType::Arc) continue;
    const Range g = range(l);
    for (Id i : with) {
      Ents parts;
      const Entity* o = s.db.get(i);
      if (!o || o == &d) continue;
      if (o->type == EType::Insert || o->type == EType::Dimension || o->type == EType::Leader) parts = expand(*o, s.tables());
      else parts = {*o};
      for (auto& q : parts) {
        if (!q.isCurve()) continue;
        for (auto& h : intersect(l, q)) {
          const double at = lengthBetween(l, g.lo, h.t1), L = length(l);
          if (at < gap / 2 || at > L - gap / 2) continue;
          out.push_back(pointAt(l, paramAtLength(l, at - gap / 2)));
          out.push_back(pointAt(l, paramAtLength(l, at + gap / 2)));
        }
      }
    }
  }
  return out;
}
Task<> cmdDimbreak(Session& s) {
  Reply r = co_await s.askEntity("Select dimension to add/remove break", {"Multiple"});
  std::vector<Id> ids;
  const bool many = r.key("Multiple");
  if (many) ids = co_await s.select("Select dimensions", false);
  else if (r.id) ids = {r.id};
  std::erase_if(ids, [&](Id i) { auto t = s.db.get(i)->type; return t != EType::Dimension && t != EType::Leader; });
  if (ids.empty()) throw Fail("No dimensions selected.");
  std::string how;
  if (many) { Reply k = co_await s.askKey("Select object to break dimensions", {"Auto", "Remove"}, "Auto"); how = k.s; }
  Reply o;
  if (!many) o = co_await s.askEntity("Select object to break dimension", {"Auto", "Manual", "Remove"}, false, "Auto");
  if (o.kind == Reply::Enter) how = "Auto";
  if (o.kind == Reply::Key) how = o.s;
  if (how == "Manual") {
    Reply a = co_await s.askPoint("Specify first break point");
    if (a.kind != Reply::Point) co_return;
    Reply b = co_await s.askPoint("Specify second break point", {}, a.p);
    if (b.kind != Reply::Point) co_return;
    // The two places go onto the line of the dimension they are nearest to.
    Entity e = *s.db.get(ids[0]), bare = e;
    bare.fit.clear();
    std::optional<Entity> line;
    double best = 1e300;
    for (auto& l : bare.type == EType::Leader ? drawLeader(bare, s.tables()) : drawDimension(bare, s.tables())) {
      if (l.type != EType::Line && l.type != EType::Arc) continue;
      const double w = distanceTo(l, a.p) + distanceTo(l, b.p);
      if (w < best) best = w, line = l;
    }
    if (!line) co_return;
    e.fit.push_back(pointAt(*line, closest(*line, a.p)));
    e.fit.push_back(pointAt(*line, closest(*line, b.p)));
    s.db.set(ids[0], e);
    s.print("1 dimension broken.");
    co_return;
  }
  std::vector<Id> with;
  if (how.empty() && o.id) {
    with.push_back(o.id);
    for (;;) {
      Reply n = co_await s.askEntity("Select object to break dimension");
      if (!n.id) break;
      with.push_back(n.id);
    }
  }
  int n = 0;
  for (Id i : ids) {
    Entity e = *s.db.get(i);
    if (how == "Remove") { if (e.fit.empty()) continue; e.fit.clear(); }
    else {
      if (e.type == EType::Leader) continue;
      std::vector<Id> w = with;
      if (how == "Auto") { w.clear(); e.fit.clear(); for (Id q : s.db.inBox(s.db.box(i))) if (q != i) w.push_back(q); }
      const auto at = crossings(s, e, w);
      if (at.empty()) continue;
      e.fit.insert(e.fit.end(), at.begin(), at.end());
    }
    s.db.set(i, e);
    ++n;
  }
  s.print(how == "Remove" ? std::to_string(n) + " dimension(s) mended." : n ? std::to_string(n) + " dimension(s) broken." : "Nothing crosses there.");
}

// ---- DIMJOGGED: the radius of an arc whose centre is too far away to show ----
Task<> cmdDimjogged(Session& s) {
  Reply r = co_await s.askEntity("Select arc or circle");
  if (!r.id) co_return;
  Entity c = *s.db.get(r.id);
  if (c.type == EType::Polyline) for (auto& q : explode(c)) if (q.type == EType::Arc && distanceTo(q, r.p) < 1e-3 * q.radius) { c = q; break; }
  if (c.type != EType::Arc && c.type != EType::Circle) throw Fail("Object selected is not a circle or arc.");
  const P2 o = c.p();
  const double R = c.radius;
  auto make = [&s, o, R](P2 centre, P2 text, P2 jog) {
    Entity e;
    e.type = EType::Dimension;
    e.dim = "Jogged";
    e.style = s.tables().dimStyle;
    P2 u = (text - o).unit();
    if (u.len() < 0.5) u = {1, 0};
    e.v = {{o}, {o + u * R}, {text}, {centre}, {jog}};
    return e;
  };
  Reply a = co_await s.askPoint("Specify center location override");
  if (a.kind != Reply::Point) co_return;
  const P2 centre = a.p;
  std::string over;
  Reply b;
  for (;;) {
    b = co_await s.askPoint("Specify dimension line location", {"Mtext", "Text"}, {}, [=](P2 q, Ents& out) { Entity e = make(centre, q, (centre + q) * 0.5); e.text = over; out.push_back(e); });
    if (b.kind != Reply::Key) break;
    Reply k = co_await s.askText("Enter dimension text", "<>");
    over = k.kind == Reply::Text && k.s != "<>" ? k.s : "";
  }
  if (b.kind != Reply::Point) co_return;
  const P2 text = b.p;
  Reply j = co_await s.askPoint("Specify jog location", {}, {}, [=](P2 q, Ents& out) { Entity e = make(centre, text, q); e.text = over; out.push_back(e); });
  Entity e = make(centre, text, j.kind == Reply::Point ? j.p : (centre + text) * 0.5);
  e.text = over;
  s.add(e);
  s.print("Dimension text = " + dimensionText(e, s.tables()));
}

// ---- DIMOVERRIDE and MLEADERSTYLE ----
// A setting by its name on the 3D side, or by the name DWG programs know it by.
bool setAny(Entity& e, const Tables& t, const std::string& name, const std::string& value) {
  static const std::map<std::string, int> vars{{"dimscale", 40}, {"dimasz", 41}, {"dimexo", 42}, {"dimdli", 43}, {"dimexe", 44}, {"dimrnd", 45}, {"dimdle", 46}, {"dimtp", 47}, {"dimtm", 48},
    {"dimtol", 71}, {"dimlim", 72}, {"dimtih", 73}, {"dimse1", 75}, {"dimse2", 76}, {"dimtad", 77}, {"dimzin", 78}, {"dimtxt", 140}, {"dimcen", 141}, {"dimtsz", 142}, {"dimaltf", 143}, {"dimlfac", 144},
    {"dimtfac", 146}, {"dimgap", 147}, {"dimalt", 170}, {"dimaltd", 171}, {"dimtix", 174}, {"dimadec", 179}, {"dimdec", 271}, {"dimtdec", 272}, {"dimaltu", 273}, {"dimaunit", 275}, {"dimlunit", 277}, {"dimpost", 3}, {"dimtxsty", 340}};
  const std::string n = lower(name), v = lower(value);
  try {
    if (annotation::styleField(name)) { setOwn(e, t, name, value); return true; }
    if (n == "dimdsep") { setOwn(e, t, "DecimalMark", value == "," ? "Comma" : "Point"); return true; }
    if (n == "dimblk" || n == "dimblk1" || n == "dimblk2" || n == "dimldrblk") {
      const std::string a = v == "closed" || v == "." || v.empty() ? "Triangle" : v == "open" || v == "open30" ? "OpenArrow" : v == "archtick" || v == "oblique" ? "Tick" : v == "dotsmall" ? "Dot" : value;
      if (n != "dimblk2" && n != "dimldrblk") setOwn(e, t, "Arrow1", a);
      if (n == "dimblk" || n == "dimblk2") setOwn(e, t, "Arrow2", a);
      if (n == "dimldrblk") setOwn(e, t, "LeaderArrow", a);
      return true;
    }
    auto k = vars.find(n);
    if (k == vars.end()) return false;
    std::string w = v == "on" || v == "yes" ? "1" : v == "off" || v == "no" ? "0" : value;
    if (n == "dimpost") { if (value == ".") w.clear(); }
    else if (n == "dimtxsty") { if (!t.textStyleDef(value)) return false; }
    else {
      const auto len = parseLength(w);
      if (!len || (*len < 0 && n != "dimcen" && n != "dimtm")) return false;
      if (*len == 0 && (n == "dimscale" || n == "dimtxt" || n == "dimlfac")) return false;
      w = formatLength(*len, 2, 8);
    }
    ownFromCodes(e, t, {{k->second, w}});
    e.block.clear();
    return true;
  } catch (const std::exception&) {
    return false;
  }
}
// Files of earlier versions kept a dimension's own settings in a style named after its real one.
std::string baseStyle(const std::string& n) { auto i = n.find(" (own "); return i == std::string::npos ? n : n.substr(0, i); }
Task<> cmdDimoverride(Session& s) {
  std::vector<std::pair<std::string, std::string>> set;
  bool clear = false;
  for (;;) {
    Strs keys;
    std::string def = "done";
    if (set.empty()) keys.push_back("Clear overrides"), def.clear();
    Reply n = co_await s.askText("Setting to change, such as TextHeight or DIMTXT", def, keys);
    if (n.key("Clear overrides")) { clear = true; break; }
    if (n.kind != Reply::Text || n.s == "done") break;
    const auto* f = annotation::styleField(n.s);
    Strs choices;
    if (f) choices = f->kind == annotation::StyleField::Toggle ? Strs{"Yes", "No"} : f->choices;
    Reply v = co_await s.askText("New value", "", choices);
    if (v.kind != Reply::Text && v.kind != Reply::Key) continue;
    Entity probe;
    probe.type = EType::Dimension;
    probe.style = s.tables().dimStyle;
    if (!setAny(probe, s.tables(), n.s, v.s)) {
      s.print("Settings go by the names in the Dimension styles window (TextHeight, ArrowSize, Precision, Suffix ...) or by DIMTXT, DIMASZ, DIMDEC and the like, each with a value that suits it.");
      continue;
    }
    set.push_back({n.s, v.s});
  }
  if (!clear && set.empty()) co_return;
  auto ids = co_await s.select();
  int n = 0;
  for (Id i : ids) {
    Entity e = *s.db.get(i);
    if (e.type != EType::Dimension && e.type != EType::Leader) continue;
    if (clear) {
      if (e.own.empty() && baseStyle(e.style) == e.style) continue;
      e.style = s.tables().dimStyleDef(baseStyle(e.style)).name;
      // The scale it is drawn at and the view it measures through are not something the style knows.
      std::erase_if(e.own.held(), [](auto& k) { return k.first != "MeasureScale" && k.first != "ModelScale"; });
      e.block.clear();
    } else for (auto& [a, b] : set) setAny(e, s.tables(), a, b);
    s.db.set(i, e);
    ++n;
  }
  s.print(std::to_string(n) + (n == 1 ? " dimension changed." : " dimensions changed."));
}
Task<> cmdMleaderstyle(Session& s) {
  Tables t = s.tables();
  const std::string now = t.leaderStyle.empty() ? t.dimStyle : t.leaderStyle;
  auto at = [&](const DimStyleDef& d) { const Settings k = dimSettings(d, t); auto i = k.find("LeaderArrow"); return i == k.end() ? std::string("Triangle") : i->second; };
  s.print("Leaders use the style \"" + now + "\"" + (t.leaderStyle.empty() ? ", the current dimension style." : "."));
  Reply k = co_await s.askKey("Enter an option", {"?", "Set current", "New", "Modify", "Follow dimension style"}, "Set current");
  if (k.key("?")) { for (auto& d : t.dimStyles) s.print("\"" + d.name + "\"  text " + formatLength(d.text, 2, 4) + "  arrow " + formatLength(d.arrow, 2, 4) + " " + d.arrowType + "  scale " + formatLength(d.scale, 2, 4)); co_return; }
  if (k.key("Follow dimension style")) { t.leaderStyle.clear(); s.db.setTables(t); co_return; }
  Reply n = co_await s.askText("Enter multileader style name", now);
  const std::string name = n.kind == Reply::Text ? n.s : now;
  auto find = [&] { return std::find_if(t.dimStyles.begin(), t.dimStyles.end(), [&](auto& d) { return sameName(d.name, name); }); };
  if (k.key("New")) {
    if (find() != t.dimStyles.end()) throw Fail("There is already a style \"" + name + "\".");
    DimStyleDef d = t.dimStyleDef(now);
    d.name = name;
    t.dimStyles.push_back(d);
  }
  if (find() == t.dimStyles.end()) throw Fail("There is no style \"" + name + "\".");
  if (!k.key("Modify")) t.leaderStyle = find()->name;
  if (!k.key("Set current")) for (;;) {
    DimStyleDef& d = *find();
    Reply o = co_await s.askKey("Change", {"Text height", "Arrow size", "arrow tYpe", "Gap", "Scale", "eXit"}, "eXit");
    if (o.key("eXit")) break;
    if (o.key("arrow tYpe")) { Reply a = co_await s.askKey("Arrowhead", annotation::arrowNames(), at(d)); setDimSetting(t, d, "LeaderArrow", a.s); continue; }
    double& x = o.key("Text height") ? d.text : o.key("Arrow size") ? d.arrow : o.key("Gap") ? d.gap : d.scale;
    Reply v = co_await s.askDistance("Enter new value", {}, {}, s.len(x));
    if (v.kind == Reply::Number && (v.n > 0 || (v.n == 0 && !o.key("Scale") && !o.key("Text height")))) x = v.n;
  }
  s.db.setTables(t);
}
}  // namespace

void registerShapes(Commands& c) {
  auto add = [&](const char* n, Strs a, const char* g, const char* h, CommandFn f, bool pick = true) { c.add({n, std::move(a), g, h, std::move(f), true, pick}); };
  add("REGION", {"REG"}, "Draw", "Closed areas from lines and arcs that meet", cmdRegion);
  add("UNION", {"UNI"}, "Modify", "Join closed areas into one", cmdUnion);
  add("SUBTRACT", {"SU"}, "Modify", "Cut closed areas out of others", cmdSubtract);
  add("INTERSECT", {"IN"}, "Modify", "Keep only where closed areas overlap", cmdIntersect);
  add("MLINE", {"ML"}, "Draw", "Parallel lines, for walls", cmdMline, false);
  add("MLSTYLE", {}, "Settings", "How many lines MLINE draws and where", cmdMlstyle);
  add("SPLINEDIT", {"SPE"}, "Modify", "Edit splines", cmdSplinedit);
  add("DIMBREAK", {}, "Annotate", "Gaps in a dimension where something crosses it", cmdDimbreak);
  add("DIMJOGGED", {"DJO", "JOG"}, "Annotate", "Radius with a kink, when the centre is far away", cmdDimjogged);
  add("DIMOVERRIDE", {"DOV", "DIMOVER", "ANNOTATIONOVERRIDE"}, "Annotate", "Change one setting for a few dimensions only", cmdDimoverride);
  add("MLEADERSTYLE", {"MLS"}, "Annotate", "How arrows with notes look", cmdMleaderstyle);
}

}  // namespace ak::draft
