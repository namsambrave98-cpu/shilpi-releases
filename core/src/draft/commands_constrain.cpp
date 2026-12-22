// Commands for constraints: geometric ones, named sizes, and what is worked out from them.
#include <akriti/draft/constrain.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>

#include <algorithm>
#include <set>

namespace ak::draft {

namespace {
using Ents = std::vector<Entity>;
using Strs = std::vector<std::string>;
std::function<const Entity*(Id)> looking(const Db& db) { return [&db](Id i) { return db.get(i); }; }
const char* const kClash = "That does not go together with the constraints already there.";
}  // namespace

std::string addRule(MemDb& db, Constraint c, bool holdFirst) {
  for (std::size_t i = 0; i < c.at.size(); ++i) if (!db.get(c.at[i].id)) return "One of the objects is gone.";
  for (std::size_t i = 1; i < c.at.size(); ++i) for (std::size_t k = 0; k < i; ++k) if (c.at[i] == c.at[k]) return "Pick two different places.";
  if (offBy(c, looking(db)).empty()) return "That does not work with objects of this kind.";
  Tables t = db.tables();
  for (auto& o : t.constraints) if (o.kind == c.kind && o.at == c.at && c.name.empty()) return "That constraint is there already.";
  t.constraints.push_back(c);
  if (std::string why; !workOutSizes(t, why)) return why;
  std::vector<Id> ids;
  for (auto& r : c.at) ids.push_back(r.id);
  std::vector<Id> firm;                                    // the second object comes to the first
  if (holdFirst && c.at.size() > 1 && c.at[1].id != c.at[0].id) for (std::size_t i = 0; i < c.at.size(); ++i) if (i != 1 && c.at[i].id != c.at[1].id) firm.push_back(c.at[i].id);
  auto s = solve(t.constraints, looking(db), ids, firm);
  if (!s.ok) return kClash;
  for (auto& [id, e] : s.moved) db.set(id, e);
  db.setTables(std::move(t));
  return "";
}
std::string setSizes(MemDb& db, Tables t) {
  if (std::string why; !workOutSizes(t, why)) return why;
  std::vector<Id> ids, hold;
  std::set<Id> firm;
  for (auto& c : t.constraints) if (!c.name.empty()) {
    double was = -1;
    for (auto& o : db.tables().constraints) if (o.at == c.at && o.kind == c.kind) was = o.value;
    if (was == c.value) continue;
    for (auto& r : c.at) ids.push_back(r.id);
    if (c.at.size() > 1 && c.at[0].id != c.at[1].id) firm.insert(c.at[0].id);
  }
  // What a changed size moves should not also be held by another.
  for (auto& c : t.constraints) if (!c.name.empty() && c.at.size() > 1 && c.at[0].id != c.at[1].id && std::find(ids.begin(), ids.end(), c.at[1].id) != ids.end()) firm.erase(c.at[1].id);
  hold.assign(firm.begin(), firm.end());
  auto s = solve(t.constraints, looking(db), ids, hold);
  if (!s.ok) return "The other constraints do not allow that.";
  for (auto& [id, e] : s.moved) db.set(id, e);
  db.setTables(std::move(t));
  return "";
}

namespace {
MemDb& memory(Session& s) {
  auto* m = dynamic_cast<MemDb*>(&s.db);
  if (!m) throw Fail("Constraints do not work here.");
  return *m;
}
// A line, or one side of a polyline.
bool straight(Session& s, const Reply& r, Constraint::Ref& to) {
  const Entity& e = *s.db.get(r.id);
  to = {r.id, nearestSide(e, r.p)};
  return sideAt(e, to.part).has_value();
}
Task<bool> askSide(Session& s, std::string prompt, Constraint::Ref& to, bool curves = false) {
  for (;;) {
    Reply r = co_await s.askEntity(prompt);
    if (!r.id) co_return false;
    if (straight(s, r, to)) co_return true;
    if (auto t = s.db.get(r.id)->type; curves && (t == EType::Circle || t == EType::Arc)) { to = {r.id, kWhole}; co_return true; }
    s.print(curves ? "Pick a line, a side of a polyline, a circle or an arc." : "Pick a line or a side of a polyline.");
  }
}
// Points show a small cross while one is being chosen.
Preview nearby(Session& s) {
  return [&s](P2 c, Ents& out) {
    const Id i = s.pickAt(c, s.pickRadius);
    const Entity* e = i ? s.db.get(i) : nullptr;
    const int k = e ? nearestPoint(*e, c) : -1;
    if (k < 0) return;
    const P2 p = *placeOf(*e, k);
    const double r = s.pickRadius;
    out.push_back(makeLine(p + P2{-r, -r}, p + P2{r, r}));
    out.push_back(makeLine(p + P2{-r, r}, p + P2{r, -r}));
  };
}
Task<bool> askPlace(Session& s, std::string prompt, Constraint::Ref& to, bool curves = false) {
  std::vector<std::string> keys;
  if (curves) keys.push_back("Object");
  for (;;) {
    Reply r = co_await s.askEntity(prompt, keys, false, "", nearby(s));
    if (r.key("Object")) {
      r = co_await s.askEntity("Select object");
      if (!r.id) co_return false;
      const Entity& e = *s.db.get(r.id);
      if (e.isCurve()) { to = {r.id, nearestSide(e, r.p)}; co_return true; }
      s.print("Pick a line, a side of a polyline, a circle or an arc.");
      continue;
    }
    if (!r.id) co_return false;
    if (const int k = nearestPoint(*s.db.get(r.id), r.p); k >= 0) { to = {r.id, k}; co_return true; }
    s.print("That object has no point to hold on to.");
  }
}
void put(Session& s, Constraint c, bool holdFirst = true) {
  if (auto why = addRule(memory(s), std::move(c), holdFirst); !why.empty()) throw Fail(why);
}

Task<> geometric(Session& s, std::string kind) {
  Constraint c;
  c.kind = kind;
  Constraint::Ref a, b, l;
  if (kind == "Coincident") {
    if (!co_await askPlace(s, "Select first point", a, true) || !co_await askPlace(s, "Select second point", b, true)) co_return;
    if (a.part < 0 && b.part < 0) throw Fail("One of the two has to be a point, such as the end of a line.");
    c.at = {a, b};
  } else if (kind == "Fix") {
    std::vector<std::string> keys{"Object"};
    Reply r = co_await s.askEntity("Select point", keys, false, "", nearby(s));
    if (r.key("Object")) {
      r = co_await s.askEntity("Select object");
      if (!r.id) co_return;
      const Entity& e = *s.db.get(r.id);
      a = {r.id, kWhole};
      const int n = e.type == EType::Line ? 2 : pointsOf(e);
      for (int i = 0; i < n; ++i) { P2 p = *placeOf(e, i); c.extra.push_back(p.x); c.extra.push_back(p.y); }
      if (e.type == EType::Circle || e.type == EType::Arc) c.extra.push_back(e.radius);
    } else {
      if (!r.id) co_return;
      const Entity& e = *s.db.get(r.id);
      a = {r.id, nearestPoint(e, r.p)};
      if (a.part < 0) throw Fail("That object has no point to hold on to.");
      P2 p = *placeOf(e, a.part);
      c.extra = {p.x, p.y};
    }
    c.at = {a};
  } else if (kind == "Horizontal" || kind == "Vertical") {
    std::vector<std::string> keys{"2Points"};
    for (;;) {
      Reply r = co_await s.askEntity("Select a line", keys);
      if (r.key("2Points")) {
        if (!co_await askPlace(s, "Select first point", a) || !co_await askPlace(s, "Select second point", b)) co_return;
        c.at = {a, b};
        break;
      }
      if (!r.id) co_return;
      if (straight(s, r, a)) { c.at = {a}; break; }
      s.print("Pick a line or a side of a polyline.");
    }
  } else if (kind == "Concentric") {
    for (auto* r : {&a, &b}) {
      Reply q = co_await s.askEntity(r == &a ? "Select first arc or circle" : "Select second arc or circle");
      if (!q.id) co_return;
      const auto t = s.db.get(q.id)->type;
      if (t != EType::Circle && t != EType::Arc && t != EType::Ellipse) throw Fail("Pick circles, arcs or ellipses.");
      *r = {q.id, 0};
    }
    c.at = {a, b};
  } else {
    const bool curves = kind == "Tangent" || kind == "Equal" || kind == "Symmetric";
    if (!co_await askSide(s, "Select first object", a, curves) || !co_await askSide(s, "Select second object", b, curves)) co_return;
    c.at = {a, b};
    if (kind == "Symmetric") {
      if (!co_await askSide(s, "Select symmetry line", l)) co_return;
      c.at.push_back(l);
    }
  }
  put(s, c);
}
CommandFn geometricly(const char* kind) { return [k = std::string(kind)](Session& s) { return geometric(s, k); }; }

Task<> cmdGeomconstraint(Session& s) {
  static const std::pair<const char*, const char*> all[] = {{"Horizontal", "Horizontal"}, {"Vertical", "Vertical"}, {"Perpendicular", "Perpendicular"}, {"PArallel", "Parallel"}, {"Tangent", "Tangent"}, {"Coincident", "Coincident"},
                                                            {"CONcentric", "Concentric"}, {"COLlinear", "Collinear"}, {"Symmetric", "Symmetric"}, {"Equal", "Equal"}, {"Fix", "Fix"}};
  std::vector<std::string> keys;
  for (auto& [k, v] : all) keys.push_back(k);
  std::string last = s.str.count("lastrule") ? s.str["lastrule"] : "Coincident", def;
  for (auto& [k, v] : all) if (last == v) def = k;
  Reply r = co_await s.askKey("Enter constraint type", keys, def);
  for (auto& [k, v] : all) if (r.key(k)) last = v;
  s.str["lastrule"] = last;
  co_await geometric(s, last);
}

// The worth typed for a new size: a number, a sum, or "width = 600".
void name(Session& s, Constraint& c, std::string t) {
  if (auto e = t.find('='); e != std::string::npos) {
    std::string n = t.substr(0, e);
    while (!n.empty() && n.back() == ' ') n.pop_back();
    while (!n.empty() && n.front() == ' ') n.erase(0, 1);
    if (n.empty() || !(std::isalpha(static_cast<unsigned char>(n[0])) || n[0] == '_') || std::any_of(n.begin(), n.end(), [](char x) { return !std::isalnum(static_cast<unsigned char>(x)) && x != '_'; })) throw Fail("A name is one word of letters and digits.");
    for (auto& p : s.tables().parameters) if (sameName(p.name, n)) throw Fail("There is a size called " + n + " already.");
    for (auto& p : s.tables().constraints) if (sameName(p.name, n)) throw Fail("There is a size called " + n + " already.");
    c.name = n;
    t = t.substr(e + 1);
    while (!t.empty() && t.front() == ' ') t.erase(0, 1);
  }
  c.worth = t;
}

Task<> sized(Session& s, std::string kind) {
  Constraint c;
  Constraint::Ref a, b;
  auto get = looking(s.db);
  const bool round = kind == "Radius" || kind == "Diameter";
  P2 o;
  if (round) {
    for (;;) {
      Reply r = co_await s.askEntity("Select arc or circle");
      if (!r.id) co_return;
      if (auto t = s.db.get(r.id)->type; t == EType::Circle || t == EType::Arc) { a = {r.id, kWhole}; break; }
      s.print("Pick an arc or a circle.");
    }
    c.kind = kind;
    c.at = {a};
  } else if (kind == "Angle") {
    P2 on[2];
    int n = 0;
    for (auto* r : {&a, &b}) {
      for (;;) {
        Reply q = co_await s.askEntity(n ? "Select second line" : "Select first line");
        if (!q.id) co_return;
        if (straight(s, q, *r)) { on[n++] = q.p; break; }
        s.print("Pick a line or a side of a polyline.");
      }
    }
    auto u = *sideAt(*s.db.get(a.id), a.part), v = *sideAt(*s.db.get(b.id), b.part);
    const P2 d1 = u.second - u.first, d2 = v.second - v.first;
    const double x = d1.cross(d2);
    if (std::fabs(x) < 1e-9 * d1.len() * d2.len()) throw Fail("Those lines are parallel.");
    o = u.first + d1 * ((v.first - u.first).cross(d2) / x);
    // The angle between the arms that were picked.
    const double s1 = d1.dot(on[0] - o) < 0 ? -1 : 1, s2 = d2.dot(on[1] - o) < 0 ? -1 : 1;
    const double t = std::remainder((d2 * s2).angle() - (d1 * s1).angle(), 2 * kPi);
    c.kind = kind;
    c.at = {a, b};
    c.extra = {t < 0 ? -1.0 : 1.0, s1 * s2 < 0 ? kPi : 0.0, s1, s2};
  } else {
    std::vector<std::string> keys{"Object"};
    Reply r = co_await s.askEntity("Specify first constraint point", keys, false, "", nearby(s));
    if (r.key("Object") || r.kind == Reply::Enter) {
      Constraint::Ref l;
      if (!co_await askSide(s, "Select object", l)) co_return;
      const Entity& e = *s.db.get(l.id);
      if (l.part == kWhole) a = {l.id, 0}, b = {l.id, 1};
      else a = {l.id, -2 - l.part}, b = {l.id, int((std::size_t(-2 - l.part) + 1) % e.v.size())};
    } else {
      if (!r.id) co_return;
      const Entity& e = *s.db.get(r.id);
      a = {r.id, nearestPoint(e, r.p)};
      if (a.part < 0) throw Fail("That object has no point to hold on to.");
      if (!co_await askPlace(s, "Specify second constraint point", b, kind == "Aligned")) co_return;
    }
    c.kind = kind == "Linear" ? "Aligned" : kind;
    c.at = {a, b};
  }
  if (offBy(c, get).empty()) throw Fail("That does not work with objects of this kind.");
  auto& m = memory(s);
  auto settle = [kind, &m](Constraint k, P2 p) {           // Linear: across or up, by where it is put
    k.where = p;
    if (kind == "Linear") {
      const P2 q = placeOf(*m.get(k.at[0].id), k.at[0].part).value_or(P2{}), w = placeOf(*m.get(k.at[1].id), k.at[1].part).value_or(P2{});
      const double ox = std::max({std::min(q.x, w.x) - p.x, p.x - std::max(q.x, w.x), 0.0}), oy = std::max({std::min(q.y, w.y) - p.y, p.y - std::max(q.y, w.y), 0.0});
      bool up = ox > oy || (ox == oy && std::fabs(q.x - w.x) < std::fabs(q.y - w.y));
      if (std::fabs(q.x - w.x) < 1e-9) up = true;
      if (std::fabs(q.y - w.y) < 1e-9) up = false;
      k.kind = up ? "VerticalDistance" : "HorizontalDistance";
    }
    k.value = sizeNow(k, [&m](Id i) { return m.get(i); });
    return k;
  };
  c.name = freeName(s.tables(), kind == "Angle" ? "ang" : kind == "Radius" ? "rad" : kind == "Diameter" ? "dia" : "d");
  const double h = s.tables().textHeight;
  Reply p = co_await s.askPoint("Specify dimension line location", {}, {}, [c, settle, &m, h](P2 q, Ents& out) { for (auto& e : sizeShape(settle(c, q), m, h)) out.push_back(e); });
  if (p.kind != Reply::Point) co_return;
  c = settle(c, p.p);
  const std::string now = formatLength(c.value, 2, 6);
  Reply v = co_await s.askText("Enter value or expression for " + c.name, now);
  c.worth = now;
  if (v.kind == Reply::Text) name(s, c, v.s);
  if (c.worth == now) {                                    // as it is, to the last digit
    char exact[40];
    std::snprintf(exact, sizeof exact, "%.12g", c.value);
    c.worth = exact;
  }
  put(s, c);
}
CommandFn sizedAs(const char* kind) { return [k = std::string(kind)](Session& s) { return sized(s, k); }; }

Task<> cmdDimconstraint(Session& s) {
  std::vector<std::string> keys{"LInear", "Horizontal", "Vertical", "Aligned", "ANgular", "Radius", "Diameter"};
  Reply r = co_await s.askKey("Enter a dimensional constraint option", keys, "Aligned");
  co_await sized(s, r.key("LInear") ? "Linear" : r.key("Horizontal") ? "HorizontalDistance" : r.key("Vertical") ? "VerticalDistance" : r.key("ANgular") ? "Angle" : r.key("Radius") ? "Radius" : r.key("Diameter") ? "Diameter" : "Aligned");
}

Task<> cmdDelconstraint(Session& s) {
  auto ids = co_await s.select("Select objects to free");
  if (ids.empty()) co_return;
  const std::set<Id> of(ids.begin(), ids.end());
  Tables t = s.tables();
  const std::size_t n = std::erase_if(t.constraints, [&](auto& c) { return std::any_of(c.at.begin(), c.at.end(), [&](auto& r) { return of.count(r.id); }); });
  if (n) {
    if (std::string why; !workOutSizes(t, why)) throw Fail("Another size is worked out from one of those. " + why);
    s.db.setTables(t);
  }
  s.print(std::to_string(n) + (n == 1 ? " constraint removed." : " constraints removed."));
}

// Find what is already level, upright, joined and so on, and keep it that way.
Task<> cmdAutoconstrain(Session& s) {
  auto ids = co_await s.select();
  auto& m = memory(s);
  auto get = looking(s.db);
  Tables t = s.tables();
  Box2 room;
  for (Id i : ids) room.add(s.db.box(i));
  const double near = room.valid() ? std::max(1e-6, dist(room.lo, room.hi) * 1e-5) : 1e-6, bend = 0.1 * kPi / 180;
  std::size_t made = 0;
  auto offer = [&](Constraint c) {
    for (auto& o : t.constraints) if (o.kind == c.kind && o.at == c.at) return;
    t.constraints.push_back(std::move(c));
    ++made;
  };
  struct Spot { P2 p; Constraint::Ref r; };
  struct Side { Constraint::Ref r; P2 u, a, b; bool set = false; };
  std::vector<Spot> spots;
  std::vector<Side> sides;
  for (Id i : ids) {
    const Entity& e = *s.db.get(i);
    if (!e.isCurve() || e.type == EType::XLine || e.type == EType::Ray) continue;
    if (e.type == EType::Line) for (int k : {0, 1}) spots.push_back({*placeOf(e, k), {i, k}});
    else if (e.type == EType::Arc) for (int k : {1, 2}) spots.push_back({*placeOf(e, k), {i, k}});
    else if (e.type == EType::Polyline && !e.closed) spots.push_back({e.v.front().p, {i, 0}}), spots.push_back({e.v.back().p, {i, int(e.v.size()) - 1}});
    auto side = [&](int part) { if (auto q = sideAt(e, part); q && dist(q->first, q->second) > near) sides.push_back({{i, part}, (q->second - q->first).unit(), q->first, q->second}); };
    if (e.type == EType::Line) side(kWhole);
    if (e.type == EType::Polyline) for (std::size_t k = 0; k < e.v.size(); ++k) side(sideOf(int(k)));
  }
  for (std::size_t i = 0; i < spots.size(); ++i) for (std::size_t k = 0; k < i; ++k) if (spots[k].r.id != spots[i].r.id && dist(spots[i].p, spots[k].p) < near) { Constraint c; c.kind = "Coincident"; c.at = {spots[k].r, spots[i].r}; offer(c); break; }
  for (auto& d : sides) {
    if (std::fabs(d.u.y) < bend || std::fabs(d.u.x) < bend) { Constraint c; c.kind = std::fabs(d.u.y) < bend ? "Horizontal" : "Vertical"; c.at = {d.r}; offer(c); d.set = true; }
  }
  for (std::size_t i = 0; i < sides.size(); ++i) if (!sides[i].set) for (std::size_t k = 0; k < i; ++k) if (!sides[k].set || true) {
    const bool along = std::fabs(sides[i].u.cross(sides[k].u)) < bend, across = std::fabs(sides[i].u.dot(sides[k].u)) < bend;
    if (!along && !across) continue;
    Constraint c;
    c.kind = along ? "Parallel" : "Perpendicular";
    c.at = {sides[k].r, sides[i].r};
    offer(c);
    break;
  }
  std::vector<Id> rounds;
  for (Id i : ids) if (auto q = s.db.get(i)->type; q == EType::Circle || q == EType::Arc) {
    const Entity& e = *s.db.get(i);
    bool same = false;
    for (Id k : rounds) if (dist(s.db.get(k)->p(), e.p()) < near) { Constraint c; c.kind = "Concentric"; c.at = {{k, 0}, {i, 0}}; offer(c); same = true; break; }
    if (!same) rounds.push_back(i);
    for (auto& d : sides) {
      const double off = std::fabs(d.u.cross(e.p() - d.a)) - e.radius, on = d.u.dot(e.p() - d.a), l = dist(d.a, d.b);
      if (std::fabs(off) < near && on > -near && on < l + near) { Constraint c; c.kind = "Tangent"; c.at = {d.r, {i, kWhole}}; offer(c); }
    }
  }
  // What was nearly so becomes exactly so.
  auto r = solve(t.constraints, get, ids, {});
  if (!r.ok) throw Fail("Those objects are too far from level, square and joined. Nothing changed.");
  for (auto& [id, e] : r.moved) m.set(id, e);
  if (made) s.db.setTables(t);
  s.print(std::to_string(made) + (made == 1 ? " constraint" : " constraints") + " applied to " + std::to_string(ids.size()) + " object(s).");
}

Task<> cmdParameters(Session& s) {
  auto& m = memory(s);
  std::vector<std::string> keys{"New", "Edit", "Rename", "Delete", "?"};
  Reply k = co_await s.askKey("Enter a parameter option", keys, "?");
  Tables t = s.tables();
  if (k.key("?") || k.kind == Reply::Enter) {
    if (t.parameters.empty() && std::none_of(t.constraints.begin(), t.constraints.end(), [](auto& c) { return !c.name.empty(); })) s.print("No parameters yet.");
    for (auto& p : t.parameters) s.print("  " + p.name + " = " + p.worth + "    " + formatLength(p.value, 2, 6));
    for (auto& p : t.constraints) if (!p.name.empty()) s.print("  " + p.name + " = " + p.worth + "    " + formatLength(p.value, 2, 6) + "    " + p.kind);
    co_return;
  }
  Reply n = co_await s.askText("Enter parameter name");
  if (n.kind != Reply::Text) co_return;
  auto user = std::find_if(t.parameters.begin(), t.parameters.end(), [&](auto& p) { return sameName(p.name, n.s); });
  auto size = std::find_if(t.constraints.begin(), t.constraints.end(), [&](auto& p) { return !p.name.empty() && sameName(p.name, n.s); });
  const bool found = user != t.parameters.end() || size != t.constraints.end();
  if (k.key("New")) {
    if (found) throw Fail("There is a size called " + n.s + " already.");
    Constraint c;
    name(s, c, n.s + "=1");
    Reply v = co_await s.askText("Enter value or expression", "1");
    t.parameters.push_back({c.name, v.kind == Reply::Text ? v.s : "1", 0});
  } else if (!found) throw Fail("There is no size called " + n.s + ".");
  else if (k.key("Delete")) {
    if (user != t.parameters.end()) t.parameters.erase(user); else t.constraints.erase(size);
  } else {
    std::string& worth = user != t.parameters.end() ? user->worth : size->worth;
    std::string& called = user != t.parameters.end() ? user->name : size->name;
    if (k.key("Edit")) {
      Reply v = co_await s.askText("Enter value or expression", worth);
      if (v.kind == Reply::Text) worth = v.s;
    } else {
      Reply v = co_await s.askText("Enter new name");
      if (v.kind != Reply::Text) co_return;
      Constraint c;
      name(s, c, v.s + "=1");
      const std::string was = called;
      called = c.name;
      // Where other sizes use it.
      auto swap = [&](std::string& w) {
        std::string o;
        for (std::size_t i = 0; i < w.size();) {
          std::size_t e = i;
          while (e < w.size() && (std::isalnum(static_cast<unsigned char>(w[e])) || w[e] == '_')) ++e;
          if (e == i) { o += w[i++]; continue; }
          o += sameName(w.substr(i, e - i), was) ? c.name : w.substr(i, e - i);
          i = e;
        }
        w = o;
      };
      for (auto& p : t.parameters) swap(p.worth);
      for (auto& p : t.constraints) swap(p.worth);
    }
  }
  if (auto why = setSizes(m, t); !why.empty()) throw Fail(why);
}
}  // namespace

void registerConstraints(Commands& c) {
  auto add = [&](const char* n, std::vector<std::string> a, const char* help, CommandFn f) { c.add({n, std::move(a), "Parametric", help, std::move(f)}); };
  add("GEOMCONSTRAINT", {"GCON"}, "Rules that objects keep: parallel, level, joined", cmdGeomconstraint);
  add("GCCOINCIDENT", {}, "Keep two points together", geometricly("Coincident"));
  add("GCCOLLINEAR", {}, "Keep two lines in line", geometricly("Collinear"));
  add("GCCONCENTRIC", {}, "Keep circles and arcs on one centre", geometricly("Concentric"));
  add("GCFIX", {}, "Keep a point or object where it is", geometricly("Fix"));
  add("GCPARALLEL", {}, "Keep two lines parallel", geometricly("Parallel"));
  add("GCPERPENDICULAR", {}, "Keep two lines square to each other", geometricly("Perpendicular"));
  add("GCHORIZONTAL", {}, "Keep a line level", geometricly("Horizontal"));
  add("GCVERTICAL", {}, "Keep a line upright", geometricly("Vertical"));
  add("GCTANGENT", {}, "Keep two curves touching", geometricly("Tangent"));
  add("GCSYMMETRIC", {}, "Keep two objects mirrored about a line", geometricly("Symmetric"));
  add("GCEQUAL", {}, "Keep lengths or radii the same", geometricly("Equal"));
  add("DIMCONSTRAINT", {"DCON"}, "A size that objects keep, with a name", cmdDimconstraint);
  add("DCLINEAR", {}, "Keep a distance across or up", sizedAs("Linear"));
  add("DCHORIZONTAL", {}, "Keep a distance across", sizedAs("HorizontalDistance"));
  add("DCVERTICAL", {}, "Keep a distance up", sizedAs("VerticalDistance"));
  add("DCALIGNED", {}, "Keep a distance", sizedAs("Aligned"));
  add("DCANGULAR", {}, "Keep an angle between two lines", sizedAs("Angle"));
  add("DCRADIUS", {}, "Keep a radius", sizedAs("Radius"));
  add("DCDIAMETER", {}, "Keep a diameter", sizedAs("Diameter"));
  add("AUTOCONSTRAIN", {}, "Keep what is level, square and joined that way", cmdAutoconstrain);
  add("DELCONSTRAINT", {"DELCON"}, "Free objects from their constraints", cmdDelconstraint);
  add("-PARAMETERS", {"-PAR"}, "Named sizes, asked on the command line", cmdParameters);
  c.add({"PARAMETERS", {"PAR", "PM"}, "Parametric", "The list of named sizes", [](Session& s) -> Task<> { s.ui({"parameters", "", {}}); co_return; }, false, false});
  c.add({"CONSTRAINTBAR", {"CBAR"}, "Parametric", "Show or hide the constraint signs", [](Session& s) -> Task<> { s.ui({"rules", "", {}}); co_return; }, false, false});
}

}  // namespace ak::draft
