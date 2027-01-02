#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/hatch.hpp>

#include <algorithm>

namespace ak::draft {

namespace {

using Strs = std::vector<std::string>;
using Ents = std::vector<Entity>;
using Ids = std::vector<Id>;

// Moving outlines under the cursor; big selections show a sample.
Ents ghosts(Session& s, const Ids& ids) {
  Ents g;
  std::size_t step = std::max<std::size_t>(1, ids.size() / 3000);
  for (std::size_t i = 0; i < ids.size(); i += step) if (auto* e = s.db.get(ids[i])) g.push_back(*e);
  return g;
}
Preview moving(Ents g, std::function<Xform(P2)> f, std::optional<P2> band = {}, bool keep = false) {
  return [g = std::move(g), f = std::move(f), band, keep](P2 c, Ents& out) {
    if (band) out.push_back(makeLine(*band, c));
    Xform m = f(c);
    for (auto& e : g) {
      Entity k = e;
      transform(k, m);
      out.push_back(k);
      (void)keep;
    }
  };
}
void applyTo(Session& s, const Ids& ids, const Xform& m) {
  for (Id i : ids) {
    Entity e = *s.db.get(i);
    transform(e, m);
    s.db.set(i, e);
  }
}
void copyWith(Session& s, const Ids& ids, const Xform& m) {
  // Copies of a group are a group of their own.
  std::map<std::string, std::string> groups;
  for (Id i : ids) if (auto& g = s.db.get(i)->group; !g.empty() && g != kOpenBlock) groups[g];
  if (!groups.empty()) {
    std::set<std::string> have;
    for (Id i : s.db.order()) have.insert(s.db.get(i)->group);
    int n = 1;
    for (auto& [was, now] : groups) { while (have.count("*A" + std::to_string(n))) ++n; now = "*A" + std::to_string(n++); }
  }
  for (Id i : ids) {
    Entity e = *s.db.get(i);
    transform(e, m);
    if (auto g = groups.find(e.group); g != groups.end()) e.group = g->second;
    s.db.copies.push_back({i, s.add(e, false)});
  }
}

Task<> cmdErase(Session& s) {
  auto ids = co_await s.select();
  if (!ids.empty()) s.erased.clear();
  for (Id i : ids) s.erased.push_back(*s.db.get(i)), s.db.erase(i);
}
Task<> cmdOops(Session& s) {
  if (s.erased.empty()) s.print("Nothing has been erased.");
  for (auto& e : s.erased) s.add(e, false);
  s.erased.clear();
  co_return;
}

Task<> cmdMove(Session& s) {
  auto ids = co_await s.select();
  if (ids.empty()) co_return;
  Reply r = co_await s.askPoint("Specify base point", {"Displacement"}, {}, {}, "Displacement");
  if (r.key("Displacement") || r.kind == Reply::Enter) {
    Reply d = co_await s.askPoint("Specify displacement", {}, P2{0, 0});
    if (d.kind == Reply::Point) applyTo(s, ids, Xform::move(d.p));
    co_return;
  }
  P2 a = r.p;
  r = co_await s.askPoint("Specify second point or <use first point as displacement>", {}, a, moving(ghosts(s, ids), [a](P2 c) { return Xform::move(c - a); }, a));
  if (r.kind == Reply::Point) applyTo(s, ids, Xform::move(r.p - a));
  else if (r.kind == Reply::Enter) applyTo(s, ids, Xform::move(a));
}

Task<> cmdCopy(Session& s) {
  auto ids = co_await s.select();
  if (ids.empty()) co_return;
  Reply r = co_await s.askPoint("Specify base point", {"Displacement"}, {}, {}, "Displacement");
  if (r.key("Displacement") || r.kind == Reply::Enter) {
    Reply d = co_await s.askPoint("Specify displacement", {}, P2{0, 0});
    if (d.kind == Reply::Point) copyWith(s, ids, Xform::move(d.p));
    co_return;
  }
  P2 a = r.p;
  std::vector<std::size_t> marks;
  bool first = true;
  Ents g = ghosts(s, ids);
  for (;;) {
    Strs keys = first ? Strs{"Array"} : Strs{"Array", "Exit", "Undo"};
    r = co_await s.askPoint(first ? "Specify second point or <use first point as displacement>" : "Specify second point", keys, a,
                            moving(g, [a](P2 c) { return Xform::move(c - a); }, a), first ? "" : "Exit");
    if (r.kind == Reply::Enter || r.key("Exit")) {
      if (first) copyWith(s, ids, Xform::move(a));
      co_return;
    }
    if (r.key("Undo")) {
      if (marks.empty()) continue;
      while (s.created.size() > marks.back()) s.db.erase(s.created.back()), s.created.pop_back();
      marks.pop_back();
      first = marks.empty();
      continue;
    }
    if (r.key("Array")) {
      Reply n = co_await s.askNumber("Enter number of items to array");
      if (n.kind != Reply::Number || n.n < 2 || n.n > 32767) { s.print("Requires an integer between 2 and 32767."); continue; }
      int k = int(n.n);
      Reply p = co_await s.askPoint("Specify second point", {"Fit"}, a, moving(g, [a](P2 c) { return Xform::move(c - a); }, a));
      bool fit = p.key("Fit");
      if (fit) p = co_await s.askPoint("Specify second point", {}, a);
      if (p.kind != Reply::Point) continue;
      P2 d = fit ? (p.p - a) / (k - 1) : p.p - a;
      marks.push_back(s.created.size());
      for (int i = 1; i < k; ++i) copyWith(s, ids, Xform::move(d * i));
      first = false;
      continue;
    }
    if (r.kind == Reply::Point) {
      marks.push_back(s.created.size());
      copyWith(s, ids, Xform::move(r.p - a));
      first = false;
    }
  }
}

Task<> cmdMirror(Session& s) {
  auto ids = co_await s.select();
  if (ids.empty()) co_return;
  Reply r = co_await s.askPoint("Specify first point of mirror line");
  if (r.kind != Reply::Point) co_return;
  P2 a = r.p;
  r = co_await s.askPoint("Specify second point of mirror line", {}, a,
                          moving(ghosts(s, ids), [a](P2 c) { return dist(a, c) > 1e-12 ? Xform::mirror(a, c) : Xform{}; }, a));
  if (r.kind != Reply::Point || dist(a, r.p) < 1e-12) co_return;
  Xform m = Xform::mirror(a, r.p);
  Reply k = co_await s.askKey("Erase source objects?", {"Yes", "No"}, "No");
  if (k.key("Yes")) applyTo(s, ids, m);
  else copyWith(s, ids, m);
}

Task<> cmdRotate(Session& s) {
  auto ids = co_await s.select();
  if (ids.empty()) co_return;
  s.print("Current positive angle in UCS:  ANGDIR=counterclockwise  ANGBASE=0");
  Reply r = co_await s.askPoint("Specify base point");
  if (r.kind != Reply::Point) co_return;
  P2 o = r.p;
  bool copy = false;
  double ref = 0, last = s.remembered("rotate", 0);
  Ents g = ghosts(s, ids);
  for (;;) {
    r = co_await s.askAngle("Specify rotation angle", {"Copy", "Reference"}, o, s.ang(last), moving(g, [o](P2 c) { return Xform::rotate(o, (c - o).angle()); }, o));
    if (r.key("Copy")) {
      copy = true;
      s.print("Rotating a copy of the selected objects.");
      continue;
    }
    if (r.key("Reference")) {
      Reply a = co_await s.askAngle("Specify the reference angle", {}, {}, "0");
      if (a.kind == Reply::Number) ref = a.n;
      r = co_await s.askAngle("Specify the new angle", {"Points"}, o, "0", moving(g, [o, ref](P2 c) { return Xform::rotate(o, (c - o).angle() - ref); }, o));
      if (r.key("Points")) {
        Reply p = co_await s.askPoint("Specify first point");
        if (p.kind != Reply::Point) co_return;
        P2 q = p.p;
        r = co_await s.askAngle("Specify second point", {}, q);
      }
      if (r.kind == Reply::Enter) r.kind = Reply::Number, r.n = 0;
    }
    double w = r.kind == Reply::Number ? r.n - ref : last;
    if (r.kind != Reply::Number && r.kind != Reply::Enter) co_return;
    s.num["rotate"] = w;
    if (copy) copyWith(s, ids, Xform::rotate(o, w));
    else applyTo(s, ids, Xform::rotate(o, w));
    co_return;
  }
}

Task<> cmdScale(Session& s) {
  auto ids = co_await s.select();
  if (ids.empty()) co_return;
  Reply r = co_await s.askPoint("Specify base point");
  if (r.kind != Reply::Point) co_return;
  P2 o = r.p;
  bool copy = false;
  Ents g = ghosts(s, ids);
  for (;;) {
    double last = s.remembered("scale", 1);
    r = co_await s.askDistance("Specify scale factor", {"Copy", "Reference"}, o, "", moving(g, [o](P2 c) { double f = dist(o, c); return f > 1e-9 ? Xform::scale(o, f, f) : Xform{}; }, o));
    if (r.key("Copy")) {
      copy = true;
      s.print("Scaling a copy of the selected objects.");
      continue;
    }
    double f = r.kind == Reply::Number ? r.n : last;
    if (r.key("Reference")) {
      Reply a = co_await s.askDistance("Specify reference length", {}, {}, "1");
      double L = a.kind == Reply::Number ? a.n : 1;
      if (L <= 0) { s.print("Value must be positive and nonzero."); continue; }
      Reply b = co_await s.askDistance("Specify new length", {"Points"}, o, "1", moving(g, [o, L](P2 c) { double k = dist(o, c) / L; return k > 1e-9 ? Xform::scale(o, k, k) : Xform{}; }, o));
      if (b.key("Points")) b = co_await s.askDistance("Specify first point");
      f = (b.kind == Reply::Number ? b.n : 1) / L;
    } else if (r.kind != Reply::Number) co_return;
    if (f <= 0) { s.print("Value must be positive and nonzero."); continue; }
    s.num["scale"] = f;
    if (copy) copyWith(s, ids, Xform::scale(o, f, f));
    else applyTo(s, ids, Xform::scale(o, f, f));
    co_return;
  }
}

Task<> cmdStretch(Session& s) {
  s.print("Select objects to stretch by crossing-window or crossing-polygon...");
  // A crossing window made beforehand says which ends move.
  if (s.selection.empty()) s.crossings.clear();
  auto ids = co_await s.select("Select objects");
  if (ids.empty()) co_return;
  auto win = s.crossings;
  // Objects picked one by one move as a whole.
  auto whole = [win](const Entity& e) {
    if (win.empty()) return true;
    for (auto& w : win) if (crossed(e, w)) return false;
    return true;
  };
  auto shift = [win, whole](Entity e, P2 d) {
    if (whole(e)) transform(e, Xform::move(d));
    else if (!stretch(e, win, d)) {}
    return e;
  };
  Reply r = co_await s.askPoint("Specify base point", {"Displacement"}, {}, {}, "Displacement");
  P2 d{};
  if (r.kind == Reply::Point) {
    P2 a = r.p;
    Ents g = ghosts(s, ids);
    r = co_await s.askPoint("Specify second point or <use first point as displacement>", {}, a, [g, a, shift](P2 c, Ents& out) {
      out.push_back(makeLine(a, c));
      for (auto& e : g) out.push_back(shift(e, c - a));
    });
    d = r.kind == Reply::Point ? r.p - a : a;
    if (r.kind != Reply::Point && r.kind != Reply::Enter) co_return;
  } else {
    r = co_await s.askPoint("Specify displacement", {}, P2{0, 0});
    if (r.kind != Reply::Point) co_return;
    d = r.p;
  }
  for (Id i : ids) s.db.set(i, shift(*s.db.get(i), d));
}

Task<> cmdOffset(Session& s) {
  double d = s.remembered("offset", -1);
  bool erase = false, current = false;
  s.print(std::string("Current settings: Erase source=") + (erase ? "Yes" : "No") + "  Layer=Source  OFFSETGAPTYPE=0");
  Reply r;
  for (;;) {
    r = co_await s.askDistance("Specify offset distance", {"Through", "Erase", "Layer"}, {}, d < 0 ? "Through" : s.len(d));
    if (r.key("Erase")) {
      std::string was = erase ? "Yes" : "No";
      Reply k = co_await s.askKey("Erase source object after offsetting?", {"Yes", "No"}, was);
      erase = k.key("Yes");
      continue;
    }
    if (r.key("Layer")) {
      Reply k = co_await s.askKey("Enter layer option for offset objects", {"Current", "Source"}, "Source");
      current = k.key("Current");
      continue;
    }
    if (r.key("Through")) d = -1;
    else if (r.kind == Reply::Number) {
      if (r.n <= 0) { s.print("Value must be positive and nonzero."); continue; }
      d = r.n;
    }
    break;
  }
  s.num["offset"] = d;
  std::vector<std::pair<Ids, std::optional<std::pair<Id, Entity>>>> undo;
  auto back = [&] {
    if (undo.empty()) { s.print("Nothing to undo."); return; }
    for (Id i : undo.back().first) s.db.erase(i), std::erase(s.created, i);
    if (undo.back().second) s.add(undo.back().second->second, false);
    undo.pop_back();
  };
  for (;;) {
    r = co_await s.askEntity("Select object to offset", {"Exit", "Undo"}, false, "Exit");
    if (r.kind == Reply::Enter || r.key("Exit")) co_return;
    if (r.key("Undo")) { back(); continue; }
    if (!r.id) continue;
    Id src = r.id;
    Entity e = *s.db.get(src);
    if (!e.isCurve()) { s.print("Cannot offset that object."); continue; }
    s.selection = {src};
    bool multiple = false;
    Ents from;                                              // in Multiple each one starts from the one before
    for (;;) {
      Preview pv = [e, d](P2 c, Ents& out) { for (auto& o : offset(e, d > 0 ? d : distanceTo(e, c), c)) out.push_back(o); };
      Strs keys{"Exit", "Multiple", "Undo"};
      if (multiple) keys = {"Exit", "Undo"};
      std::string ask = d > 0 ? "Specify point on side to offset" : "Specify through point", dflt = multiple ? "next object" : "Exit";
      Reply p = co_await s.askPoint(ask, keys, {}, pv, dflt);
      if (p.key("Multiple")) { multiple = true; continue; }
      if (p.key("Undo")) {
        back();
        if (!from.empty()) e = from.back(), from.pop_back();
        if (s.db.get(src)) continue;
        s.selection.clear();                                // it was made by the step that went
        break;
      }
      if (p.kind != Reply::Point) {
        s.selection.clear();
        if (p.key("Exit") || (p.kind == Reply::Enter && !multiple)) co_return;
        break;
      }
      auto o = offset(e, d > 0 ? d : distanceTo(e, p.p), p.p);
      if (o.empty()) s.print("The offset would leave nothing.");
      Ids made;
      for (auto& k : o) {
        k.props = current ? s.tables().current : e.props;
        made.push_back(s.add(k, false));
      }
      undo.push_back({made, {}});
      if (multiple && !o.empty()) { from.push_back(e); e = o[0]; continue; }
      if (erase && !o.empty()) undo.back().second = {src, *s.db.get(src)}, s.db.erase(src);
      break;
    }
    s.selection.clear();
  }
}

// ---- TRIM and EXTEND -----------------------------------------------------------------------------------
Task<> trimExtend(Session& s, bool trim) {
  bool edge = s.remembered("edgemode", 0) != 0;
  const std::string verb = trim ? "trim" : "extend";
  s.print(std::string("Current settings: Projection=UCS, Edge=") + (edge ? "Extend" : "None"));
  s.print(trim ? "Select cutting edges ..." : "Select boundary edges ...");
  auto edges = co_await s.select("Select objects or <select all>");
  const bool all = edges.empty();
  struct Step { Ids made; std::vector<Entity> gone; Id changed = 0; std::optional<Entity> before; };
  std::vector<Step> steps;

  // Curves that can cut near a place: drawn contents of blocks count too.
  auto cutters = [&](Id self, const Entity& e, std::vector<Entity>& store, bool cutting) {
    Box2 b = cutting ? s.db.box(self) : Box2{{-1e300, -1e300}, {1e300, 1e300}};
    if (edge || e.type == EType::XLine || e.type == EType::Ray) b = {{-1e300, -1e300}, {1e300, 1e300}};
    auto near = all ? s.db.inBox(b) : edges;
    for (Id i : near) {
      const Entity* q = s.db.get(i);
      if (!q) continue;
      if (q->type == EType::Insert) { for (auto& k : expand(*q, s.tables())) if (k.isCurve()) store.push_back(k); }
      else if (q->isCurve()) {
        // A closed or bent object may cut itself only at real crossings, which end points would fake.
        if (i != self) store.push_back(*q);
      } else if (q->type == EType::Hatch) {
        for (auto& l : q->loops) { Entity k; k.type = EType::Polyline; k.v = l; k.closed = true; store.push_back(k); }
      }
    }
  };
  auto act = [&](Id id, P2 at, bool doTrim, Step& st) -> bool {
    const Entity* e = s.db.get(id);
    if (!e || !e->isCurve() || !s.db.editable(id)) return false;
    std::vector<Entity> store;
    cutters(id, *e, store, doTrim);
    std::vector<const Entity*> c;
    for (auto& k : store) c.push_back(&k);
    Entity src = *e;
    if (doTrim) {
      auto r = trimAt(src, at, c, edge);
      if (!r) return false;
      if (r->empty()) return false;
      st.gone.push_back(src);
      s.db.set(id, (*r)[0]);
      st.changed = id;
      st.before = src;
      for (std::size_t i = 1; i < r->size(); ++i) st.made.push_back(s.add((*r)[i], false));
      return true;
    }
    auto r = extendTo(src, at, c, edge);
    if (!r) return false;
    st.changed = id;
    st.before = src;
    s.db.set(id, *r);
    return true;
  };

  auto trimAll = [&](const std::vector<P2>& path) {
    // Every object the path crosses, at the place it is crossed.
    Entity f = makePolyline(path, false);
    Ids ids;
    for (Id i : s.db.order()) if (s.db.visible(i) && fenced(*s.db.get(i), path)) ids.push_back(i);
    int n = 0;
    for (Id i : ids) {
      auto h = intersect(*s.db.get(i), f);
      std::vector<P2> at;
      for (auto& k : h) at.push_back(k.p);
      for (P2 p : at) {
        Id hit = 0;
        for (Id q : ids) if (s.db.get(q) && distanceTo(*s.db.get(q), p) < 1e-6 && q == i) hit = q;
        if (!hit) for (Id q : s.created) if (s.db.get(q) && distanceTo(*s.db.get(q), p) < 1e-6) hit = q;
        if (!hit) continue;
        Step st;
        if (act(hit, p, trim, st)) steps.push_back(st), ++n;
      }
    }
    if (!n) s.print(trim ? "Object does not intersect an edge." : "No edge in that direction.");
  };

  Preview hover = [&](P2 c, Ents& out) {
    // Shows the piece about to go, or the length about to be added.
    Id id = s.pickAt(c, s.pickRadius);
    const Entity* e = id ? s.db.get(id) : nullptr;
    if (!e || !e->isCurve()) return;
    std::vector<Entity> store;
    cutters(id, *e, store, trim);
    std::vector<const Entity*> cs;
    for (auto& k : store) cs.push_back(&k);
    if (trim) {
      if (auto r = trimAt(*e, c, cs, edge)) for (auto& k : *r) out.push_back(k);
    } else if (auto r = extendTo(*e, c, cs, edge)) out.push_back(*r);
  };

  for (;;) {
    Reply r = co_await s.askEntity(trim ? "Select object to trim or shift-select to extend" : "Select object to extend or shift-select to trim",
                                   {"Fence", "Crossing", "Project", "Edge", "eRase", "Undo"}, true, "", hover);
    if (r.kind == Reply::Enter) co_return;
    if (r.key("Undo")) {
      if (steps.empty()) { s.print("Command has been completely undone."); continue; }
      auto& st = steps.back();
      for (Id i : st.made) s.db.erase(i), std::erase(s.created, i);
      if (st.changed && st.before) s.db.set(st.changed, *st.before);
      steps.pop_back();
      continue;
    }
    if (r.key("Edge")) {
      Reply k = co_await s.askKey("Enter an implied edge extension mode", {"Extend", "No extend"}, edge ? "Extend" : "No extend");
      edge = k.key("Extend");
      s.num["edgemode"] = edge;
      continue;
    }
    if (r.key("Project")) { s.print("2D drawings always use the drawing plane."); continue; }
    if (r.key("eRase")) {
      const auto found2 = co_await s.select("Select objects to erase or <exit>", false);   // apart from the loop: GCC drops it otherwise
      for (Id i : found2) s.db.erase(i);
      continue;
    }
    if (r.key("Fence")) {
      Reply a = co_await s.askPoint("Specify first fence point");
      std::vector<P2> path;
      while (a.kind == Reply::Point) {
        path.push_back(a.p);
        a = co_await s.askPoint("Specify next fence point", {"Undo"}, path.back());
        if (a.key("Undo") && path.size() > 1) path.pop_back(), a.kind = Reply::Point, a.p = path.back(), path.pop_back();
      }
      if (path.size() > 1) trimAll(path);
      continue;
    }
    if (r.key("Crossing")) {
      Reply a = co_await s.askPoint("Specify first corner");
      if (a.kind != Reply::Point) continue;
      P2 o = a.p;
      Reply b = co_await s.askPoint("Specify opposite corner", {}, o, [o](P2 c, Ents& out) { out.push_back(makePolyline({o, {c.x, o.y}, c, {o.x, c.y}}, true)); }, "", Session::Corner);
      if (b.kind != Reply::Point) continue;
      trimAll({o, {b.p.x, o.y}, b.p, {o.x, b.p.y}, o});
      continue;
    }
    if (r.kind == Reply::Window) {
      auto q = r.poly;
      if (!q.empty()) q.push_back(q.front());
      trimAll(q);
      continue;
    }
    if (r.kind == Reply::Pick) {
      if (!r.id) continue;
      if (!s.db.editable(r.id)) { s.print("The object is on a locked layer."); continue; }
      Step st;
      bool doTrim = trim != r.shift;
      if (act(r.id, r.p, doTrim, st)) steps.push_back(st);
      else if (!s.db.get(r.id)->isCurve()) s.print("Cannot " + verb + " this object.");
      else s.print(doTrim ? "Object does not intersect an edge." : "No edge in that direction.");
    }
  }
}
Task<> cmdTrim(Session& s) { co_await trimExtend(s, true); }
Task<> cmdExtend(Session& s) { co_await trimExtend(s, false); }

// ---- FILLET and CHAMFER -------------------------------------------------------------------------------------
// Which corner of one polyline two picks mean: the vertex shared by the picked segments, or -1.
int sharedCorner(const Entity& e, P2 p1, P2 p2) {
  int n = int(e.v.size()), m = n - (e.closed ? 0 : 1);
  int i = std::clamp(int(std::floor(closest(e, p1))), 0, m - 1), j = std::clamp(int(std::floor(closest(e, p2))), 0, m - 1);
  if (j == (i + 1) % n && (e.closed || j == i + 1)) return j;
  if (i == (j + 1) % n && (e.closed || i == j + 1)) return i;
  return -1;
}
// Round or cut one corner of a polyline.
std::optional<Entity> polyCorner(const Entity& e, int k, bool round, double a, double b) {
  int n = int(e.v.size());
  Entity three = makePolyline({e.v[(k + n - 1) % n].p, e.v[k].p, e.v[(k + 1) % n].p}, false);
  if (e.v[(k + n - 1) % n].bulge != 0 || e.v[k].bulge != 0) return std::nullopt;
  int ok = 0;
  Entity c = round ? filletPolyline(three, a, &ok) : chamferPolyline(three, a, b, &ok);
  if (!ok) return std::nullopt;
  Entity r = e;
  Vertex v1 = c.v[1], v2 = e.v[k];
  v2.p = c.v[2].p;
  v1.w0 = v1.w1 = e.v[k].w0;
  r.v[k] = v1;
  r.v.insert(r.v.begin() + k + 1, v2);
  return r;
}

Task<> corner(Session& s, bool round) {
  double rad = s.remembered("filletrad", 0), d1 = s.remembered("chamfera", 0), d2 = s.remembered("chamferb", 0);
  bool trim = s.remembered("trimmode", 1) != 0, multiple = false;
  double angLen = s.remembered("chamferc", 0), angAng = s.remembered("chamferd", 0);
  bool byAngle = s.remembered("chamfermethod", 0) != 0;
  auto say = [&] {
    if (round) s.print(std::string("Current settings: Mode = ") + (trim ? "TRIM" : "NOTRIM") + ", Radius = " + s.len(rad));
    else if (byAngle) s.print(std::string(trim ? "(TRIM" : "(NOTRIM") + " mode) Current chamfer Length = " + s.len(angLen) + ", Angle = " + s.ang(angAng));
    else s.print(std::string(trim ? "(TRIM" : "(NOTRIM") + " mode) Current chamfer Dist1 = " + s.len(d1) + ", Dist2 = " + s.len(d2));
  };
  say();
  std::vector<std::function<void()>> undo;
  for (;;) {
    Strs keys = round ? Strs{"Undo", "Polyline", "Radius", "Trim", "Multiple"} : Strs{"Undo", "Polyline", "Distance", "Angle", "Trim", "Multiple"};
    Reply r = co_await s.askEntity(round ? "Select first object" : "Select first line", keys);
    if (r.kind == Reply::Enter) co_return;
    if (r.key("Undo")) { if (!undo.empty()) undo.back()(), undo.pop_back(); else s.print("Command has been completely undone."); continue; }
    if (r.key("Multiple")) { multiple = true; continue; }
    if (r.key("Trim")) {
      Reply k = co_await s.askKey("Enter Trim mode option", {"Trim", "No trim"}, trim ? "Trim" : "No trim");
      trim = k.key("Trim");
      s.num["trimmode"] = trim;
      continue;
    }
    if (r.key("Radius")) {
      Reply k = co_await s.askDistance("Specify fillet radius", {}, {}, s.len(rad));
      if (k.kind == Reply::Number && k.n >= 0) rad = k.n;
      s.num["filletrad"] = rad;
      continue;
    }
    if (r.key("Distance")) {
      Reply k = co_await s.askDistance("Specify first chamfer distance", {}, {}, s.len(d1));
      if (k.kind == Reply::Number && k.n >= 0) d1 = k.n;
      k = co_await s.askDistance("Specify second chamfer distance", {}, {}, s.len(d1));
      d2 = k.kind == Reply::Number && k.n >= 0 ? k.n : d1;
      byAngle = false;
      s.num["chamfera"] = d1;
      s.num["chamferb"] = d2;
      s.num["chamfermethod"] = 0;
      continue;
    }
    if (r.key("Angle")) {
      Reply k = co_await s.askDistance("Specify chamfer length on the first line", {}, {}, s.len(angLen));
      if (k.kind == Reply::Number && k.n >= 0) angLen = k.n;
      k = co_await s.askAngle("Specify chamfer angle from the first line", {}, {}, s.ang(angAng));
      if (k.kind == Reply::Number) angAng = k.n;
      byAngle = true;
      s.num["chamferc"] = angLen;
      s.num["chamferd"] = angAng;
      s.num["chamfermethod"] = 1;
      continue;
    }
    if (r.key("Polyline")) {
      Reply k = co_await s.askEntity("Select 2D polyline");
      if (!k.id) continue;
      Entity e = *s.db.get(k.id);
      if (e.type != EType::Polyline) { s.print("Object selected is not a 2D polyline."); continue; }
      int ok = 0, no = 0;
      Entity n = round ? filletPolyline(e, rad, &ok, &no) : chamferPolyline(e, d1, d2, &ok);
      s.db.set(k.id, n);
      s.print(std::to_string(ok) + (ok == 1 ? " line was " : " lines were ") + (round ? "filleted" : "chamfered"));
      if (no) s.print(std::to_string(no) + " were too short");
      Id id = k.id;
      undo.push_back([&s, id, e] { s.db.set(id, e); });
      if (!multiple) co_return;
      continue;
    }
    if (r.kind != Reply::Pick || !r.id) continue;
    const Entity first = *s.db.get(r.id);
    Id ia = r.id;
    P2 pa = r.p;
    if (!first.isCurve() || first.type == EType::Ellipse || first.type == EType::Spline) { s.print("Requires a line, arc, circle or polyline."); continue; }
    s.selection = {ia};
    Preview hover = [&, first, ia, pa](P2 c, Ents& out) {
      Id ib = s.pickAt(c, s.pickRadius);
      const Entity* q = ib ? s.db.get(ib) : nullptr;
      if (!q || ib == ia || !q->isCurve()) return;
      auto f = round ? fillet(first, pa, *q, c, rad, false) : chamfer(first, pa, *q, c, d1, d2, false);
      if (f && f->arc) out.push_back(*f->arc);
    };
    Reply q = co_await s.askEntity(round ? "Select second object or shift-select to apply corner" : "Select second line or shift-select to apply corner", {}, false, "", hover);
    s.selection.clear();
    if (q.kind != Reply::Pick || !q.id) { if (q.kind == Reply::Enter) co_return; continue; }
    Id ib = q.id;
    double R = q.shift ? 0 : rad, D1 = q.shift ? 0 : d1, D2 = q.shift ? 0 : d2;
    if (byAngle && !round && !q.shift) D1 = angLen, D2 = 0;
    const Entity second = *s.db.get(ib);
    if (ia == ib) {
      int k = first.type == EType::Polyline ? sharedCorner(first, pa, q.p) : -1;
      std::optional<Entity> n = k >= 0 ? polyCorner(first, k, round, round ? R : D1, D2) : std::nullopt;
      if (!n) { s.print("Those segments do not share a corner that fits."); continue; }
      s.db.set(ia, *n);
      undo.push_back([&s, ia, first] { s.db.set(ia, first); });
      if (!multiple) co_return;
      continue;
    }
    // A polyline takes part with the segment picked, when that is an end segment.
    if (byAngle && !round && !q.shift && first.type == EType::Line && second.type == EType::Line) {
      // Second distance from the triangle at the corner.
      auto x = intersect(first, second, true, true);
      if (!x.empty()) {
        P2 o = x[0].p, u = (pa - o).unit(), w = (q.p - o).unit();
        double g = std::acos(std::clamp(u.dot(w), -1.0, 1.0)), rest = kPi - g - angAng;
        if (rest > 1e-9) D2 = angLen * std::sin(angAng) / std::sin(rest);
      }
    }
    auto f = round ? fillet(first, pa, second, q.p, R, trim) : chamfer(first, pa, second, q.p, D1, D2, trim);
    if (!f) { s.print(round ? "Radius does not fit these objects." : "Lines are parallel or the distances do not fit."); continue; }
    if (first.type == EType::Polyline || second.type == EType::Polyline) {
      // Join everything into one polyline, as the usual result is.
      auto endPart = [](const Entity& e, P2 p, Ents& rest, Entity& leg) {
        if (e.type != EType::Polyline) { leg = e; return true; }
        if (e.closed) return false;
        auto parts = explode(e);
        int k = std::clamp(int(std::floor(closest(e, p))), 0, int(parts.size()) - 1);
        if (k != 0 && k != int(parts.size()) - 1) return false;
        leg = parts[k];
        parts.erase(parts.begin() + k);
        rest = parts;
        return true;
      };
      Ents ra, rb;
      Entity la, lb;
      if (!endPart(first, pa, ra, la) || !endPart(second, q.p, rb, lb)) { s.print("Pick the last segment of an open polyline."); continue; }
      f = round ? fillet(la, pa, lb, q.p, R, true) : chamfer(la, pa, lb, q.p, D1, D2, true);
      if (!f) { s.print("The corner does not fit these objects."); continue; }
      Ents allParts = ra;
      allParts.push_back(f->first);
      if (f->arc) allParts.push_back(*f->arc);
      allParts.push_back(f->second);
      allParts.insert(allParts.end(), rb.begin(), rb.end());
      auto j = join(allParts, 1e-6 * (1 + length(la)));
      if (j.size() != 1) { s.print("The corner does not fit these objects."); continue; }
      j[0].props = first.props;
      s.db.set(ia, j[0]);
      s.db.erase(ib);
      undo.push_back([&s, ia, first, second] { s.db.set(ia, first); s.add(second, false); });
    } else {
      s.db.set(ia, f->first);
      s.db.set(ib, f->second);
      Id made = 0;
      if (f->arc) {
        Entity a = *f->arc;
        a.props = first.props.layer == second.props.layer ? first.props : s.tables().current;
        made = s.add(a, false);
      }
      undo.push_back([&s, ia, ib, made, first, second] {
        s.db.set(ia, first);
        s.db.set(ib, second);
        if (made) s.db.erase(made), std::erase(s.created, made);
      });
    }
    if (!multiple) co_return;
  }
}
Task<> cmdFillet(Session& s) { co_await corner(s, true); }
Task<> cmdChamfer(Session& s) { co_await corner(s, false); }

// ---- BREAK, JOIN, EXPLODE, LENGTHEN -----------------------------------------------------------------------------
void breakBetween(Session& s, Id id, P2 a, P2 b) {
  Entity e = *s.db.get(id);
  Range r = range(e);
  double t0 = closest(e, a), t1 = closest(e, b);
  bool same = dist(pointAt(e, t0), pointAt(e, t1)) < 1e-9;
  if (isClosed(e)) {
    if (same) throw Fail("Arc cannot be full 360 degrees.");
    // Anticlockwise from the first point to the second goes.
    s.db.set(id, subcurve(e, t1, t0));
    return;
  }
  if (t0 > t1) std::swap(t0, t1);
  Ents keep;
  if (t0 > r.lo + 1e-12 && (r.lo < -1e200 || dist(pointAt(e, r.lo), pointAt(e, t0)) > 1e-9)) keep.push_back(subcurve(e, r.lo, t0));
  if (t1 < r.hi - 1e-12 && (r.hi > 1e200 || dist(pointAt(e, r.hi), pointAt(e, t1)) > 1e-9)) keep.push_back(subcurve(e, t1, r.hi));
  if (keep.empty()) { s.db.erase(id); return; }
  s.db.set(id, keep[0]);
  if (keep.size() > 1) s.add(keep[1], false);
}
Task<> cmdBreak(Session& s) {
  Reply r = co_await s.askEntity("Select object");
  if (!r.id) co_return;
  Id id = r.id;
  if (!s.db.get(id)->isCurve()) throw Fail("Cannot break that object.");
  P2 a = r.p;
  s.lastPoint = a;                                          // "@" means the same place again
  Reply p = co_await s.askPoint("Specify second break point", {"First point"}, {});
  if (p.key("First point")) {
    p = co_await s.askPoint("Specify first break point");
    if (p.kind != Reply::Point) co_return;
    a = p.p;
    p = co_await s.askPoint("Specify second break point");
  }
  if (p.kind != Reply::Point) co_return;
  breakBetween(s, id, a, p.p);
}
Task<> cmdBreakAtPoint(Session& s) {
  Reply r = co_await s.askEntity("Select object");
  if (!r.id) co_return;
  Id id = r.id;
  if (!s.db.get(id)->isCurve()) throw Fail("Cannot break that object.");
  Reply p = co_await s.askPoint("Specify break point");
  if (p.kind == Reply::Point) breakBetween(s, id, p.p, p.p);
}

Task<> cmdJoin(Session& s) {
  auto ids = co_await s.select("Select source object or multiple objects to join at once");
  if (ids.size() == 1) {
    const Entity e = *s.db.get(ids[0]);
    if (e.type == EType::Arc || e.type == EType::Ellipse) {
      Reply k = co_await s.askKey("Select arcs to join to source", {"cLose", "Select"}, "Select");
      if (k.key("cLose")) {
        Entity c = e;
        if (e.type == EType::Arc) c = makeCircle(e.p(), e.radius);
        else c.a0 = 0, c.a1 = 2 * kPi, c.closed = true;
        c.props = e.props;
        s.db.set(ids[0], c);
        co_return;
      }
    }
    const auto found3 = co_await s.select("Select objects to join to source", false);   // apart from the loop: GCC drops it otherwise
    for (Id i : found3) if (i != ids[0]) ids.push_back(i);
  }
  Ents in;
  Ids src;
  for (Id i : ids) if (s.db.get(i)->isCurve()) in.push_back(*s.db.get(i)), src.push_back(i);
  Box2 b;
  for (auto& e : in) if (e.type != EType::XLine && e.type != EType::Ray) b.add(bounds(e));
  std::vector<int> used;
  auto out = join(in, std::max(1e-6, b.valid() ? dist(b.lo, b.hi) * 1e-7 : 0), &used);
  std::map<int, int> count;
  for (int u : used) if (u >= 0) ++count[u];
  int joined = 0;
  std::set<int> done;
  for (std::size_t i = 0; i < src.size(); ++i) {
    int u = used[i];
    if (u < 0 || count[u] < 2) continue;
    ++joined;
    if (done.insert(u).second) s.db.set(src[i], out[u]);
    else s.db.erase(src[i]);
  }
  if (!joined) s.print("0 objects joined, " + std::to_string(ids.size()) + " objects discarded from the operation");
  else s.print(std::to_string(joined) + " objects joined into " + std::to_string(done.size()) + (done.size() == 1 ? " object" : " objects"));
}

}  // namespace
std::vector<Entity> brokenUp(const Session& s, const Entity& e) {
  Ents parts;
  if (e.type == EType::Polyline) parts = explode(e);
  else if (e.type == EType::Insert) {
    auto* b = s.tables().block(e.block);
    if (b) {
      Xform m = Xform::move(e.p()) * Xform::rotate({}, e.rotation) * Xform::scale({}, e.sx, e.sy) * Xform::move(-b->base);
      // One level: blocks inside stay blocks. Attribute values go, their definitions come back.
      for (auto q : b->entities) transform(q, m), parts.push_back(q);
    }
  } else if (e.type == EType::Dimension || e.type == EType::Leader) parts = expand(e, s.tables());
  else if (e.type == EType::Hatch) return {};
  else if (e.type == EType::MText) {
    // One text per line.
    std::string line;
    int n = 0;
    double top = 0;
    Box2 b = bounds(e);
    (void)b;
    std::string t = e.text + "\n";
    int rows = int(std::count(t.begin(), t.end(), '\n'));
    int col = (e.attach - 1) % 3, row = (e.attach - 1) / 3;
    double lh = e.height * 5 / 3, H = e.height + (rows - 1) * lh;
    top = row == 0 ? 0 : row == 1 ? H / 2 : H;
    for (char c : t) {
      if (c != '\n') { line += c; continue; }
      Entity x = makeText({}, line, e.height, e.rotation);
      double w = 0;
      for (unsigned char q : line) if ((q & 0xC0) != 0x80) w += 0.62 * e.height;
      P2 u = polar({}, e.rotation, 1), nrm = u.perp();
      x.v[0].p = e.p() + u * (-w * col / 2) + nrm * (top - e.height - n * lh);
      x.style = e.style;
      x.props = e.props;
      if (!line.empty()) parts.push_back(x);
      line.clear();
      ++n;
    }
  }
  return parts;
}
namespace {
Task<> cmdExplode(Session& s) {
  auto ids = co_await s.select();
  int no = 0;
  for (Id i : ids) {
    const Ents parts = brokenUp(s, *s.db.get(i));
    if (parts.empty()) { ++no; continue; }
    s.db.erase(i);
    for (auto p : parts) {
      if (TextStyleDef f; ownFont(p.style, f)) {
        Tables t = s.tables();
        f.name = f.font.substr(0, f.font.rfind('.'));
        if (auto* have = t.textStyleDef(f.name); have && (have->font != f.font || have->oblique != f.oblique)) f.name += " letters";
        if (!t.textStyleDef(f.name)) t.textStyles.push_back(f), s.db.setTables(t);
        p.style = f.name;
      }
      s.add(p, false);
    }
  }
  if (no) s.print(std::to_string(no) + (no == 1 ? " object" : " objects") + " could not be exploded.");
}

Task<> cmdLengthen(Session& s) {
  std::string mode;
  double val = 0;
  for (;;) {
    Reply r = co_await s.askEntity("Select an object to measure", {"DElta", "Percent", "Total", "DYnamic"}, false, "Total");
    if (r.kind == Reply::Enter) r.kind = Reply::Key, r.s = "Total";
    if (r.kind == Reply::Pick) {
      if (!r.id) continue;
      const Entity& e = *s.db.get(r.id);
      if (!e.isCurve() || e.type == EType::XLine || e.type == EType::Ray) { s.print("This object has no length."); continue; }
      std::string m = "Current length: " + s.len(length(e));
      if (e.type == EType::Arc) m += ", included angle: " + s.ang(e.a1 - e.a0);
      s.print(m);
      continue;
    }
    if (r.kind != Reply::Key) continue;
    mode = r.s;
    if (mode == "DYnamic") break;
    std::string p = mode == "DElta" ? "Enter delta length" : mode == "Percent" ? "Enter percentage length" : "Specify total length";
    std::string k = "len" + mode;
    double last = s.remembered(k.c_str(), mode == "Percent" ? 100 : mode == "Total" ? 1 : 0);
    Reply v = co_await s.askDistance(p, {}, {}, s.len(last));
    val = v.kind == Reply::Number ? v.n : last;
    if (mode != "DElta" && val <= 0) { s.print("Value must be positive and nonzero."); continue; }
    s.num[k] = val;
    break;
  }
  std::vector<std::pair<Id, Entity>> undo;
  auto resize = [](const Entity& e, bool end, double newLen) -> std::optional<Entity> {
    double L = length(e);
    Range g = range(e);
    if (newLen <= 1e-12) return std::nullopt;
    Entity r = e;
    if (e.type == EType::Arc) {
      double w = newLen / e.radius;
      if (w >= 2 * kPi) return std::nullopt;
      if (end) r.a1 = r.a0 + w;
      else {
        r.a0 = r.a1 - w;
        if (r.a0 < 0) r.a0 += 2 * kPi, r.a1 += 2 * kPi;
      }
      return r;
    }
    if (e.type == EType::Line) {
      P2 u = (e.p(1) - e.p(0)).unit();
      if (end) r.v[1].p = e.p(0) + u * newLen;
      else r.v[0].p = e.p(1) - u * newLen;
      return r;
    }
    if (newLen < L) return end ? subcurve(e, g.lo, paramAtLength(e, newLen)) : subcurve(e, paramAtLength(e, L - newLen), g.hi);
    if (e.type != EType::Polyline) return std::nullopt;
    // Run the last segment on.
    Entity k = end ? e : reversed(e);
    int n = int(k.v.size());
    double add = newLen - L, seg = lengthBetween(k, n - 2, n - 1);
    Vertex& a = k.v[n - 2];
    if (a.bulge == 0) k.v[n - 1].p = k.v[n - 1].p + (k.v[n - 1].p - a.p).unit() * add;
    else {
      double w = 4 * std::atan(a.bulge) * (seg + add) / seg;
      if (std::fabs(w) >= 2 * kPi) return std::nullopt;
      k.v[n - 1].p = pointAt([&] { Entity q; q.type = EType::Polyline; q.v = {a, k.v[n - 1]}; return q; }(), 0);
      Entity q = explode([&] { Entity z; z.type = EType::Polyline; z.v = {a, e.v[end ? n - 1 : 0]}; return z; }())[0];
      double s0 = (a.p - q.p()).angle();
      k.v[n - 1].p = polar(q.p(), s0 + w, q.radius);
      a.bulge = std::tan(w / 4);
    }
    return end ? k : reversed(k);
  };
  for (;;) {
    Reply r = co_await s.askEntity("Select an object to change", {"Undo"});
    if (r.kind == Reply::Enter) co_return;
    if (r.key("Undo")) { if (!undo.empty()) s.db.set(undo.back().first, undo.back().second), undo.pop_back(); continue; }
    if (!r.id) continue;
    Entity e = *s.db.get(r.id);
    if (!e.isCurve() || isClosed(e) || e.type == EType::XLine || e.type == EType::Ray) { s.print("Cannot lengthen this object."); continue; }
    double L = length(e);
    bool end = lengthBetween(e, range(e).lo, closest(e, r.p)) > L / 2;
    std::optional<Entity> n;
    if (mode == "DYnamic") {
      Range g = range(e);
      Id id = r.id;
      auto fit = [e, end, resize, L](P2 c) -> std::optional<Entity> {
        if (e.type == EType::Line) {
          P2 fixed = e.p(end ? 0 : 1), u = (e.p(end ? 1 : 0) - fixed).unit();
          return resize(e, end, (c - fixed).dot(u));
        }
        return resize(e, end, end ? lengthBetween(e, range(e).lo, closest(e, c)) : L - lengthBetween(e, range(e).lo, closest(e, c)));
      };
      Reply p = co_await s.askPoint("Specify new end point", {}, pointAt(e, end ? g.lo : g.hi), [fit](P2 c, Ents& out) { if (auto k = fit(c)) out.push_back(*k); });
      if (p.kind != Reply::Point) continue;
      n = fit(p.p);
      r.id = id;
    } else n = resize(e, end, mode == "DElta" ? L + val : mode == "Percent" ? L * val / 100 : val);
    if (!n) { s.print("That length does not fit the object."); continue; }
    undo.push_back({r.id, e});
    s.db.set(r.id, *n);
  }
}

// ---- PEDIT ---------------------------------------------------------------------------------------------------
Task<> cmdPedit(Session& s) {
  Reply r = s.picked();
  if (!r) r = co_await s.askEntity("Select polyline", {"Multiple"});
  Ids ids;
  if (r.key("Multiple")) {
    ids = co_await s.select("Select objects", false);
    bool conv = std::any_of(ids.begin(), ids.end(), [&](Id i) { auto t = s.db.get(i)->type; return t == EType::Line || t == EType::Arc || t == EType::Spline; });
    if (conv) {
      Reply k = co_await s.askKey("Convert lines, arcs and splines to polylines?", {"Yes", "No"}, "Yes");
      if (k.key("Yes")) for (Id i : ids) if (s.db.get(i)->isCurve()) s.db.set(i, toPolyline(*s.db.get(i)));
    }
    std::erase_if(ids, [&](Id i) { return s.db.get(i)->type != EType::Polyline; });
  } else {
    if (!r.id) co_return;
    auto t = s.db.get(r.id)->type;
    if (t != EType::Polyline) {
      if (!s.db.get(r.id)->isCurve() || t == EType::XLine || t == EType::Ray) throw Fail("Object selected is not a polyline.");
      s.print("Object selected is not a polyline.");
      Reply k = co_await s.askKey("Do you want to turn it into one?", {"Yes", "No"}, "Yes");
      if (!k.key("Yes")) co_return;
      s.db.set(r.id, toPolyline(*s.db.get(r.id)));
    }
    ids = {r.id};
  }
  if (ids.empty()) co_return;
  std::vector<std::vector<std::pair<Id, Entity>>> undo;
  std::vector<Ents> undoAdd;
  auto mark = [&] {
    std::vector<std::pair<Id, Entity>> u;
    for (Id i : ids) if (auto* e = s.db.get(i)) u.push_back({i, *e});
    undo.push_back(u);
    undoAdd.push_back({});
  };
  for (;;) {
    std::erase_if(ids, [&](Id i) { return !s.db.get(i); });
    if (ids.empty()) co_return;
    bool closed = s.db.get(ids[0])->closed;
    Strs keys{"Close", "Join", "Width", "Edit vertex", "Fit", "Spline", "Decurve", "Reverse", "Undo"};
    if (closed) keys[0] = "Open";
    Reply k = co_await s.askKey("Enter an option", keys, "exit");
    if (k.key("exit")) co_return;
    if (k.key("Undo")) {
      if (undo.empty()) { s.print("Nothing to undo."); continue; }
      for (auto& [i, e] : undo.back()) if (s.db.get(i)) s.db.set(i, e);
      for (auto& e : undoAdd.back()) s.add(e, false);
      undo.pop_back();
      undoAdd.pop_back();
      continue;
    }
    mark();
    if (k.key("Close") || k.key("Open")) for (Id i : ids) { Entity e = *s.db.get(i); e.closed = k.key("Close"); s.db.set(i, e); }
    else if (k.key("Reverse")) for (Id i : ids) s.db.set(i, reversed(*s.db.get(i)));
    else if (k.key("Width")) {
      Reply w = co_await s.askDistance("Specify new width for all segments");
      if (w.kind == Reply::Number && w.n >= 0) for (Id i : ids) { Entity e = *s.db.get(i); for (auto& v : e.v) v.w0 = v.w1 = w.n; s.db.set(i, e); }
    } else if (k.key("Decurve")) {
      for (Id i : ids) { Entity e = *s.db.get(i); for (auto& v : e.v) v.bulge = 0; s.db.set(i, e); }
    } else if (k.key("Fit") || k.key("Spline")) {
      for (Id i : ids) {
        Entity e = *s.db.get(i);
        std::vector<P2> q;
        for (auto& v : e.v) q.push_back(v.p);
        if (q.size() < 3) continue;
        Entity n;
        if (k.key("Fit")) n = toPolyline(splineThrough(q, e.closed), length(e) * 1e-4);
        else {
          // The corners pull the curve: a cubic with the vertices as control points.
          Entity b;
          b.type = EType::Spline;
          b.degree = std::min(3, int(q.size()) - 1);
          for (auto p : q) b.v.push_back({p});
          int m = int(q.size()) - b.degree;
          b.knots.assign(b.degree + 1, 0);
          for (int j = 1; j < m; ++j) b.knots.push_back(j);
          b.knots.insert(b.knots.end(), b.degree + 1, m);
          n = toPolyline(b, length(e) * 1e-4);
        }
        n.props = e.props;
        s.db.set(i, n);
      }
    } else if (k.key("Join")) {
      Ids more = co_await s.select("Select objects", false);
      double fuzz = 1e-6;
      if (ids.size() > 1) {
        Reply f = co_await s.askDistance("Enter fuzz distance", {}, {}, "0");
        if (f.kind == Reply::Number) fuzz = std::max(fuzz, f.n);
      }
      Ids pool = ids;
      for (Id i : more) if (std::find(pool.begin(), pool.end(), i) == pool.end() && s.db.get(i)->isCurve()) pool.push_back(i);
      Ents in;
      for (Id i : pool) in.push_back(*s.db.get(i));
      std::vector<int> used;
      auto out = join(in, fuzz, &used, false);
      std::set<int> done;
      int n = 0;
      for (std::size_t i = 0; i < pool.size(); ++i) {
        int u = used[i];
        if (u < 0 || std::count(used.begin(), used.end(), u) < 2) continue;
        if (done.insert(u).second) s.db.set(pool[i], toPolyline(out[u]));
        else {
          if (std::find(ids.begin(), ids.end(), pool[i]) == ids.end()) undoAdd.back().push_back(*s.db.get(pool[i]));
          s.db.erase(pool[i]);
          ++n;
        }
      }
      s.print(std::to_string(n) + (n == 1 ? " segment added to polyline" : " segments added to polyline"));
    } else if (k.key("Edit vertex")) {
      Id id = ids[0];
      std::size_t at = 0;
      for (;;) {
        Entity e = *s.db.get(id);
        P2 p = e.v[at].p;
        Box2 b = bounds(e);
        double m = dist(b.lo, b.hi) * 0.01;
        Ask a;
        a.prompt = "Enter a vertex editing option";
        a.keys = {"Next", "Previous", "Insert", "Move", "Delete", "Straighten", "eXit"};
        a.def = "Next";
        a.want = 0;
        a.preview = [p, m](P2, Ents& out) { out.push_back(makeLine(p + P2{-m, -m}, p + P2{m, m})); out.push_back(makeLine(p + P2{-m, m}, p + P2{m, -m})); };
        Reply v = co_await s.ask(std::move(a));
        if (v.key("eXit")) break;
        if (v.kind == Reply::Enter || v.key("Next")) at = std::min(at + 1, e.v.size() - 1);
        else if (v.key("Previous")) at = at ? at - 1 : 0;
        else if (v.key("Move")) {
          Reply q = co_await s.askPoint("Specify new location for marked vertex", {}, p);
          if (q.kind == Reply::Point) e.v[at].p = q.p, s.db.set(id, e);
        } else if (v.key("Insert")) {
          Reply q = co_await s.askPoint("Specify location for new vertex", {}, p);
          if (q.kind == Reply::Point) { Vertex n = e.v[at]; n.p = q.p; n.bulge = 0; e.v[at].bulge = 0; e.v.insert(e.v.begin() + long(at) + 1, n); s.db.set(id, e); }
        } else if (v.key("Delete")) {
          if (e.v.size() > 2) e.v.erase(e.v.begin() + long(at)), at = std::min(at, e.v.size() - 1), s.db.set(id, e);
          else s.print("A polyline needs two vertices.");
        } else if (v.key("Straighten")) e.v[at].bulge = 0, s.db.set(id, e);
      }
    }
  }
}

// ---- ARRAY -----------------------------------------------------------------------------------------------------
Task<> arrayRect(Session& s, Ids ids) {
  Box2 b;
  for (Id i : ids) b.add(s.db.box(i));
  double dx = b.valid() ? (b.hi.x - b.lo.x) * 1.5 : 1, dy = b.valid() ? (b.hi.y - b.lo.y) * 1.5 : 1;
  if (dx <= 0) dx = 1;
  if (dy <= 0) dy = 1;
  int cols = 4, rows = 3;
  double ang = 0;                                        // from the X of the UCS
  const double base = s.tables().ucs.angle;
  Ents g = ghosts(s, ids);
  auto cells = [&] {
    std::vector<P2> o;
    P2 u = polar({}, ang + base, 1), n = u.perp();
    for (int r = 0; r < rows; ++r) for (int c = 0; c < cols; ++c) if (r || c) o.push_back(u * (c * dx) + n * (r * dy));
    return o;
  };
  for (;;) {
    Ask a;
    a.prompt = "Select an option to edit array";
    a.keys = {"COUnt", "Spacing", "COLumns", "Rows", "Angle", "eXit"};
    a.def = "eXit";
    a.want = 0;
    a.preview = [g, c = cells()](P2, Ents& out) {
      std::size_t lim = 0;
      for (P2 d : c) for (auto& e : g) { if (++lim > 4000) return; Entity k = e; transform(k, Xform::move(d)); out.push_back(k); }
    };
    Reply r = co_await s.ask(std::move(a));
    if (r.kind == Reply::Enter || r.key("eXit")) break;
    auto count = [&](std::string p, int d) -> Task<int> {
      Reply n = co_await s.askNumber(p, {}, std::to_string(d));
      if (n.kind != Reply::Number) co_return d;
      if (n.n < 1 || n.n > 32767) { s.print("Requires an integer between 1 and 32767."); co_return d; }
      co_return int(n.n);
    };
    if (r.key("COUnt")) { cols = co_await count("Enter the number of columns", cols); rows = co_await count("Enter the number of rows", rows); }
    else if (r.key("Spacing")) {
      Reply n = co_await s.askDistance("Specify the distance between columns", {}, {}, s.len(dx));
      if (n.kind == Reply::Number) dx = n.n;
      n = co_await s.askDistance("Specify the distance between rows", {}, {}, s.len(dy));
      if (n.kind == Reply::Number) dy = n.n;
    } else if (r.key("COLumns")) {
      cols = co_await count("Enter the number of columns", cols);
      Reply n = co_await s.askDistance("Specify the distance between columns", {}, {}, s.len(dx));
      if (n.kind == Reply::Number) dx = n.n;
    } else if (r.key("Rows")) {
      rows = co_await count("Enter the number of rows", rows);
      Reply n = co_await s.askDistance("Specify the distance between rows", {}, {}, s.len(dy));
      if (n.kind == Reply::Number) dy = n.n;
    } else if (r.key("Angle")) {
      Reply n = co_await s.askAngle("Specify angle of array", {}, {}, s.ang(ang));
      ang = s.direction(n, ang) - base;
    }
  }
  if (double(cols) * rows * double(ids.size()) > 200000) throw Fail("That would make more than 200,000 objects. Use fewer rows or columns.");
  for (P2 d : cells()) copyWith(s, ids, Xform::move(d));
}
Task<> arrayPolar(Session& s, Ids ids) {
  Reply c = co_await s.askPoint("Specify center point of array");
  if (c.kind != Reply::Point) co_return;
  P2 o = c.p;
  int n = 6;
  double fill = 2 * kPi;
  bool turn = true;
  Box2 b;
  for (Id i : ids) b.add(s.db.box(i));
  P2 mid = b.center();
  Ents g = ghosts(s, ids);
  auto places = [&] {
    std::vector<Xform> m;
    double step = std::fabs(std::fabs(fill) - 2 * kPi) < 1e-9 ? fill / n : n > 1 ? fill / (n - 1) : 0;
    for (int i = 1; i < n; ++i) {
      Xform r = Xform::rotate(o, step * i);
      m.push_back(turn ? r : Xform::move(r(mid) - mid));
    }
    return m;
  };
  for (;;) {
    Ask a;
    a.prompt = "Select an option to edit array";
    a.keys = {"Items", "Fill angle", "ROTate items", "eXit"};
    a.def = "eXit";
    a.want = 0;
    a.preview = [g, m = places()](P2, Ents& out) {
      std::size_t lim = 0;
      for (auto& x : m) for (auto& e : g) { if (++lim > 4000) return; Entity k = e; transform(k, x); out.push_back(k); }
    };
    Reply r = co_await s.ask(std::move(a));
    if (r.kind == Reply::Enter || r.key("eXit")) break;
    if (r.key("Items")) {
      Reply k = co_await s.askNumber("Enter number of items in array", {}, std::to_string(n));
      if (k.kind == Reply::Number && k.n >= 1 && k.n <= 32767) n = int(k.n);
    } else if (r.key("Fill angle")) {
      Reply k = co_await s.askAngle("Specify the angle to fill (+=ccw, -=cw)", {}, {}, s.ang(fill));
      if (k.kind == Reply::Number && k.n != 0) fill = k.n;
    } else if (r.key("ROTate items")) turn = (co_await s.askKey("Rotate arrayed items?", {"Yes", "No"}, turn ? "Yes" : "No")).key("Yes");
  }
  if (double(n) * double(ids.size()) > 200000) throw Fail("That would make more than 200,000 objects. Use fewer items.");
  for (auto& m : places()) copyWith(s, ids, m);
}
Task<> arrayPath(Session& s, Ids ids) {
  Reply p = co_await s.askEntity("Select path curve");
  if (!p.id || !s.db.get(p.id)->isCurve()) co_return;
  Entity path = *s.db.get(p.id);
  if (path.type == EType::XLine || path.type == EType::Ray) throw Fail("The path needs two ends.");
  Box2 b;
  for (Id i : ids) b.add(s.db.box(i));
  double L = length(path);
  int n = std::clamp(int(L / std::max(1e-9, (b.hi.x - b.lo.x) * 1.5)) + 1, 2, 200);
  bool align = true;
  // The path end nearer the objects is the start.
  bool back = !isClosed(path) && dist(pointAt(path, range(path).hi), b.center()) < dist(pointAt(path, range(path).lo), b.center());
  Ents g = ghosts(s, ids);
  auto places = [&] {
    auto at = [&](int i) {
      const double x = isClosed(path) ? L * i / n : L * i / (n - 1), t = paramAtLength(path, back ? L - x : x);
      return std::pair{pointAt(path, t), tangentAt(path, t).angle() + (back ? kPi : 0)};
    };
    std::vector<Xform> m;
    const auto [p0, g0] = at(0);
    for (int i = 1; i < n; ++i) { const auto [q, turn] = at(i); m.push_back(Xform::move(q - p0) * (align ? Xform::rotate(p0, turn - g0) : Xform{})); }
    return m;
  };
  for (;;) {
    Ask a;
    a.prompt = "Select an option to edit array";
    a.keys = {"Items", "Align items", "eXit"};
    a.def = "eXit";
    a.want = 0;
    a.preview = [g, m = places()](P2, Ents& out) {
      std::size_t lim = 0;
      for (auto& x : m) for (auto& e : g) { if (++lim > 4000) return; Entity k = e; transform(k, x); out.push_back(k); }
    };
    Reply r = co_await s.ask(std::move(a));
    if (r.kind == Reply::Enter || r.key("eXit")) break;
    if (r.key("Items")) {
      Reply k = co_await s.askNumber("Enter number of items along path", {}, std::to_string(n));
      if (k.kind == Reply::Number && k.n >= 2 && k.n <= 32767) n = int(k.n);
    } else if (r.key("Align items")) align = (co_await s.askKey("Align arrayed items to path?", {"Yes", "No"}, "Yes")).key("Yes");
  }
  if (double(n) * double(ids.size()) > 200000) throw Fail("That would make more than 200,000 objects. Use fewer items.");
  for (auto& m : places()) copyWith(s, ids, m);
}
Task<> cmdArray(Session& s) {
  auto ids = co_await s.select();
  if (ids.empty()) co_return;
  Reply k = co_await s.askKey("Enter array type", {"Rectangular", "PAth", "POlar"}, "Rectangular");
  if (k.key("PAth")) co_await arrayPath(s, ids);
  else if (k.key("POlar")) co_await arrayPolar(s, ids);
  else co_await arrayRect(s, ids);
}
Task<> cmdArrayRect(Session& s) { auto ids = co_await s.select(); if (!ids.empty()) co_await arrayRect(s, ids); }
Task<> cmdArrayPolar(Session& s) { auto ids = co_await s.select(); if (!ids.empty()) co_await arrayPolar(s, ids); }
Task<> cmdArrayPath(Session& s) { auto ids = co_await s.select(); if (!ids.empty()) co_await arrayPath(s, ids); }

Task<> cmdAlign(Session& s) {
  auto ids = co_await s.select();
  if (ids.empty()) co_return;
  Reply a = co_await s.askPoint("Specify first source point");
  if (a.kind != Reply::Point) co_return;
  Reply b = co_await s.askPoint("Specify first destination point", {}, a.p);
  if (b.kind != Reply::Point) co_return;
  P2 s1 = a.p, d1 = b.p;
  a = co_await s.askPoint("Specify second source point");
  if (a.kind != Reply::Point) { applyTo(s, ids, Xform::move(d1 - s1)); co_return; }
  b = co_await s.askPoint("Specify second destination point", {}, a.p);
  if (b.kind != Reply::Point) co_return;
  P2 s2 = a.p, d2 = b.p;
  if (dist(s1, s2) < 1e-12 || dist(d1, d2) < 1e-12) throw Fail("The two points of a pair are the same.");
  Reply k = co_await s.askKey("Scale objects based on alignment points?", {"Yes", "No"}, "No");
  double f = k.key("Yes") ? dist(d1, d2) / dist(s1, s2) : 1;
  applyTo(s, ids, Xform::rotate(d1, (d2 - d1).angle() - (s2 - s1).angle()) * Xform::scale(d1, f, f) * Xform::move(d1 - s1));
}

Task<> cmdReverse(Session& s) {
  const auto found4 = co_await s.select("Select a line, polyline or spline to reverse direction");   // apart from the loop: GCC drops it otherwise
  for (Id i : found4) s.db.set(i, reversed(*s.db.get(i)));
}

Task<> cmdMatchprop(Session& s) {
  Reply r = s.picked();
  if (!r) r = co_await s.askEntity("Select source object");
  if (!r.id) co_return;
  Entity src = *s.db.get(r.id);
  s.print("Current active settings: Color Layer Ltype Ltscale Lineweight Text Dim Hatch");
  for (;;) {
    auto apply = [&](Id i) {
      Entity e = *s.db.get(i);
      if (!s.db.editable(i)) return;
      e.props = src.props;
      bool txt = e.type == EType::Text || e.type == EType::MText;
      if (txt && (src.type == EType::Text || src.type == EType::MText)) e.height = src.height, e.style = src.style, e.widthFactor = src.widthFactor;
      if ((e.type == EType::Dimension && src.type == EType::Dimension) || (e.type == EType::Leader && src.type == EType::Leader)) e.style = src.style, e.own = src.own, e.block.clear();
      if (e.type == EType::Hatch && src.type == EType::Hatch) {
        const HatchLook look = lookOf(src, s.tables().metric);
        e.pattern = src.pattern, e.patternScale = src.patternScale, e.patternAngle = src.patternAngle, e.patternLines = src.patternLines, e.block = src.block;
        dress(e, look, s.tables().metric);
      }
      s.db.set(i, e);
    };
    Reply t = co_await s.askEntity("Select destination object(s)", {}, true);
    if (t.kind == Reply::Enter) co_return;
    if (t.kind == Reply::Pick && t.id) apply(t.id);
    if (t.kind == Reply::Window) for (Id i : s.pickWindow(t.poly, t.crossing)) apply(i);
  }
}

Task<> cmdDraworder(Session& s) {
  auto ids = co_await s.select();
  if (ids.empty()) co_return;
  Reply k = co_await s.askKey("Enter object ordering option", {"Above objects", "Under objects", "Front", "Back"}, "Back");
  std::set<Id> set(ids.begin(), ids.end());
  Ids rest, mine;
  for (Id i : s.db.order()) (set.count(i) ? mine : rest).push_back(i);
  std::size_t at = k.key("Front") ? rest.size() : 0;
  if (k.key("Above objects") || k.key("Under objects")) {
    auto refs = co_await s.select("Select reference objects", false);
    bool above = k.key("Above objects");
    at = above ? 0 : rest.size();
    for (std::size_t i = 0; i < rest.size(); ++i)
      if (std::find(refs.begin(), refs.end(), rest[i]) != refs.end()) at = above ? std::max(at, i + 1) : std::min(at, i);
  }
  rest.insert(rest.begin() + long(at), mine.begin(), mine.end());
  s.db.setOrder(rest);
}

// ---- OVERKILL ---------------------------------------------------------------------------------------------------
Task<> cmdOverkill(Session& s) {
  auto ids = co_await s.select();
  double tol = s.remembered("overkilltol", 1e-6);
  Reply t = co_await s.askDistance("Specify tolerance", {}, {}, s.len(tol));
  if (t.kind == Reply::Number && t.n >= 0) tol = std::max(1e-9, t.n);
  s.num["overkilltol"] = tol;
  int dup = 0, over = 0;
  // Exact copies, by a rounded key.
  std::map<std::string, Id> seen;
  Ids left;
  for (Id i : ids) {
    const Entity& e = *s.db.get(i);
    std::string k = std::string(typeName(e.type)) + "|" + e.props.layer + "|" + colorName(e.props) + "|" + e.text + "|" + e.block + "|";
    auto put = [&](double v) { k += std::to_string(std::llround(v / std::max(tol, 1e-9))) + ","; };
    auto pts = e.v;
    if (e.type == EType::Line && (pts[0].p.x > pts[1].p.x || (pts[0].p.x == pts[1].p.x && pts[0].p.y > pts[1].p.y))) std::swap(pts[0], pts[1]);
    for (auto& v : pts) put(v.p.x), put(v.p.y), put(v.bulge);
    put(e.radius); put(e.a0); put(e.a1); put(e.rotation); put(e.sx); put(e.sy); put(e.height); put(e.major.x); put(e.major.y); put(e.ratio);
    for (auto& l : e.loops) for (auto& v : l) put(v.p.x), put(v.p.y);
    if (!seen.emplace(k, i).second) s.db.erase(i), ++dup;
    else left.push_back(i);
  }
  // Lines lying on each other become one.
  std::map<std::string, std::vector<Id>> rows;
  for (Id i : left) {
    const Entity& e = *s.db.get(i);
    if (e.type != EType::Line) continue;
    P2 u = (e.p(1) - e.p(0)).unit();
    if (u.x < -1e-9 || (std::fabs(u.x) <= 1e-9 && u.y < 0)) u = -u;
    rows[e.props.layer + "|" + colorName(e.props) + "|" + e.props.linetype + "|" + std::to_string(std::llround(u.angle() * 1e5)) + "|" + std::to_string(std::llround(u.cross(e.p(0)) / std::max(tol, 1e-6)))].push_back(i);
  }
  for (auto& [key, r] : rows) {
    if (r.size() < 2) continue;
    const Entity e0 = *s.db.get(r[0]);
    P2 u = (e0.p(1) - e0.p(0)).unit(), o = e0.p(0);
    struct S { double lo, hi; Id id; };
    std::vector<S> v;
    for (Id i : r) { const Entity& e = *s.db.get(i); double a = (e.p(0) - o).dot(u), b = (e.p(1) - o).dot(u); v.push_back({std::min(a, b), std::max(a, b), i}); }
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.lo < b.lo; });
    std::size_t k = 0;
    for (std::size_t i = 1; i < v.size(); ++i) {
      if (v[i].lo < v[k].hi - tol) {
        v[k].hi = std::max(v[k].hi, v[i].hi);
        Entity e = *s.db.get(v[k].id);
        e.v = {{o + u * v[k].lo}, {o + u * v[k].hi}};
        s.db.set(v[k].id, e);
        s.db.erase(v[i].id);
        ++over;
      } else k = i;
    }
  }
  s.print(std::to_string(dup) + " duplicate(s) deleted");
  s.print(std::to_string(over) + " overlapping object(s) or segment(s) deleted");
}

Task<> cmdChprop(Session& s) {
  auto ids = co_await s.select();
  if (ids.empty()) co_return;
  for (;;) {
    Reply k = co_await s.askKey("Enter property to change", {"Color", "LAyer", "LType", "ltScale", "LWeight"}, "exit");
    if (k.key("exit")) co_return;
    std::string ask = "Enter new lineweight";
    if (k.key("Color")) ask = "New color";
    if (k.key("LAyer")) ask = "Enter new layer name";
    if (k.key("LType")) ask = "Enter new linetype name";
    Reply v;
    if (k.key("ltScale")) v = co_await s.askNumber("Specify new linetype scale", {}, "1");
    else v = co_await s.askText(ask);
    if (v.kind == Reply::Enter) continue;
    Entity probe;
    if (k.key("Color") && !parseColor(v.s, probe.props.color, probe.props.trueColor)) { s.print("Invalid color."); continue; }
    if (k.key("LAyer") && !s.tables().layer(v.s)) { s.print("Cannot find layer " + v.s + "."); continue; }
    if (k.key("LType") && !sameName(v.s, "ByLayer") && !sameName(v.s, "ByBlock") && !s.tables().linetype(v.s)) { s.print("Linetype \"" + v.s + "\" is not loaded."); continue; }
    double w = 0;
    if (k.key("LWeight")) { auto n = parseLength(v.s); if (!n && !sameName(v.s, "ByLayer")) { s.print("Invalid lineweight."); continue; } w = n ? *n * 100 : kLwByLayer; }
    for (Id i : ids) {
      Entity e = *s.db.get(i);
      if (k.key("Color")) e.props.color = probe.props.color, e.props.trueColor = probe.props.trueColor;
      if (k.key("LAyer")) e.props.layer = s.tables().layer(v.s)->name;
      if (k.key("LType")) e.props.linetype = s.tables().linetype(v.s) ? s.tables().linetype(v.s)->name : v.s;
      if (k.key("ltScale") && v.n > 0) e.props.ltscale = v.n;
      if (k.key("LWeight")) e.props.lineweight = int(std::lround(w));
      s.db.set(i, e);
    }
  }
}
Task<> cmdSetbylayer(Session& s) {
  const auto found5 = co_await s.select();   // apart from the loop: GCC drops it otherwise
  for (Id i : found5) {
    Entity e = *s.db.get(i);
    e.props.color = kByLayer;
    e.props.trueColor.reset();
    e.props.linetype = "ByLayer";
    e.props.lineweight = kLwByLayer;
    s.db.set(i, e);
  }
}

// Dragging grips. Enter or Space goes round Stretch, Move, Rotate, Scale and Mirror.
Task<> cmdGrips(Session& s) {
  const auto hot = s.hot;
  if (hot.empty()) co_return;
  const std::set<Id> keep = s.selection;
  P2 base = s.hotAt;
  bool copy = false;
  int mode = 0;
  static const char* kTitle[] = {"** STRETCH **", "** MOVE **", "** ROTATE **", "** SCALE **", "** MIRROR **"};
  Ids ids;
  for (Id i : keep) if (s.db.editable(i)) ids.push_back(i);
  Ents g = ghosts(s, ids);
  s.print(kTitle[0]);
  const Strs keys{"Base point", "Copy", "Undo", "eXit"};
  for (;;) {
    auto stretched = [&s, hot, base](P2 c) {
      std::map<Id, Entity> m;
      for (auto& h : hot) {
        auto* e = s.db.get(h.id);
        if (!e || !s.db.editable(h.id)) continue;
        auto it = m.try_emplace(h.id, *e).first;
        for (auto& k : grips(*e)) if (k.index == h.index) moveGrip(it->second, h.index, k.p + (c - base));
      }
      return m;
    };
    auto xf = [mode, base](P2 c, std::optional<double> n) {
      if (mode == 1) return Xform::move(c - base);
      if (mode == 2) return Xform::rotate(base, n ? *n : (c - base).angle());
      if (mode == 3) { double f = n ? *n : dist(c, base); return Xform::scale(base, f, f); }
      return Xform::mirror(base, c);
    };
    Preview pv = [mode, stretched, xf, g, base](P2 c, Ents& out) {
      out.push_back(makeLine(base, c));
      if (mode == 0) { for (auto& [i, e] : stretched(c)) out.push_back(e); return; }
      if (dist(c, base) < 1e-12) return;
      Xform m = xf(c, {});
      for (auto& e : g) { Entity k = e; transform(k, m); out.push_back(k); }
    };
    Reply r;
    if (mode == 0) r = co_await s.askPoint("Specify stretch point", keys, base, pv);
    else if (mode == 1) r = co_await s.askPoint("Specify move point", keys, base, pv);
    else if (mode == 2) r = co_await s.askAngle("Specify rotation angle", keys, base, "", pv);
    else if (mode == 3) r = co_await s.askDistance("Specify scale factor", keys, base, "", pv);
    else r = co_await s.askPoint("Specify second point of mirror line", keys, base, pv);
    if (r.kind == Reply::Enter) { mode = (mode + 1) % 5; s.print(kTitle[mode]); continue; }
    if (r.key("eXit")) break;
    if (r.key("Undo")) { s.print("Nothing to undo."); continue; }
    if (r.key("Copy")) { copy = true; continue; }
    if (r.key("Base point")) {
      Reply b = co_await s.askPoint("Specify base point");
      if (b.kind == Reply::Point) base = b.p;
      continue;
    }
    std::optional<double> n;
    if (r.kind == Reply::Number) n = r.n;
    else if (r.kind != Reply::Point) continue;
    if (mode == 0) {
      for (auto& [i, e] : stretched(r.p)) { if (copy) s.add(e, false); else s.db.set(i, e); }
    } else {
      if (mode == 3 && (!n || *n <= 0)) { s.print("Value must be positive and nonzero."); continue; }
      if (mode == 4 && dist(r.p, base) < 1e-12) continue;
      Xform m = xf(r.p, n);
      if (copy) copyWith(s, ids, m); else applyTo(s, ids, m);
    }
    if (!copy) break;
  }
  s.selection = keep;
}

}  // namespace

void registerModify(Commands& c) {
  auto add = [&](const char* n, Strs a, const char* h, CommandFn f) { c.add({n, std::move(a), "Modify", h, std::move(f), true, true}); };
  add("ERASE", {"E", "DELETE"}, "Remove objects", cmdErase);
  add("OOPS", {}, "Bring back the last erased objects", cmdOops);
  add("MOVE", {"M"}, "Move objects", cmdMove);
  add("COPY", {"CO", "CP"}, "Copy objects, again and again", cmdCopy);
  add("MIRROR", {"MI"}, "Mirror across a line", cmdMirror);
  add("ROTATE", {"RO"}, "Rotate about a point", cmdRotate);
  add("SCALE", {"SC"}, "Make larger or smaller", cmdScale);
  add("STRETCH", {"S"}, "Move the ends caught in a crossing window", cmdStretch);
  add("OFFSET", {"O"}, "Parallel copies at a distance", cmdOffset);
  add("TRIM", {"TR"}, "Cut objects back to edges", cmdTrim);
  add("EXTEND", {"EX"}, "Lengthen objects to edges", cmdExtend);
  add("FILLET", {"F"}, "Round a corner", cmdFillet);
  add("CHAMFER", {"CHA"}, "Bevel a corner", cmdChamfer);
  add("BREAK", {"BR"}, "Cut a gap in an object", cmdBreak);
  add("BREAKATPOINT", {}, "Cut an object in two at a point", cmdBreakAtPoint);
  add("JOIN", {"J"}, "Make touching objects one", cmdJoin);
  add("EXPLODE", {"X"}, "Break an object into its parts", cmdExplode);
  add("LENGTHEN", {"LEN"}, "Change the length of an object", cmdLengthen);
  add("PEDIT", {"PE"}, "Edit polylines", cmdPedit);
  add("ARRAY", {"AR"}, "Copies in rows, round a centre or along a path", cmdArray);
  add("ARRAYRECT", {}, "Copies in rows and columns", cmdArrayRect);
  add("ARRAYPOLAR", {}, "Copies round a centre", cmdArrayPolar);
  add("ARRAYPATH", {}, "Copies along a path", cmdArrayPath);
  add("ALIGN", {"AL"}, "Move, turn and scale to match points", cmdAlign);
  add("REVERSE", {}, "Swap start and end", cmdReverse);
  add("MATCHPROP", {"MA", "PAINTER"}, "Copy the properties of one object to others", cmdMatchprop);
  add("DRAWORDER", {"DR"}, "Bring in front or send behind", cmdDraworder);
  add("GRIPS", {}, "Drag the blue squares of selected objects", cmdGrips);
  add("OVERKILL", {}, "Remove duplicates and overlapping lines", cmdOverkill);
  add("CHPROP", {}, "Change properties from the command line", cmdChprop);
  add("SETBYLAYER", {}, "Colour, line type and weight back to the layer's", cmdSetbylayer);
}

}  // namespace ak::draft
