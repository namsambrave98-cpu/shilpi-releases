// Animations: see animation.hpp. Commands SetTurntableAnimation and the others.
#include <akriti/animation.hpp>

#include "xform.hpp"

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Wire.hxx>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace ak::animation {

using nlohmann::json;

namespace {
Vec3 along(const Adaptor3d_Curve& c, double f) {
  const double l = GCPnts_AbscissaPoint::Length(c);
  GCPnts_AbscissaPoint p(c, std::clamp(f, 0.0, 1.0) * l, c.FirstParameter());
  return occ::toVec(c.Value(p.IsDone() ? p.Parameter() : c.FirstParameter()));
}
Vec3 along(const TopoDS_Shape& s, double f) {
  if (TopExp_Explorer w(s, TopAbs_WIRE); w.More()) return along(BRepAdaptor_CompCurve(TopoDS::Wire(w.Current())), f);
  if (TopExp_Explorer e(s, TopAbs_EDGE); e.More()) return along(BRepAdaptor_Curve(TopoDS::Edge(e.Current())), f);
  throw GeometryError("the path of the animation is not a curve");
}
// Days since 1 January 1970 and back (the civil calendar).
long dayNumber(const int d[3]) {
  const int y = d[0] - (d[1] <= 2), era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = unsigned(y - era * 400), doy = unsigned((153 * (d[1] + (d[1] > 2 ? -3 : 9)) + 2) / 5 + d[2] - 1), doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return long(era) * 146097 + long(doe) - 719468;
}
void dateOf(long z, int d[3]) {
  z += 719468;
  const long era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = unsigned(z - era * 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
  d[2] = int(doy - (153 * mp + 2) / 5 + 1), d[1] = int(mp < 10 ? mp + 3 : mp - 9), d[0] = int(long(yoe) + era * 400 + (d[1] <= 2));
}
}  // namespace

Animation get(const Document& doc) {
  Animation a;
  const auto it = doc.state().notes.find("render.animation");
  if (it == doc.state().notes.end()) return a;
  const auto j = json::parse(it->second, nullptr, false);
  if (!j.is_object()) return a;
  a.kind = Animation::Kind(std::clamp(j.value("kind", 0), 0, 5)), a.frames = std::clamp(j.value("frames", 36), 1, 100000), a.camera = j.value("camera", ObjectId(0)), a.target = j.value("target", ObjectId(0)), a.turn = j.value("turn", 360.0);
  const auto f = j.value("from", std::vector<int>{}), t = j.value("to", std::vector<int>{});
  if (f.size() == 3) std::copy(f.begin(), f.end(), a.from);
  if (t.size() == 3) std::copy(t.begin(), t.end(), a.to);
  a.hour = j.value("hour", 8.0), a.until = j.value("until", 18.0);
  return a;
}

void set(Document& doc, const Animation& a) {
  doc.setNote("render.animation", json{{"kind", int(a.kind)}, {"frames", a.frames}, {"camera", a.camera}, {"target", a.target}, {"turn", a.turn}, {"from", {a.from[0], a.from[1], a.from[2]}}, {"to", {a.to[0], a.to[1], a.to[2]}}, {"hour", a.hour}, {"until", a.until}}.dump());
}

Frame frame(const Document& doc, const Animation& a, int i) {
  Frame f;
  if (a.kind == Animation::None) throw GeometryError("set an animation up first: SetTurntableAnimation, SetPathAnimation, SetFlythroughAnimation, SetOneDaySunAnimation or SetSeasonalSunAnimation");
  i = std::clamp(i, 0, a.frames - 1);
  const double t = a.frames > 1 ? double(i) / (a.frames - 1) : 0;
  auto path = [&](ObjectId id) {
    const auto o = doc.get(id);
    if (!o) throw GeometryError("the curve of the animation is gone");
    return o->shape;
  };
  if (a.kind == Animation::Turntable) f.turn = a.turn * i / a.frames;   // the last picture is one step before the first
  if (a.kind == Animation::Path) f.eye = along(path(a.camera), t), f.target = along(path(a.target), t);
  if (a.kind == Animation::Flythrough) {
    const auto s = path(a.camera);
    f.eye = along(s, t);
    const Vec3 ahead = t < 0.98 ? along(s, t + 0.02) - *f.eye : *f.eye - along(s, t - 0.02);
    f.target = *f.eye + (ahead.length() > 1e-9 ? ahead.normalized() : Vec3{1, 0, 0}) * std::max(ahead.length() * 5, 1.0);
  }
  if (a.kind == Animation::OneDay || a.kind == Animation::Seasonal) {
    auto s = lighting::sun(doc);
    s.on = true, s.byHand = false;
    int d[3] = {a.from[0], a.from[1], a.from[2]};
    s.hours = a.hour;
    if (a.kind == Animation::OneDay) s.hours = a.hour + (a.until - a.hour) * t;
    else dateOf(std::lround(dayNumber(a.from) + (dayNumber(a.to) - dayNumber(a.from)) * t), d);
    s.year = d[0], s.month = d[1], s.day = d[2];
    char b[60];
    const int mins = int(std::lround(s.hours * 60));
    std::snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d", d[0], d[1], d[2], mins / 60, mins % 60);
    f.sun = s, f.label = b;
  }
  return f;
}

}  // namespace ak::animation

namespace ak {

using namespace cmdutil;
using animation::Animation;

namespace {
void readDay(const std::string& s, int d[3]) {
  if (std::sscanf(s.c_str(), "%d-%d-%d", &d[0], &d[1], &d[2]) != 3 || d[1] < 1 || d[1] > 12 || d[2] < 1 || d[2] > 31) throw GeometryError("give the day as 2026-06-21");
}
int frames(const CommandContext& c, std::size_t i) {
  const int n = c.integer(i);
  if (n < 2 || n > 100000) throw GeometryError("give 2 pictures or more");
  return n;
}
const char* kNext = "PlayAnimation shows it, RecordAnimation makes the pictures";
}  // namespace

void registerAnimationCommands(CommandRegistry& r) {
  add(r, {"SetTurntableAnimation", {}, "An animation that goes once round the model", "Render", Persona::Model, {num("Number of pictures", "72")}, [](CommandContext& c) {
            Animation a;
            a.kind = Animation::Turntable, a.frames = frames(c, 0);
            animation::set(c.doc(), a), c.resultMessage = kNext;
          }});
  add(r, {"SetPathAnimation", {}, "An animation with the camera on one curve, looking at a point that goes along another", "Render", Persona::Model, {obj1("Curve for the camera", isCurve), obj1("Curve for what it looks at", isCurve), num("Number of pictures", "100")}, [](CommandContext& c) {
            Animation a;
            a.kind = Animation::Path, a.camera = refObject(c.object(0)), a.target = refObject(c.object(1)), a.frames = frames(c, 2);
            animation::set(c.doc(), a), c.resultMessage = kNext;
          }});
  add(r, {"SetFlythroughAnimation", {}, "An animation that flies along a curve, looking ahead", "Render", Persona::Model, {obj1("Curve for the camera", isCurve), num("Number of pictures", "100")}, [](CommandContext& c) {
            Animation a;
            a.kind = Animation::Flythrough, a.camera = refObject(c.object(0)), a.frames = frames(c, 1);
            animation::set(c.doc(), a), c.resultMessage = kNext;
          }});
  add(r, {"SetOneDaySunAnimation", {}, "An animation of the shadows through one day; Sun says where on Earth", "Render", Persona::Model, {text("Day", "2026-06-21"), num("From hour", "7"), num("To hour", "19"), num("Minutes between pictures", "15")}, [](CommandContext& c) {
            Animation a;
            a.kind = Animation::OneDay, readDay(c.text(0), a.from), a.hour = std::clamp(c.number(1), 0.0, 24.0), a.until = std::clamp(c.number(2), 0.0, 24.0);
            if (!(a.until > a.hour) || !(c.number(3) > 0)) throw GeometryError("the last hour comes after the first, with some minutes between pictures");
            a.frames = std::clamp(int(std::lround((a.until - a.hour) * 60 / c.number(3))) + 1, 2, 100000);
            animation::set(c.doc(), a), c.resultMessage = std::to_string(a.frames) + " pictures. " + kNext;
          }});
  add(r, {"SetSeasonalSunAnimation", {}, "An animation of the shadows at one hour through the year; Sun says where on Earth", "Render", Persona::Model, {text("First day", "2026-01-01"), text("Last day", "2026-12-31"), num("Hour", "12"), num("Days between pictures", "7")}, [](CommandContext& c) {
            Animation a;
            a.kind = Animation::Seasonal, readDay(c.text(0), a.from), readDay(c.text(1), a.to), a.hour = std::clamp(c.number(2), 0.0, 24.0);
            const long n = animation::dayNumber(a.to) - animation::dayNumber(a.from);
            if (n <= 0 || !(c.number(3) > 0)) throw GeometryError("the last day comes after the first, with some days between pictures");
            a.frames = std::clamp(int(std::lround(n / c.number(3))) + 1, 2, 100000);
            animation::set(c.doc(), a), c.resultMessage = std::to_string(a.frames) + " pictures. " + kNext;
          }});
}

}  // namespace ak
