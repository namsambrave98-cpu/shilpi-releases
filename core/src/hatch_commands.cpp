// Akriti core: Hatch and the commands that change hatches.
#include <akriti/annotation.hpp>
#include <akriti/plotting.hpp>

#include "xform.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>

namespace ak {

using namespace cmdutil;
using xf::keyed;
using Next = std::optional<InputSpec>;
using Opt = OptionSpec;

namespace {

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
  if (now)
    for (auto& x : o) x.remember = false;
  return o;
}
std::optional<Color> background(const Answers& a) {
  if (!a.on("Background")) return std::nullopt;
  return Color::fromHex(a.opt("BackgroundColour"), Color{255, 255, 255});
}
double scaleOf(const Answers& a) {
  double s = a.num("Scale", 1);
  if (s <= 0) throw GeometryError("the hatch scale must be more than 0");
  return s;
}

// The areas a Hatch fills, each with its holes.
std::vector<TopoDS_Shape> areas(const Answers& a) {
  if (a.has("in")) {
    std::vector<TopoDS_Shape> curves;
    for (auto& [id, o] : a.doc.state().objects) {
      if (a.has("obj")) {
        auto ids = a.objects("obj");
        if (std::none_of(ids.begin(), ids.end(), [&, id = id](ObjectId k) { return refObject(k) == id; })) continue;
      } else if (!a.doc.isVisible(*o) || o->annotation || hatching::isHatch(*o) || !isCurve(*o)) {
        continue;
      }
      auto pl = drafting::planeOf(o->shape, a.cplane);
      bool line = !pl;  // a straight line lies in many planes
      if (line || std::abs(pl->normal().dot(a.cplane.normal())) > 0.9999) curves.push_back(o->shape);
    }
    auto cs = hatching::cells(curves, a.cplane);
    std::set<std::size_t> in;
    for (auto& p : a.points("in")) {
      auto i = hatching::cellAt(cs, p, a.cplane);
      if (!i) throw GeometryError("a picked point is not inside any closed area");
      in.insert(*i);
    }
    std::vector<TopoDS_Shape> out;
    for (auto i : in) out.push_back(cs[i]);
    if (a.on("CombineRegions") && out.size() > 1) return {hatching::joined(out)};
    return out;
  }
  std::vector<TopoDS_Shape> curves, out;
  for (auto id : a.objects("obj")) {
    auto s = shapeOfRef(a.doc, id);
    if (classify(s) == GeomKind::Curve) curves.push_back(s);
    else
      for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) out.push_back(e.Current());
  }
  if (a.on("AllRegions") && !curves.empty()) {
    for (auto& c : hatching::cells(curves, a.cplane)) out.push_back(c);
  } else if (!curves.empty()) {
    for (auto& f : hatching::region(curves)) out.push_back(f);
  }
  return out;
}

Vec3 baseOf(const Answers& a) { return a.has("base") ? a.point("base") : a.cplane.origin; }

std::vector<Object> make(const Answers& a) {
  std::vector<Object> out;
  for (auto& s : areas(a)) {
    Object o = hatching::make(a.doc, s, a.opt("Pattern").empty() ? "Hatch1" : a.opt("Pattern"), scaleOf(a), a.num("Rotation", 0), baseOf(a), a.cplane, background(a));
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
        o.drafting->hatch = hatching::pattern(a.doc, a.opt("Pattern")).name;
        f.scale = scaleOf(a), f.angle = a.num("Rotation", f.angle), f.background = background(a);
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

  // ---- patterns from a file
  addCmd({"ImportHatchPatterns", {"HatchImport"}, "Add hatch patterns from a pattern file (.pat)", "Drafting", Persona::All,
          {text("Pattern file"), choice("The file is in", {"Inches", "Millimetres"}, "Millimetres")},
          [](CommandContext& c) {
            std::ifstream f(c.text(0));
            if (!f) throw GeometryError("could not open " + c.text(0));
            const double k = c.text(1) == "Inches" ? 25.4 : 1;
            std::vector<HatchPattern> got;
            std::string l;
            while (std::getline(f, l)) {
              if (auto p = l.find(';'); p != std::string::npos) l.erase(p);
              while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
              if (l.empty()) continue;
              if (l[0] == '*') {
                HatchPattern p;
                p.name = l.substr(1, l.find(',') == std::string::npos ? std::string::npos : l.find(',') - 1);
                got.push_back(p);
                continue;
              }
              if (got.empty()) continue;
              std::vector<double> v;
              std::stringstream ss(l);
              for (std::string t; std::getline(ss, t, ',');) v.push_back(std::strtod(t.c_str(), nullptr));
              if (v.size() < 5) continue;
              HatchLine h;
              h.angleDeg = v[0], h.baseX = v[1] * k, h.baseY = v[2] * k, h.offsetX = v[3] * k, h.offsetY = v[4] * k;
              for (std::size_t i = 5; i < v.size(); ++i) h.dashes.push_back(std::abs(v[i]) * k);
              if (std::abs(h.offsetY) > 1e-9) got.back().lines.push_back(h);
            }
            std::erase_if(got, [](auto& p) { return p.lines.empty(); });
            if (got.empty()) throw GeometryError("there are no hatch patterns in that file");
            int n = 0;
            c.doc().editState("Hatch patterns", [&](Document::State& s) {
              for (auto& p : got) {
                std::erase_if(s.hatches, [&](auto& h) { return h.name == p.name; });
                s.hatches.push_back(p), ++n;
              }
            });
            c.resultMessage = std::to_string(n) + (n == 1 ? " pattern added" : " patterns added");
          }});
}

}  // namespace ak
