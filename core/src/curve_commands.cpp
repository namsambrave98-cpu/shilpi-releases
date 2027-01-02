// More commands for curves: joining corners, extending, tweening, converting, taking curves
// apart, and finding points and shapes from them.
#include <akriti/modelling.hpp>
#include "command_helpers.hpp"
#include "curve_chain.hpp"
#include "nurbs_core.hpp"
#include "xform.hpp"

#include <akriti/subd.hpp>
#include <akriti/hatching.hpp>
#include <akriti/mesh.hpp>
#include <akriti/surfaces.hpp>

#include <BRepBuilderAPI_MakeWire.hxx>
#include <TopoDS_Wire.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GeomAdaptor_Curve.hxx>
#include <GeomConvert.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRep_Tool.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <GeomAPI_PointsToBSpline.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BezierCurve.hxx>
#include <Geom_Circle.hxx>
#include <Geom_Ellipse.hxx>
#include <Geom_Hyperbola.hxx>
#include <Geom_Line.hxx>
#include <Geom_Parabola.hxx>
#include <Geom_Surface.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Lin.hxx>

#include <algorithm>
#include <map>
#include <set>

namespace ak {

using namespace cmdutil;
using Opt = OptionSpec;
using xf::keyed;
using Next = std::optional<InputSpec>;

namespace {

double tolOf(const Document& d) { return std::max(d.state().absoluteTolerance, 1e-4); }
std::string many(std::size_t n, const std::string& one, const std::string& more = "") {
  return std::to_string(n) + " " + (n == 1 ? one : more.empty() ? one + "s" : more);
}
bool isCrv(const Object& o) { return isCurve(o) && !o.annotation && !hatching::isHatch(o); }
bool faceOne(const Object& o) { return o.kind() == GeomKind::Surface; }

// Puts new geometry on the layer and with the looks of an object it came from.
ObjectId addLike(CommandContext& c, const Object& src, const TopoDS_Shape& s) {
  Object o = src;
  o.id = kNoObject, o.shape = s, o.names = {}, o.history.reset(), o.mapping.reset(), o.faceMaterials.clear(), o.revision = 1;
  ObjectId id = c.doc().add(std::move(o));
  c.created.push_back(id);
  return id;
}
void change(CommandContext& c, ObjectId id, const TopoDS_Shape& s) {
  c.doc().replaceShape(id, s, {});
  c.created.push_back(id);
}

// A plane both curves lie in, or as near as can be told.
Plane planeFor(const std::vector<TopoDS_Shape>& curves, const Plane& hint) {
  for (auto& s : curves)
    if (Chain(s).segs.size() > 1 || Handle(Geom_Line)::DownCast(Chain(s).segs[0].c).IsNull())
      if (auto p = drafting::planeOf(s, hint)) return *p;
  if (curves.size() > 1) {
    const Chain a(curves[0]), b(curves[1]);
    const Vec3 n = a.tangent(0).cross(b.tangent(0));
    if (n.length() > 1e-6) {
      Plane p;
      Vec3 z = n.normalized();
      if (z.dot(hint.normal()) < 0) z = -z;
      p.origin = a.point(0), p.xAxis = a.tangent(0), p.yAxis = z.cross(p.xAxis).normalized();
      return p;
    }
  }
  return hint;
}

struct Corner {
  Chain a, b;      // a runs to the corner, b from it
};

// The two curves brought to the point where they meet, longer or shorter, keeping the picked sides.
Corner meet(const Chain& A, const Vec3& pickA, const Chain& B, const Vec3& pickB, double tol, Chain::By by, bool extend = true,
            std::optional<Chain::By> others = std::nullopt) {   // for ends that are neither straight nor round
  auto variants = [&](const Chain& c, double len) {
    std::vector<Chain> v{c};
    if (!extend || c.closed()) return v;
    for (bool atEnd : {true, false}) {
      Chain x = c;
      const auto& end = (atEnd ? c.segs.back() : c.segs.front()).c;
      const bool plain = !Handle(Geom_Line)::DownCast(end).IsNull() || !Handle(Geom_Circle)::DownCast(end).IsNull();
      x.extend(atEnd, len, plain ? by : others.value_or(by));
      v.push_back(x);
    }
    return v;
  };
  const BBox box = [&] {
    BBox b;
    for (auto& p : A.polyline(1)) b.add(p);
    for (auto& p : B.polyline(1)) b.add(p);
    return b;
  }();
  const double len = std::max(box.diagonal() * 4, 10.0);
  const auto va = variants(A, len), vb = variants(B, len);
  double best = 1e300;
  Corner out;
  for (std::size_t i = 0; i < va.size(); ++i)
    for (std::size_t j = 0; j < vb.size(); ++j) {
      for (auto& [s, t] : va[i].crossings(vb[j], tol)) {
        const Vec3 at = va[i].point(s);
        // Curves that cross as they are come first, then the ones that need least.
        const double cost = ((i > 0) + (j > 0)) * 1e6 * len + (at - pickA).length() + (at - pickB).length();
        if (cost >= best) continue;
        auto side = [](const Chain& c, double s, const Vec3& pick) {  // from the corner to the far end
          const double p = c.nearest(pick);
          if (c.closed()) {
            Chain r = c;
            if (s > 1e-9 && s < c.end() - 1e-9) r = c.part(s, c.end()), r.append(c.part(0, s));
            const double ahead = p >= s ? c.length(s, p) : c.length() - c.length(p, s);
            if (ahead > c.length() / 2) r.reverse();
            return r;
          }
          if (p > s) return c.part(s, c.end());
          Chain r = c.part(0, s);
          r.reverse();
          return r;
        };
        Corner k{side(va[i], s, pickA), side(vb[j], t, pickB)};
        if (k.a.segs.empty() || k.b.segs.empty()) continue;
        k.a.reverse();
        best = cost, out = std::move(k);
      }
    }
  if (best > 1e299) throw GeometryError(extend ? "those curves do not meet, not even when they are made longer" : "those curves do not meet");
  return out;
}

// The arc of a radius that rounds a corner; the two sides are shortened to its ends.
Chain roundOff(Corner& k, double r, const Plane& pl) {
  const Vec3 n = pl.normal();
  const Vec3 ta = k.a.tangent(k.a.end(), true), tb = k.b.tangent(0);
  const double turn = std::atan2(ta.cross(tb).dot(n), ta.dot(tb));
  if (std::abs(turn) < 1e-6) throw GeometryError("those curves run on smoothly already");
  if (std::abs(turn) > 3.14159) throw GeometryError("those curves run back over each other");
  const double side = turn > 0 ? 1 : -1, la = k.a.length(), lb = k.b.length();
  auto centre = [&](const Chain& c, double s) { return c.point(s) + n.cross(c.tangent(s)) * (r * side); };
  double x = std::min(r * std::tan(std::abs(turn) / 2), la * 0.95), y = std::min(r * std::tan(std::abs(turn) / 2), lb * 0.95);  // lengths from the corner
  auto miss = [&](double p, double q) {
    const Vec3 d = centre(k.a, k.a.atLength(la - p)) - centre(k.b, k.b.atLength(q));
    return std::pair{d.dot(pl.xAxis), d.dot(pl.yAxis)};
  };
  bool ok = false;
  for (int i = 0; i < 60; ++i) {
    auto [fx, fy] = miss(x, y);
    if (std::hypot(fx, fy) < 1e-9 * (1 + r)) {
      ok = true;
      break;
    }
    const double h = 1e-5 * (1 + r), hx = x + h > la ? -h : h, hy = y + h > lb ? -h : h;
    auto [ax, ay] = miss(x + hx, y);
    auto [bx, by] = miss(x, y + hy);
    const double a = (ax - fx) / hx, b = (bx - fx) / hy, c = (ay - fy) / hx, d = (by - fy) / hy, det = a * d - b * c;
    if (std::abs(det) < 1e-14) break;
    double dx = (fx * d - fy * b) / det, dy = (a * fy - c * fx) / det;
    const double cap = 0.5 * std::max({x, y, r}), big = std::max(std::abs(dx), std::abs(dy));
    if (big > cap) dx *= cap / big, dy *= cap / big;
    x = std::clamp(x - dx, 0.0, la), y = std::clamp(y - dy, 0.0, lb);
  }
  if (!ok) throw GeometryError("a radius of " + fmt(r) + " does not fit there");
  const double s = k.a.atLength(la - x), t = k.b.atLength(y);
  const Vec3 c = centre(k.a, s), p = k.a.point(s), q = k.b.point(t);
  const Vec3 mid = c + (k.a.point(k.a.end()) - c).normalized() * r;
  Vec3 m = (p - c + (q - c));
  m = m.length() > 1e-9 * r ? c + m.normalized() * r : mid;
  if (std::abs(turn) > kPi / 2 + 1e-9 && (m - c).dot(k.a.point(k.a.end()) - c) < 0) m = c - (m - c);
  Chain arc(geom::arc3pt(p, m, q).shape);
  if ((arc.point(0) - p).length() > (arc.point(0) - q).length()) arc.reverse();
  k.a = k.a.part(0, s), k.b = k.b.part(t, k.b.end());
  return arc;
}

// Rounds every kink of a curve; corners the radius does not fit are left.
int roundAll(Chain& c, double r, const Plane& hint) {
  int n = 0;
  for (double k = c.kinks().empty() ? -1 : c.kinks().front(); k > 0;) {
    const Vec3 t = c.tangent(k, true).cross(c.tangent(k));
    double next = -1;
    Chain before = c.part(0, k), after = c.part(k, c.end());
    if (t.length() > 1e-6) {
      Plane p = hint;
      p.xAxis = c.tangent(k, true), p.yAxis = t.normalized().cross(p.xAxis);
      try {
        // Only the two pieces at the corner may be shortened.
        Corner corner{before.part(before.end() - 1, before.end()), after.part(0, 1)};
        Chain arc = roundOff(corner, r, p);
        Chain made = before.part(0, before.end() - 1);
        made.append(corner.a), made.append(arc);
        next = made.end();
        made.append(corner.b);
        if (after.end() > 1) made.append(after.part(1, after.end()));
        c = made;
        ++n;
      } catch (const GeometryError&) {
        next = k;
      }
    } else {
      next = k;
    }
    double found = -1;
    for (double q : c.kinks())
      if (q > next + 1e-9) {
        found = q;
        break;
      }
    k = found;
  }
  return n;
}

TopoDS_Shape closedJoin(Chain& c, double r, const Plane& hint, int& n) {
  // The corner where a closed curve starts: turn it so that corner is inside, then round.
  if (c.closed() && c.segs.size() > 1 && c.tangent(c.end(), true).dot(c.tangent(0)) < 0.9998) {
    std::rotate(c.segs.begin(), c.segs.begin() + 1, c.segs.end());
    n += roundAll(c, r, hint);
    if (c.tangent(c.end(), true).dot(c.tangent(0)) < 0.9998) {
      // The start is a corner still: round it as the end of one piece and the start of the next.
      std::rotate(c.segs.begin(), c.segs.end() - 1, c.segs.end());
      n += roundAll(c, r, hint);
    }
  } else {
    n += roundAll(c, r, hint);
  }
  return c.shape();
}

TopoDS_Shape interpolated(const std::vector<Vec3>& p, const Vec3* start = nullptr, const Vec3* end = nullptr) {
  Handle(TColgp_HArray1OfPnt) a = new TColgp_HArray1OfPnt(1, int(p.size()));
  for (std::size_t i = 0; i < p.size(); ++i) a->SetValue(int(i) + 1, occ::P(p[i]));
  GeomAPI_Interpolate in(a, false, 1e-7);
  if (start || end) {
    gp_Vec s = occ::V(start ? *start : (p[1] - p[0]).normalized()), e = occ::V(end ? *end : (p[p.size() - 1] - p[p.size() - 2]).normalized());
    in.Load(s, e, true);
  }
  in.Perform();
  if (!in.IsDone()) throw GeometryError("a curve through those points could not be made");
  return nurbs::curveShape(in.Curve());
}

InputSpec curvePick(const std::string& prompt, const std::string& key, std::vector<Opt> o = {}) { return keyed(obj1(prompt, isCrv), key, std::move(o)); }

Chain::By byOf(const std::string& s) { return s == "Arc" ? Chain::By::Arc : s == "Smooth" ? Chain::By::Smooth : Chain::By::Line; }

// Two curves picked near a corner, for Fillet, Chamfer and Connect.
void cornerCommand(CommandRegistry& r, const std::string& name, const std::string& help, const std::string& what) {
  CommandDef d;
  d.name = name, d.group = "Curves", d.help = help;
  d.inputs = {obj1("First curve", isCrv), obj1("Second curve", isCrv)};
  if (name == "Fillet") d.aliases = {"F"};
  d.next = [what](const Answers& a) -> Next {
    std::vector<Opt> o;
    if (what == "fillet") o = {Opt::number("Radius", "1")};
    if (what == "chamfer") o = {Opt::number("Distance1", "1"), Opt::number("Distance2", "1")};
    o.push_back(Opt::toggle("Join", false));
    if (what != "connect") o.push_back(Opt::toggle("Trim", true));
    o.push_back(Opt::list("ExtendArcsBy", {"Arc", "Line"}, "Arc"));
    o.push_back(Opt::list("ExtendOtherCurvesBy", {"Arc", "Line", "Smooth"}, "Arc"));
    if (a.has("one") && a.has("two")) return std::nullopt;
    InputSpec s = !a.has("one") ? curvePick("First curve to " + what + ", near the corner", "one", o) : curvePick("Second curve", "two", o);
    if (what == "fillet") s.numberOption = "Radius";  // a number typed at either pick is the radius
    if (what == "chamfer") s.numberOption = "Distance1,Distance2";
    return s;
  };
  d.run = [what](CommandContext& c) {
    const Answers a = c.a();
    const ObjectId i = a.object("one"), j = a.object("two");
    auto A = c.doc().get(i), B = c.doc().get(j);
    const double tol = tolOf(c.doc());
    Corner k;
    Chain rest;
    const Chain ca(A->shape), cb(B->shape);
    if (i == j) {
      // Two sides of one curve: the corner between the places picked.
      auto p = a.picked(i);
      const auto ks = ca.kinks();
      if (ks.empty()) throw GeometryError("that curve has no corner; pick two curves");
      const double at = p ? ca.nearest(*p) : ks.front();
      double kink = ks.front();
      for (double q : ks)
        if (std::abs(q - at) < std::abs(kink - at)) kink = q;
      k = {ca.part(0, kink), ca.part(kink, ca.end())};
    } else {
      const Vec3 pa = a.picked(i).value_or(ca.point(ca.end() / 2)), pb = a.picked(j).value_or(cb.point(cb.end() / 2));
      k = meet(ca, pa, cb, pb, tol, byOf(a.opt("ExtendArcsBy")), true, byOf(a.opt("ExtendOtherCurvesBy")));
    }
    const Plane pl = planeFor({k.a.shape(), k.b.shape()}, c.cplane());
    Chain bridge;
    if (what == "fillet") {
      const double r = a.num("Radius", 1);
      if (r < 0) throw GeometryError("the radius cannot be negative");
      if (r > 0) bridge = roundOff(k, r, pl);
    } else if (what == "chamfer") {
      const double x = a.num("Distance1", 1), y = a.num("Distance2", 1), la = k.a.length(), lb = k.b.length();
      if (x < 0 || y < 0) throw GeometryError("the distances cannot be negative");
      if (x >= la || y >= lb) throw GeometryError("the curves are too short for that chamfer");
      k.a = k.a.part(0, k.a.atLength(la - x)), k.b = k.b.part(k.b.atLength(y), k.b.end());
      if (x + y > 0) bridge = Chain(geom::line(k.a.point(k.a.end()), k.b.point(0)).shape);
    }
    const bool trim = what == "connect" || a.on("Trim");
    if (i == j) {
      if (!trim) return void(bridge.segs.empty() ? 0 : addLike(c, *A, bridge.shape()));
      Chain all = k.a;
      all.append(bridge), all.append(k.b);
      return change(c, i, all.shape());
    }
    if (!trim) {
      if (!bridge.segs.empty()) addLike(c, *A, bridge.shape());
      return;
    }
    if (a.on("Join")) {
      Chain all = k.a;
      all.append(bridge), all.append(k.b);
      c.doc().remove(j);
      return change(c, i, all.shape());
    }
    // Each curve keeps running the way it did.
    if ((k.a.point(0) - ca.point(0)).length() > (k.a.point(0) - ca.point(ca.end())).length()) k.a.reverse();
    if ((k.b.point(k.b.end()) - cb.point(cb.end())).length() > (k.b.point(k.b.end()) - cb.point(0)).length()) k.b.reverse();
    change(c, i, k.a.shape()), change(c, j, k.b.shape());
    if (!bridge.segs.empty()) addLike(c, *A, bridge.shape());
  };
  add(r, d);
}

// A small calculator: + - * / ^ ( ) pi e and the usual functions, angles in degrees.
struct Calculator {
  const std::string& s;
  std::size_t i = 0;
  double last = 0;
  void skip() { while (i < s.size() && std::isspace((unsigned char)s[i])) ++i; }
  bool eat(char c) {
    skip();
    return i < s.size() && s[i] == c ? (++i, true) : false;
  }
  double sum() {
    double v = product();
    for (;;)
      if (eat('+')) v += product();
      else if (eat('-')) v -= product();
      else return v;
  }
  double product() {
    double v = signedOne();
    for (;;)
      if (eat('*')) v *= signedOne();
      else if (eat('/')) {
        const double d = signedOne();
        if (d == 0) throw GeometryError("that divides by zero");
        v /= d;
      } else return v;
  }
  double signedOne() {
    if (eat('-')) return -signedOne();
    if (eat('+')) return signedOne();
    return power();
  }
  double power() {
    const double v = atom();
    return eat('^') ? std::pow(v, signedOne()) : v;
  }
  double atom() {
    skip();
    if (eat('(')) {
      const double v = sum();
      if (!eat(')')) throw GeometryError("a bracket is not closed");
      return v;
    }
    if (i < s.size() && std::isalpha((unsigned char)s[i])) {
      std::string w;
      while (i < s.size() && std::isalnum((unsigned char)s[i])) w += char(std::tolower((unsigned char)s[i++]));
      if (w == "pi") return kPi;
      if (w == "e") return std::exp(1.0);
      if (w == "ans") return last;
      if (!eat('(')) throw GeometryError("no such name: " + w);
      const double x = sum();
      double y = 0;
      const bool two = eat(',');
      if (two) y = sum();
      if (!eat(')')) throw GeometryError("a bracket is not closed");
      const double k = kPi / 180;
      static const std::map<std::string, std::function<double(double)>> f = {
          {"sin", [k](double v) { return std::sin(v * k); }}, {"cos", [k](double v) { return std::cos(v * k); }}, {"tan", [k](double v) { return std::tan(v * k); }},
          {"asin", [k](double v) { return std::asin(v) / k; }}, {"acos", [k](double v) { return std::acos(v) / k; }}, {"atan", [k](double v) { return std::atan(v) / k; }},
          {"sqrt", [](double v) { return std::sqrt(v); }}, {"abs", [](double v) { return std::abs(v); }}, {"ln", [](double v) { return std::log(v); }},
          {"log", [](double v) { return std::log10(v); }}, {"exp", [](double v) { return std::exp(v); }}, {"round", [](double v) { return std::round(v); }},
          {"floor", [](double v) { return std::floor(v); }}, {"ceil", [](double v) { return std::ceil(v); }}};
      if (w == "min" && two) return std::min(x, y);
      if (w == "max" && two) return std::max(x, y);
      if (w == "mod" && two && y != 0) return std::fmod(x, y);
      auto it = f.find(w);
      if (it == f.end()) throw GeometryError("no such function: " + w);
      return it->second(x);
    }
    char* endp = nullptr;
    const double v = std::strtod(s.c_str() + i, &endp);
    if (endp == s.c_str() + i) throw GeometryError(i < s.size() ? "cannot read this from here: " + s.substr(i) : "something is missing at the end");
    i = std::size_t(endp - s.c_str());
    return v;
  }
  double all() {
    const double v = sum();
    skip();
    if (i < s.size()) throw GeometryError("cannot read this from here: " + s.substr(i));
    if (!std::isfinite(v)) throw GeometryError("that has no answer");
    return v;
  }
};
double lastAnswer = 0;

}  // namespace

namespace {
// SoftEditCrv: the control points near the picked place move, less the further along the curve they are. The curve
// keeps its pieces, its corners and every control point further off; knots are only added where there are too few.
TopoDS_Shape softCurve(const TopoDS_Shape& shape, const Vec3& from, const Vec3& by, double reach, bool fixEnds) {
  const Chain k(shape);
  const double at = k.length(0, k.nearest(from)), all = k.length();
  const bool ring = k.closed();
  auto fall = [](double t) { return t >= 1 ? 0.0 : (1 - t * t) * (1 - t * t); };
  auto weight = [&](double l) {
    double gap = std::abs(l - at);
    if (ring) gap = std::min(gap, all - gap);
    double w = fall(gap / reach);
    if (fixEnds && !ring)
      w *= std::clamp(std::min(at > 1e-9 ? l / std::min(at, reach) : 1.0, all - at > 1e-9 ? (all - l) / std::min(all - at, reach) : 1.0), 0.0, 1.0);
    return w;
  };
  Chain out = k;
  std::vector<std::vector<double>> w(k.segs.size());
  std::size_t held = 0;  // the piece and place that were picked
  double heldAt = 0;
  double start = 0;
  for (std::size_t i = 0; i < k.segs.size(); ++i) {
    const auto& seg = k.segs[i];
    Handle(Geom_BSplineCurve) b = GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(seg.c, std::min(seg.a, seg.b), std::max(seg.a, seg.b)));
    if (b->IsPeriodic()) b->SetNotPeriodic();
    if (seg.a > seg.b) b->Reverse();
    if (b->Degree() < 3) b->IncreaseDegree(3);
    const GeomAdaptor_Curve along(b);
    const double span = GCPnts_AbscissaPoint::Length(along);
    auto parameterAt = [&](double l) {
      if (l <= 0) return b->FirstParameter();
      if (l >= span) return b->LastParameter();
      return GCPnts_AbscissaPoint(along, l, b->FirstParameter()).Parameter();
    };
    for (int round = ring ? -1 : 0; round <= (ring ? 1 : 0); ++round)
      for (int j = -4; j <= 4; ++j) {
        const double l = at + round * all + reach * j / 4 - start;
        if (l > 1e-6 * span && l < span * (1 - 1e-6)) b->InsertKnot(parameterAt(l), 1, 1e-9 * (b->LastParameter() - b->FirstParameter()), false);
      }
    if (at >= start - 1e-9 && at <= start + span + 1e-9) held = i, heldAt = parameterAt(at - start);
    // Each control point goes by the place it rules most (its Greville point).
    TColStd_Array1OfReal knots(1, b->NbPoles() + b->Degree() + 1);
    b->KnotSequence(knots);
    auto placeOf = [&](double u) {
      return start + GCPnts_AbscissaPoint::Length(along, b->FirstParameter(), std::clamp(u, b->FirstParameter(), b->LastParameter()));
    };
    auto inReach = [&](double l) {
      double gap = std::abs(l - at);
      if (ring) gap = std::min(gap, all - gap);
      return gap <= reach * (1 + 1e-6);
    };
    for (int pole = 1; pole <= b->NbPoles(); ++pole) {
      double u = 0;
      for (int d = 1; d <= b->Degree(); ++d) u += knots(pole + d) / b->Degree();
      // A point whose stretch of curve runs out of reach stays, so that nothing further off moves.
      const bool local = inReach(placeOf(knots(pole))) && inReach(placeOf(knots(pole + b->Degree() + 1)));
      w[i].push_back(local ? weight(placeOf(u)) : 0.0);
    }
    out.segs[i] = {b, b->FirstParameter(), b->LastParameter()};
    start += span;
  }
  auto moved = [&](std::size_t i, double scale) {
    Handle(Geom_BSplineCurve) b = Handle(Geom_BSplineCurve)::DownCast(out.segs[i].c->Copy());
    for (int pole = 1; pole <= b->NbPoles(); ++pole) b->SetPole(pole, occ::P(occ::toVec(b->Pole(pole)) + by * (w[i][std::size_t(pole - 1)] * scale)));
    return b;
  };
  // Scaled so that the picked place goes all the way to where it was pulled.
  double scale = 1;
  if (by.length() > 1e-12) {
    const Vec3 before = occ::toVec(out.segs[held].c->Value(heldAt)), after = occ::toVec(moved(held, 1)->Value(heldAt));
    const double got = (after - before).dot(by) / by.dot(by);
    if (got > 0.3) scale = 1 / got;
  }
  std::vector<Handle(Geom_BSplineCurve)> made;
  for (std::size_t i = 0; i < out.segs.size(); ++i) made.push_back(moved(i, scale));
  for (std::size_t i = 0; i < out.segs.size(); ++i) out.segs[i].c = made[i];
  return out.shape();
}
}  // namespace

void registerCurveCommands(CommandRegistry& r) {
  cornerCommand(r, "Fillet", "Round the corner between two curves", "fillet");
  cornerCommand(r, "Chamfer", "Bevel the corner between two curves", "chamfer");
  cornerCommand(r, "Connect", "Bring two curves to the point where they meet", "connect");

  add(r, {"FilletCorners", {}, "Round every corner of polylines and joined curves", "Curves", Persona::All, {objs("Curves to round", isCrv), num("Radius", "1")}, [](CommandContext& c) {
            int n = 0;
            for (auto id : c.objects(0)) {
              Chain k(c.doc().get(id)->shape);
              if (k.kinks().empty() && !k.closed()) continue;
              change(c, id, closedJoin(k, c.number(1), c.cplane(), n));
            }
            c.resultMessage = many(std::size_t(n), "corner") + " rounded";
          }});
  {
    CommandDef d;
    d.name = "Extend", d.aliases = {"Ex", "ExtendDynamic"}, d.group = "Curves", d.help = "Make a curve longer: by a length, to a point, or to other objects";
    d.inputs = {ptOf("Click a curve near the end to extend", curveToPick), num("Length to add")};
    d.next = [](const Answers& a) -> Next {
      std::vector<Opt> o{Opt::list("Type", {"Natural", "Line", "Arc", "Smooth"}, "Natural"), Opt::toggle("ToObjects", false, false),
                         Opt::toggle("Join", true), Opt::toggle("Several", false, false), Opt::toggle("Center", false, false)};
      if (a.on("ToObjects") && !a.has("to")) return keyed(objs("Objects to extend to"), "to");
      if (!a.has("at")) return keyed(ptOf("Click a curve near the end to extend", curveToPick), "at", o);
      if (!a.on("ToObjects") && a.on("Center") && a.opt("Type") == "Arc" && !a.has("centre"))
        return keyed(pt("Centre of the arc to add"), "centre", {o[0], o[4]});
      if (!a.on("ToObjects") && !a.has("len")) {
        auto s = keyed(pt("Length to add, or a point to extend to"), "len", {o[0], o[2], o[3], o[4]});
        s.orNumber = true;
        return s;
      }
      // To objects, or the same length again: end after end, as they are clicked, until Enter.
      for (int k = 1; (a.on("ToObjects") || (a.on("Several") && a.isNumber("len"))) && k < 1000; ++k) {
        const std::string key = "at" + std::to_string(k), last = k == 1 ? "at" : "at" + std::to_string(k - 1);
        if (!a.isPoint(last)) break;
        if (!a.has(key)) {
          auto s = keyed(ptOf("Click another curve end to extend (Enter: done)", curveToPick), key, o);
          s.minCount = 0;
          return s;
        }
      }
      return std::nullopt;
    };
    auto longer = [](const Answers& a, const Document& d, ObjectId id, const Vec3* cursor, const std::string& picked = "at") {
      Chain k(d.get(id)->shape);
      if (k.closed()) throw GeometryError("a closed curve has no end to extend");
      const Vec3 at = a.point(picked);
      const bool atEnd = (at - k.point(k.end())).length() <= (at - k.point(0)).length();
      const std::string type = a.opt("Type");
      const Chain::By by = type == "Natural" ? Chain::By::Arc : byOf(type);
      const Chain::Seg& last = atEnd ? k.segs.back() : k.segs.front();
      const bool bent = Handle(Geom_Line)::DownCast(last.c).IsNull() && Handle(Geom_Circle)::DownCast(last.c).IsNull();
      const Chain::By how = type == "Natural" && bent ? Chain::By::Smooth : by;
      if (a.on("ToObjects")) {
        Chain x = k;
        BBox b;
        std::vector<TopoDS_Shape> to;
        for (auto t : a.objects("to")) to.push_back(d.get(t)->shape), b.add(geom::boundingBox(to.back()));
        b.add(geom::boundingBox(d.get(id)->shape));
        x.extend(atEnd, b.diagonal() * 3, how);
        double best = 1e300, stop = -1;
        const TopoDS_Shape whole = x.shape();
        const double from = x.nearest(atEnd ? k.point(k.end()) : k.point(0));
        for (auto& t : to)
          for (auto& hit : srf::intersect({whole, t}))
            for (TopExp_Explorer v(hit, TopAbs_VERTEX); v.More(); v.Next()) {
              const double s = x.nearest(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(v.Current()))));
              const double away = atEnd ? s - from : from - s;
              if (away > 1e-7 && away < best) best = away, stop = s;
            }
        if (stop < 0) throw GeometryError("the longer curve does not reach those objects");
        return (atEnd ? x.part(0, stop) : x.part(stop, x.end())).shape();
      }
      double len;
      if (a.isNumber("len")) len = a.number("len");
      else {
        const Vec3 p = cursor ? *cursor : a.point("len");
        if (type == "Arc" && a.on("Center") && a.isPoint("centre")) {
          // The centre is set square to the end, so that the arc leaves it smoothly; the point says how far round.
          const Vec3 from = atEnd ? k.point(k.end()) : k.point(0);
          const Vec3 out = atEnd ? k.tangent(k.end(), true) : -k.tangent(0);
          Vec3 centre = a.point("centre");
          centre = centre - out * (centre - from).dot(out);
          const double radius = (from - centre).length();
          if (radius < 1e-6) throw GeometryError("that centre lies straight ahead of the end or on it");
          const Vec3 x = (from - centre) / radius;
          const Vec3 q = p - centre;
          double turn = std::atan2(q.dot(out), q.dot(x));
          if (turn <= 1e-6) turn += 2 * 3.14159265358979323846;
          Handle(Geom_Circle) full = new Geom_Circle(gp_Ax2(occ::P(centre), occ::D(x.cross(out)), occ::D(x)), radius);
          Chain added(BRepBuilderAPI_MakeEdge(full, 0, turn).Edge());
          Chain grown = atEnd ? k : added;
          if (atEnd) grown.append(added);
          else {
            grown.reverse();
            grown.append(k);
          }
          return grown.shape();
        }
        if (type == "Arc") {  // an arc that leaves the end smoothly and ends on the point
          const Vec3 from = atEnd ? k.point(k.end()) : k.point(0);
          const Vec3 out = atEnd ? k.tangent(k.end(), true) : -k.tangent(0);
          GC_MakeArcOfCircle arc(occ::P(from), occ::V(out), occ::P(p));
          if (!arc.IsDone()) throw GeometryError("that point is straight ahead or on the end: use Type=Line");
          Chain added(BRepBuilderAPI_MakeEdge(arc.Value()).Edge());
          Chain x = atEnd ? k : added;
          if (atEnd) x.append(added);
          else {
            x.reverse();
            x.append(k);
          }
          return x.shape();
        }
        const double most = (p - (atEnd ? k.point(k.end()) : k.point(0))).length();
        Chain x = k;
        x.extend(atEnd, most * 1.5 + 1e-6, how);
        const double s = x.nearest(p);
        return (atEnd ? x.part(0, std::max(s, 1e-9)) : x.part(std::min(s, x.end() - 1e-9), x.end())).shape();
      }
      if (len < 0) {
        const double l = k.length();
        if (-len >= l) throw GeometryError("the curve is not that long");
        return (atEnd ? k.part(0, k.atLength(l + len)) : k.part(k.atLength(-len), k.end())).shape();
      }
      k.extend(atEnd, len, how);
      return k.shape();
    };
    auto clicked = [](CommandContext& c) {
      const Answers a = c.a();
      const ObjectId id = a.pointObject("at");
      return id != kNoObject ? id : nearestCurve(c.doc(), a.point("at"));
    };
    d.preview = [longer, clicked](CommandContext& c, CommandPreview& out) {
      const Answers a = c.a();
      if (!a.isPoint("len")) return;
      out.shapes.push_back(longer(a, c.doc(), clicked(c), nullptr));
    };
    d.run = [longer, clicked](CommandContext& c) {
      const Answers a = c.a();
      // Join=No leaves the curve as it is and adds only what was grown, as a curve of its own.
      auto put = [&](ObjectId on, const TopoDS_Shape& made, const std::string& picked) {
        const Chain was(c.doc().get(on)->shape), now(made);
        const double grown = now.length() - was.length();
        if (a.on("Join") || grown <= 1e-9) return change(c, on, made);
        const Vec3 at = a.point(picked);
        const bool atEnd = (at - was.point(was.end())).length() <= (at - was.point(0)).length();
        const Chain add = atEnd ? now.part(now.atLength(was.length()), now.end()) : now.part(0, now.atLength(grown));
        addLike(c, *c.doc().get(on), add.shape());
      };
      const ObjectId id = clicked(c);
      put(id, longer(a, c.doc(), id, nullptr), "at");
      for (int k = 1; (a.on("ToObjects") || a.on("Several")) && a.isPoint("at" + std::to_string(k)); ++k) {
        const std::string key = "at" + std::to_string(k);
        const ObjectId named = a.pointObject(key);
        const ObjectId next = named != kNoObject ? named : nearestCurve(c.doc(), a.point(key));
        put(next, longer(a, c.doc(), next, nullptr, key), key);
      }
    };
    add(r, d);
  }

  // ---- points on curves
  auto mark = [&](const std::string& name, const std::string& help, bool atEnd) {
    add(r, {name, {}, help, "Points", Persona::All, {objs("Curves", isCrv)}, [atEnd](CommandContext& c) {
              for (auto id : c.objects(0)) {
                const Chain k(c.doc().get(id)->shape);
                c.addResult(geom::point(k.point(atEnd ? k.end() : 0)));
              }
            }});
  };
  mark("CrvStart", "Points where curves start", false);
  mark("CrvEnd", "Points where curves end", true);
  add(r, {"MarkFoci", {}, "Points at the foci of ellipses, parabolas and hyperbolas", "Points", Persona::All, {objs("Curves", isCrv)}, [](CommandContext& c) {
            for (auto id : c.objects(0))
              for (auto& g : Chain(c.doc().get(id)->shape).segs) {
                if (auto e = Handle(Geom_Ellipse)::DownCast(g.c); !e.IsNull()) c.addResult(geom::point(occ::toVec(e->Focus1()))), c.addResult(geom::point(occ::toVec(e->Focus2())));
                else if (auto p = Handle(Geom_Parabola)::DownCast(g.c); !p.IsNull()) c.addResult(geom::point(occ::toVec(p->Focus())));
                else if (auto h = Handle(Geom_Hyperbola)::DownCast(g.c); !h.IsNull()) c.addResult(geom::point(occ::toVec(h->Focus1()))), c.addResult(geom::point(occ::toVec(h->Focus2())));
              }
            if (c.created.empty()) throw GeometryError("none of those is an ellipse, a parabola or a hyperbola");
          }});
  add(r, {"IntersectSelf", {}, "Points where curves cross themselves", "Points", Persona::All, {objs("Curves", isCrv)}, [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              const Chain k(c.doc().get(id)->shape);
              for (auto& [s, t] : k.selfCrossings(tolOf(c.doc()))) c.addResult(geom::point(k.point(s)));
            }
            c.resultMessage = c.created.empty() ? "They do not cross themselves" : many(c.created.size(), "crossing");
          }});
  {
    CommandDef d{"SelSelfIntersectingCrv", {}, "Select curves that cross themselves", "Select", Persona::All, {}, [](CommandContext& c) {
                   int n = 0;
                   for (auto id : c.doc().objectIds()) {
                     auto o = c.doc().get(id);
                     if (!isCrv(*o) || !c.doc().isSelectable(*o)) continue;
                     if (!Chain(o->shape).selfCrossings(tolOf(c.doc())).empty()) c.doc().select(id), ++n;
                   }
                   c.resultMessage = many(std::size_t(n), "curve") + " selected";
                 }};
    d.modifiesDocument = false;
    add(r, d);
  }

  // ---- making curves from curves
  InputSpec firstOfThree = pt("Start");
  firstOfThree.options = {OptionSpec::list("PickOrder", {"EndSecond", "MiddleSecond"}, "EndSecond")};
  add(r, {"Parabola3Pt", {}, "Parabola through three points (PickOrder=MiddleSecond: start, a point on it, end)", "Curves", Persona::All,
          {firstOfThree, pt("Second point"), pt("Third point")}, [](CommandContext& c) {
            const bool middle = c.a().opt("PickOrder") == "MiddleSecond";
            const Vec3 a = c.point(0), b = c.point(middle ? 2 : 1), m = c.point(middle ? 1 : 2);
            if ((b - a).cross(m - a).length() < 1e-9) throw GeometryError("the three points lie on a line");
            // Where the third point falls along the chord decides the parameter it is passed at.
            const double t = std::clamp((m - a).dot(b - a) / (b - a).dot(b - a), 0.05, 0.95);
            const Vec3 q = (m - a * ((1 - t) * (1 - t)) - b * (t * t)) / (2 * t * (1 - t));
            TColgp_Array1OfPnt p(1, 3);
            p(1) = occ::P(a), p(2) = occ::P(q), p(3) = occ::P(b);
            Handle(Geom_BezierCurve) z = new Geom_BezierCurve(p);
            c.addResult({BRepBuilderAPI_MakeEdge(z).Edge(), {}});
          }});
  {
    CommandDef d{"CSec", {}, "Cross-section curves through profile curves, where a line cuts across them (Several: line after line)", "Curves", Persona::Model,
          {objs("Profile curves, in order", isCrv, 3), pt("Start of section line"), pt("End of section line"), choice("Closed", {"Yes", "No"}, "Yes")}, [](CommandContext& c) {
            const Answers in = c.a();
            const bool several = in.on("Several");
            const std::vector<Vec3> ends = several ? in.points("ends") : std::vector<Vec3>{c.point(1), c.point(2)};
            if (ends.size() < 2 || ends.size() % 2) throw GeometryError("each section line needs two points");
            for (std::size_t line = 0; line < ends.size(); line += 2) {
            const Vec3 a = ends[line], along = (ends[line + 1] - a).normalized(), n = along.cross(c.cplane().normal());
            if (n.length() < 1e-9) throw GeometryError("the section line needs two different points");
            std::vector<Vec3> at;
            for (auto id : c.objects(0)) {
              const Chain k(c.doc().get(id)->shape);
              const auto pts = k.polyline(0.01 * std::max(1.0, k.length() / 1000));
              bool hit = false;
              for (std::size_t i = 1; i < pts.size() && !hit; ++i) {
                const double x = (pts[i - 1] - a).dot(n), y = (pts[i] - a).dot(n);
                if ((x <= 0) == (y <= 0)) continue;
                double lo = k.nearest(pts[i - 1]), hi = k.nearest(pts[i]);
                if (hi < lo) hi = k.end();
                for (int b = 0; b < 60; ++b) {
                  const double m = (lo + hi) / 2;
                  (((k.point(m) - a).dot(n) <= 0) == (x <= 0) ? lo : hi) = m;
                }
                at.push_back(k.point(lo)), hit = true;
              }
            }
            if (at.size() < 3) throw GeometryError("the line has to cross at least three of the profile curves");
            c.addResult(geom::interpCurve(at, c.text(several ? 2 : 3) == "Yes"));
            }
          }};
    d.inputs[0].options = {OptionSpec::toggle("Several", false, false)};
    d.next = [in = d.inputs](const Answers& a) -> std::optional<InputSpec> {
      for (std::size_t i = 0; i < in.size(); ++i) {
        if ((i == 1 || i == 2) && a.on("Several")) {
          if (a.has("ends")) continue;
          InputSpec s = pts("Ends of the section lines, two for each", 2);
          s.key = "ends", s.rubberBand = false;
          return s;
        }
        if (a.has(std::to_string(i))) continue;
        InputSpec s = in[i];
        s.key = std::to_string(i);
        return s;
      }
      return std::nullopt;
    };
    add(r, std::move(d));
  }
  {
    CommandDef d;
    d.name = "TweenCurves", d.group = "Curves", d.help = "Curves in between two curves", d.inputs = {obj1("First curve", isCrv), obj1("Second curve", isCrv), num("Number of curves", "1")};
    d.next = [](const Answers& a) -> Next {
      const std::vector<Opt> o{Opt::number("Number", "1"), Opt::list("MatchMethod", {"None", "SamplePoints"}, "None"), Opt::number("Samples", "20"), Opt::toggle("Flip", false, false),
                               Opt::toggle("Refit", false)};
      if (!a.has("one")) return curvePick("First curve", "one", o);
      if (!a.has("two")) return curvePick("Second curve", "two", o);
      if (!a.has("accept")) return xf::accept(o);
      return std::nullopt;
    };
    auto make = [](const Answers& a, const Document& d) {
      // Refit: both are first made plain cubics, so curves built very differently blend evenly.
      auto taken = [&](const char* key) {
        const TopoDS_Shape s = d.get(a.object(key))->shape;
        return a.on("Refit") ? mdl::fitCrv(s, 3, std::max(1e-6, d.state().absoluteTolerance)) : s;
      };
      const Chain x(taken("one"));
      Chain y(taken("two"));
      const bool ring = x.closed() && y.closed();
      if (ring) {
        // Start the second where it lies to its own middle as the first's start does to its middle, and go round the
        // same way: the two may be far apart, and then the nearest places face each other instead of matching.
        const int n = 64;
        std::vector<Vec3> p, q;
        Vec3 mp, mq;
        for (int i = 0; i < n; ++i) {
          p.push_back(x.point(x.atLength(x.length() * i / n))), q.push_back(y.point(y.atLength(y.length() * i / n)));
          mp = mp + p.back() * (1.0 / n), mq = mq + q.back() * (1.0 / n);
        }
        double best = -1;
        int from = 0;
        bool back = false;
        for (const bool b : {false, true})
          for (int k = 0; k < n; ++k) {
            double sum = 0;
            for (int i = 0; i < n; ++i) {
              const Vec3 g = (p[std::size_t(i)] - mp) - (q[std::size_t((b ? k - i + n : k + i) % n)] - mq);
              sum += g.dot(g);
            }
            if (best < 0 || sum < best * (1 - 1e-9) - 1e-12) best = sum, from = k, back = b;
          }
        // The sample is near; the exact place is where the first's start would fall on it.
        double s = y.atLength(y.length() * from / n);
        const double exact = y.nearest(x.point(0) - mp + mq);
        double off = std::abs(y.length(0, exact) - y.length() * from / n);
        off = std::min(off, y.length() - off);
        if (off < y.length() / n) s = exact;
        if (s > 1e-6 && s < y.end() - 1e-6) {
          Chain k = y.part(s, y.end());
          k.append(y.part(0, s));
          y = k;
        }
        if (back) y.reverse();
      } else if ((x.point(0) - y.point(0)).length() + (x.point(x.end()) - y.point(y.end())).length() > (x.point(0) - y.point(y.end())).length() + (x.point(x.end()) - y.point(0)).length()) {
        y.reverse();
      }
      if (a.on("Flip")) y.reverse();
      const int n = std::clamp(int(a.num("Number", 1)), 1, 1000);
      std::vector<TopoDS_Shape> out;
      if (a.opt("MatchMethod") == "SamplePoints") {
        const int m = std::clamp(int(a.num("Samples", 20)), 3, 2000);
        std::vector<Vec3> p, q;
        for (int i = 0; i < m + (ring ? 0 : 1); ++i) p.push_back(x.point(x.atLength(x.length() * i / m))), q.push_back(y.point(y.atLength(y.length() * i / m)));
        for (int k = 1; k <= n; ++k) {
          std::vector<Vec3> v;
          for (std::size_t i = 0; i < p.size(); ++i) v.push_back(p[i] + (q[i] - p[i]) * (double(k) / (n + 1)));
          out.push_back(geom::interpCurve(v, ring).shape);
        }
        return out;
      }
      nurbs::Spline u = nurbs::fromCurve(nurbs::wholeCurve(x.shape())), v = nurbs::fromCurve(nurbs::wholeCurve(y.shape()));
      u.setDomain(0, 1), v.setDomain(0, 1);
      nurbs::makeCompatible(u, v);
      for (int k = 1; k <= n; ++k) {
        const double t = double(k) / (n + 1);
        nurbs::Spline w = u;
        for (int i = 0; i < w.n(); ++i)
          for (std::size_t j = 0; j < 4; ++j) w.cp[std::size_t(i)][j] = u.cp[std::size_t(i)][j] * (1 - t) + v.cp[std::size_t(i)][j] * t;
        out.push_back(nurbs::curveShape(nurbs::toCurve(w)));
      }
      return out;
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      if (c.a().has("two")) out.shapes = make(c.a(), c.doc());
    };
    d.run = [make](CommandContext& c) {
      for (auto& s : make(c.a(), c.doc())) c.addResult({s, {}});
    };
    add(r, d);
  }
  add(r, {"ContinueCurve", {}, "Go on drawing a curve with more control points", "Curves", Persona::All, {ptOf("Click a curve near the end to go on from", curveToPick), pts("Next control points", 1)}, [](CommandContext& c) {
            const ObjectId id = c.pointObject(0) != kNoObject ? c.pointObject(0) : nearestCurve(c.doc(), c.point(0));
            Handle(Geom_BSplineCurve) b = nurbs::wholeCurve(c.doc().get(id)->shape);
            std::vector<Vec3> p;
            for (int i = 1; i <= b->NbPoles(); ++i) p.push_back(occ::toVec(b->Pole(i)));
            if (b->IsClosed()) throw GeometryError("a closed curve has no end to go on from");
            if ((p.front() - c.point(0)).length() < (p.back() - c.point(0)).length()) std::reverse(p.begin(), p.end());
            const int deg = std::max(b->Degree(), 3);
            for (auto& q : c.points(1)) p.push_back(q);
            change(c, id, geom::controlPointCurve(p, std::min(deg, int(p.size()) - 1)).shape);
          }});
  add(r, {"ContinueInterpCrv", {}, "Go on drawing a curve through more points", "Curves", Persona::All, {ptOf("Click a curve near the end to go on from", curveToPick), pts("Next points", 1)}, [](CommandContext& c) {
            const ObjectId id = c.pointObject(0) != kNoObject ? c.pointObject(0) : nearestCurve(c.doc(), c.point(0));
            Chain k(c.doc().get(id)->shape);
            if (k.closed()) throw GeometryError("a closed curve has no end to go on from");
            const bool atEnd = (c.point(0) - k.point(k.end())).length() <= (c.point(0) - k.point(0)).length();
            if (!atEnd) k.reverse();
            std::vector<Vec3> p{k.point(k.end())};
            for (auto& q : c.points(1))
              if ((q - p.back()).length() > 1e-7) p.push_back(q);
            if (p.size() < 2) throw GeometryError("pick points away from the end");
            const Vec3 t = k.tangent(k.end(), true);
            k.append(Chain(interpolated(p, &t)));
            if (!atEnd) k.reverse();
            change(c, id, k.shape());
          }});
  InputSpec handles = pts("Point, then its handle, then the next point and handle", 4);
  handles.options = {OptionSpec::toggle("Closed", false, false)};
  add(r, {"HandleCurve", {}, "Curve drawn by points with handles, as in drawing programs (Closed joins the last point to the first)", "Curves", Persona::All, {handles}, [](CommandContext& c) {
            const auto p = c.points(0);
            Chain k;
            auto piece = [&](const Vec3& a, const Vec3& leaving, const Vec3& arriving, const Vec3& b) {
              TColgp_Array1OfPnt q(1, 4);
              q(1) = occ::P(a), q(2) = occ::P(leaving), q(3) = occ::P(arriving), q(4) = occ::P(b);
              k.segs.push_back({new Geom_BezierCurve(q), 0, 1});
            };
            for (std::size_t i = 0; i + 3 < p.size(); i += 2) piece(p[i], p[i + 1], p[i + 2] * 2 - p[i + 3], p[i + 2]);
            if (c.a().on("Closed") && p.size() >= 4) {
              const std::size_t last = p.size() / 2 * 2 - 2;
              piece(p[last], p[last + 1], p[0] * 2 - p[1], p[0]);
            }
            c.addResult({k.shape(), {}});
            if (p.size() % 2) c.print("The last point had no handle and was left out");
          }});
  add(r, {"InsertLineIntoCrv", {}, "Replace a stretch of a curve by a straight line", "Curves", Persona::All, {obj1("Curve", isCrv), pt("Start of the stretch"), pt("End of the stretch")}, [](CommandContext& c) {
            const Chain k(c.doc().get(c.object(0))->shape);
            double s = k.nearest(c.point(1)), t = k.nearest(c.point(2));
            if (std::abs(s - t) < 1e-9) throw GeometryError("pick two different places on the curve");
            if (s > t) std::swap(s, t);
            Chain n = k.part(0, s);
            n.append(Chain(geom::line(k.point(s), k.point(t)).shape));
            if (t < k.end() - 1e-12) n.append(k.part(t, k.end()));
            change(c, c.object(0), n.shape());
          }});
  add(r, {"MergeCrv", {"MergeCurves"}, "Make touching curves one curve without joints", "Curves", Persona::All, {objs("Curves that touch end to end", isCrv, 1)}, [](CommandContext& c) {
            const auto ids = c.objects(0);
            const TopoDS_Shape all = ids.size() == 1 ? c.shapes(0)[0] : geom::joinCurves(c.shapes(0), tolOf(c.doc())).shape;
            Handle(Geom_BSplineCurve) b = nurbs::wholeCurve(all);
            // Joints that are smooth lose their knots; corners stay.
            for (int i = b->LastUKnotIndex() - 1; i > b->FirstUKnotIndex(); --i)
              for (int m = b->Multiplicity(i) - 1; m >= 1; --m)
                if (!b->RemoveKnot(i, m, tolOf(c.doc()))) break;
            for (std::size_t i = 1; i < ids.size(); ++i) c.doc().remove(ids[i]);
            change(c, ids[0], nurbs::curveShape(b));
          }});
  add(r, {"ModifyRadius", {}, "Give circles and arcs another radius", "Curves", Persona::All, {objs("Circles and arcs", [](const Object& o) {
             Vec3 a, b;
             double q;
             return isCrv(o) && circleOf(o.shape, a, q, b);
           }), num("New radius")},
          [](CommandContext& c) {
            if (c.number(1) <= 0) throw GeometryError("the radius has to be more than zero");
            for (auto id : c.objects(0)) {
              Chain k(c.doc().get(id)->shape);
              for (auto& g : k.segs)
                if (auto ci = Handle(Geom_Circle)::DownCast(g.c); !ci.IsNull()) g.c = new Geom_Circle(ci->Position(), c.number(1));
              if (k.segs.size() > 1) throw GeometryError("only single circles and arcs can change their radius");
              change(c, id, k.shape());
            }
          }});
  InputSpec within = num("Tolerance", "0.1");
  within.options = {OptionSpec::number("MaxLength", "0", false), OptionSpec::number("MinLength", "0", false), OptionSpec::toggle("SimplifyInput", false)};   // 0: any length
  add(r, {"Convert", {"ConvertCurves"}, "Turn curves into lines, or into arcs and lines (MaxLength: no new piece longer than that)", "Curves", Persona::All,
          {objs("Curves to convert", isCrv), choice("Turn into", {"Arcs", "Lines"}, "Arcs"), within}, [](CommandContext& c) {
            const double tol = std::max(c.number(2), 1e-6);
            const double longest = std::max(0.0, c.a().num("MaxLength", 0));
            int pieces = 0;
            for (auto id : c.objects(0)) {
              const TopoDS_Shape in = c.doc().get(id)->shape;
              const Chain k(c.a().on("SimplifyInput") ? simplifiedCurve(in, tol) : in);
              Chain out;
              if (c.text(1) == "Lines") {
                auto p = k.polyline(tol);
                if (const double shortest = c.a().num("MinLength", 0); shortest > 0 && p.size() > 2) {
                  std::vector<Vec3> kept{p.front()};
                  for (std::size_t i = 1; i + 1 < p.size(); ++i)
                    if ((p[i] - kept.back()).length() >= shortest && (p.back() - p[i]).length() >= shortest) kept.push_back(p[i]);
                  kept.push_back(p.back());
                  p = std::move(kept);
                }
                for (std::size_t i = 1; i < p.size(); ++i) {
                  const double chord = (p[i] - p[i - 1]).length();
                  if (chord <= 1e-9) continue;
                  const int parts = longest > 0 ? std::clamp(int(std::ceil(chord / longest - 1e-9)), 1, 10000) : 1;
                  for (int j = 0; j < parts; ++j)
                    out.append(Chain(geom::line(p[i - 1] + (p[i] - p[i - 1]) * (double(j) / parts), p[i - 1] + (p[i] - p[i - 1]) * (double(j + 1) / parts)).shape));
                }
              } else {
                std::function<void(double, double, int)> fit = [&](double s, double t, int depth) {
                  const Vec3 a = k.point(s), b = k.point(t), m = k.point((s + t) / 2);
                  const bool flat = (m - a).cross(b - a).length() < 1e-9 * std::max(1.0, (b - a).dot(b - a));
                  Chain piece;
                  if ((b - a).length() > 1e-9) {
                    if (flat) piece = Chain(geom::line(a, b).shape);
                    else {
                      piece = Chain(geom::arc3pt(a, m, b).shape);
                      if ((piece.point(0) - a).length() > (piece.point(0) - b).length()) piece.reverse();
                    }
                  }
                  double worst = piece.segs.empty() ? 1e300 : 0;
                  for (int i = 1; i < 12 && worst < tol; ++i) {
                    const Vec3 p = k.point(s + (t - s) * i / 12);
                    worst = std::max(worst, (piece.point(piece.nearest(p)) - p).length());
                  }
                  if (longest > 0 && !piece.segs.empty() && geom::length(piece.shape()) > longest) worst = 1e300;
                  if (worst > tol && depth < 14) fit(s, (s + t) / 2, depth + 1), fit((s + t) / 2, t, depth + 1);
                  else if (!piece.segs.empty()) out.append(piece);
                };
                for (std::size_t i = 0; i < k.segs.size(); ++i) {
                  const bool simple = !Handle(Geom_Line)::DownCast(k.segs[i].c).IsNull() || !Handle(Geom_Circle)::DownCast(k.segs[i].c).IsNull();
                  if (simple) out.segs.push_back(k.segs[i]);
                  else {
                    const int n = std::max(1, k.segs[i].c->IsKind(STANDARD_TYPE(Geom_BSplineCurve)) ? Handle(Geom_BSplineCurve)::DownCast(k.segs[i].c)->NbKnots() - 1 : 2);
                    for (int j = 0; j < n; ++j) fit(double(i) + double(j) / n, double(i) + double(j + 1) / n, 0);
                  }
                }
              }
              pieces += int(out.segs.size());
              change(c, id, out.shape());
            }
            c.resultMessage = many(std::size_t(pieces), "piece");
          }});
  add(r, {"CreateRegions", {}, "Closed outlines of every area that curves enclose", "Curves", Persona::All, {objs("Curves that overlap or cross", isCrv), choice("Output", {"Curves", "Surfaces"}, "Curves")}, [](CommandContext& c) {
            for (auto& f : hatching::cells(c.shapes(0), c.cplane())) {
              if (c.text(1) == "Surfaces") c.addResult({f, {}});
              else for (auto& b : srf::dupBorder(f)) c.addResult({b, {}});
            }
            if (c.created.empty()) throw GeometryError("those curves enclose nothing");
          }});
  add(r, {"RibbonOffset", {}, "Offset a flat closed curve and fill the strip between with a surface", "Surfaces", Persona::Model, {obj1("Flat closed curve", isClosedCurveObj), num("Distance", "1")}, [](CommandContext& c) {
            const TopoDS_Shape s = c.shapes(0)[0];
            const auto pl = drafting::planeOf(s, c.cplane());
            if (!pl) throw GeometryError("the curve has to be flat");
            c.addResult(geom::planarSurface({s, geom::offsetCurve(s, c.number(1), *pl).shape}));
          }});
  add(r, {"Crv2View", {"CurveFrom2Views"}, "The curve in space that looks like two flat curves from their own sides", "Curves", Persona::Model, {obj1("First flat curve", isCrv), obj1("Second flat curve", isCrv)}, [](CommandContext& c) {
            const TopoDS_Shape a = c.shapes(0)[0], b = c.shapes(1)[0];
            const Plane pa = planeFor({a}, c.cplane()), pb = planeFor({b}, c.cplane());
            if (pa.normal().cross(pb.normal()).length() < 1e-6) throw GeometryError("the two curves have to lie in planes that face different ways");
            BBox box = geom::boundingBox(a);
            box.add(geom::boundingBox(b));
            const double len = box.diagonal() * 2 + 1;
            auto wall = [&](const TopoDS_Shape& s, const Vec3& n) { return srf::extrudeAlongCurve(s, geom::line({}, n * (2 * len)).shape); };
            auto from = [&](const TopoDS_Shape& s, const Vec3& n) { return geom::move({s, {}}, n * -len).shape; };
            std::vector<TopoDS_Shape> cut;
            for (auto& s : srf::intersect({wall(from(a, pa.normal()), pa.normal()), wall(from(b, pb.normal()), pb.normal())}))
              if (classify(s) == GeomKind::Curve) cut.push_back(s);
            if (cut.empty()) throw GeometryError("the two curves do not go together: nothing in space looks like both");
            for (auto& s : cut) c.addResult({s, {}});
          }});

  // ---- taking curves and surfaces apart
  add(r, {"ExtractControlPolygon", {}, "Polylines through the control points of curves and surfaces; the cage of a SubD", "Curves", Persona::All, {objs("Curves, surfaces or SubD", [](const Object& o) { return isCrv(o) || faceOne(o) || o.subd; })}, [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              if (o->subd) {
                c.addResult({mesh::toShape(subd::cageMesh(o->subd->cage)), {}});
              } else if (isCurve(*o)) {
                Handle(Geom_BSplineCurve) b = nurbs::wholeCurve(o->shape);
                std::vector<Vec3> p;
                for (int i = 1; i <= b->NbPoles(); ++i) p.push_back(occ::toVec(b->Pole(i)));
                c.addResult(geom::polyline(p));
              } else {
                Handle(Geom_BSplineSurface) s;
                nurbs::faceNurbs(o->shape, s);
                Mesh m;
                for (int i = 1; i <= s->NbUPoles(); ++i)
                  for (int j = 1; j <= s->NbVPoles(); ++j) m.v.push_back(occ::toVec(s->Pole(i, j)));
                const int nv = s->NbVPoles();
                for (int i = 0; i + 1 < s->NbUPoles(); ++i)
                  for (int j = 0; j + 1 < nv; ++j) m.f.push_back({i * nv + j, (i + 1) * nv + j, (i + 1) * nv + j + 1, i * nv + j + 1});
                c.addResult({mesh::toShape(m), {}});
              }
            }
          }});
  add(r, {"ExtractCurvatureGraph", {}, "The curvature graph of curves as lines and a curve", "Curves", Persona::All, {objs("Curves", isCrv), num("Scale", "100"), num("Hairs", "60")}, [](CommandContext& c) {
            for (auto& s : c.shapes(0)) {
              std::vector<Vec3> tips;
              // At Scale 100 the longest hair is a fifth of the curve's size, as the graph on screen is.
              auto comb = srf::curvatureComb(s, std::clamp(c.integer(2), 4, 5000), 1.0);
              double longest = 0;
              for (auto& [p, q] : comb) longest = std::max(longest, (q - p).length());
              const double k = longest > 1e-12 ? geom::boundingBox(s, true).diagonal() * 0.2 / longest * c.number(1) / 100 : 0;
              for (auto& [p, tip] : comb) {
                const Vec3 q = p + (tip - p) * k;
                if ((q - p).length() > 1e-9) c.addResult(geom::line(p, q));
                if (tips.empty() || (q - tips.back()).length() > 1e-9) tips.push_back(q);
              }
              if (tips.size() > 1) c.addResult(geom::polyline(tips));
            }
          }});
  add(r, {"ExtractLineTypeSegments", {"ExplodeLinetype"}, "Turn the dashes of curves into separate curves", "Curves", Persona::All, {objs("Dashed curves", isCrv)}, [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              const Linetype& lt = c.doc().linetypeOf(*o);
              if (lt.dashes.size() < 2) continue;
              const double k = c.doc().state().linetypeScale * o->plot.linetypeScale;
              const Chain ch(o->shape);
              const double all = ch.length();
              double sum = 0;
              for (double d : lt.dashes) sum += d * k;
              if (sum <= 1e-9 || all / sum > 20000) throw GeometryError("the dashes are too short to be made into curves");
              std::vector<TopoDS_Shape> bits;
              std::size_t i = 0;
              for (double at = 0; at < all - 1e-9; ++i) {
                const double d = lt.dashes[i % lt.dashes.size()] * k, to = std::min(at + d, all);
                if (i % 2 == 0) bits.push_back(d < 1e-9 ? geom::point(ch.point(ch.atLength(at))).shape : ch.part(ch.atLength(at), ch.atLength(to)).shape());
                at = std::max(to, at);
                if (d <= 0 && lt.dashes.size() == 1) break;
              }
              Object plain = *o;
              plain.plot.linetype = kContinuous;
              for (auto& b : bits) addLike(c, plain, b);
              c.doc().remove(id);
            }
            if (c.created.empty()) throw GeometryError("those curves are drawn with whole lines");
          }});
  add(r, {"ExtractPipedCurve", {}, "The centre line of pipes", "Curves", Persona::Model, {objs("Pipes", hasFaces)}, [](CommandContext& c) {
            for (auto& s : c.shapes(0)) {
              std::vector<TopoDS_Shape> lines;
              std::set<long> radii;
              for (TopExp_Explorer f(s, TopAbs_FACE); f.More(); f.Next()) {
                BRepAdaptor_Surface a(TopoDS::Face(f.Current()));
                if (a.GetType() == GeomAbs_Plane) continue;
                // Round one way: the centres of the rings are the line.
                for (bool ringIsU : {true, false}) {
                  const double r0 = ringIsU ? a.FirstUParameter() : a.FirstVParameter(), r1 = ringIsU ? a.LastUParameter() : a.LastVParameter();
                  const double l0 = ringIsU ? a.FirstVParameter() : a.FirstUParameter(), l1 = ringIsU ? a.LastVParameter() : a.LastUParameter();
                  auto at = [&](double ring, double along) { return occ::toVec(ringIsU ? a.Value(ring, along) : a.Value(along, ring)); };
                  std::vector<Vec3> centres;
                  double radius = -1;
                  bool ok = true;
                  const int n = a.GetType() == GeomAbs_Cylinder ? 1 : 24;
                  for (int i = 0; i <= n && ok; ++i) {
                    const double t = l0 + (l1 - l0) * i / n;
                    const Vec3 p = at(r0, t), q = at(r0 + (r1 - r0) / 3, t), w = at(r0 + (r1 - r0) * 2 / 3, t);
                    const Vec3 u = q - p, v = w - p, m = u.cross(v);
                    const double d = 2 * m.dot(m);
                    if (d < 1e-18) {
                      ok = false;
                      break;
                    }
                    const Vec3 ctr = p + (m.cross(u) * v.dot(v) + v.cross(m) * u.dot(u)) / d;
                    const double rad = (p - ctr).length();
                    if (radius < 0) radius = rad;
                    ok = std::abs(rad - radius) < 1e-3 * radius && std::abs((at(r0 + (r1 - r0) * 0.5, t) - ctr).length() - rad) < 1e-3 * rad;
                    centres.push_back(ctr);
                  }
                  if (ok && centres.size() > 1 && (centres.front() - centres[centres.size() / 2]).length() > 1e-6) {
                    lines.push_back(centres.size() == 2 ? geom::line(centres[0], centres[1]).shape : interpolated(centres));
                    break;
                  }
                }
              }
              if (lines.empty()) continue;
              // Faces that go round in halves give the same line twice.
              std::vector<TopoDS_Shape> once;
              for (auto& l : lines) {
                const Vec3 m = Chain(l).point(Chain(l).end() / 2);
                bool dup = false;
                for (auto& o : once) dup |= geom::distance(o, geom::point(m).shape) < 1e-3;
                if (!dup) once.push_back(l);
              }
              try {
                c.addResult(once.size() == 1 ? NamedShape{once[0], {}} : geom::joinCurves(once, 0.01));
              } catch (const std::exception&) {
                for (auto& o : once) c.addResult({o, {}});
              }
            }
            if (c.created.empty()) throw GeometryError("no round pipe among those");
          }});
  add(r, {"JoinCopy", {}, "Join copies of objects and keep the ones you picked", "General", Persona::All, {objs("Curves to join", isCrv, 2)}, [](CommandContext& c) { c.addResult(geom::joinCurves(c.shapes(0), tolOf(c.doc()))); }});

  // ---- curves and points on surfaces
  add(r, {"ShortPath", {"Geodesic"}, "Shortest curve between two points on a surface", "Curves", Persona::Model, {obj1("Surface", faceOne), pt("Start of the path"), pt("End of the path")}, [](CommandContext& c) {
            const TopoDS_Shape s = c.shapes(0)[0];
            Vec3 a = geom::closestPoint(s, c.point(1)), b = geom::closestPoint(s, c.point(2));
            if ((a - b).length() < 1e-6) throw GeometryError("pick two different points on the surface");
            Handle(Geom_BSplineSurface) n;
            nurbs::faceNurbs(s, n);
            // A string laid along the surface and pulled tight, coarse first and then finer.
            const gp_Pnt2d ua = nurbs::nearestParameters(n, occ::P(a)), ub = nurbs::nearestParameters(n, occ::P(b));
            std::vector<gp_Pnt2d> q;
            for (int i = 0; i <= 8; ++i) q.push_back(gp_Pnt2d(ua.X() + (ub.X() - ua.X()) * i / 8, ua.Y() + (ub.Y() - ua.Y()) * i / 8));
            double u0, u1, v0, v1;
            n->Bounds(u0, u1, v0, v1);
            auto at = [&](const gp_Pnt2d& p) { return occ::toVec(n->Value(p.X(), p.Y())); };
            for (int level = 0; level < 4; ++level) {
              for (int it = 0; it < 400; ++it) {
                double moved = 0;
                for (std::size_t i = 1; i + 1 < q.size(); ++i) {
                  gp_Pnt p;
                  gp_Vec du, dv;
                  n->D1(q[i].X(), q[i].Y(), p, du, dv);
                  const Vec3 d = (at(q[i - 1]) + at(q[i + 1])) * 0.5 - occ::toVec(p), x = occ::toVec(du), y = occ::toVec(dv);
                  const double E = x.dot(x), F = x.dot(y), G = y.dot(y), D = E * G - F * F;
                  if (D < 1e-18) continue;
                  const double su = (d.dot(x) * G - d.dot(y) * F) / D, sv = (d.dot(y) * E - d.dot(x) * F) / D;
                  const gp_Pnt2d to(std::clamp(q[i].X() + su, u0, u1), std::clamp(q[i].Y() + sv, v0, v1));
                  moved = std::max(moved, (at(to) - occ::toVec(p)).length());
                  q[i] = to;
                }
                if (moved < 1e-7) break;
              }
              if (level == 3) break;
              std::vector<gp_Pnt2d> f{q[0]};
              for (std::size_t i = 1; i < q.size(); ++i) f.push_back(gp_Pnt2d((q[i - 1].X() + q[i].X()) / 2, (q[i - 1].Y() + q[i].Y()) / 2)), f.push_back(q[i]);
              q = f;
            }
            std::vector<Vec3> p;
            for (auto& x : q) p.push_back(at(x));
            c.addResult({interpolated(p), {}});
            c.resultMessage = "Length " + fmt(geom::length(c.doc().get(c.created[0])->shape));
          }});
  add(r, {"OffsetNormal", {}, "Lift a curve off a surface by a distance", "Curves", Persona::Model, {obj1("Curve on the surface", isCrv), obj1("Surface", hasFaces), num("Height", "1")}, [](CommandContext& c) {
            const Chain k(c.shapes(0)[0]);
            const TopoDS_Shape s = c.shapes(1)[0];
            const std::vector<double> corners = k.kinks();
            auto lifted = [&](double l) {
              const Vec3 q = k.point(k.atLength(l));
              return q + srf::frameAt(s, q).normal * c.number(2);
            };
            if (corners.empty()) {
              const int n = std::clamp(int(k.segs.size()) * 16, 32, 400);
              const bool ring = k.closed();
              std::vector<Vec3> p;
              for (int i = 0; i < n + (ring ? 0 : 1); ++i) p.push_back(lifted(k.length() * i / n));
              c.addResult(geom::interpCurve(p, ring));
              return;
            }
            // A curve with corners is lifted piece by piece, so that the corners stay sharp.
            BRepBuilderAPI_MakeWire wire;
            for (std::size_t i = 0; i < k.segs.size(); ++i) {
              const double from = k.length(0, double(i)), span = k.length(double(i), double(i + 1));
              if (span < 1e-9) continue;
              std::vector<Vec3> p;
              for (int j = 0; j <= 32; ++j) p.push_back(lifted(from + span * j / 32));
              for (TopExp_Explorer e(geom::interpCurve(p, false).shape, TopAbs_EDGE); e.More(); e.Next()) wire.Add(TopoDS::Edge(e.Current()));
            }
            if (!wire.IsDone()) throw GeometryError("the lifted pieces do not meet at a corner of the surface");
            const TopoDS_Shape joined = wire.Wire();
            c.addResult({joined, {}});
          }});
  add(r, {"PointsFromUV", {}, "Points on a surface at U and V values", "Points", Persona::Model, {obj1("Surface", faceOne), num("U"), num("V"), choice("Values", {"Normalized", "Parameters"}, "Normalized")}, [](CommandContext& c) {
            Handle(Geom_BSplineSurface) s;
            nurbs::faceNurbs(c.shapes(0)[0], s);
            double u0, u1, v0, v1, u = c.number(1), v = c.number(2);
            s->Bounds(u0, u1, v0, v1);
            if (c.text(3) == "Normalized") u = u0 + (u1 - u0) * u, v = v0 + (v1 - v0) * v;
            if (u < u0 - 1e-9 || u > u1 + 1e-9 || v < v0 - 1e-9 || v > v1 + 1e-9) throw GeometryError("that is off the surface: U runs from " + fmt(u0) + " to " + fmt(u1) + ", V from " + fmt(v0) + " to " + fmt(v1));
            c.addResult(geom::point(occ::toVec(s->Value(u, v))));
          }});
  add(r, {"DrapePt", {}, "Points of a grid dropped onto objects", "Points", Persona::Model, {objs("Objects to drop onto", hasFaces), pt("First corner"), pt("Other corner"), num("Spacing", "10")}, [](CommandContext& c) {
            const Plane& pl = c.cplane();
            const Vec3 a = c.point(1), b = c.point(2), d = b - a, n = pl.normal();
            const double w = d.dot(pl.xAxis), h = d.dot(pl.yAxis), step = c.number(3);
            if (step <= 0) throw GeometryError("the spacing has to be more than zero");
            const int nx = int(std::abs(w) / step + 1e-9), ny = int(std::abs(h) / step + 1e-9);
            if (double(nx + 1) * (ny + 1) > 100000) throw GeometryError("that would make more than 100,000 points");
            std::vector<TopoDS_Shape> s = c.shapes(0);
            BBox box;
            for (auto& x : s) box.add(geom::boundingBox(x));
            box.add(a);
            const double top = box.diagonal() * 2 + 1;
            std::vector<std::unique_ptr<IntCurvesFace_ShapeIntersector>> hit;
            for (auto& x : s) hit.push_back(std::make_unique<IntCurvesFace_ShapeIntersector>()), hit.back()->Load(x, 1e-6);
            for (int i = 0; i <= nx; ++i)
              for (int j = 0; j <= ny; ++j) {
                const Vec3 p = a + pl.xAxis * (std::copysign(step, w) * i) + pl.yAxis * (std::copysign(step, h) * j) + n * top;
                double best = 1e300;
                for (auto& x : hit) {
                  x->PerformNearest(gp_Lin(occ::P(p), occ::D(-n)), 0, 1e30);
                  if (x->IsDone() && x->NbPnt() > 0) best = std::min(best, x->WParameter(1));
                }
                if (best < 1e299) c.addResult(geom::point(p - n * best));
              }
            if (c.created.empty()) throw GeometryError("the grid lies beside the objects");
            c.resultMessage = many(c.created.size(), "point");
          }});
  add(r, {"Bounce", {}, "Path of a ray that bounces off surfaces", "Curves", Persona::Model, {objs("Surfaces to bounce off", hasFaces), pt("Start of the ray"), pt("Direction of the ray"), num("Most bounces", "10")}, [](CommandContext& c) {
            Vec3 p = c.point(1), d = (c.point(2) - p).normalized();
            if (d.length() < 0.5) throw GeometryError("the ray needs a direction");
            const auto s = c.shapes(0);
            BBox box;
            for (auto& x : s) box.add(geom::boundingBox(x));
            box.add(p);
            std::vector<Vec3> path{p};
            const int most = std::clamp(c.integer(3), 1, 10000);
            for (int i = 0; i < most; ++i) {
              double best = 1e300;
              Vec3 normal;
              for (auto& x : s) {
                IntCurvesFace_ShapeIntersector h;
                h.Load(x, 1e-7);
                h.Perform(gp_Lin(occ::P(p), occ::D(d)), 1e-5, 1e30);
                for (int k = 1; h.IsDone() && k <= h.NbPnt(); ++k)
                  if (h.WParameter(k) > 1e-5 && h.WParameter(k) < best) best = h.WParameter(k), normal = srf::frameAt(h.Face(k), occ::toVec(h.Pnt(k))).normal;
              }
              if (best > 1e299) break;
              p = p + d * best;
              path.push_back(p);
              d = (d - normal * (2 * d.dot(normal))).normalized();
            }
            const int n = int(path.size()) - 1;
            if (n < most) path.push_back(p + d * box.diagonal());   // on its way out
            c.addResult(geom::polyline(path));
            c.resultMessage = many(std::size_t(n), "bounce");
          }});
  auto soft = [&](const std::string& name, const std::string& help, bool surface) {
    CommandDef d;
    d.name = name, d.group = "Transform", d.help = help;
    d.inputs = {obj1(surface ? "Surface" : "Curve"), pt("Point to move"), pt("Point to move to")};
    d.next = [surface](const Answers& a) -> Next {
      std::vector<Opt> o{Opt::number("Distance", "20"), Opt::toggle("FixEnds", true), Opt::toggle("Copy", false)};
      if (surface) o.push_back(Opt::list("Direction", {"Any", "Normal", "Vertical"}, "Any"));
      if (!a.has("obj")) return keyed(obj1(surface ? "Surface to edit" : "Curve to edit", [surface](const Object& x) { return surface ? faceOne(x) || x.kind() == GeomKind::Mesh : isCrv(x); }), "obj");
      if (!a.has("from")) {
        auto s = keyed(pt("Point on it to move"), "from", o);
        s.onShape = surface && mesh::of(a.doc.get(a.object("obj"))->shape) ? TopoDS_Shape{} : shapeOfRef(a.doc, a.object("obj"));
        return s;
      }
      if (!a.has("to")) return keyed(pt("Point to move it to"), "to", o);
      return std::nullopt;
    };
    auto make = [surface](const Answers& a) {
      auto o = a.doc.get(a.object("obj"));
      const Vec3 from = geom::closestPoint(o->shape, a.point("from"));
      Vec3 by = a.point("to") - from;
      if (surface && a.opt("Direction") != "Any" && !a.opt("Direction").empty()) {
        if (a.opt("Direction") == "Normal" && mesh::of(o->shape)) throw GeometryError("Direction=Normal is for surfaces");
        const Vec3 n = a.opt("Direction") == "Normal" ? srf::frameAt(o->shape, from).normal : a.cplane.normal();
        by = n * by.dot(n);
      }
      const double reach = a.num("Distance", 20);
      if (reach <= 0) throw GeometryError("the distance has to be more than zero");
      auto fall = [](double t) { return t >= 1 ? 0.0 : (1 - t * t) * (1 - t * t); };
      if (!surface) return softCurve(o->shape, from, by, reach, a.on("FixEnds"));
      const std::function<Vec3(const Vec3&)> pull = [=](const Vec3& p) { return p + by * fall((p - from).length() / reach); };
      if (a.on("FixEnds"))  // the edges of a single untrimmed surface stay where they are
        if (TopoDS_Shape held = srf::deformInside(o->shape, pull, 32); !held.IsNull()) return held;
      return srf::deform(o->shape, pull, 32);
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) {
      if (c.a().isPoint("to")) out.shapes.push_back(make(c.a()));
    };
    d.run = [make](CommandContext& c) {
      const Answers a = c.a();
      const TopoDS_Shape s = make(a);
      if (a.on("Copy")) addLike(c, *c.doc().get(a.object("obj")), s);
      else change(c, a.object("obj"), s);
    };
    add(r, d);
  };
  soft("SoftEditCrv", "Pull a place on a curve; the curve around it follows less and less", false);
  soft("SoftEditSrf", "Pull a place on a surface; the surface around it follows less and less", true);

  // ---- telling
  auto tell = [&](const std::string& name, const std::string& help, std::vector<InputSpec> in, CommandFn run) {
    CommandDef d{name, {}, help, "Analyze", Persona::All, std::move(in), std::move(run)};
    d.modifiesDocument = false;
    add(r, d);
  };
  tell("Domain", "The parameter range of a curve or surface", {obj1("Curve or surface", [](const Object& o) { return isCrv(o) || faceOne(o); })}, [](CommandContext& c) {
    auto o = c.doc().get(c.object(0));
    if (isCurve(*o)) {
      Handle(Geom_BSplineCurve) b = nurbs::wholeCurve(o->shape);
      c.resultMessage = "Domain " + fmt(b->FirstParameter(), 6) + " to " + fmt(b->LastParameter(), 6);
    } else {
      Handle(Geom_BSplineSurface) s;
      nurbs::faceNurbs(o->shape, s);
      double u0, u1, v0, v1;
      s->Bounds(u0, u1, v0, v1);
      c.resultMessage = "U " + fmt(u0, 6) + " to " + fmt(u1, 6) + ", V " + fmt(v0, 6) + " to " + fmt(v1, 6);
    }
  });
  tell("PointDeviation", "How far points are from a surface, curve or mesh", {objs("Points", [](const Object& o) { return o.kind() == GeomKind::Point && !o.annotation; }), objs("Surfaces, curves or meshes to measure to", [](const Object& o) { return notMesh(o) || o.kind() == GeomKind::Mesh; })}, [](CommandContext& c) {
    std::vector<double> d;
    const auto to = c.shapes(1);
    for (auto& s : c.shapes(0))
      for (TopExp_Explorer v(s, TopAbs_VERTEX); v.More(); v.Next()) {
        const Vec3 p = occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(v.Current())));
        double best = 1e300;
        for (auto& t : to) best = std::min(best, (geom::closestPoint(t, p) - p).length());
        d.push_back(best);
      }
    double sum = 0, sq = 0, most = 0;
    for (double x : d) sum += x, most = std::max(most, x);
    const double mean = sum / double(d.size());
    for (double x : d) sq += (x - mean) * (x - mean);
    c.resultMessage = many(d.size(), "point") + ": average distance " + fmt(mean, 4) + ", largest " + fmt(most, 4) + ", spread " + fmt(std::sqrt(sq / double(d.size())), 4);
  });
  tell("DraftAnglePoint", "The draft angle of a surface at a point, against the construction plane", {obj1("Surface or solid", hasFaces), pt("Point on it")}, [](CommandContext& c) {
    const TopoDS_Shape s = c.shapes(0)[0];
    const Vec3 n = srf::frameAt(s, c.point(1)).normal;
    c.resultMessage = "Draft angle " + fmt(std::asin(std::clamp(n.dot(c.cplane().normal()), -1.0, 1.0)) * 180 / kPi, 3) + " degrees";
  });
  tell("Calc", "A calculator: 2*(3+4)^2, sqrt(2), sin(30); ans is the last answer", {text("Expression")}, [](CommandContext& c) {
    const std::string s = c.text(0);
    Calculator k{s, 0, lastAnswer};
    lastAnswer = k.all();
    c.resultMessage = "= " + fmt(lastAnswer, 10);
  });
  tell("CalcRPN", "A calculator that takes numbers first and signs after: 3 4 + 2 *", {text("Numbers and signs")}, [](CommandContext& c) {
    std::vector<double> st;
    std::istringstream is(c.text(0));
    std::string w;
    while (is >> w) {
      if (w.size() == 1 && std::string("+-*/^").find(w) != std::string::npos) {
        if (st.size() < 2) throw GeometryError("a sign needs two numbers before it");
        const double b = st.back();
        st.pop_back();
        double& a = st.back();
        if (w == "/" && b == 0) throw GeometryError("that divides by zero");
        a = w == "+" ? a + b : w == "-" ? a - b : w == "*" ? a * b : w == "/" ? a / b : std::pow(a, b);
      } else {
        Calculator k{w, 0, lastAnswer};
        st.push_back(k.all());
      }
    }
    if (st.empty()) throw GeometryError("type numbers first, then signs");
    lastAnswer = st.back();
    c.resultMessage = "= " + fmt(lastAnswer, 10);
  });
}

}  // namespace ak
