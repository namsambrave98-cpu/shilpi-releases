// Akriti core: Hatch and the commands that change hatches.
#include <akriti/annotation.hpp>
#include <akriti/plotting.hpp>

#include "xform.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>

namespace ak {

using namespace cmdutil;
using xf::keyed;
using Next = std::optional<InputSpec>;
using Opt = OptionSpec;

namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
std::string num9(double v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.9g", v);
  return b;
}
bool fillable(const Object& o) {
  if (o.annotation || hatching::isHatch(o)) return false;
  if (isCurve(o)) return drafting::isClosed(o.shape);
  return hasFaces(o) && drafting::planeOf(o.shape, {}).has_value();
}
InputSpec hatches(const std::string& p) { return objs(p, [](const Object& o) { return hatching::isHatch(o) && o.drafting->fill; }); }

std::vector<Opt> looks(const Answers& a, const Object* now = nullptr) {
  auto names = hatching::patterns(a.doc);
  std::string pat = now ? now->drafting->hatch : "Hatch1";
  if (std::find(names.begin(), names.end(), pat) == names.end()) names.push_back(pat);
  std::vector<Opt> o{Opt::list("Pattern", names, pat), Opt::number("Rotation", now ? num9(now->drafting->fill->angle) : "45").as("Rotation, degrees"),
                     Opt::number("Scale", now ? num9(now->drafting->fill->scale) : "1"),
                     Opt::toggle("Background", now && now->drafting->fill->background).as("Colour behind the pattern"),
                     Opt::text("BackgroundColour", now && now->drafting->fill->background ? now->drafting->fill->background->toHex() : "#ffffff").as("Its colour")};
  const HatchGradient g = now && now->drafting->fill->gradient ? *now->drafting->fill->gradient : HatchGradient{HatchGradient::Linear, {{0, {40, 110, 190}}, {1, {255, 255, 255}}}, {}, {}, 1, false};
  o.push_back(Opt::list("Gradient", {"None", "Linear", "Radial"}, !now || !now->drafting->fill->gradient ? "None" : g.kind == HatchGradient::Radial ? "Radial" : "Linear").as("Colours that run into one another"));
  std::string all;
  for (auto& [t, c] : g.stops) all += (all.empty() ? "" : " ") + c.toHex();
  o.push_back(Opt::text("Colours", all).as("Gradient colours, two or more"));
  o.push_back(Opt::number("Repeat", num9(g.repeat)).as("Times the colours are repeated"));
  o.push_back(Opt::toggle("Reflect", g.reflect).as("Every other time backwards"));
  for (std::size_t i = o.size() - 4; i < o.size(); ++i) o[i].remember = false;   // a pattern asked for next time is not hidden by it
  o.push_back(Opt::toggle("Outline", now && now->drafting->fill->border).as("Draw the outline too"));
  if (now)
    for (auto& x : o) x.remember = false;
  return o;
}
std::optional<Color> background(const Answers& a) {
  if (!a.on("Background")) return std::nullopt;
  return Color::fromHex(a.opt("BackgroundColour"), Color{255, 255, 255});
}
// The gradient asked for, over the area: along the rotation of the pattern, or from its middle outwards.
std::optional<HatchGradient> gradientOf(const Answers& a, const HatchFill& f, const HatchGradient* now = nullptr) {
  const std::string kind = a.opt("Gradient");
  if (kind.empty() || kind == "None") return std::nullopt;
  HatchGradient g;
  g.kind = kind == "Radial" ? HatchGradient::Radial : HatchGradient::Linear;
  std::stringstream ss(a.opt("Colours"));
  std::vector<Color> cs;
  for (std::string s; ss >> s;) cs.push_back(Color::fromHex(s));
  if (cs.size() < 2) throw GeometryError("a gradient needs two or more colours, such as #286ebe #ffffff");
  for (std::size_t i = 0; i < cs.size(); ++i) g.stops.push_back({double(i) / double(cs.size() - 1), cs[i]});
  if (now && now->stops.size() == g.stops.size())
    for (std::size_t i = 0; i < cs.size(); ++i) g.stops[i].first = now->stops[i].first;
  g.repeat = a.num("Repeat", 1), g.reflect = a.on("Reflect");
  if (g.repeat <= 0) throw GeometryError("the number of repeats must be more than 0");
  if (now && now->kind == g.kind) {
    g.from = now->from, g.to = now->to;
    return g;
  }
  const double t = f.angle * kPi / 180;
  const Vec3 d = f.plane.xAxis * std::cos(t) + f.plane.yAxis * std::sin(t);
  const BBox b = geom::boundingBox(f.region, true);
  const Vec3 c = b.center();
  double lo = 1e300, hi = -1e300;
  for (int i = 0; i < 8; ++i) {
    const Vec3 q{i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z};
    lo = std::min(lo, (q - c).dot(d)), hi = std::max(hi, (q - c).dot(d));
  }
  g.from = g.kind == HatchGradient::Radial ? c : c + d * lo, g.to = c + d * hi;
  return g;
}
double scaleOf(const Answers& a) {
  double s = a.num("Scale", 1);
  if (s <= 0) throw GeometryError("the hatch scale must be more than 0");
  return s;
}

// The areas a Hatch fills, each with its holes, and what it follows.
struct Area {
  TopoDS_Shape shape;
  std::optional<HatchSource> source;
};
std::vector<Area> areas(const Answers& a) {
  auto follows = [&](const TopoDS_Shape& s, const std::vector<ObjectId>& from, bool cells) {
    Area r{s, {}};
    try {
      auto k = hatching::sourceOf(a.doc, s, from, cells);
      if (!k.ids.empty()) r.source = k;
    } catch (const std::exception&) {  // it is filled, and stands alone
    }
    return r;
  };
  if (a.has("in")) {
    std::vector<TopoDS_Shape> curves;
    std::vector<ObjectId> from;
    for (auto& [id, o] : a.doc.state().objects) {
      if (a.has("obj")) {
        auto ids = a.objects("obj");
        if (std::none_of(ids.begin(), ids.end(), [&, id = id](ObjectId k) { return refObject(k) == id; })) continue;
      } else if (!a.doc.isVisible(*o) || o->annotation || hatching::isHatch(*o) || !isCurve(*o)) {
        continue;
      }
      auto pl = drafting::planeOf(o->shape, a.cplane);
      bool line = !pl;  // a straight line lies in many planes
      if (line || std::abs(pl->normal().dot(a.cplane.normal())) > 0.9999) curves.push_back(o->shape), from.push_back(id);
    }
    auto cs = hatching::cells(curves, a.cplane);
    std::set<std::size_t> in;
    for (auto& p : a.points("in")) {
      auto i = hatching::cellAt(cs, p, a.cplane);
      if (!i) throw GeometryError("a picked point is not inside any closed area");
      in.insert(*i);
    }
    std::vector<Area> out;
    for (auto i : in) out.push_back(follows(cs[i], from, true));
    if (a.on("CombineRegions") && out.size() > 1) {
      Area all;
      std::vector<TopoDS_Shape> parts;
      HatchSource s;
      bool known = true;
      s.cells = true;
      for (auto& o : out) {
        parts.push_back(o.shape), known &= o.source.has_value();
        if (!o.source) continue;
        s.seeds.push_back(o.source->seeds[0]);
        for (auto id : o.source->ids)
          if (std::find(s.ids.begin(), s.ids.end(), id) == s.ids.end()) s.ids.push_back(id);
      }
      all.shape = hatching::joined(parts);
      if (known) all.source = s;
      return {all};
    }
    return out;
  }
  std::vector<TopoDS_Shape> curves;
  std::vector<ObjectId> from;
  std::vector<Area> out;
  for (auto id : a.objects("obj")) {
    auto s = shapeOfRef(a.doc, id);
    if (classify(s) == GeomKind::Curve) curves.push_back(s), from.push_back(id);
    else
      for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) out.push_back(follows(e.Current(), {id}, false));
  }
  if (a.on("AllRegions") && !curves.empty()) {
    for (auto& c : hatching::cells(curves, a.cplane)) out.push_back(follows(c, from, true));
  } else if (!curves.empty()) {
    for (auto& f : hatching::region(curves)) out.push_back(follows(f, from, false));
  }
  return out;
}

Vec3 baseOf(const Answers& a) { return a.has("base") ? a.point("base") : a.cplane.origin; }

std::vector<Object> make(const Answers& a) {
  std::vector<Object> out;
  for (auto& s : areas(a)) {
    const bool shaded = !a.opt("Gradient").empty() && a.opt("Gradient") != "None";
    Object o = hatching::make(a.doc, s.shape, shaded ? "Solid" : a.opt("Pattern").empty() ? "Hatch1" : a.opt("Pattern"), scaleOf(a), a.num("Rotation", 0), baseOf(a), a.cplane, background(a));
    HatchFill& f = *o.drafting->fill;
    f.source = s.source, f.gradient = gradientOf(a, f), f.border = a.on("Outline");
    if (f.border) hatching::rebuild(a.doc, o);
    o.layer = a.doc.state().currentLayer;
    out.push_back(o);
  }
  if (out.empty()) throw GeometryError("there is no closed area to fill");
  return out;
}

// Working a pattern out at every frame would be slow; the last preview is kept while nothing changes.
struct Kept {
  std::string key, wrong;
  std::vector<TopoDS_Shape> shapes;
};
std::string keyOf(const Answers& a) {
  std::string k;
  for (auto& [n, v] : a.options()) k += n + "=" + v + ";";
  for (auto id : a.objects("obj")) k += std::to_string(id) + "r" + std::to_string(a.doc.get(refObject(id)) ? a.doc.get(refObject(id))->revision : 0) + ",";
  for (const char* n : {"in", "base"})
    for (auto& p : a.points(n)) k += num9(p.x) + "," + num9(p.y) + "," + num9(p.z) + ";";
  return k;
}
void preview(const Answers& a, CommandPreview& out, Kept& kept, const std::function<std::vector<Object>()>& f) {
  auto key = keyOf(a);
  if (key != kept.key) {
    kept = {key, "", {}};
    try {
      for (auto& o : f()) kept.shapes.push_back(o.shape);
    } catch (const std::exception& e) {
      kept.wrong = e.what();
    }
  }
  out.shapes = kept.shapes;
  out.label = kept.wrong;
}

}  // namespace

void registerHatchCommands(CommandRegistry& r) {
  auto addCmd = [&](CommandDef d) { r.add(std::move(d)); };

  {
    CommandDef d;
    d.name = "Hatch", d.aliases = {"H"}, d.group = "Drafting", d.help = "Fill closed curves, flat surfaces, or areas you click in, with a pattern";
    auto pick = [] {
      auto s = objs("Select closed curves or flat surfaces", fillable);
      s.acceptEdges = false, s.acceptFaces = true;
      return s;
    };
    d.inputs = {pick()};
    d.next = [pick](const Answers& a) -> Next {
      const bool inside = a.on("Boundary");
      if (inside && !a.has("in")) {
        auto s = keyed(pts("Click inside the areas to fill", 1), "in", {Opt::toggle("CombineRegions", false).as("Make one hatch")});
        s.rubberBand = false;
        return s;
      }
      if (!inside && !a.has("obj")) return keyed(pick(), "obj", {Opt::action("Boundary"), Opt::toggle("AllRegions", false)});
      if (a.on("BasePoint") && !a.has("base")) return keyed(pt("Base point of the pattern"), "base");
      if (!a.has("ok")) {
        auto o = looks(a);
        if (!a.has("base")) o.push_back(Opt::action("BasePoint").as("Choose the base point"));
        auto s = keyed(xf::accept(o, "Choose the pattern, then press Enter"), "ok");
        s.window = true;
        return s;
      }
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      for (auto& o : make(c.a())) c.created.push_back(c.doc().add(o));
    };
    auto kept = std::make_shared<Kept>();
    d.preview = [kept](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (a.has("obj") || a.has("in")) preview(a, out, *kept, [&] { return make(a); });
    };
    addCmd(d);
  }

  // ---- HatchEdit: pattern, scale, rotation and background of hatches there are
  {
    CommandDef d;
    d.name = "HatchEdit", d.aliases = {"EditHatch"}, d.group = "Drafting", d.help = "Change the pattern, scale, rotation or background of hatches";
    d.inputs = {hatches("Select hatches")};
    d.next = [](const Answers& a) -> Next {
      if (!a.has("obj")) return keyed(hatches("Select hatches"), "obj");
      if (!a.has("ok")) {
        auto s = keyed(xf::accept(looks(a, a.doc.get(a.object("obj")).get()), "Change the hatch, then press Enter"), "ok");
        s.window = true;
        return s;
      }
      return std::nullopt;
    };
    auto changed = [](const Answers& a) {
      std::vector<Object> out;
      for (auto id : a.objects("obj")) {
        Object o = *a.doc.get(id);
        auto& f = *o.drafting->fill;
        // What was not changed stays as each of them has it.
        const Object& first = *a.doc.get(a.object("obj"));
        const HatchFill& g = *first.drafting->fill;
        const bool same = o.id == first.id;
        const std::string pattern = hatching::pattern(a.doc, a.opt("Pattern")).name;
        if (same || lower(pattern) != lower(hatching::pattern(a.doc, first.drafting->hatch).name)) o.drafting->hatch = pattern;
        if (const double s = scaleOf(a); same || std::abs(s - g.scale) > 1e-8 * std::abs(g.scale)) f.scale = s;
        if (const double r = a.num("Rotation", g.angle); same || std::abs(r - g.angle) > 1e-8) f.angle = r;
        if (auto b = background(a); same || b != g.background) f.background = b;
        if (a.on("Outline") != g.border || same) f.border = a.on("Outline");
        const auto now = gradientOf(a, g, g.gradient ? &*g.gradient : nullptr);
        if (same) f.gradient = now;
        else if (now != g.gradient) f.gradient = gradientOf(a, f, f.gradient ? &*f.gradient : nullptr);
        if (f.gradient) o.drafting->hatch = "Solid";
        hatching::rebuild(a.doc, o);
        out.push_back(o);
      }
      return out;
    };
    d.run = [changed](CommandContext& c) {
      for (auto& o : changed(c.a())) c.doc().replace(o.id, o), c.created.push_back(o.id);
    };
    auto kept = std::make_shared<Kept>();
    d.preview = [kept, changed](CommandContext& c, CommandPreview& out) {
      auto a = c.a();
      if (a.has("obj") && !a.opt("Pattern").empty()) preview(a, out, *kept, [&] { return changed(a); });
    };
    addCmd(d);
  }
  auto edit = [](CommandContext& c, const std::vector<ObjectId>& ids, const std::function<void(HatchFill&)>& f) {
    for (auto id : ids) {
      Object o = *c.doc().get(id);
      f(*o.drafting->fill);
      hatching::rebuild(c.doc(), o);
      c.doc().replace(id, o);
      c.created.push_back(id);
    }
  };
  addCmd({"HatchBase", {}, "Move the point hatch patterns start from", "Drafting", Persona::All, {hatches("Select hatches"), pt("New base point")},
          [edit](CommandContext& c) {
            edit(c, c.objects(0), [&](HatchFill& f) { f.plane.origin = c.point(1) - f.plane.normal() * (c.point(1) - f.plane.origin).dot(f.plane.normal()); });
          }});
  addCmd({"HatchScale", {}, "Set the scale of hatches", "Drafting", Persona::All, {hatches("Select hatches"), num("Pattern scale", "1")},
          [edit](CommandContext& c) {
            if (c.number(1) <= 0) throw GeometryError("the hatch scale must be more than 0");
            edit(c, c.objects(0), [&](HatchFill& f) { f.scale = c.number(1); });
          }});
  addCmd({"HatchRotation", {}, "Set the rotation of hatches", "Drafting", Persona::All, {hatches("Select hatches"), num("Rotation in degrees", "0")},
          [edit](CommandContext& c) { edit(c, c.objects(0), [&](HatchFill& f) { f.angle = c.number(1); }); }});
  addCmd({"HatchBoundary", {"DupHatchBoundary"}, "Curves round hatches", "Drafting", Persona::All, {hatches("Select hatches")},
          [](CommandContext& c) {
            for (auto id : c.objects(0))
              for (auto& w : srf::dupBorder(c.doc().get(id)->drafting->fill->region)) c.addResult({w, {}}, "");
          }});

  addCmd({"MatchHatch", {}, "Give hatches the pattern, scale, rotation and colours of another", "Drafting", Persona::All,
          {hatches("Select hatches to change"), obj1("Select the hatch to match", [](const Object& o) { return hatching::isHatch(o) && o.drafting->fill; })},
          [](CommandContext& c) {
            const Object src = *c.doc().get(c.object(1));
            const HatchFill& s = *src.drafting->fill;
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(id);
              if (o.id == src.id) continue;
              HatchFill& f = *o.drafting->fill;
              o.drafting->hatch = src.drafting->hatch;
              f.scale = s.scale, f.angle = s.angle, f.background = s.background, f.border = s.border, f.gradient = s.gradient;
              if (f.gradient) {                          // over the same part of its own area
                const BBox p = geom::boundingBox(s.region, true), q = geom::boundingBox(f.region, true);
                const Vec3 by = q.center() - p.center();
                const double k = p.diagonal() > 1e-9 ? q.diagonal() / p.diagonal() : 1;
                for (Vec3* v : {&f.gradient->from, &f.gradient->to}) *v = q.center() + (*v + by - q.center()) * k;
              }
              hatching::rebuild(c.doc(), o);
              c.doc().replace(id, o);
              c.created.push_back(id);
            }
          }});
  auto own = [](const Document& d) {
    std::vector<std::string> n;
    for (auto& h : d.state().hatches) n.push_back(h.name);
    if (n.empty()) throw GeometryError("this file has no hatch patterns of its own; ImportHatchPatterns brings some in");
    return n;
  };
  {
    CommandDef d;
    d.name = "RenameHatchPattern", d.group = "Drafting", d.help = "Give a hatch pattern of this file another name";
    d.inputs = {choice("Pattern", {"Hatch1"}, ""), text("New name")};
    d.next = [own](const Answers& a) -> Next {
      if (!a.has("name")) return keyed(choice("Pattern", own(a.doc), ""), "name");
      if (!a.has("to")) return keyed(text("New name"), "to");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      const std::string from = c.a().text("name"), to = c.a().text("to");
      if (to.empty()) throw GeometryError("the pattern needs a name");
      for (auto& n : hatching::patterns(c.doc()))
        if (lower(n) == lower(to) && n != from) throw GeometryError("there is a pattern called " + n + " already");
      c.doc().editState("Hatch patterns", [&](Document::State& s) {
        for (auto& h : s.hatches)
          if (h.name == from) h.name = to;
      });
      for (auto id : c.doc().objectIds()) {
        auto o = c.doc().get(id);
        if (!hatching::isHatch(*o) || o->drafting->hatch != from) continue;
        Object n = *o;
        n.drafting->hatch = to;
        c.doc().replace(id, n);
      }
    };
    addCmd(d);
  }
  {
    CommandDef d;
    d.name = "DeleteHatchPattern", d.group = "Drafting", d.help = "Take a hatch pattern that nothing is drawn with out of this file";
    d.inputs = {choice("Pattern", {"Hatch1"}, "")};
    d.next = [own](const Answers& a) -> Next {
      if (!a.has("name")) return keyed(choice("Pattern", own(a.doc), ""), "name");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      const std::string name = c.a().text("name");
      int used = 0;
      for (auto& [id, o] : c.doc().state().objects) used += hatching::isHatch(*o) && o->drafting->hatch == name;
      if (used) throw GeometryError(std::to_string(used) + (used == 1 ? " hatch is" : " hatches are") + " drawn with it; give them another pattern first");
      c.doc().editState("Hatch patterns", [&](Document::State& s) { std::erase_if(s.hatches, [&](auto& h) { return h.name == name; }); });
    };
    addCmd(d);
  }

  // ---- patterns from a file
  addCmd({"ImportHatchPatterns", {"HatchImport"}, "Add hatch patterns from a pattern file (.pat)", "Drafting", Persona::All,
          {text("Pattern file"), choice("The file is in", {"Inches", "Millimetres"}, "Millimetres"), text("Patterns to take (* for all)", "*")},
          [](CommandContext& c) {
            std::ifstream f(c.text(0));
            if (!f) throw GeometryError("could not open " + c.text(0));
            const double k = c.text(1) == "Inches" ? 25.4 : 1;
            auto got = hatching::readPatterns(f, k);
            if (const std::string which = lower(c.text(2)); which != "*" && !which.empty()) {
              std::set<std::string> names;
              std::stringstream ss(which);
              for (std::string n; std::getline(ss, n, ',');) {
                n.erase(0, std::min(n.find_first_not_of(' '), n.size()));
                while (!n.empty() && n.back() == ' ') n.pop_back();
                names.insert(n);
              }
              std::string there;
              for (auto& p : got) there += (there.empty() ? "" : ", ") + p.name;
              std::erase_if(got, [&](auto& p) { return !names.count(lower(p.name)); });
              if (got.empty()) throw GeometryError("no pattern of that name is in the file (" + there + ")");
            }
            if (got.empty()) throw GeometryError("there are no hatch patterns in that file");
            int n = 0;
            c.doc().editState("Hatch patterns", [&](Document::State& s) {
              for (auto& p : got) {
                std::erase_if(s.hatches, [&](auto& h) { return h.name == p.name; });
                s.hatches.push_back(p), ++n;
              }
            });
            // What was drawn with a pattern of that name is drawn again.
            for (auto id : c.doc().objectIds()) {
              auto o = c.doc().get(id);
              if (!hatching::isHatch(*o) || !o->drafting->fill || std::none_of(got.begin(), got.end(), [&](auto& p) { return p.name == o->drafting->hatch; })) continue;
              Object h = *o;
              try {
                hatching::rebuild(c.doc(), h);
              } catch (const GeometryError& e) {
                c.print("One hatch stays as it was: " + std::string(e.what()));
                continue;
              }
              c.doc().replace(id, h);
            }
            c.resultMessage = std::to_string(n) + (n == 1 ? " pattern added" : " patterns added");
          }});
}

}  // namespace ak
