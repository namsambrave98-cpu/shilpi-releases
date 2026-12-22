#include <akriti/draft/dims.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>

#include <algorithm>

namespace ak::draft {

namespace {

using Strs = std::vector<std::string>;
using Ents = std::vector<Entity>;

int attachOf(const std::string& k) {
  static const std::pair<const char*, int> m[] = {{"TL", 1}, {"TC", 2}, {"TR", 3}, {"ML", 4}, {"MC", 5}, {"MR", 6}, {"BL", 7}, {"BC", 8}, {"BR", 9}};
  for (auto& [n, v] : m) if (k == n) return v;
  return 0;
}

Task<> cmdText(Session& s) {
  const Tables& t0 = s.tables();
  s.print("Current text style:  \"" + t0.textStyle + "\"  Text height:  " + s.len(t0.textHeight) + "  Annotative:  No");
  int attach = 0;
  Reply r;
  for (;;) {
    r = co_await s.askPoint(attach ? "Specify the alignment point of text" : "Specify start point of text", {"Justify", "Style"});
    if (r.key("Justify")) {
      Reply k = co_await s.askKey("Enter an option", {"Left", "Center", "Right", "Middle", "TL", "TC", "TR", "ML", "MC", "MR", "BL", "BC", "BR"}, "Left");
      attach = k.key("Left") ? 0 : k.key("Center") ? 8 : k.key("Right") ? 9 : k.key("Middle") ? 5 : attachOf(k.s);
      continue;
    }
    if (r.key("Style")) {
      Reply k = co_await s.askText("Enter style name", s.tables().textStyle);
      if (k.kind == Reply::Text) {
        if (!s.tables().textStyleDef(k.s)) { s.print("Cannot find text style \"" + k.s + "\"."); continue; }
        Tables t = s.tables();
        t.textStyle = t.textStyleDef(k.s)->name;
        s.db.setTables(t);
      }
      continue;
    }
    break;
  }
  if (r.kind != Reply::Point) co_return;
  P2 at = r.p;
  auto* st = s.tables().textStyleDef(s.tables().textStyle);
  double h = st ? st->height : 0;
  if (h <= 0) {
    Reply k = co_await s.askDistance("Specify height", {}, at, s.len(s.tables().textHeight));
    h = k.kind == Reply::Number && k.n > 0 ? k.n : s.tables().textHeight;
    Tables t = s.tables();
    t.textHeight = h;
    s.db.setTables(t);
  }
  double rot = s.remembered("textrot", 0);
  Reply k = co_await s.askAngle("Specify rotation angle of text", {}, at, s.ang(rot));
  rot = s.direction(k, rot);
  s.num["textrot"] = rot - s.tables().ucs.angle;
  double wf = st ? st->widthFactor : 1;
  // Line after line until an empty one.
  for (;;) {
    Ask q;
    q.prompt = "Enter text";
    q.want = WantText;
    P2 here = at;
    q.preview = [here, h, rot](P2, Ents& out) { out.push_back(makeLine(here, here + polar({}, rot + kPi / 2, h))); };
    k = co_await s.ask(std::move(q));
    if (k.kind != Reply::Text) co_return;
    Entity e = makeText(at, k.s, h, rot);
    e.attach = attach;
    e.widthFactor = wf;
    e.style = s.tables().textStyle;
    s.add(e);
    at = at + polar({}, rot - kPi / 2, h * 5 / 3);
  }
}

Task<> cmdMtext(Session& s) {
  s.print("Current text style:  \"" + s.tables().textStyle + "\"  Text height:  " + s.len(s.tables().textHeight));
  Reply r = co_await s.askPoint("Specify first corner");
  if (r.kind != Reply::Point) co_return;
  P2 a = r.p;
  int attach = 1;
  double h = s.tables().textHeight, rot = 0;                    // from the X of the UCS
  const double base = s.tables().ucs.angle;
  for (;;) {
    r = co_await s.askPoint("Specify opposite corner", {"Height", "Justify", "Rotation"}, a, [a, &s](P2 c, Ents& out) { out.push_back(makePolyline(s.rect(a, c), true)); });
    if (r.key("Height")) {
      Reply k = co_await s.askDistance("Specify height", {}, a, s.len(h));
      if (k.kind == Reply::Number && k.n > 0) {
        h = k.n;
        Tables t = s.tables();
        t.textHeight = h;
        s.db.setTables(t);
      }
      continue;
    }
    if (r.key("Justify")) { Reply k = co_await s.askKey("Enter justification", {"TL", "TC", "TR", "ML", "MC", "MR", "BL", "BC", "BR"}, "TL"); attach = std::max(1, attachOf(k.s)); continue; }
    if (r.key("Rotation")) { Reply k = co_await s.askAngle("Specify rotation angle", {}, a, s.ang(rot)); rot = s.direction(k, rot) - base; continue; }
    break;
  }
  if (r.kind != Reply::Point) co_return;
  P2 c = r.p;
  // The app shows a text box here; typed lines work as well, "\P" starts a new line.
  Ask q;
  q.prompt = "MText";
  q.want = WantText;
  q.base = a;
  q.band = false;
  Reply k = co_await s.ask(std::move(q));
  if (k.kind != Reply::Text) co_return;
  Entity e;
  e.type = EType::MText;
  const Xform to = Xform::rotate({}, base), own = Xform::rotate({}, -base);
  a = own(a), c = own(c);
  double x0 = std::min(a.x, c.x), x1 = std::max(a.x, c.x), y0 = std::min(a.y, c.y), y1 = std::max(a.y, c.y);
  int col = (attach - 1) % 3, row = (attach - 1) / 3;
  e.v = {{{col == 0 ? x0 : col == 1 ? (x0 + x1) / 2 : x1, row == 0 ? y1 : row == 1 ? (y0 + y1) / 2 : y0}}};
  e.v[0].p = to(e.v[0].p);
  std::string t = k.s;
  for (std::size_t p; (p = t.find("\\P")) != std::string::npos;) t.replace(p, 2, "\n");
  e.text = t;
  e.height = h;
  e.rotation = rot + base;
  e.attach = attach;
  e.boxWidth = x1 - x0;
  e.style = s.tables().textStyle;
  s.add(e);
}

Task<> cmdTextedit(Session& s) {
  for (;;) {
    Reply r;
    if (s.selection.size() == 1) {
      r.kind = Reply::Pick;
      r.id = *s.selection.begin();
      s.selection.clear();
    } else r = co_await s.askEntity("Select an annotation object", {"Undo"});
    if (r.kind == Reply::Enter || r.key("Undo")) co_return;
    if (!r.id) continue;
    Id id = r.id;
    Entity e = *s.db.get(id);
    if (e.type == EType::Insert) {
      if (e.attribs.empty()) { s.print("Object has no editable text."); continue; }
      for (auto& a : e.attribs) {
        Reply k = co_await s.askText(a.tag, a.field.empty() ? a.value : a.field);
        if (k.kind == Reply::Text) a.value = k.s;
      }
      s.db.set(id, e);
      continue;
    }
    if (e.type != EType::Text && e.type != EType::MText && e.type != EType::Dimension && e.type != EType::Leader && e.type != EType::AttDef) { s.print("Object has no editable text."); continue; }
    std::string now = e.type == EType::Dimension && e.text.empty() ? "<>" : e.type == EType::AttDef && !e.attribs.empty() ? e.attribs[0].tag : !e.field.empty() ? e.field : e.text;
    for (std::size_t p; (p = now.find('\n')) != std::string::npos;) now.replace(p, 1, "\\P");
    Reply k = co_await s.askText("Enter new text", now);
    if (k.kind == Reply::Text) {
      std::string t = k.s;
      if (e.type != EType::Text) for (std::size_t p; (p = t.find("\\P")) != std::string::npos;) t.replace(p, 2, "\n");
      if (e.type == EType::AttDef) { if (e.attribs.empty()) e.attribs.resize(1); e.attribs[0].tag = t; }
      else e.text = e.type == EType::Dimension && t == "<>" ? "" : t;
      s.db.set(id, e);
    }
  }
}

// ---- dimensions ------------------------------------------------------------------------------------------
Entity dimOf(Session& s, const char* kind, std::vector<P2> pts) {
  Entity e;
  e.type = EType::Dimension;
  e.dim = kind;
  for (auto p : pts) e.v.push_back({p});
  e.style = s.tables().dimStyle;
  e.text.clear();
  return e;
}
void tell(Session& s, const Entity& e) { s.print("Dimension text = " + dimensionText(e, s.tables())); }

// Extension line origins: two points, or the ends of a picked object.
Task<bool> origins(Session& s, P2& a, P2& b, std::optional<Entity>* picked = nullptr) {
  Reply r = co_await s.askPoint("Specify first extension line origin or <select object>");
  if (r.kind == Reply::Point) {
    a = r.p;
    r = co_await s.askPoint("Specify second extension line origin", {}, a);
    if (r.kind != Reply::Point) co_return false;
    b = r.p;
    co_return true;
  }
  if (r.kind != Reply::Enter) co_return false;
  r = co_await s.askEntity("Select object to dimension");
  if (!r.id) co_return false;
  Entity e = *s.db.get(r.id);
  if (!e.isCurve() || e.type == EType::XLine || e.type == EType::Ray) throw Fail("Object selected is not a line, arc, or circle.");
  if (e.type == EType::Polyline) {
    double d = 1e300;
    Entity best = e;
    for (auto& q : explode(e)) if (distanceTo(q, r.p) < d) d = distanceTo(q, r.p), best = q;
    e = best;
  }
  if (e.type == EType::Circle) {
    P2 u = (r.p - e.p()).unit();
    P2 w = std::fabs(u.x) > std::fabs(u.y) ? P2{0, 1} : P2{1, 0};
    a = e.p() - w * e.radius;
    b = e.p() + w * e.radius;
  } else {
    Range g = range(e);
    a = pointAt(e, g.lo);
    b = pointAt(e, g.hi);
  }
  if (picked) *picked = e;
  co_return true;
}

Entity linear(Session& s, P2 a, P2 b, P2 loc, std::optional<double> forced) {
  Entity e = dimOf(s, "Linear", {a, b, loc});
  const double base = s.tables().ucs.angle;
  if (forced) e.rotation = *forced;
  else {
    const Xform own = Xform::rotate({}, -base);
    a = own(a), b = own(b), loc = own(loc);
    // Outside above or below reads across; outside left or right reads up.
    double lx = std::min(a.x, b.x), hx = std::max(a.x, b.x), ly = std::min(a.y, b.y), hy = std::max(a.y, b.y);
    double ox = std::max({lx - loc.x, loc.x - hx, 0.0}), oy = std::max({ly - loc.y, loc.y - hy, 0.0});
    bool vertical = ox > oy;
    if (ox == 0 && oy == 0) vertical = hx - lx < hy - ly;
    if (hx - lx < 1e-12) vertical = true;
    if (hy - ly < 1e-12) vertical = false;
    e.rotation = base + (vertical ? kPi / 2 : 0);
  }
  return e;
}

Task<> placeDim(Session& s, std::function<Entity(P2)> make, Strs keys) {
  std::string over;
  double textRot = 0;
  (void)textRot;
  for (;;) {
    Reply r = co_await s.askPoint("Specify dimension line location", keys, {}, [&make, &over](P2 c, Ents& out) { Entity e = make(c); e.text = over; out.push_back(e); });
    if (r.key("Mtext") || r.key("Text")) {
      Reply k = co_await s.askText("Enter dimension text", "<>");
      over = k.kind == Reply::Text ? k.s : "";
      continue;
    }
    if (r.kind != Reply::Point) co_return;
    Entity e = make(r.p);
    e.text = over;
    s.add(e);
    tell(s, e);
    co_return;
  }
}

Task<> cmdDimlinear(Session& s) {
  P2 a, b;
  if (!co_await origins(s, a, b)) co_return;
  std::optional<double> forced;
  std::string over;
  for (;;) {
    Reply r = co_await s.askPoint("Specify dimension line location", {"Mtext", "Text", "Horizontal", "Vertical", "Rotated"}, {}, [&, a, b](P2 c, Ents& out) { Entity e = linear(s, a, b, c, forced); e.text = over; out.push_back(e); });
    if (r.key("Horizontal")) forced = s.tables().ucs.angle;
    else if (r.key("Vertical")) forced = s.tables().ucs.angle + kPi / 2;
    else if (r.key("Rotated")) { Reply k = co_await s.askAngle("Specify angle of dimension line", {}, {}, "0"); forced = s.direction(k, 0); }
    else if (r.key("Mtext") || r.key("Text")) { Reply k = co_await s.askText("Enter dimension text", "<>"); over = k.kind == Reply::Text ? k.s : ""; }
    else if (r.kind == Reply::Point) {
      Entity e = linear(s, a, b, r.p, forced);
      e.text = over;
      s.add(e);
      tell(s, e);
      co_return;
    } else co_return;
  }
}
Task<> cmdDimaligned(Session& s) {
  P2 a, b;
  if (!co_await origins(s, a, b)) co_return;
  if (dist(a, b) < 1e-12) throw Fail("The two points are the same.");
  co_await placeDim(s, [&s, a, b](P2 c) { return dimOf(s, "Aligned", {a, b, c}); }, {"Mtext", "Text"});
}

std::optional<Entity> roundPart(const Entity& e, P2 at) {
  if (e.type == EType::Circle || e.type == EType::Arc) return e;
  if (e.type == EType::Polyline) for (auto& q : explode(e)) if (q.type == EType::Arc && distanceTo(q, at) < 1e-6 * (1 + q.radius) + 1e-3 * q.radius) return q;
  return std::nullopt;
}
Task<> roundDim(Session& s, bool radius) {
  Reply r;
  std::optional<Entity> c;
  while (!c) {
    r = co_await s.askEntity("Select arc or circle");
    if (r.kind == Reply::Enter) co_return;
    if (r.id) c = roundPart(*s.db.get(r.id), r.p);
    if (!c) s.print("Object selected is not a circle or arc.");
  }
  P2 o = c->p();
  double R = c->radius;
  const char* kind = radius ? "Radius" : "Diameter";
  s.print("Dimension text = " + dimensionText(dimOf(s, kind, {o, o + P2{R, 0}}), s.tables()));
  co_await placeDim(s, [&s, o, R, kind](P2 q) {
    P2 u = (q - o).unit();
    if (u.len() < 0.5) u = {1, 0};
    return dimOf(s, kind, {o, o + u * R, q});
  }, {"Mtext", "Text"});
}
Task<> cmdDimradius(Session& s) { co_await roundDim(s, true); }
Task<> cmdDimdiameter(Session& s) { co_await roundDim(s, false); }

Task<> cmdDimangular(Session& s) {
  Reply r = co_await s.askEntity("Select arc, circle, line, or <specify vertex>");
  P2 v, a, b;
  if (r.kind == Reply::Enter) {
    Reply k = co_await s.askPoint("Specify angle vertex");
    if (k.kind != Reply::Point) co_return;
    v = k.p;
    k = co_await s.askPoint("Specify first angle endpoint", {}, v);
    if (k.kind != Reply::Point) co_return;
    a = k.p;
    k = co_await s.askPoint("Specify second angle endpoint", {}, v);
    if (k.kind != Reply::Point) co_return;
    b = k.p;
  } else {
    if (!r.id) co_return;
    Entity e = *s.db.get(r.id);
    auto part = [](const Entity& q, P2 p) {
      if (q.type != EType::Polyline) return q;
      Entity best = q;
      double d = 1e300;
      for (auto& k : explode(q)) if (distanceTo(k, p) < d) d = distanceTo(k, p), best = k;
      return best;
    };
    e = part(e, r.p);
    if (e.type == EType::Arc) v = e.p(), a = pointAt(e, e.a0), b = pointAt(e, e.a1);
    else if (e.type == EType::Circle) {
      v = e.p();
      a = v + (r.p - v).unit() * e.radius;
      Reply k = co_await s.askPoint("Specify second angle endpoint", {}, v);
      if (k.kind != Reply::Point) co_return;
      b = k.p;
    } else if (e.type == EType::Line) {
      Reply k = co_await s.askEntity("Select second line");
      if (!k.id) co_return;
      Entity f = part(*s.db.get(k.id), k.p);
      if (f.type != EType::Line) throw Fail("Object selected is not a line.");
      auto x = intersect(e, f, true, true);
      if (x.empty()) throw Fail("Lines are parallel.");
      v = x[0].p;
      auto far = [&](const Entity& q, P2 near) { double d0 = (q.p(0) - v).dot(near - v), d1 = (q.p(1) - v).dot(near - v); return d0 > d1 ? q.p(0) : q.p(1); };
      a = far(e, r.p);
      b = far(f, k.p);
    } else throw Fail("Object selected is not a line, arc or circle.");
  }
  co_await placeDim(s, [&s, v, a, b](P2 q) { return dimOf(s, "Angular", {v, a, b, q}); }, {"Mtext", "Text"});
}

Task<> cmdDimarc(Session& s) {
  Reply r = co_await s.askEntity("Select arc or polyline arc segment");
  if (!r.id) co_return;
  auto c = roundPart(*s.db.get(r.id), r.p);
  if (!c || c->type != EType::Arc) throw Fail("Object selected is not an arc.");
  P2 o = c->p(), a = pointAt(*c, c->a0), b = pointAt(*c, c->a1);
  co_await placeDim(s, [&s, o, a, b](P2 q) { return dimOf(s, "ArcLength", {o, a, b, q}); }, {"Mtext", "Text"});
}
Task<> cmdDimordinate(Session& s) {
  // Counted from the origin of the UCS, along its X and Y.
  const UcsDef ucs = s.tables().ucs;
  auto make = [&s, ucs](P2 a, P2 e) { Entity d = dimOf(s, "Ordinate", {a, e, ucs.origin}); d.rotation = ucs.angle; return d; };
  Reply r = co_await s.askPoint("Specify feature location");
  if (r.kind != Reply::Point) co_return;
  P2 a = r.p;
  std::string over;
  r = co_await s.askPoint("Specify leader endpoint", {"Xdatum", "Ydatum", "Text"}, a, [make, a](P2 c, Ents& out) { if (dist(a, c) > 0) out.push_back(make(a, c)); });
  bool x = r.key("Xdatum"), y = r.key("Ydatum");
  if (r.key("Text")) { Reply k = co_await s.askText("Enter dimension text", "<>"); over = k.kind == Reply::Text ? k.s : ""; }
  if (x || y || r.key("Text")) r = co_await s.askPoint("Specify leader endpoint", {}, a);
  if (r.kind != Reply::Point || dist(r.p, a) < 1e-12) co_return;
  P2 e = ucs.local(r.p), b = ucs.local(a);
  // A forced direction keeps the reading whichever way the leader goes.
  if (x && std::fabs(e.x - b.x) >= std::fabs(e.y - b.y)) e = {b.x + (e.x - b.x) * 1e-6, e.y == b.y ? b.y + 1 : e.y};
  if (y && std::fabs(e.x - b.x) < std::fabs(e.y - b.y)) e = {e.x == b.x ? b.x + 1 : e.x, b.y + (e.y - b.y) * 1e-6};
  Entity d = make(a, ucs.world(e));
  d.text = over;
  s.add(d);
  tell(s, d);
}

const Entity* lastLinear(Session& s) {
  const Entity* l = nullptr;
  Id best = 0;
  for (Id i : s.db.order()) { auto* e = s.db.get(i); if (e->type == EType::Dimension && (e->dim == "Linear" || e->dim == "Aligned") && i > best) best = i, l = e; }
  return l;
}
Task<> chainDim(Session& s, bool baseline) {
  std::optional<Entity> base;
  if (auto* l = lastLinear(s)) base = *l;
  std::vector<Id> made;
  std::vector<Entity> prev;
  bool side = false;  // false: carry on from the second origin
  if (!base) {
    Reply r = co_await s.askEntity(baseline ? "Select base dimension" : "Select continued dimension");
    if (!r.id || s.db.get(r.id)->type != EType::Dimension) throw Fail("Linear dimension required.");
    base = *s.db.get(r.id);
  }
  auto next = [&s, baseline](const Entity& b, P2 q, bool first) {
    Entity e = b;
    P2 from = baseline ? b.p(first ? 1 : 0) : b.p(first ? 0 : 1);
    P2 u = b.dim == "Aligned" ? (b.p(1) - b.p(0)).unit() : polar({}, b.rotation, 1), n = u.perp();
    P2 loc = b.p(2);
    if (baseline) {
      double side2 = (loc - from).dot(n) >= 0 ? 1 : -1;
      const auto& st = s.tables().dimStyleDef(b.style);
      loc = loc + n * (side2 * st.baseline * st.scale);
    }
    e.dim = "Linear";
    e.rotation = u.angle();
    e.v = {{from}, {q}, {loc}};
    e.text.clear();
    return e;
  };
  for (;;) {
    Entity b = *base;
    bool sd = side;
    Reply r = co_await s.askPoint("Specify second extension line origin", {"Select", "Undo"}, {}, [next, b, sd](P2 c, Ents& out) { out.push_back(next(b, c, sd)); }, "Select");
    if (r.kind == Reply::Enter && !made.empty()) co_return;
    if (r.key("Select") || r.kind == Reply::Enter) {
      Reply k = co_await s.askEntity(baseline ? "Select base dimension" : "Select continued dimension");
      if (!k.id) co_return;
      const Entity* e = s.db.get(k.id);
      if (e->type != EType::Dimension || (e->dim != "Linear" && e->dim != "Aligned")) { s.print("Linear dimension required."); continue; }
      base = *e;
      side = dist(k.p, e->p(0)) < dist(k.p, e->p(1));
      continue;
    }
    if (r.key("Undo")) {
      if (made.empty()) { s.print("Command has been completely undone."); continue; }
      s.db.erase(made.back());
      std::erase(s.created, made.back());
      made.pop_back();
      base = prev.back();
      prev.pop_back();
      continue;
    }
    if (r.kind != Reply::Point) continue;
    Entity e = next(*base, r.p, side);
    e.props = base->props;
    made.push_back(s.add(e, false));
    prev.push_back(*base);
    tell(s, e);
    base = e;
    side = false;
  }
}
Task<> cmdDimcontinue(Session& s) { co_await chainDim(s, false); }
Task<> cmdDimbaseline(Session& s) { co_await chainDim(s, true); }

// DIM chooses the kind from what is picked.
Task<> cmdDim(Session& s) {
  for (;;) {
    Ask q;
    q.prompt = "Select objects or specify first extension line origin";
    q.keys = {"Angular", "Baseline", "Continue", "Ordinate", "Undo"};
    q.want = WantPick;
    q.preview = [&s](P2 c, Ents& out) {
      Id i = s.pickAt(c, s.pickRadius);
      if (!i) return;
      const Entity& e = *s.db.get(i);
      if (auto k = roundPart(e, c)) out.push_back(dimOf(s, k->type == EType::Arc ? "Radius" : "Diameter", {k->p(), k->p() + P2{k->radius, 0}, k->p() + polar({}, kPi / 4, k->radius * 1.3)}));
    };
    Reply r = co_await s.ask(std::move(q));
    if (r.kind == Reply::Enter) co_return;
    if (r.key("Angular")) { co_await cmdDimangular(s); continue; }
    if (r.key("Baseline")) { co_await chainDim(s, true); continue; }
    if (r.key("Continue")) { co_await chainDim(s, false); continue; }
    if (r.key("Ordinate")) { co_await cmdDimordinate(s); continue; }
    if (r.key("Undo")) { if (!s.created.empty()) s.db.erase(s.created.back()), s.created.pop_back(); continue; }
    if (r.kind != Reply::Pick) continue;
    const Entity* e = r.id ? s.db.get(r.id) : nullptr;
    if (e) if (auto k = roundPart(*e, r.p)) {
      P2 o = k->p();
      double R = k->radius;
      const char* kind = k->type == EType::Arc ? "Radius" : "Diameter";
      co_await placeDim(s, [&s, o, R, kind](P2 c) { P2 u = (c - o).unit(); if (u.len() < 0.5) u = {1, 0}; return dimOf(s, kind, {o, o + u * R, c}); }, {"Mtext", "Text"});
      continue;
    }
    P2 a = r.p, b;
    Entity l;
    bool have = false;
    if (e && e->type == EType::Line) l = *e, have = true;
    if (e && e->type == EType::Polyline) { double d = 1e300; for (auto& k : explode(*e)) if (distanceTo(k, r.p) < d) d = distanceTo(k, r.p), l = k, have = k.type == EType::Line; }
    // Near an end, a click is a point; along the line, the line itself.
    if (have && std::min(dist(r.p, l.p(0)), dist(r.p, l.p(1))) > s.pickRadius) a = l.p(0), b = l.p(1);
    else {
      Reply k = co_await s.askPoint("Specify second extension line origin", {}, a);
      if (k.kind != Reply::Point) continue;
      b = k.p;
    }
    if (dist(a, b) < 1e-12) continue;
    co_await placeDim(s, [&s, a, b](P2 c) {
      // Across or up when the cursor is square to that side, aligned otherwise.
      P2 d = b - a;
      if (std::fabs(d.x) < 1e-9 || std::fabs(d.y) < 1e-9) return linear(s, a, b, c, {});
      double lx = std::min(a.x, b.x), hx = std::max(a.x, b.x), ly = std::min(a.y, b.y), hy = std::max(a.y, b.y);
      bool inX = c.x >= lx && c.x <= hx, inY = c.y >= ly && c.y <= hy;
      return inX != inY ? linear(s, a, b, c, {}) : dimOf(s, "Aligned", {a, b, c});
    }, {"Mtext", "Text"});
  }
}

Task<> cmdQdim(Session& s) {
  auto ids = co_await s.select("Select geometry to dimension");
  if (ids.empty()) co_return;
  std::vector<P2> pts;
  for (Id i : ids) {
    const Entity& e = *s.db.get(i);
    std::vector<SnapPoint> sp;
    staticSnaps(e, e.type == EType::Circle ? unsigned(SnapCenter) : unsigned(SnapEnd), sp);
    for (auto& p : sp) pts.push_back(p.p);
  }
  if (pts.size() < 2) throw Fail("Nothing to dimension.");
  auto build = [&s, pts](P2 c) {
    Box2 b;
    for (auto p : pts) b.add(p);
    double ox = std::max({b.lo.x - c.x, c.x - b.hi.x, 0.0}), oy = std::max({b.lo.y - c.y, c.y - b.hi.y, 0.0});
    bool vert = ox > oy;
    // One origin per position: the one nearest the dimension line.
    std::vector<P2> q = pts;
    std::sort(q.begin(), q.end(), [&](P2 x, P2 y) { return vert ? x.y < y.y : x.x < y.x; });
    std::vector<P2> u;
    for (auto p : q) {
      double k = vert ? p.y : p.x;
      if (!u.empty() && std::fabs(k - (vert ? u.back().y : u.back().x)) < 1e-9) {
        if (std::fabs(vert ? p.x - c.x : p.y - c.y) < std::fabs(vert ? u.back().x - c.x : u.back().y - c.y)) u.back() = p;
      } else u.push_back(p);
    }
    Ents out;
    for (std::size_t i = 1; i < u.size(); ++i) { Entity e = dimOf(s, "Linear", {u[i - 1], u[i], c}); e.rotation = vert ? kPi / 2 : 0; out.push_back(e); }
    return out;
  };
  Reply r = co_await s.askPoint("Specify dimension line position", {}, {}, [build](P2 c, Ents& out) { for (auto& e : build(c)) out.push_back(e); });
  if (r.kind == Reply::Point) for (auto& e : build(r.p)) s.add(e);
}

Task<> cmdDimcenter(Session& s) {
  Reply r = co_await s.askEntity("Select arc or circle");
  if (!r.id) co_return;
  auto c = roundPart(*s.db.get(r.id), r.p);
  if (!c) throw Fail("Object selected is not a circle or arc.");
  P2 o = c->p();
  double m = c->radius * 0.1, far = c->radius * 1.15;
  for (P2 u : {P2{1, 0}, P2{0, 1}}) {
    s.add(makeLine(o - u * m, o + u * m));
    for (double k : {-1.0, 1.0}) s.add(makeLine(o + u * (k * 2 * m), o + u * (k * far)));
  }
}
Task<> cmdCenterline(Session& s) {
  Reply a = co_await s.askEntity("Select first line");
  if (!a.id) co_return;
  Reply b = co_await s.askEntity("Select second line");
  if (!b.id) co_return;
  Entity x = *s.db.get(a.id), y = *s.db.get(b.id);
  if (x.type != EType::Line || y.type != EType::Line) throw Fail("Requires two lines.");
  P2 p0 = x.p(0), p1 = x.p(1), q0 = y.p(0), q1 = y.p(1);
  if ((p1 - p0).dot(q1 - q0) < 0) std::swap(q0, q1);
  Entity c = makeLine((p0 + q0) * 0.5, (p1 + q1) * 0.5);
  P2 u = (c.p(1) - c.p(0)).unit();
  double ext = length(c) * 0.05;
  c.v[0].p = c.v[0].p - u * ext;
  c.v[1].p = c.v[1].p + u * ext;
  Tables t = s.tables();
  if (!t.linetype("CENTER")) {
    for (auto& l : standardLinetypes(!sameName(t.insunits, "Inches"))) if (l.name == "CENTER") t.linetypes.push_back(l);
    s.db.setTables(t);
  }
  Id id = s.add(c);
  Entity e = *s.db.get(id);
  e.props.linetype = "CENTER";
  s.db.set(id, e);
}

Task<> leader(Session& s, bool multi) {
  Reply r = co_await s.askPoint("Specify leader arrowhead location");
  if (r.kind != Reply::Point) co_return;
  std::vector<P2> q{r.p};
  auto mk = [&s, multi](const std::vector<P2>& p, const std::string& t) {
    Entity e;
    e.type = EType::Leader;
    for (auto k : p) e.v.push_back({k});
    e.text = t;
    e.style = s.tables().dimStyle;
    e.height = s.tables().textHeight;
    if (multi && !s.tables().leaderStyle.empty()) {
      const auto& d = s.tables().dimStyleDef(s.tables().leaderStyle);
      e.style = d.name;
      e.height = d.text * (d.scale > 0 ? d.scale : 1);
    }
    return e;
  };
  while (q.size() < 3) {
    r = co_await s.askPoint(q.size() == 1 ? "Specify next point" : "Specify next point or <text>", {}, q.back(), [q, mk](P2 c, Ents& out) { auto k = q; k.push_back(c); if (dist(q.back(), c) > 0) out.push_back(mk(k, "")); });
    if (r.kind != Reply::Point) break;
    if (dist(r.p, q.back()) > 1e-12) q.push_back(r.p);
  }
  if (q.size() < 2) co_return;
  Reply t = co_await s.askText("Enter leader text");
  s.add(mk(q, t.kind == Reply::Text ? t.s : ""));
}
Task<> cmdQleader(Session& s) { co_await leader(s, false); }
Task<> cmdMleader(Session& s) { co_await leader(s, true); }

Task<> cmdDimstyleLine(Session& s) {
  s.print("Current dimension style: " + s.tables().dimStyle);
  Reply k = co_await s.askKey("Enter a dimension style option", {"Save", "Restore", "STatus", "Apply", "?"}, "Restore");
  Tables t = s.tables();
  if (k.key("?")) { for (auto& d : t.dimStyles) s.print("\"" + d.name + "\""); co_return; }
  if (k.key("STatus")) {
    auto& d = t.dimStyleDef(t.dimStyle);
    s.print("Overall scale " + formatLength(d.scale, 2, 4) + ", arrow " + formatLength(d.arrow, 2, 4) + ", text " + formatLength(d.text, 2, 4) + ", precision " + std::to_string(d.precision));
    co_return;
  }
  if (k.key("Apply")) {
    const auto found6 = co_await s.select();   // apart from the loop: GCC drops it otherwise
    for (Id i : found6) { Entity e = *s.db.get(i); if (e.type == EType::Dimension || e.type == EType::Leader) e.style = t.dimStyle, s.db.set(i, e); }
    co_return;
  }
  Reply n = co_await s.askText("Enter name for dimension style");
  if (n.kind != Reply::Text) co_return;
  bool have = std::any_of(t.dimStyles.begin(), t.dimStyles.end(), [&](auto& d) { return sameName(d.name, n.s); });
  if (k.key("Save")) {
    DimStyleDef d = t.dimStyleDef(t.dimStyle);
    d.name = n.s;
    if (have) { for (auto& q : t.dimStyles) if (sameName(q.name, n.s)) q = d; }
    else t.dimStyles.push_back(d);
  } else if (!have) throw Fail("Cannot find dimension style \"" + n.s + "\".");
  t.dimStyle = t.dimStyleDef(n.s).name;
  s.db.setTables(t);
}
Task<> cmdDimscale(Session& s) {
  Tables t = s.tables();
  double now = t.dimStyleDef(t.dimStyle).scale;
  Reply r = co_await s.askNumber("Enter new value for DIMSCALE", {}, formatLength(now, 2, 4));
  if (r.kind != Reply::Number) co_return;
  if (r.n <= 0) throw Fail("Value must be positive and nonzero.");
  for (auto& d : t.dimStyles) if (sameName(d.name, t.dimStyle)) d.scale = r.n;
  s.db.setTables(t);
}
Task<> cmdDimedit(Session& s) {
  Reply k = co_await s.askKey("Enter type of dimension editing", {"Home", "New"}, "Home");
  std::string t;
  if (k.key("New")) { Reply n = co_await s.askText("Enter dimension text", "<>"); t = n.kind == Reply::Text ? n.s : ""; }
  const auto found7 = co_await s.select();   // apart from the loop: GCC drops it otherwise
  for (Id i : found7) {
    Entity e = *s.db.get(i);
    if (e.type != EType::Dimension) continue;
    if (k.key("New")) e.text = t == "<>" ? "" : t;
    else if (e.v.size() > 3 && (e.dim == "Linear" || e.dim == "Aligned")) e.v.resize(3);
    s.db.set(i, e);
  }
}
Task<> cmdDimtedit(Session& s) {
  Reply r = co_await s.askEntity("Select dimension");
  if (!r.id) co_return;
  Id id = r.id;
  Entity e = *s.db.get(id);
  if (e.type != EType::Dimension) throw Fail("Object selected is not a dimension.");
  auto put = [e](P2 c) {
    Entity k = e;
    if (k.dim == "Linear" || k.dim == "Aligned") { k.v.resize(4); k.v[3].p = c; k.v[2].p = c; P2 u = k.dim == "Aligned" ? (k.p(1) - k.p(0)).unit() : polar({}, k.rotation, 1); (void)u; }
    else if (k.v.size() > 2) k.v.back().p = c;
    return k;
  };
  Reply p = co_await s.askPoint("Specify new location for dimension text", {"Home"}, {}, [put](P2 c, Ents& out) { out.push_back(put(c)); });
  if (p.key("Home")) { if (e.v.size() > 3 && e.dim != "Angular" && e.dim != "ArcLength") e.v.resize(3); s.db.set(id, e); }
  else if (p.kind == Reply::Point) s.db.set(id, put(p.p));
}
// Even spacing between stacked dimensions.
Task<> cmdDimspace(Session& s) {
  Reply r = co_await s.askEntity("Select base dimension");
  if (!r.id || s.db.get(r.id)->type != EType::Dimension) co_return;
  Entity b = *s.db.get(r.id);
  if (b.dim != "Linear" && b.dim != "Aligned") throw Fail("Linear dimension required.");
  auto ids = co_await s.select("Select dimensions to space");
  Reply v = co_await s.askDistance("Enter value", {"Auto"}, {}, "Auto");
  const auto& st = s.tables().dimStyleDef(b.style);
  double gap = v.kind == Reply::Number ? v.n : 2 * st.text * st.scale;
  P2 u = b.dim == "Aligned" ? (b.p(1) - b.p(0)).unit() : polar({}, b.rotation, 1), n = u.perp();
  std::vector<std::pair<double, Id>> k;
  for (Id i : ids) if (i != r.id && s.db.get(i)->type == EType::Dimension) k.push_back({(s.db.get(i)->p(2) - b.p(2)).dot(n), i});
  std::sort(k.begin(), k.end(), [](auto& x, auto& y) { return std::fabs(x.first) < std::fabs(y.first); });
  int up = 0, down = 0;
  for (auto& [d, i] : k) {
    int m = d >= 0 ? ++up : -++down;
    Entity e = *s.db.get(i);
    e.v[2].p = e.v[2].p + n * (gap * m - d);
    s.db.set(i, e);
  }
}

Task<> cmdStyle(Session& s) {
  Reply n = co_await s.askText("Enter name of text style", s.tables().textStyle);
  Tables t = s.tables();
  std::string name = n.kind == Reply::Text ? n.s : t.textStyle;
  TextStyleDef d = t.textStyleDef(name) ? *t.textStyleDef(name) : TextStyleDef{};
  if (!t.textStyleDef(name)) s.print("New style."), d.name = name;
  Reply k = co_await s.askText("Specify full font name", d.font);
  if (k.kind == Reply::Text) d.font = k.s;
  k = co_await s.askDistance("Specify height of text", {}, {}, s.len(d.height));
  if (k.kind == Reply::Number && k.n >= 0) d.height = k.n;
  k = co_await s.askNumber("Specify width factor", {}, formatLength(d.widthFactor, 2, 4));
  if (k.kind == Reply::Number && k.n > 0) d.widthFactor = k.n;
  if (t.textStyleDef(name)) { for (auto& q : t.textStyles) if (sameName(q.name, name)) q = d; }
  else t.textStyles.push_back(d);
  t.textStyle = d.name;
  s.db.setTables(t);
  s.print("\"" + d.name + "\" is now the current text style.");
}

}  // namespace

void registerAnnotate(Commands& c) {
  auto add = [&](const char* n, Strs a, const char* h, CommandFn f) { c.add({n, std::move(a), "Annotate", h, std::move(f), true, true}); };
  add("TEXT", {"DT", "DTEXT"}, "Single lines of text", cmdText);
  add("MTEXT", {"MT", "T"}, "A paragraph of text in a box", cmdMtext);
  add("TEXTEDIT", {"ED", "DDEDIT", "TEDIT"}, "Change text", cmdTextedit);
  add("-STYLE", {"-ST"}, "Text styles from the command line", cmdStyle);
  add("DIM", {}, "Dimension whatever is picked", cmdDim);
  add("DIMLINEAR", {"DLI", "DIMLIN"}, "Horizontal, vertical or turned dimension", cmdDimlinear);
  add("DIMALIGNED", {"DAL", "DIMALI"}, "Dimension along two points", cmdDimaligned);
  add("DIMRADIUS", {"DRA", "DIMRAD"}, "Radius of an arc or circle", cmdDimradius);
  add("DIMDIAMETER", {"DDI", "DIMDIA"}, "Diameter of a circle or arc", cmdDimdiameter);
  add("DIMANGULAR", {"DAN", "DIMANG"}, "Angle between lines or of an arc", cmdDimangular);
  add("DIMARC", {"DAR"}, "Length along an arc", cmdDimarc);
  add("DIMORDINATE", {"DOR", "DIMORD"}, "X or Y distance from the origin", cmdDimordinate);
  add("DIMCONTINUE", {"DCO", "DIMCONT"}, "Next dimension in a row", cmdDimcontinue);
  add("DIMBASELINE", {"DBA", "DIMBASE"}, "Dimensions stacked from one origin", cmdDimbaseline);
  add("QDIM", {}, "Dimension several objects at once", cmdQdim);
  add("DIMCENTER", {"DCE", "CENTERMARK"}, "Centre mark and centre lines", cmdDimcenter);
  add("CENTERLINE", {}, "Centre line between two lines", cmdCenterline);
  add("DIMSPACE", {}, "Even spacing between dimensions", cmdDimspace);
  add("DIMEDIT", {"DED", "DIMED"}, "Change or reset dimension text", cmdDimedit);
  add("DIMTEDIT", {"DIMTED"}, "Move dimension text", cmdDimtedit);
  add("-DIMSTYLE", {}, "Dimension styles from the command line", cmdDimstyleLine);
  add("DIMSCALE", {}, "Overall size of dimensions in the current style", cmdDimscale);
  add("QLEADER", {"LE", "LEADER", "LEAD"}, "Arrow with a note", cmdQleader);
  add("MLEADER", {"MLD"}, "Arrow with a note", cmdMleader);
}

}  // namespace ak::draft
