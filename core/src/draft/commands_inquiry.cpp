#include <akriti/draft/dims.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>

#include <algorithm>

namespace ak::draft {

namespace {

using Strs = std::vector<std::string>;
using Ents = std::vector<Entity>;

Task<> cmdDist(Session& s) {
  Reply a = co_await s.askPoint("Specify first point");
  if (a.kind != Reply::Point) co_return;
  P2 p = a.p, from = p;
  double total = 0;
  Reply b = co_await s.askPoint("Specify second point", {"Multiple points"}, p);
  bool many = b.key("Multiple points");
  if (many) b = co_await s.askPoint("Specify next point", {"Undo", "Total"}, p, {}, "Total");
  std::vector<P2> path{p};
  while (b.kind == Reply::Point || b.key("Undo")) {
    if (b.key("Undo")) { if (path.size() > 1) path.pop_back(); }
    else path.push_back(b.p);
    total = 0;
    for (std::size_t i = 1; i < path.size(); ++i) total += dist(path[i - 1], path[i]);
    if (!many) break;
    s.print("Distance = " + s.len(total));
    b = co_await s.askPoint("Specify next point", {"Undo", "Total"}, path.back(), {}, "Total");
  }
  if (path.size() < 2) co_return;
  if (many) { s.print("Distance = " + s.len(total)); co_return; }
  P2 q = path.back(), d = q - from;
  s.print("Distance = " + s.len(d.len()) + ",  Angle in XY Plane = " + s.ang(norm2pi(d.angle())) + ",  Angle from XY Plane = 0");
  s.print("Delta X = " + s.len(d.x) + ",  Delta Y = " + s.len(d.y) + ",   Delta Z = " + s.len(0));
}

Task<> cmdId(Session& s) {
  Reply a = co_await s.askPoint("Specify point");
  if (a.kind == Reply::Point) s.print("X = " + s.len(a.p.x) + "     Y = " + s.len(a.p.y) + "     Z = " + s.len(0));
}

Task<> cmdArea(Session& s) {
  double total = 0;
  int mode = 0;  // 0 once, 1 add, -1 subtract
  auto show = [&](double A, double P, bool circle) {
    std::string u = s.tables().lunits == 3 || s.tables().lunits == 4 ? " square in. (" + formatLength(A / 144, 2, 4) + " square ft.)" : "";
    s.print("Area = " + formatLength(A, 2, std::max(2, s.tables().lunits <= 3 ? s.tables().luprec : 4)) + u + ", " + (circle ? "Circumference = " : "Perimeter = ") + s.len(P));
    if (mode) total += mode * A, s.print("Total area = " + formatLength(total, 2, 4));
  };
  for (;;) {
    Strs keys{"Object", "Add area", "Subtract area"};
    if (mode) keys.push_back("eXit");
    Reply r = co_await s.askPoint(mode > 0 ? "(ADD mode) Specify first corner point" : mode < 0 ? "(SUBTRACT mode) Specify first corner point" : "Specify first corner point", keys, {}, {}, mode ? "" : "Object");
    if (r.key("Add area")) { mode = 1; continue; }
    if (r.key("Subtract area")) { mode = -1; continue; }
    if (r.key("eXit") || (r.kind == Reply::Enter && mode)) co_return;
    if (r.key("Object") || r.kind == Reply::Enter) {
      do {
        Reply e = co_await s.askEntity(mode > 0 ? "(ADD mode) Select objects" : mode < 0 ? "(SUBTRACT mode) Select objects" : "Select objects");
        if (!e.id) break;
        const Entity& q = *s.db.get(e.id);
        if (q.type != EType::Circle && q.type != EType::Polyline && q.type != EType::Ellipse && q.type != EType::Spline && q.type != EType::Hatch && q.type != EType::Solid) { s.print("Selected object does not have an area."); continue; }
        show(area(q), q.type == EType::Hatch || q.type == EType::Solid ? 0 : length(q), q.type == EType::Circle);
      } while (mode);
      if (!mode) co_return;
      continue;
    }
    if (r.kind != Reply::Point) co_return;
    std::vector<P2> p{r.p};
    for (;;) {
      Strs ks;
      if (p.size() > 1) ks.push_back("Undo");
      std::string dflt = p.size() > 2 ? "Total" : "";
      Reply n = co_await s.askPoint("Specify next point", ks, p.back(), [p](P2 c, Ents& out) { auto k = p; k.push_back(c); out.push_back(makePolyline(k, true)); }, dflt);
      if (n.key("Undo")) { p.pop_back(); continue; }
      if (n.kind != Reply::Point) break;
      p.push_back(n.p);
    }
    if (p.size() > 2) { Entity k = makePolyline(p, true); show(area(k), length(k), false); }
    if (!mode) co_return;
  }
}

void listOne(Session& s, Id id) {
  const Entity& e = *s.db.get(id);
  s.print("                  " + std::string(typeName(e.type)) + "      Layer: \"" + e.props.layer + "\"");
  if (e.props.color != kByLayer || e.props.trueColor) s.print("                  Color: " + colorName(e.props));
  if (!sameName(e.props.linetype, "ByLayer")) s.print("                  Linetype: \"" + e.props.linetype + "\"");
  if (e.props.lineweight >= 0) s.print("                  Lineweight: " + formatLength(e.props.lineweight / 100.0, 2, 2) + " mm");
  switch (e.type) {
    case EType::Line: {
      P2 d = e.p(1) - e.p(0);
      s.print("   from point, " + s.pt(e.p(0)));
      s.print("     to point, " + s.pt(e.p(1)));
      s.print("   Length = " + s.len(d.len()) + ",  Angle in XY Plane = " + s.ang(norm2pi(d.angle())));
      s.print("   Delta X = " + s.len(d.x) + ", Delta Y = " + s.len(d.y));
      break;
    }
    case EType::Circle:
      s.print("   center point, " + s.pt(e.p()));
      s.print("   radius    " + s.len(e.radius));
      s.print("   circumference    " + s.len(length(e)));
      s.print("   area    " + formatLength(area(e), 2, 4));
      break;
    case EType::Arc:
      s.print("   center point, " + s.pt(e.p()));
      s.print("   radius    " + s.len(e.radius));
      s.print("   start angle    " + s.ang(e.a0) + ",  end angle    " + s.ang(norm2pi(e.a1)));
      s.print("   length    " + s.len(length(e)));
      break;
    case EType::Polyline:
      s.print(std::string("   ") + (e.closed ? "Closed" : "Open"));
      s.print("   area    " + formatLength(area(e), 2, 4));
      s.print(std::string("   ") + (e.closed ? "perimeter    " : "length    ") + s.len(length(e)));
      for (std::size_t i = 0; i < e.v.size() && i < 50; ++i) s.print("   at point  " + s.pt(e.v[i].p) + (e.v[i].bulge != 0 ? "  bulge " + formatLength(e.v[i].bulge, 2, 4) : ""));
      if (e.v.size() > 50) s.print("   ... " + std::to_string(e.v.size() - 50) + " more vertices");
      break;
    case EType::Text:
    case EType::MText:
      s.print("   Style = \"" + e.style + "\"   Height " + s.len(e.height));
      s.print("   at point  " + s.pt(e.p()));
      s.print("   Text " + e.text);
      break;
    case EType::Insert:
      s.print("   Block Name: \"" + e.block + "\"   at point  " + s.pt(e.p()));
      s.print("   X scale factor: " + formatLength(e.sx, 2, 4) + "   Y scale factor: " + formatLength(e.sy, 2, 4) + "   rotation angle: " + s.ang(e.rotation));
      for (auto& a : e.attribs) s.print("   " + a.tag + " = " + a.value);
      break;
    case EType::Dimension: s.print("   " + e.dim + " dimension, style \"" + e.style + "\", text \"" + dimensionText(e, s.tables()) + "\""); break;
    case EType::Hatch: s.print("   Pattern " + e.pattern + ", scale " + formatLength(e.patternScale, 2, 4) + ", angle " + s.ang(e.patternAngle) + ", area " + formatLength(area(e), 2, 4)); break;
    default:
      if (e.isCurve()) s.print("   length    " + (e.type == EType::XLine || e.type == EType::Ray ? "endless" : s.len(length(e))));
      for (std::size_t i = 0; i < e.v.size() && i < 20; ++i) s.print("   point  " + s.pt(e.v[i].p));
  }
}
Task<> cmdList(Session& s) {
  auto ids = co_await s.select();
  for (std::size_t i = 0; i < ids.size() && i < 100; ++i) listOne(s, ids[i]);
}

Task<> cmdMeasuregeom(Session& s) {
  for (;;) {
    Reply k = co_await s.askKey("Enter an option", {"Distance", "Radius", "Angle", "ARea", "eXit"}, "eXit");
    if (k.key("eXit")) co_return;
    if (k.key("Distance")) co_await cmdDist(s);
    else if (k.key("ARea")) co_await cmdArea(s);
    else if (k.key("Radius")) {
      Reply r = co_await s.askEntity("Select arc or circle");
      if (r.id) { const Entity& e = *s.db.get(r.id); if (e.type == EType::Circle || e.type == EType::Arc) s.print("Radius = " + s.len(e.radius) + "   Diameter = " + s.len(2 * e.radius)); }
    } else if (k.key("Angle")) {
      Reply v = co_await s.askPoint("Specify angle vertex");
      if (v.kind != Reply::Point) continue;
      P2 o = v.p;
      Reply a = co_await s.askPoint("Specify first angle endpoint", {}, o);
      if (a.kind != Reply::Point) continue;
      Reply b = co_await s.askPoint("Specify second angle endpoint", {}, o);
      if (b.kind == Reply::Point) { double w = norm2pi((b.p - o).angle() - (a.p - o).angle()); s.print("Angle = " + s.ang(std::min(w, 2 * kPi - w))); }
    }
  }
}

}  // namespace

void registerInquiry(Commands& c) {
  auto add = [&](const char* n, Strs a, const char* h, CommandFn f) { c.add({n, std::move(a), "Inquiry", h, std::move(f), false, true}); };
  add("DIST", {"DI"}, "Distance and angle between two points", cmdDist);
  add("ID", {}, "Coordinates of a point", cmdId);
  add("AREA", {"AA"}, "Area and perimeter", cmdArea);
  add("LIST", {"LI", "LS"}, "Everything about an object", cmdList);
  add("MEASUREGEOM", {"MEA"}, "Distance, radius, angle or area", cmdMeasuregeom);
}

}  // namespace ak::draft
