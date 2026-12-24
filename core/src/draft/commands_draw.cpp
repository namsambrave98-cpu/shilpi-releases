#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/hatch.hpp>
#include <akriti/modelling.hpp>
#include <akriti/onefile.hpp>

#include <TopoDS_Shape.hxx>

#include <algorithm>

namespace ak::draft {

namespace {

using Strs = std::vector<std::string>;
using Ents = std::vector<Entity>;

P2 rect(P2 a, P2 c, int i) { return i == 0 ? a : i == 1 ? P2{c.x, a.y} : i == 2 ? c : P2{a.x, c.y}; }

// ---- LINE
Task<> cmdLine(Session& s) {
  Reply r = co_await s.askPoint("Specify first point");
  if (r.kind == Reply::Enter && s.lastPoint) r.kind = Reply::Point, r.p = *s.lastPoint;
  if (r.kind != Reply::Point) co_return;
  std::vector<P2> pts{r.p};
  std::vector<Id> ids;
  for (;;) {
    Strs keys;
    if (pts.size() > 2) keys.push_back("Close");
    if (pts.size() > 1 || !ids.empty()) keys.push_back("Undo");
    r = co_await s.askPoint("Specify next point", keys, pts.back());
    if (r.kind == Reply::Enter) co_return;
    if (r.key("Undo")) {
      if (!ids.empty()) {
        s.db.erase(ids.back());
        std::erase(s.created, ids.back());
        ids.pop_back();
        pts.pop_back();
        s.lastPoint = pts.back();
      } else s.print("All segments already undone.");
      continue;
    }
    if (r.key("Close")) {
      s.add(makeLine(pts.back(), pts.front()));
      co_return;
    }
    if (r.kind != Reply::Point) continue;
    if (dist(r.p, pts.back()) < 1e-12) { s.print("Zero length line created at " + s.pt(r.p)); continue; }
    ids.push_back(s.add(makeLine(pts.back(), r.p)));
    pts.push_back(r.p);
  }
}

// ---- PLINE
double tangentBulge(P2 a, P2 dir, P2 b) {
  // The arc leaving a along dir and reaching b.
  double t = std::remainder((b - a).angle() - dir.angle(), 2 * kPi);
  return std::tan(t / 2);
}
P2 endDir(const Entity& e) {
  int n = int(e.v.size());
  if (n < 2) return {1, 0};
  Entity q = e;
  q.closed = false;
  return tangentAt(q, n - 1 - 1e-9).unit();
}

Task<> cmdPline(Session& s) {
  Reply r = co_await s.askPoint("Specify start point");
  if (r.kind != Reply::Point) co_return;
  Entity e;
  e.type = EType::Polyline;
  double w0 = s.remembered("plinewid", 0), w1 = w0;
  e.v.push_back({r.p, 0, w0, w1});
  s.print("Current line-width is " + s.len(w0));
  bool arc = false;
  Id id = 0;
  std::vector<Entity> hist;
  auto store = [&] {
    if (e.v.size() < 2) { if (id) s.db.erase(id), std::erase(s.created, id), id = 0; return; }
    if (id) { Entity k = e; k.props = s.db.get(id)->props; s.db.set(id, k); }
    else id = s.add(e);
  };
  auto push = [&](P2 p, double bulge) {
    hist.push_back(e);
    e.v.back().bulge = bulge;
    e.v.back().w0 = w0;
    e.v.back().w1 = w1;
    e.v.push_back({p, 0, w1, w1});
    w0 = w1;
    s.num["plinewid"] = w1;
    store();
  };
  for (;;) {
    P2 a = e.v.back().p;
    P2 dir = endDir(e);
    Strs keys = arc ? Strs{"Angle", "CEnter", "CLose", "Direction", "Halfwidth", "Line", "Radius", "Second pt", "Undo", "Width"}
                    : Strs{"Arc", "Close", "Halfwidth", "Length", "Undo", "Width"};
    if (e.v.size() < 3) std::erase_if(keys, [](const std::string& k) { return k == "Close" || k == "CLose"; });
    Preview pv = [a, dir, arc](P2 c, Ents& out) {
      Entity q = makePolyline({a, c}, false);
      if (arc) q.v[0].bulge = tangentBulge(a, dir, c);
      out.push_back(q);
    };
    r = co_await s.askPoint(arc ? "Specify endpoint of arc" : "Specify next point", keys, a, pv);
    if (r.kind == Reply::Enter) co_return;
    if (r.kind == Reply::Point) {
      if (dist(r.p, a) > 1e-12) push(r.p, arc ? tangentBulge(a, dir, r.p) : 0);
      continue;
    }
    if (r.key("Arc")) { arc = true; continue; }
    if (r.key("Line")) { arc = false; continue; }
    if (r.key("Close") || r.key("CLose")) {
      e.v.back().bulge = arc ? tangentBulge(a, dir, e.v.front().p) : 0;
      e.v.back().w0 = w0;
      e.v.back().w1 = w1;
      e.closed = true;
      store();
      co_return;
    }
    if (r.key("Undo")) {
      if (hist.empty()) s.print("All segments already undone.");
      else e = hist.back(), hist.pop_back(), store();
      s.lastPoint = e.v.back().p;
      continue;
    }
    if (r.key("Width") || r.key("Halfwidth")) {
      double k = r.key("Width") ? 1 : 2;
      std::string what = k == 1 ? "width" : "half-width";
      Reply x = co_await s.askDistance("Specify starting " + what, {}, a, s.len(w0 / k));
      if (x.kind == Reply::Number) w0 = std::max(0.0, x.n * k);
      x = co_await s.askDistance("Specify ending " + what, {}, a, s.len(w0 / k));
      w1 = x.kind == Reply::Number ? std::max(0.0, x.n * k) : w0;
      continue;
    }
    if (r.key("Length")) {
      Reply x = co_await s.askDistance("Specify length of line", {}, a);
      if (x.kind == Reply::Number) push(a + dir * x.n, 0), s.lastPoint = e.v.back().p;
      continue;
    }
    if (r.key("Second pt")) {
      Reply m = co_await s.askPoint("Specify second point on arc", {}, a);
      if (m.kind != Reply::Point) continue;
      P2 mp = m.p;
      Reply x = co_await s.askPoint("Specify end point of arc", {}, mp, [a, mp](P2 c, Ents& out) { if (auto k = arc3(a, mp, c)) out.push_back(*k); });
      if (x.kind != Reply::Point) continue;
      if (auto k = arc3(a, mp, x.p)) push(x.p, std::tan((k->a1 - k->a0) / 4) * ((mp - a).cross(x.p - a) > 0 ? 1 : -1));
      else push(x.p, 0);
      continue;
    }
    if (r.key("CEnter")) {
      Reply c = co_await s.askPoint("Specify center point of arc", {}, a);
      if (c.kind != Reply::Point) continue;
      P2 o = c.p;
      double rad = dist(o, a), g0 = (a - o).angle();
      Reply x = co_await s.askPoint("Specify endpoint of arc", {"Angle", "Length"}, o, [o, rad, g0](P2 q, Ents& out) { out.push_back(makeArc(o, rad, g0, (q - o).angle())); });
      double sw = 0;
      if (x.kind == Reply::Point) sw = norm2pi((x.p - o).angle() - g0);
      else if (x.key("Angle")) { Reply n = co_await s.askAngle("Specify included angle"); if (n.kind != Reply::Number) continue; sw = n.n; }
      else if (x.key("Length")) { Reply n = co_await s.askDistance("Specify length of chord"); if (n.kind != Reply::Number || n.n > 2 * rad) continue; sw = 2 * std::asin(n.n / (2 * rad)); }
      else continue;
      push(polar(o, g0 + sw, rad), std::tan(sw / 4));
      s.lastPoint = e.v.back().p;
      continue;
    }
    if (r.key("Angle")) {
      Reply n = co_await s.askAngle("Specify included angle");
      if (n.kind != Reply::Number) continue;
      Reply x = co_await s.askPoint("Specify endpoint of arc", {}, a);
      if (x.kind == Reply::Point) push(x.p, std::tan(n.n / 4));
      continue;
    }
    if (r.key("Direction")) {
      Reply d = co_await s.askPoint("Specify the tangent direction for the start point of arc", {}, a);
      if (d.kind != Reply::Point) continue;
      P2 u = (d.p - a).unit();
      Reply x = co_await s.askPoint("Specify endpoint of the arc", {}, a);
      if (x.kind == Reply::Point) push(x.p, tangentBulge(a, u, x.p));
      continue;
    }
    if (r.key("Radius")) {
      Reply n = co_await s.askDistance("Specify radius of arc");
      if (n.kind != Reply::Number || n.n <= 0) continue;
      Reply x = co_await s.askPoint("Specify endpoint of arc", {}, a);
      if (x.kind != Reply::Point) continue;
      double d = dist(a, x.p);
      if (d > 2 * n.n) { s.print("The endpoint is too far for that radius."); continue; }
      double b = std::tan(std::asin(d / (2 * n.n)) / 2);
      push(x.p, dir.cross(x.p - a) >= 0 ? b : -b);
      continue;
    }
  }
}

// ---- CIRCLE
// Circle of radius r touching two curves, nearest to where they were picked.
std::optional<Entity> circleTtr(const Entity& a, P2 p1, const Entity& b, P2 p2, double r) {
  auto f = fillet(a, p1, b, p2, r, false);
  if (f && f->arc && std::fabs(f->arc->radius - r) < 1e-6 * (1 + r)) return makeCircle(f->arc->p(), r);
  return std::nullopt;
}
// Touching three curves: Newton on centre and radius from the picks.
std::optional<Entity> circleTtt(const Entity* e[3], const P2 p[3]) {
  auto start = circle3(p[0], p[1], p[2]);
  if (!start) return std::nullopt;
  double x[3] = {start->p().x, start->p().y, start->radius};
  double side[3];
  auto gap = [&](int i, const double* q) {
    P2 c{q[0], q[1]};
    const Entity& k = *e[i];
    if (k.type == EType::Circle || k.type == EType::Arc) return side[i] > 0 ? dist(c, k.p()) - k.radius - q[2] : dist(c, k.p()) - k.radius + q[2];
    P2 u = tangentAt(k, closest(k, p[i])).unit(), o = pointAt(k, closest(k, p[i]));
    return u.cross(c - o) * side[i] - q[2];
  };
  for (int i = 0; i < 3; ++i) {
    P2 c{x[0], x[1]};
    const Entity& k = *e[i];
    if (k.type == EType::Circle || k.type == EType::Arc) side[i] = dist(c, k.p()) > k.radius ? 1 : -1;
    else side[i] = tangentAt(k, closest(k, p[i])).unit().cross(c - pointAt(k, closest(k, p[i]))) >= 0 ? 1 : -1;
  }
  for (int it = 0; it < 60; ++it) {
    double f[3], J[3][3];
    double h = 1e-6 * (1 + std::fabs(x[2]));
    for (int i = 0; i < 3; ++i) {
      f[i] = gap(i, x);
      for (int j = 0; j < 3; ++j) {
        double y[3] = {x[0], x[1], x[2]};
        y[j] += h;
        J[i][j] = (gap(i, y) - f[i]) / h;
      }
    }
    double D = J[0][0] * (J[1][1] * J[2][2] - J[1][2] * J[2][1]) - J[0][1] * (J[1][0] * J[2][2] - J[1][2] * J[2][0]) + J[0][2] * (J[1][0] * J[2][1] - J[1][1] * J[2][0]);
    if (std::fabs(D) < 1e-14) return std::nullopt;
    double dx[3];
    for (int c = 0; c < 3; ++c) {
      double M[3][3];
      for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) M[i][j] = j == c ? -f[i] : J[i][j];
      dx[c] = (M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) + M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0])) / D;
    }
    for (int j = 0; j < 3; ++j) x[j] += dx[j];
    if (std::fabs(dx[0]) + std::fabs(dx[1]) + std::fabs(dx[2]) < 1e-12 * (1 + std::fabs(x[2]))) break;
  }
  for (int i = 0; i < 3; ++i) if (std::fabs(gap(i, x)) > 1e-6 * (1 + std::fabs(x[2]))) return std::nullopt;
  if (x[2] <= 0) return std::nullopt;
  return makeCircle({x[0], x[1]}, x[2]);
}

Task<Reply> askTangent(Session& s, std::string which) {
  for (;;) {
    Reply r = co_await s.askEntity("Specify point on object for " + which + " tangent of circle");
    if (r.kind == Reply::Enter) co_return r;
    if (r.kind == Reply::Pick && r.id) {
      auto t = s.db.get(r.id)->type;
      if (t == EType::Line || t == EType::Circle || t == EType::Arc || t == EType::Polyline || t == EType::XLine || t == EType::Ray) co_return r;
    }
    s.print("Requires a line, circle, arc or polyline.");
  }
}
// The single line or arc of a polyline that was picked.
Entity pickedPart(const Entity& e, P2 p) {
  if (e.type != EType::Polyline) return e;
  auto parts = explode(e);
  const Entity* b = &e;
  double d = 1e300;
  for (auto& q : parts) if (distanceTo(q, p) < d) d = distanceTo(q, p), b = &q;
  return *b;
}

Task<> cmdCircle(Session& s) {
  Reply r = co_await s.askPoint("Specify center point for circle", {"3P", "2P", "Ttr (tan tan radius)", "TTT (tan tan tan)"});
  if (r.kind == Reply::Point) {
    P2 c = r.p;
    double last = s.remembered("circlerad", 0);
    std::string def = last > 0 ? s.len(last) : "";
    Preview ring = [c](P2 p, Ents& out) { out.push_back(makeLine(c, p)); if (dist(c, p) > 0) out.push_back(makeCircle(c, dist(c, p))); };
    for (;;) {
      r = co_await s.askDistance("Specify radius of circle", {"Diameter"}, c, def, ring);
      double rad = 0;
      if (r.key("Diameter")) {
        Reply d = co_await s.askDistance("Specify diameter of circle", {}, c, last > 0 ? s.len(2 * last) : "",
                                         [c](P2 p, Ents& out) { out.push_back(makeLine(c, p)); if (dist(c, p) > 0) out.push_back(makeCircle(c, dist(c, p) / 2)); });
        rad = d.kind == Reply::Number ? d.n / 2 : last;
      } else rad = r.kind == Reply::Number ? r.n : last;
      if (rad > 0) {
        s.num["circlerad"] = rad;
        s.add(makeCircle(c, rad));
        co_return;
      }
      s.print("Value must be positive and nonzero.");
    }
  }
  if (r.key("3P")) {
    Reply a = co_await s.askPoint("Specify first point on circle");
    if (a.kind != Reply::Point) co_return;
    Reply b = co_await s.askPoint("Specify second point on circle", {}, a.p);
    if (b.kind != Reply::Point) co_return;
    P2 p = a.p, q = b.p;
    Reply c = co_await s.askPoint("Specify third point on circle", {}, q, [p, q](P2 x, Ents& out) { if (auto k = circle3(p, q, x)) out.push_back(*k); });
    if (c.kind != Reply::Point) co_return;
    auto k = circle3(p, q, c.p);
    if (!k) throw Fail("The three points are in line.");
    s.add(*k);
  } else if (r.key("2P")) {
    Reply a = co_await s.askPoint("Specify first end point of circle's diameter");
    if (a.kind != Reply::Point) co_return;
    P2 p = a.p;
    Reply b = co_await s.askPoint("Specify second end point of circle's diameter", {}, p, [p](P2 x, Ents& out) { if (dist(p, x) > 0) out.push_back(makeCircle((p + x) * 0.5, dist(p, x) / 2)); });
    if (b.kind != Reply::Point || dist(p, b.p) < 1e-12) co_return;
    s.add(makeCircle((p + b.p) * 0.5, dist(p, b.p) / 2));
  } else if (r.key("Ttr (tan tan radius)")) {
    Reply a = co_await askTangent(s, "first");
    if (!a.id) co_return;
    Reply b = co_await askTangent(s, "second");
    if (!b.id) co_return;
    double last = s.remembered("circlerad", 0);
    Reply n = co_await s.askDistance("Specify radius of circle", {}, {}, last > 0 ? s.len(last) : "");
    double rad = n.kind == Reply::Number ? n.n : last;
    if (rad <= 0) co_return;
    auto k = circleTtr(pickedPart(*s.db.get(a.id), a.p), a.p, pickedPart(*s.db.get(b.id), b.p), b.p, rad);
    if (!k) throw Fail("Circle does not exist.");
    s.num["circlerad"] = rad;
    s.add(*k);
  } else if (r.key("TTT (tan tan tan)")) {
    Entity part[3];
    P2 p[3];
    const char* n[3] = {"first", "second", "third"};
    for (int i = 0; i < 3; ++i) {
      Reply a = co_await askTangent(s, n[i]);
      if (!a.id) co_return;
      part[i] = pickedPart(*s.db.get(a.id), a.p);
      p[i] = a.p;
    }
    const Entity* e[3] = {&part[0], &part[1], &part[2]};
    auto k = circleTtt(e, p);
    if (!k) throw Fail("Circle does not exist.");
    s.add(*k);
  }
}

// ---- ARC
Task<> arcFromCenter(Session& s, P2 c, P2 st) {
  double r = dist(c, st), g = (st - c).angle();
  Reply e = co_await s.askPoint("Specify end point of arc", {"Angle", "chord Length"}, c, [c, r, g](P2 q, Ents& out) { out.push_back(makeLine(c, q)); out.push_back(makeArc(c, r, g, (q - c).angle())); });
  if (e.kind == Reply::Point) s.add(makeArc(c, r, g, (e.p - c).angle()));
  else if (e.key("Angle")) {
    Reply a = co_await s.askAngle("Specify included angle", {}, c);
    if (a.kind == Reply::Number && a.n != 0) s.add(a.n > 0 ? makeArc(c, r, g, g + a.n) : makeArc(c, r, g + a.n, g));
  } else if (e.key("chord Length")) {
    Reply a = co_await s.askDistance("Specify length of chord", {}, st);
    if (a.kind == Reply::Number) {
      if (std::fabs(a.n) > 2 * r) throw Fail("The chord is longer than the circle is wide.");
      double w = 2 * std::asin(std::fabs(a.n) / (2 * r));
      s.add(makeArc(c, r, g, g + (a.n > 0 ? w : 2 * kPi - w)));
    }
  }
}

Task<> cmdArc(Session& s) {
  Reply r = co_await s.askPoint("Specify start point of arc", {"Center"});
  if (r.key("Center")) {
    Reply c = co_await s.askPoint("Specify center point of arc");
    if (c.kind != Reply::Point) co_return;
    Reply a = co_await s.askPoint("Specify start point of arc", {}, c.p);
    if (a.kind == Reply::Point && dist(a.p, c.p) > 0) co_await arcFromCenter(s, c.p, a.p);
    co_return;
  }
  if (r.kind == Reply::Enter && s.lastPoint) {
    // Carry on from the last line or arc, smoothly.
    const Entity* last = nullptr;
    for (Id i : s.db.order()) { auto* e = s.db.get(i); if (e && (e->type == EType::Line || e->type == EType::Arc || e->type == EType::Polyline) && !isClosed(*e)) last = e; }
    if (!last) co_return;
    Range g = range(*last);
    P2 a = pointAt(*last, g.hi), d = tangentAt(*last, g.hi).unit();
    auto mk = [a, d](P2 q) {
      Entity e = makePolyline({a, q}, false);
      e.v[0].bulge = tangentBulge(a, d, q);
      auto x = explode(e);
      return x.empty() ? e : x[0];
    };
    Reply e = co_await s.askPoint("Specify end point of arc", {}, a, [mk](P2 q, Ents& out) { out.push_back(mk(q)); });
    if (e.kind == Reply::Point) s.add(mk(e.p));
    co_return;
  }
  if (r.kind != Reply::Point) co_return;
  P2 a = r.p;
  r = co_await s.askPoint("Specify second point of arc", {"Center", "End"}, a);
  if (r.key("Center")) {
    Reply c = co_await s.askPoint("Specify center point of arc", {}, a);
    if (c.kind == Reply::Point && dist(c.p, a) > 0) co_await arcFromCenter(s, c.p, a);
    co_return;
  }
  if (r.key("End")) {
    Reply e = co_await s.askPoint("Specify end point of arc", {}, a);
    if (e.kind != Reply::Point || dist(a, e.p) < 1e-12) co_return;
    P2 b = e.p;
    Preview byCentre = [a, b](P2 q, Ents& out) { out.push_back(makeArc(q, dist(q, a), (a - q).angle(), (b - q).angle())); };
    Reply k = co_await s.askPoint("Specify center point of arc", {"Angle", "Direction", "Radius"}, b, byCentre);
    double d = dist(a, b);
    auto byAngle = [&](double w) {
      Entity q = makePolyline({a, b}, false);
      q.v[0].bulge = std::tan(w / 4);
      auto x = explode(q);
      if (!x.empty()) s.add(x[0]);
    };
    if (k.kind == Reply::Point) {
      // The centre is moved on to the line halfway between the ends.
      P2 m = (a + b) * 0.5, n = (b - a).unit().perp();
      P2 c = m + n * (k.p - m).dot(n);
      s.add(makeArc(c, dist(c, a), (a - c).angle(), (b - c).angle()));
    } else if (k.key("Angle")) {
      Reply w = co_await s.askAngle("Specify included angle", {}, a);
      if (w.kind == Reply::Number && w.n != 0) byAngle(w.n);
    } else if (k.key("Direction")) {
      Reply w = co_await s.askAngle("Specify tangent direction for the start point of arc", {}, a);
      if (w.kind == Reply::Number) byAngle(4 * std::atan(tangentBulge(a, polar({}, w.n, 1), b)));
    } else if (k.key("Radius")) {
      Reply w = co_await s.askDistance("Specify radius of arc", {}, b);
      if (w.kind != Reply::Number || w.n == 0) co_return;
      if (2 * std::fabs(w.n) < d * (1 - 1e-12)) throw Fail("The radius is too small to reach both ends.");
      double half = std::asin(std::min(1.0, d / (2 * std::fabs(w.n))));
      byAngle(w.n > 0 ? 2 * half : 2 * kPi - 2 * half);
    }
    co_return;
  }
  if (r.kind != Reply::Point) co_return;
  P2 b = r.p;
  Reply c = co_await s.askPoint("Specify end point of arc", {}, b, [a, b](P2 q, Ents& out) { if (auto k = arc3(a, b, q)) out.push_back(*k); });
  if (c.kind != Reply::Point) co_return;
  auto k = arc3(a, b, c.p);
  if (!k) throw Fail("The three points are in line.");
  s.add(*k);
}

// ---- RECTANG
Task<> cmdRectang(Session& s) {
  double c1 = s.remembered("rectcha1", 0), c2 = s.remembered("rectcha2", 0), fr = s.remembered("rectfil", 0), w = s.remembered("rectwid", 0), rot = s.remembered("rectrot", 0);
  const double base = s.tables().ucs.angle;
  auto make = [&](P2 a, P2 c, double g) {
    // Corners along the turned axes.
    P2 u = polar({}, g + base, 1), n = u.perp(), d = c - a;
    double x = d.dot(u), y = d.dot(n);
    Entity e = makePolyline({a, a + u * x, a + u * x + n * y, a + n * y}, true);
    if (fr > 0) e = filletPolyline(e, fr);
    else if (c1 > 0 || c2 > 0) e = chamferPolyline(e, c1, c2);
    for (auto& q : e.v) q.w0 = q.w1 = w;
    return e;
  };
  if (rot != 0) s.print("Current rectangle modes: Rotation=" + s.ang(rot));
  Reply r;
  for (;;) {
    r = co_await s.askPoint("Specify first corner point", {"Chamfer", "Fillet", "Width"});
    if (r.kind == Reply::Point || r.kind == Reply::Enter) break;
    if (r.key("Chamfer")) {
      Reply x = co_await s.askDistance("Specify first chamfer distance for rectangles", {}, {}, s.len(c1));
      if (x.kind == Reply::Number) c1 = x.n;
      x = co_await s.askDistance("Specify second chamfer distance for rectangles", {}, {}, s.len(c1));
      c2 = x.kind == Reply::Number ? x.n : c1;
      fr = 0;
    } else if (r.key("Fillet")) {
      Reply x = co_await s.askDistance("Specify fillet radius for rectangles", {}, {}, s.len(fr));
      if (x.kind == Reply::Number) fr = x.n;
      c1 = c2 = 0;
    } else if (r.key("Width")) {
      Reply x = co_await s.askDistance("Specify line width for rectangles", {}, {}, s.len(w));
      if (x.kind == Reply::Number) w = x.n;
    }
    s.num["rectcha1"] = c1; s.num["rectcha2"] = c2; s.num["rectfil"] = fr; s.num["rectwid"] = w;
  }
  if (r.kind != Reply::Point) co_return;
  P2 a = r.p;
  for (;;) {
    r = co_await s.askPoint("Specify other corner point", {"Area", "Dimensions", "Rotation"}, a, [&, a](P2 c, Ents& out) { out.push_back(make(a, c, rot)); });
    if (r.kind == Reply::Enter) co_return;
    if (r.kind == Reply::Point) {
      P2 u = polar({}, rot + base, 1), d = r.p - a;
      if (std::fabs(d.dot(u)) < 1e-12 || std::fabs(d.dot(u.perp())) < 1e-12) { s.print("The rectangle would have no area."); continue; }
      s.add(make(a, r.p, rot));
      co_return;
    }
    P2 u = polar({}, rot + base, 1), n = u.perp();
    if (r.key("Rotation")) {
      Reply x = co_await s.askAngle("Specify rotation angle", {}, a, s.ang(rot));
      rot = s.direction(x, rot) - base, s.num["rectrot"] = rot;
    } else if (r.key("Dimensions")) {
      Reply x = co_await s.askDistance("Specify length for rectangles", {}, {}, s.len(s.remembered("rectlen", 10)));
      double L = x.kind == Reply::Number ? x.n : s.remembered("rectlen", 10);
      x = co_await s.askDistance("Specify width for rectangles", {}, {}, s.len(s.remembered("recthgt", 10)));
      double H = x.kind == Reply::Number ? x.n : s.remembered("recthgt", 10);
      if (L <= 0 || H <= 0) continue;
      s.num["rectlen"] = L; s.num["recthgt"] = H;
      auto place = [a, u, n, L, H](P2 c) { return a + u * ((c - a).dot(u) >= 0 ? L : -L) + n * ((c - a).dot(n) >= 0 ? H : -H); };
      x = co_await s.askPoint("Specify other corner point", {}, a, [&, a, place](P2 c, Ents& out) { out.push_back(make(a, place(c), rot)); });
      s.add(make(a, place(x.kind == Reply::Point ? x.p : a + u + n), rot));
      co_return;
    } else if (r.key("Area")) {
      Reply x = co_await s.askNumber("Enter area of rectangle in current units", {}, s.len(100));
      double A = x.kind == Reply::Number ? x.n : 100;
      Reply k = co_await s.askKey("Calculate rectangle dimensions based on", {"Length", "Width"}, "Length");
      x = co_await s.askDistance(k.key("Width") ? "Enter rectangle width" : "Enter rectangle length", {}, {}, s.len(10));
      double L = x.kind == Reply::Number ? x.n : 10;
      if (A <= 0 || L <= 0) continue;
      s.add(k.key("Width") ? make(a, a + u * (A / L) + n * L, rot) : make(a, a + u * L + n * (A / L), rot));
      co_return;
    }
  }
}

// ---- POLYGON
Entity polygon(P2 c, P2 v, int n, bool inscribed) {
  std::vector<P2> q;
  double r = dist(c, v), a = (v - c).angle();
  if (!inscribed) r /= std::cos(kPi / n), a += kPi / n;
  for (int i = 0; i < n; ++i) q.push_back(polar(c, a + 2 * kPi * i / n, r));
  return makePolyline(q, true);
}
Task<> cmdPolygon(Session& s) {
  int n = int(s.remembered("polysides", 4));
  for (;;) {
    Reply r = co_await s.askNumber("Enter number of sides", {}, std::to_string(n));
    if (r.kind == Reply::Number) {
      if (r.n < 3 || r.n > 1024 || r.n != std::floor(r.n)) { s.print("Requires an integer between 3 and 1024."); continue; }
      n = int(r.n);
    }
    break;
  }
  s.num["polysides"] = n;
  Reply r = co_await s.askPoint("Specify center of polygon", {"Edge"});
  if (r.key("Edge")) {
    Reply a = co_await s.askPoint("Specify first endpoint of edge");
    if (a.kind != Reply::Point) co_return;
    P2 p = a.p;
    auto mk = [p, n](P2 q) {
      std::vector<P2> v{p, q};
      P2 d = q - p;
      for (int i = 2; i < n; ++i) d = Xform::rotate({}, 2 * kPi / n)(d), v.push_back(v.back() + d);
      return makePolyline(v, true);
    };
    Reply b = co_await s.askPoint("Specify second endpoint of edge", {}, p, [mk](P2 q, Ents& out) { out.push_back(mk(q)); });
    if (b.kind == Reply::Point && dist(p, b.p) > 0) s.add(mk(b.p));
    co_return;
  }
  if (r.kind != Reply::Point) co_return;
  P2 c = r.p;
  Reply k = co_await s.askKey("Enter an option", {"Inscribed in circle", "Circumscribed about circle"}, s.str.count("polyopt") ? s.str["polyopt"] : "Inscribed in circle");
  bool in = !k.key("Circumscribed about circle");
  s.str["polyopt"] = in ? "Inscribed in circle" : "Circumscribed about circle";
  r = co_await s.askDistance("Specify radius of circle", {}, c, "", [c, n, in](P2 q, Ents& out) { if (dist(c, q) > 0) out.push_back(polygon(c, q, n, in)); });
  if (r.kind != Reply::Number || r.n <= 0) co_return;
  // A typed radius sits flat on its base.
  P2 v = r.p;
  if (!r.clicked) v = polar(c, s.tables().ucs.angle + (in ? -kPi / 2 + (n % 2 ? kPi : kPi / n) : -kPi / 2), r.n);
  s.add(polygon(c, v, n, in));
}

// ---- ELLIPSE
Entity ellipse(P2 c, P2 axis, double other) {
  Entity e;
  e.type = EType::Ellipse;
  e.v = {{c}};
  e.closed = true;
  double L = axis.len();
  if (other <= L) e.major = axis, e.ratio = other / L;
  else e.major = axis.perp() * (other / L), e.ratio = L / other;
  return e;
}
Task<> cmdEllipse(Session& s) {
  bool arc = false;
  Reply r = co_await s.askPoint("Specify axis endpoint of ellipse", {"Arc", "Center"});
  if (r.key("Arc")) arc = true, r = co_await s.askPoint("Specify axis endpoint of elliptical arc", {"Center"});
  P2 c, axis;
  if (r.key("Center")) {
    Reply o = co_await s.askPoint("Specify center of ellipse");
    if (o.kind != Reply::Point) co_return;
    c = o.p;
    Reply e = co_await s.askPoint("Specify endpoint of axis", {}, c);
    if (e.kind != Reply::Point) co_return;
    axis = e.p - c;
  } else if (r.kind == Reply::Point) {
    P2 a = r.p;
    Reply e = co_await s.askPoint("Specify other endpoint of axis", {}, a);
    if (e.kind != Reply::Point) co_return;
    c = (a + e.p) * 0.5;
    axis = e.p - c;
  } else co_return;
  if (axis.len() < 1e-12) co_return;
  Reply d = co_await s.askDistance("Specify distance to other axis", {"Rotation"}, c, "", [c, axis](P2 q, Ents& out) { if (dist(c, q) > 0) out.push_back(ellipse(c, axis, dist(c, q))); });
  double other = 0;
  if (d.key("Rotation")) {
    Reply g = co_await s.askAngle("Specify rotation around major axis", {}, c);
    if (g.kind != Reply::Number) co_return;
    other = axis.len() * std::fabs(std::cos(g.n));
  } else if (d.kind == Reply::Number) other = std::fabs(d.n);
  if (other < 1e-12) throw Fail("Invalid ellipse.");
  Entity e = ellipse(c, axis, other);
  if (arc) {
    double base = e.major.angle(), ratio = e.ratio;
    // Angles at the centre become positions on the ellipse.
    auto ecc = [base, ratio](double g) { double k = g - base; return std::atan2(std::sin(k) / ratio, std::cos(k)); };
    Reply a = co_await s.askAngle("Specify start angle", {}, c);
    if (a.kind != Reply::Number) co_return;
    bool typed = !a.clicked;
    double t0 = ecc(typed ? a.n + base : a.n);
    Reply b = co_await s.askAngle("Specify end angle", {}, c, "", [e, t0, ecc, c](P2 q, Ents& out) {
      Entity k = e;
      k.closed = false;
      k.a0 = norm2pi(t0);
      k.a1 = k.a0 + norm2pi(ecc((q - c).angle()) - t0);
      out.push_back(k);
    });
    if (b.kind != Reply::Number) co_return;
    double t1 = ecc(!b.clicked ? b.n + base : b.n);
    e.closed = false;
    e.a0 = norm2pi(t0);
    double w = norm2pi(t1 - t0);
    e.a1 = e.a0 + (w < 1e-12 ? 2 * kPi : w);
  }
  s.add(e);
}

// ---- SPLINE
Task<> cmdSpline(Session& s) {
  Reply r = co_await s.askPoint("Specify first point", {"Object"});
  if (r.key("Object")) {
    auto ids = co_await s.select("Select polylines");
    for (Id i : ids) {
      Entity e = *s.db.get(i);
      if (e.type != EType::Polyline) continue;
      std::vector<P2> q;
      for (auto& v : e.v) q.push_back(v.p);
      Entity k = splineThrough(q, e.closed);
      k.props = e.props;
      s.db.set(i, k);
    }
    co_return;
  }
  if (r.kind != Reply::Point) co_return;
  std::vector<P2> q{r.p};
  for (;;) {
    Strs keys;
    if (q.size() > 2) keys.push_back("Close");
    if (q.size() > 1) keys.push_back("Undo");
    r = co_await s.askPoint("Enter next point", keys, q.back(), [q](P2 c, Ents& out) {
      auto k = q;
      k.push_back(c);
      out.push_back(splineThrough(k));
    });
    if (r.kind == Reply::Enter) break;
    if (r.key("Undo")) { q.pop_back(); s.lastPoint = q.back(); continue; }
    if (r.key("Close")) { s.add(splineThrough(q, true)); co_return; }
    if (r.kind == Reply::Point && dist(r.p, q.back()) > 1e-12) q.push_back(r.p);
  }
  if (q.size() > 1) s.add(splineThrough(q));
}

Task<> cmdPoint(Session& s) {
  for (;;) {
    Reply r = co_await s.askPoint("Specify a point");
    if (r.kind != Reply::Point) co_return;
    Entity e;
    e.type = EType::Point;
    e.v = {{r.p}};
    s.add(e);
  }
}

Entity xline(P2 a, P2 b) {
  Entity e;
  e.type = EType::XLine;
  e.v = {{a}, {a + (b - a).unit()}};
  return e;
}
Task<> cmdXline(Session& s) {
  Reply r = co_await s.askPoint("Specify a point", {"Hor", "Ver", "Ang", "Bisect", "Offset"});
  std::optional<double> fixed;
  if (r.key("Hor")) fixed = s.tables().ucs.angle;
  else if (r.key("Ver")) fixed = s.tables().ucs.angle + kPi / 2;
  else if (r.key("Ang")) {
    Reply a = co_await s.askAngle("Enter angle of xline", {}, {}, "0");
    fixed = s.direction(a, 0);
  } else if (r.key("Bisect")) {
    Reply v = co_await s.askPoint("Specify angle vertex point");
    if (v.kind != Reply::Point) co_return;
    Reply a = co_await s.askPoint("Specify angle start point", {}, v.p);
    if (a.kind != Reply::Point) co_return;
    for (;;) {
      Reply b = co_await s.askPoint("Specify angle end point", {}, v.p);
      if (b.kind != Reply::Point) co_return;
      P2 d = (a.p - v.p).unit() + (b.p - v.p).unit();
      s.add(xline(v.p, v.p + (d.len() < 1e-9 ? (a.p - v.p).perp() : d)));
    }
  } else if (r.key("Offset")) {
    double last = s.remembered("offset", 1);
    Reply d = co_await s.askDistance("Specify offset distance", {}, {}, s.len(last));
    if (d.kind == Reply::Number) last = d.n;
    for (;;) {
      Reply e = co_await s.askEntity("Select a line object");
      if (e.kind != Reply::Pick) co_return;
      if (!e.id || !s.db.get(e.id)->isCurve()) continue;
      Entity src = pickedPart(*s.db.get(e.id), e.p);
      if (src.type != EType::Line && src.type != EType::XLine && src.type != EType::Ray) { s.print("Requires a line."); continue; }
      Reply p = co_await s.askPoint("Specify side to offset");
      if (p.kind != Reply::Point) co_return;
      auto o = offset(src, last, p.p);
      if (!o.empty()) s.add(xline(o[0].p(0), o[0].p(1)));
    }
  }
  if (fixed) {
    double g = *fixed;
    for (;;) {
      Reply p = co_await s.askPoint("Specify through point", {}, {}, [g](P2 c, Ents& out) { out.push_back(xline(c, polar(c, g, 1))); });
      if (p.kind != Reply::Point) co_return;
      s.add(xline(p.p, polar(p.p, g, 1)));
    }
  }
  if (r.kind != Reply::Point) co_return;
  P2 a = r.p;
  for (;;) {
    Reply p = co_await s.askPoint("Specify through point", {}, a, [a](P2 c, Ents& out) { if (dist(a, c) > 0) out.push_back(xline(a, c)); });
    if (p.kind != Reply::Point) co_return;
    if (dist(a, p.p) > 1e-12) s.add(xline(a, p.p));
  }
}
Task<> cmdRay(Session& s) {
  Reply r = co_await s.askPoint("Specify start point");
  if (r.kind != Reply::Point) co_return;
  P2 a = r.p;
  for (;;) {
    Reply p = co_await s.askPoint("Specify through point", {}, a, [a](P2 c, Ents& out) { if (dist(a, c) > 0) { Entity e = xline(a, c); e.type = EType::Ray; out.push_back(e); } });
    if (p.kind != Reply::Point) co_return;
    Entity e = xline(a, p.p);
    e.type = EType::Ray;
    if (dist(a, p.p) > 1e-12) s.add(e);
  }
}

Task<> cmdDonut(Session& s) {
  double di = s.remembered("donutid", 0.5), od = s.remembered("donutod", 1);
  Reply r = co_await s.askDistance("Specify inside diameter of donut", {}, {}, s.len(di));
  if (r.kind == Reply::Number) di = r.n;
  r = co_await s.askDistance("Specify outside diameter of donut", {}, {}, s.len(od));
  if (r.kind == Reply::Number) od = r.n;
  if (di > od) std::swap(di, od);
  if (od <= 0) throw Fail("Value must be positive and nonzero.");
  s.num["donutid"] = di;
  s.num["donutod"] = od;
  auto mk = [di, od](P2 c) {
    double m = (di + od) / 4, w = (od - di) / 2;
    Entity e = makePolyline({{c.x - m, c.y}, {c.x + m, c.y}}, true);
    for (auto& v : e.v) v.bulge = 1, v.w0 = v.w1 = w;
    return e;
  };
  for (;;) {
    r = co_await s.askPoint("Specify center of donut or <exit>", {}, {}, [mk](P2 c, Ents& out) { out.push_back(mk(c)); });
    if (r.kind != Reply::Point) co_return;
    s.add(mk(r.p));
  }
}

Task<> cmdRevcloud(Session& s) {
  double arc = s.remembered("revarc", 0);
  if (arc <= 0) arc = s.tables().dimStyleDef(s.tables().dimStyle).scale * 10;
  auto cloud = [](const Entity& path, double L) {
    double total = length(path);
    int n = std::max(3, int(std::lround(total / L)));
    std::vector<P2> q;
    for (int i = 0; i < n; ++i) q.push_back(pointAt(path, paramAtLength(path, total * i / n)));
    Entity e = makePolyline(q, true);
    // Bumps point outwards.
    double A = 0;
    for (int i = 0; i < n; ++i) A += q[i].cross(q[(i + 1) % n]);
    for (auto& v : e.v) v.bulge = A > 0 ? 0.52 : -0.52;
    return e;
  };
  Reply r;
  for (;;) {
    r = co_await s.askPoint("Specify first corner point", {"Arc length", "Object", "Polygonal"});
    if (!r.key("Arc length")) break;
    Reply a = co_await s.askDistance("Specify length of arc", {}, {}, s.len(arc));
    if (a.kind == Reply::Number && a.n > 0) arc = a.n, s.num["revarc"] = arc;
  }
  if (r.key("Object")) {
    Reply e = co_await s.askEntity("Select object");
    if (!e.id) co_return;
    Entity src = *s.db.get(e.id);
    if (!isClosed(src)) throw Fail("Requires a closed object.");
    Entity c = cloud(src, arc);
    c.props = src.props;
    s.db.set(e.id, c);
    co_return;
  }
  if (r.key("Polygonal")) {
    r = co_await s.askPoint("Specify start point");
    if (r.kind != Reply::Point) co_return;
    std::vector<P2> q{r.p};
    for (;;) {
      r = co_await s.askPoint("Specify next point", {"Undo"}, q.back(), [q, arc, cloud](P2 c, Ents& out) { auto k = q; k.push_back(c); if (k.size() > 2) out.push_back(cloud(makePolyline(k, true), arc)); else out.push_back(makeLine(q.back(), c)); });
      if (r.kind == Reply::Enter) break;
      if (r.key("Undo") && q.size() > 1) q.pop_back();
      if (r.kind == Reply::Point) q.push_back(r.p);
    }
    if (q.size() > 2) s.add(cloud(makePolyline(q, true), arc));
    co_return;
  }
  if (r.kind != Reply::Point) co_return;
  P2 a = r.p;
  auto box = [a](P2 c) { return makePolyline({a, rect(a, c, 1), c, rect(a, c, 3)}, true); };
  r = co_await s.askPoint("Specify opposite corner", {}, a, [box, cloud, arc](P2 c, Ents& out) { if (length(box(c)) > 0) out.push_back(cloud(box(c), arc)); });
  if (r.kind == Reply::Point && area(box(r.p)) > 0) s.add(cloud(box(r.p), arc));
}

Task<> cmdSolid(Session& s) {
  Reply a = co_await s.askPoint("Specify first point");
  if (a.kind != Reply::Point) co_return;
  Reply b = co_await s.askPoint("Specify second point", {}, a.p);
  if (b.kind != Reply::Point) co_return;
  P2 p = a.p, q = b.p;
  for (;;) {
    Reply c = co_await s.askPoint("Specify third point", {}, q);
    if (c.kind != Reply::Point) co_return;
    Reply d = co_await s.askPoint("Specify fourth point or <exit>", {}, c.p);
    Entity e;
    e.type = EType::Solid;
    e.v = {{p}, {q}, {c.p}};
    if (d.kind == Reply::Point) e.v.push_back({d.p});
    s.add(e);
    if (d.kind != Reply::Point) co_return;
    p = c.p;
    q = d.p;
  }
}

Task<> cmdWipeout(Session& s) {
  Reply r = co_await s.askPoint("Specify first point", {"Polyline"});
  Entity e;
  e.type = EType::Wipeout;
  if (r.key("Polyline")) {
    Reply k = co_await s.askEntity("Select a closed polyline");
    if (!k.id) co_return;
    const Entity* p = s.db.get(k.id);
    if (!isClosed(*p)) throw Fail("Requires a closed polyline.");
    for (auto q : flatten(*p, length(*p) * 1e-5)) e.v.push_back({q});
  } else if (r.kind == Reply::Point) {
    std::vector<P2> q{r.p};
    for (;;) {
      r = co_await s.askPoint("Specify next point", {"Undo"}, q.back(), [q](P2 c, Ents& out) { auto k = q; k.push_back(c); out.push_back(makePolyline(k, true)); });
      if (r.kind == Reply::Enter) break;
      if (r.key("Undo") && q.size() > 1) q.pop_back();
      if (r.kind == Reply::Point) q.push_back(r.p);
    }
    for (auto p : q) e.v.push_back({p});
  }
  if (e.v.size() > 2) s.add(e);
}

// ---- HATCH
Task<> fill(Session& s, bool fade) {
  s.str["hpkind"] = fade ? "gradient" : "pattern";        // the hatch window can change it on the way
  if (!s.str.count("hpgrad")) s.str["hpgrad"] = Gradient{}.text();
  auto get = [&](const char* k, const char* d) { auto i = s.str.find(k); return i == s.str.end() ? std::string(d) : i->second; };
  std::string pat = get("hpname", "ANSI31");
  double scale = s.remembered("hpscale", 1), angle = s.remembered("hpang", 0);
  std::vector<Entity> made;
  auto view = [&](const std::vector<std::vector<Vertex>>& loops) {
    Entity h;
    h.type = EType::Hatch;
    h.loops = loops;
    if (s.str["hpkind"] == "gradient") {
      setPattern(h, "SOLID", 1, 0, s.tables().metric);
      h.block = s.str["hpgrad"];
      h.patternAngle = angle;
    } else setPattern(h, pat, scale, angle, s.tables().metric);
    return h;
  };
  auto sane = [&](const Entity& h) {
    if (!sameName(h.pattern, "SOLID") && hatchLineCount(h) > 200000) {
      s.print("Hatch spacing too dense. Use a larger scale.");
      return false;
    }
    return true;
  };
  // Behind everything, so the outline and what lies inside stay in sight.
  auto lay = [&](Entity h, std::optional<P2> inside) {
    if (s.remembered("hpassoc", 1) != 0) {
      h.sources = boundarySources(s.db, h.loops);
      if (inside && !h.sources.empty()) h.fit = {*inside};
    }
    const Id id = s.add(h);
    auto order = s.db.order();
    std::erase(order, id);
    order.insert(order.begin(), id);
    s.db.setOrder(order);
  };
  for (;;) {
    Reply r = co_await s.askPoint("Pick internal point", {"Select objects", "Properties", "Associative", "Undo"});
    // The hatch window may have changed them in the meantime.
    pat = get("hpname", "ANSI31"), scale = s.remembered("hpscale", 1), angle = s.remembered("hpang", 0);
    if (r.kind == Reply::Enter) co_return;
    if (r.key("Undo")) {
      if (!s.created.empty()) s.db.erase(s.created.back()), s.created.pop_back();
      continue;
    }
    if (r.key("Associative")) {
      Reply k = co_await s.askKey("Should the hatch follow its boundary?", {"Yes", "No"}, s.remembered("hpassoc", 1) != 0 ? "Yes" : "No");
      if (k.kind == Reply::Key) s.num["hpassoc"] = k.key("Yes");
      continue;
    }
    if (r.key("Properties") && s.str["hpkind"] == "gradient") {
      Entity now;
      now.type = EType::Hatch;
      now.block = s.str["hpgrad"];
      Gradient g = gradient(now).value_or(Gradient{});
      Strs names{"Linear", "Cylinder", "Spherical", "Hemispherical", "CUrved", "INvcylinder", "invSpherical"};
      Reply k = co_await s.askKey("Enter the kind of gradient", names, "Linear");
      g.name = k.s;
      std::transform(g.name.begin(), g.name.end(), g.name.begin(), [](unsigned char c) { return char(std::toupper(c)); });
      for (int i = 0; i < 2; ++i) {
        std::uint32_t& c = i ? g.to : g.from;
        const std::string def = std::to_string(c >> 16 & 255) + "," + std::to_string(c >> 8 & 255) + "," + std::to_string(c & 255);
        Reply n = co_await s.askText(i ? "Enter second colour" : "Enter first colour", def);
        int ix = 7;
        std::optional<std::uint32_t> rgb;
        if (n.kind != Reply::Text) continue;
        if (!parseColor(n.s, ix, rgb) || (!rgb && (ix < 1 || ix > 255))) { s.print("That is not a colour."); continue; }
        c = rgb ? *rgb : indexColor(ix);
      }
      Reply a = co_await s.askAngle("Specify an angle for the gradient", {}, {}, s.ang(angle));
      if (a.kind == Reply::Number) s.num["hpang"] = a.n;
      s.str["hpgrad"] = g.text();
      continue;
    }
    if (r.key("Properties")) {
      Reply p = co_await s.askText("Enter a pattern name", pat, {});
      if (p.kind == Reply::Text) {
        if (!hatchPattern(p.s)) { s.print("Unknown pattern. Known: " + hatchPatternList()); continue; }
        pat = hatchPattern(p.s)->name;
      }
      if (pat != "SOLID") {
        Reply n = co_await s.askNumber("Specify a scale for the pattern", {}, formatLength(scale, 2, 4));
        if (n.kind == Reply::Number && n.n > 0) scale = n.n;
        n = co_await s.askAngle("Specify an angle for the pattern", {}, {}, s.ang(angle));
        if (n.kind == Reply::Number) angle = n.n;
      }
      s.str["hpname"] = pat;
      s.num["hpscale"] = scale;
      s.num["hpang"] = angle;
      continue;
    }
    if (r.key("Select objects")) {
      auto ids = co_await s.select("Select objects", false);
      std::vector<Entity> cs;
      for (Id i : ids) if (s.db.get(i)->isCurve()) cs.push_back(*s.db.get(i));
      auto loops = loopsFrom(cs);
      if (loops.empty()) { s.print("Those objects do not enclose an area."); continue; }
      Entity h = view(loops);
      if (sane(h)) lay(h, std::nullopt);
      continue;
    }
    if (r.kind == Reply::Point) {
      auto loops = boundaryAround(s.db, r.p);
      if (!loops) { s.print("Valid hatch boundary not found."); continue; }
      Entity h = view(*loops);
      if (sane(h)) lay(h, r.p);
    }
  }
}

Task<> cmdHatch(Session& s) { co_await fill(s, false); }
Task<> cmdGradient(Session& s) { co_await fill(s, true); }

Task<> cmdBoundary(Session& s) {
  for (;;) {
    Reply r = co_await s.askPoint("Pick internal point");
    if (r.kind != Reply::Point) co_return;
    auto loops = boundaryAround(s.db, r.p);
    if (!loops) { s.print("Valid boundary not found."); continue; }
    for (auto& l : *loops) {
      Entity e;
      e.type = EType::Polyline;
      e.v = l;
      e.closed = true;
      s.add(e);
    }
    s.print("BOUNDARY created " + std::to_string(loops->size()) + (loops->size() == 1 ? " polyline" : " polylines"));
  }
}

// ---- CURVEBOOLEAN
// The outlines of the areas clicked between crossing curves; the curves stay unless asked otherwise.
Task<> cmdCurveBoolean(Session& s) {
  auto ids = co_await s.select("Select curves");
  const std::string unit = s.tables().insunits;
  const double mm = unit == "Inches" ? 25.4 : unit == "Feet" ? 304.8 : unit == "Centimeters" ? 10 : unit == "Meters" ? 1000 : 1;
  std::vector<Id> curves;
  std::vector<TopoDS_Shape> shapes;
  for (Id i : ids) {
    const Entity* e = s.db.get(i);
    if (!e || !e->isCurve() || e->type == EType::XLine || e->type == EType::Ray) continue;
    const TopoDS_Shape shape = onefile::shapeOf(*e, s.tables(), mm);
    if (!shape.IsNull()) curves.push_back(i), shapes.push_back(shape);
  }
  if (shapes.empty()) throw Fail("Select curves that cross or close to make areas.");
  std::vector<Vec3> picks;
  bool combine = true, every = false;
  std::string take = "None";
  auto regions = [&](const std::vector<Vec3>& at, std::vector<bool>* used) {
    std::vector<Entity> out;
    for (auto& wire : mdl::curveBoolean(shapes, at, combine, Plane::worldXY(), every, used)) {
      Object o;
      o.shape = wire;
      if (auto e = onefile::entityOf(o, mm)) out.push_back(std::move(*e));
    }
    return out;
  };
  for (;;) {
    Preview shown = [&](P2 cursor, Ents& out) {
      std::vector<Vec3> at = picks;
      if (at.empty()) at.push_back({cursor.x * mm, cursor.y * mm, 0});
      try {
        for (auto& e : regions(at, nullptr)) out.push_back(e);
      } catch (const std::exception&) {  // the cursor is outside every area
      }
    };
    Reply r = co_await s.askPoint(std::string("Click inside a region to take or leave it, Enter when done (CombineRegions=") + (combine ? "Yes" : "No") +
                                      " DeleteInput=" + take + ")",
                                  {"AllRegions", "CombineRegions", "DeleteInput"}, {}, shown);
    if (r.key("AllRegions")) {
      every = true;
      break;
    }
    if (r.key("CombineRegions")) {
      combine = !combine;
      continue;
    }
    if (r.key("DeleteInput")) {
      Reply k = co_await s.askKey("Delete input curves", {"None", "All", "Used"}, take);
      if (k.kind == Reply::Key) take = k.s;
      continue;
    }
    if (r.kind != Reply::Point) break;
    picks.push_back({r.p.x * mm, r.p.y * mm, 0});
  }
  if (!every && picks.empty()) co_return;
  std::vector<bool> used;
  std::vector<Entity> made;
  try {
    made = regions(picks, &used);
  } catch (const std::exception& e) {
    throw Fail(e.what());
  }
  for (auto& e : made) s.add(e);
  for (std::size_t i = 0; i < curves.size(); ++i)
    if (take == "All" || (take == "Used" && i < used.size() && used[i])) s.db.erase(curves[i]);
  s.print(std::to_string(made.size()) + (made.size() == 1 ? " outline created." : " outlines created."));
}

// ---- DIVIDE and MEASURE
Task<> alongCurve(Session& s, bool divide) {
  Reply e = co_await s.askEntity(divide ? "Select object to divide" : "Select object to measure");
  if (!e.id) co_return;
  Entity c = *s.db.get(e.id);
  if (!c.isCurve() || c.type == EType::XLine || c.type == EType::Ray) throw Fail("Cannot divide that object.");
  double L = length(c);
  std::string block;
  bool align = true;
  Reply r;
  for (;;) {
    if (divide) r = co_await s.askNumber("Enter the number of segments", {"Block"});
    else r = co_await s.askDistance("Specify length of segment", {"Block"});
    if (r.key("Block")) {
      Reply b = co_await s.askText("Enter name of block to insert");
      if (!s.tables().block(b.s)) throw Fail("Cannot find block \"" + b.s + "\".");
      block = b.s;
      Reply a = co_await s.askKey("Align block with object?", {"Yes", "No"}, "Yes");
      align = a.key("Yes");
      continue;
    }
    break;
  }
  if (r.kind != Reply::Number) co_return;
  std::vector<double> at;
  if (divide) {
    int n = int(r.n);
    if (n < 2 || n > 32767) throw Fail("Requires an integer between 2 and 32767.");
    for (int i = isClosed(c) ? 0 : 1; i < n; ++i) at.push_back(L * i / n);
  } else {
    if (r.n <= 0 || L / r.n > 100000) throw Fail("That segment length does not fit.");
    // Measured from the end nearer the pick.
    bool back = !isClosed(c) && lengthBetween(c, range(c).lo, closest(c, e.p)) > L / 2;
    for (double x = r.n; x < L - 1e-9; x += r.n) at.push_back(back ? L - x : x);
  }
  for (double x : at) {
    double t = paramAtLength(c, x);
    Entity m;
    m.type = block.empty() ? EType::Point : EType::Insert;
    m.v = {{pointAt(c, t)}};
    m.block = block;
    if (!block.empty() && align) m.rotation = tangentAt(c, t).angle();
    s.add(m);
  }
}
Task<> cmdDivide(Session& s) { co_await alongCurve(s, true); }
Task<> cmdMeasure(Session& s) { co_await alongCurve(s, false); }

}  // namespace

void registerDraw(Commands& c) {
  auto add = [&](const char* n, Strs a, const char* h, CommandFn f) { c.add({n, std::move(a), "Draw", h, std::move(f), true, false}); };
  add("LINE", {"L"}, "Straight lines, one after another", cmdLine);
  add("PLINE", {"PL"}, "One object made of lines and arcs", cmdPline);
  add("CIRCLE", {"C"}, "Circle by centre, points or tangents", cmdCircle);
  add("ARC", {"A"}, "Arc by points, centre, angle or radius", cmdArc);
  add("RECTANG", {"REC", "RECTANGLE"}, "Rectangle from two corners", cmdRectang);
  add("POLYGON", {"POL"}, "Regular polygon", cmdPolygon);
  add("ELLIPSE", {"EL"}, "Ellipse or elliptical arc", cmdEllipse);
  add("SPLINE", {"SPL"}, "Smooth curve through points", cmdSpline);
  add("POINT", {"PO"}, "Point objects", cmdPoint);
  add("XLINE", {"XL"}, "Endless construction lines", cmdXline);
  add("RAY", {}, "Construction lines with one end", cmdRay);
  add("DONUT", {"DO"}, "Filled ring or dot", cmdDonut);
  add("REVCLOUD", {}, "Revision cloud", cmdRevcloud);
  add("SOLID", {"SO"}, "Filled triangle or four-sided area", cmdSolid);
  add("WIPEOUT", {}, "Blank area that hides what is behind it", cmdWipeout);
  add("HATCH", {"H", "BH", "BHATCH"}, "Fill an enclosed area with a pattern", cmdHatch);
  add("GRADIENT", {"GD"}, "Fill an enclosed area with colours that run into each other", cmdGradient);
  add("BOUNDARY", {"BO"}, "Polyline around an enclosed area", cmdBoundary);
  add("CURVEBOOLEAN", {}, "Outline the areas clicked between crossing curves; the curves stay", cmdCurveBoolean);
  add("DIVIDE", {"DIV"}, "Points or blocks at equal parts of an object", cmdDivide);
  add("MEASURE", {"ME"}, "Points or blocks at a set spacing along an object", cmdMeasure);
}

}  // namespace ak::draft
