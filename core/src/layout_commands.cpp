// Layout commands: pages, details, what each detail shows, and printing to PDF.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/layers.hpp>
#include <akriti/layouts.hpp>
#include <akriti/sheet_templates.hpp>

#include "command_helpers.hpp"

#include <gp_Ax3.hxx>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace ak {

using namespace cmdutil;

namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

LayoutId need(const Document& d, const std::string& name) {
  if (name.empty() || name == "-") {
    if (d.view().layout) return d.view().layout;
    if (d.state().layouts.size() == 1) return d.state().layouts[0].id;
    throw GeometryError("name the layout, or open it first");
  }
  auto* l = layouts::byName(d, name);
  if (!l) throw GeometryError("there is no layout called " + name);
  return l->id;
}

// "A3" or "420x297"; named sizes lie down or stand up as asked, typed ones stay as typed.
void parseSize(const std::string& t, bool landscape, double& w, double& h) {
  for (auto& s : layouts::pageSizes())
    if (lower(s.name) == lower(t)) {
      w = landscape ? s.height : s.width, h = landscape ? s.width : s.height;
      return;
    }
  double a = 0, b = 0;
  char unit[8] = "";
  if (std::sscanf(lower(t).c_str(), "%lfx%lf%7s", &a, &b, unit) < 2) throw GeometryError("type a size as A3, or as width x height: 420x297 in mm, 17x11in, 42x29.7cm");
  const std::string u = unit;
  const double mm = u.empty() || u == "mm" ? 1 : u == "cm" ? 10 : u == "m" ? 1000 : u == "in" || u == "inch" || u == "\"" ? 25.4 : 0;
  if (!mm) throw GeometryError("a page is measured in mm, cm, m or in: " + t);
  w = a * mm, h = b * mm;
}

// "*" = every layout; "-" = the open one; else names or numbers with commas, "2-5" for a run of them. A name in
// double quotes, or one that is a layout's whole name, may have commas in it.
std::vector<LayoutId> manyLayouts(const Document& d, const std::string& t) {
  std::vector<LayoutId> out;
  const auto& all = d.state().layouts;
  auto put = [&](LayoutId id) {
    if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
  };
  if (t == "*") {
    for (auto& l : all) put(l.id);
    return out;
  }
  if (auto* l = layouts::byName(d, t)) return {l->id};
  std::vector<std::string> parts(1);
  bool quoted = false;
  for (char c : t)
    if (c == '\'' || c == '"') quoted = !quoted;
    else if (c == ',' && !quoted) parts.emplace_back();
    else parts.back() += c;
  for (auto& s : parts) {
    while (!s.empty() && s.front() == ' ') s.erase(0, 1);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    int a = 0, b = 0, used = 0;
    if (!layouts::byName(d, s) && std::sscanf(s.c_str(), "%d-%d%n", &a, &b, &used) == 2 && used == int(s.size())) {
      if (a < 1 || b < a || b > int(all.size())) throw GeometryError("there are " + std::to_string(all.size()) + " layouts, not " + s);
      for (int i = a; i <= b; ++i) put(all[std::size_t(i - 1)].id);
    } else {
      put(need(d, s));
    }
  }
  return out;
}

// Files a page may be printed to; anything else becomes a PDF.
std::string printPath(std::string p) {
  const std::string l = lower(p);
  for (const char* e : {".pdf", ".svg", ".png", ".jpg", ".jpeg"})
    if (l.size() > std::strlen(e) && l.compare(l.size() - std::strlen(e), std::string::npos, e) == 0) return p;
  return p + ".pdf";
}
bool isPdf(const std::string& p) { return lower(p).ends_with(".pdf"); }

void needPage(const Document& d) {
  if (!d.view().layout || d.view().detail) throw GeometryError("open a layout first: details sit on a page");
}

void notLocked(const DetailView& v) {
  if (v.locked) throw GeometryError("the detail is locked; DetailUnlock frees it");
}

bool isDetail(const Object& o) { return o.detail.has_value(); }

ObjectId activeDetail(const Document& d) {
  if (!d.view().detail) throw GeometryError("go into a detail first: double-click it, or use EnterDetail");
  return d.view().detail;
}

InputSpec views(const std::string& prompt) {
  return choice(prompt, {"Top", "Bottom", "Front", "Back", "Right", "Left", "Perspective", "Isometric"}, "Top");
}

// Model to page through a parallel detail, as a scaled move: what was seen in the detail
// lies on the page in the same place.
gp_Trsf throughDetail(const Object& detail) {
  const DetailView& v = *detail.detail;
  if (!v.isParallel()) throw GeometryError("only a parallel detail has a scale to go through");
  const auto a = layouts::axesOf(v);
  const auto f = layouts::frameOf(detail);
  gp_Trsf t, s, m;
  t.SetTransformation(gp_Ax3(occ::P(v.target), occ::D(-a.dir), occ::D(a.right)));
  s.SetScale(gp_Pnt(0, 0, 0), 1 / v.scale);
  m.SetTranslation(gp_Vec(f.cx(), f.cy(), 0));
  return m * s * t;
}

}  // namespace

void registerLayoutCommands(CommandRegistry& r) {
  // ---- pages
  add(r, {"-Layout", {}, "A new page to print on, with details already placed", "Layout", Persona::All,
          {text("Name (- for the next Page number)", "-"), text("Size: A4 to A0, Letter ... or width x height, 420x297 or 17x11in", "A3"),
           choice("Which way", {"Landscape", "Portrait"}, "Landscape"), choice("Details", {"0", "1", "2", "3", "4"}, "1"),
           choice("Where the views go", {"ThirdAngle", "FirstAngle"}, "FirstAngle")},
          [](CommandContext& c) {
            layouts::NewLayout w;
            if (c.text(0) != "-") w.name = c.text(0);
            parseSize(c.text(1), c.text(2) == "Landscape", w.width, w.height);
            w.details = std::stoi(c.text(3));
            w.thirdAngle = c.text(4) == "ThirdAngle";
            LayoutId id = layouts::create(c.doc(), w);
            c.doc().setView({id, 0});
            c.resultMessage = c.doc().layout(id)->name + " made";
          }});
  add(r, {"SetLayout", {"SetActiveLayout"}, "Go to a layout by name or number, or back to the model", "Layout", Persona::All,
          {text("Layout, or Model")},
          [](CommandContext& c) {
            if (lower(c.text(0)) == "model") c.doc().setView({});
            else c.doc().setView({need(c.doc(), c.text(0)), 0});
          },
          false});
  add(r, {"CopyLayout", {}, "A copy of a page with everything on it", "Layout", Persona::All,
          {text("Layout (- for the open one)", "-"), text("Name of the copy (- for a free one)", "-")},
          [](CommandContext& c) {
            LayoutId id = layouts::copy(c.doc(), need(c.doc(), c.text(0)), c.text(1) == "-" ? "" : c.text(1));
            c.doc().setView({id, 0});
            c.resultMessage = c.doc().layout(id)->name + " made";
          }});
  add(r, {"DeleteLayout", {}, "Delete a page and what is on it", "Layout", Persona::All, {text("Layout (- for the open one)", "-")},
          [](CommandContext& c) {
            LayoutId id = need(c.doc(), c.text(0));
            std::string name = c.doc().layout(id)->name;
            if (c.doc().view().layout == id) c.doc().setView({});
            layouts::remove(c.doc(), id);
            c.resultMessage = name + " deleted";
          }});
  add(r, {"RenameLayout", {}, "Give a page another name", "Layout", Persona::All,
          {text("Layout (- for the open one)", "-"), text("New name")},
          [](CommandContext& c) { layouts::rename(c.doc(), need(c.doc(), c.text(0)), c.text(1)); }});
  add(r, {"MoveLayout", {}, "Move a page up or down the list", "Layout", Persona::All,
          {text("Layout (- for the open one)", "-"), num("Places (up is minus)", "1")},
          [](CommandContext& c) { layouts::move(c.doc(), need(c.doc(), c.text(0)), c.integer(1)); }});
  add(r, {"-LayoutProperties", {}, "Change a page's size", "Layout", Persona::All,
          {text("Layout (- for the open one)", "-"), text("Size: A4 to A0, Letter ... or width x height in mm"),
           choice("Which way", {"Landscape", "Portrait"}, "Landscape")},
          [](CommandContext& c) {
            LayoutId id = need(c.doc(), c.text(0));
            double w = 0, h = 0;
            parseSize(c.text(1), c.text(2) == "Landscape", w, h);
            layouts::resize(c.doc(), id, w, h);
          }});

  // ---- details
  {
    CommandDef d;
    d.name = "Detail", d.help = "A window on the page that shows the model", d.group = "Layout";
    d.inputs = {pt("First corner of the detail"), pt("Other corner"), views("View")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      const std::vector<OptionSpec> opts = {OptionSpec::toggle("Center", false, false).as("From its centre"), OptionSpec::text("Scale", "Fit", false).as("Scale: Fit, 1:50, 1/4\"=1'")};
      const bool centre = a.on("Center");
      InputSpec s;
      if (!a.has("a")) s = pt(centre ? "Centre of the detail" : "First corner of the detail"), s.key = "a";
      else if (!a.has("b")) s = pt(centre ? "Corner of the detail" : "Other corner"), s.key = "b";
      else if (!a.has("view")) return s = views("View"), s.key = "view", s;
      else return std::nullopt;
      s.options = opts;
      return s;
    };
    d.run = [](CommandContext& c) {
      needPage(c.doc());
      const Answers a = c.a();
      const Vec3 p = a.point("a"), q = a.point("b");
      const layouts::Rect f = a.on("Center") ? layouts::Rect{2 * p.x - q.x, 2 * p.y - q.y, q.x, q.y} : layouts::Rect{p.x, p.y, q.x, q.y};
      double scale = 0;
      if (const std::string t = a.opt("Scale"); lower(t) != "fit" && !t.empty()) {
        scale = layouts::readScale(t) / unitToMm(c.doc().state().units);
        if (scale <= 0) throw GeometryError("type the scale as 1:50, 2:1 or 1/4\"=1'-0\", or Fit: " + t);
      }
      c.created.push_back(layouts::addDetail(c.doc(), c.doc().view().layout, f, a.text("view"), scale));
    };
    add(r, std::move(d));
  }
  add(r, {"FromDetail", {"ProjectedDetail"}, "A detail beside another, showing the view that belongs on that side, at the same scale and in line with it", "Layout", Persona::All,
          {obj1("Detail to start from", isDetail), pt("Where the new detail goes: right, left, above or below"),
           choice("Projection", {"FirstAngle", "ThirdAngle"}, "FirstAngle")},
          [](CommandContext& c) {
            needPage(c.doc());
            const Vec3 p = c.point(1);
            const ObjectId id = layouts::addProjectedDetail(c.doc(), c.object(0), p.x, p.y, c.text(2) == "ThirdAngle");
            c.created.push_back(id);
            const DetailView& v = *c.doc().get(id)->detail;
            c.resultMessage = v.title + " at " + layouts::scaleText(v, unitToMm(c.doc().state().units));
          }});
  add(r, {"DetailScale", {}, "The scale of details: a length on the page and what it is in the model", "Layout", Persona::All,
          {objs("Details", isDetail), paper(num("mm on the page", "1")), num("Length in the model")},
          [](CommandContext& c) {
            double p = c.number(1), m = c.number(2);
            if (!(p > 0 && m > 0)) throw GeometryError("both lengths must be more than 0");
            for (auto id : c.objects(0)) {
              if (!c.doc().get(id)->detail->isParallel()) throw GeometryError("a perspective detail has no scale; give it a parallel view");
              notLocked(*c.doc().get(id)->detail);
              layouts::editDetail(c.doc(), id, "Detail scale", [&](DetailView& v) { v.scale = m / p; });
            }
            c.resultMessage = "Scale " + layouts::scaleText(*c.doc().get(c.objects(0)[0])->detail, unitToMm(c.doc().state().units));
          }});
  add(r, {"DetailDrawingScale", {}, "Give details a scale as it is written on a drawing: 1:50, 2:1, 1/4\"=1'-0\"", "Layout", Persona::All,
          {objs("Details", isDetail), text("Scale: 1:50, 2:1 or 1/4\"=1'", "1:1")},
          [](CommandContext& c) {
            const double k = layouts::readScale(c.text(1));
            if (k <= 0) throw GeometryError("type the scale as 1:50, 2:1 or 1/4\"=1'-0\": " + c.text(1));
            for (auto id : c.objects(0)) {
              const DetailView& was = *c.doc().get(id)->detail;
              if (!was.isParallel()) throw GeometryError("a perspective detail has no scale; give it a parallel view");
              notLocked(was);
              layouts::editDetail(c.doc(), id, "Detail scale", [&](DetailView& v) { v.scale = k / unitToMm(c.doc().state().units); });
            }
            c.resultMessage = "Scale " + layouts::scaleText(*c.doc().get(c.objects(0)[0])->detail, unitToMm(c.doc().state().units));
          }});
  add(r, {"DetailLock", {}, "Lock details, so their view and scale stay as they are", "Layout", Persona::All, {objs("Details", isDetail)},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) layouts::editDetail(c.doc(), id, "Lock detail", [](DetailView& v) { v.locked = true; });
          }});
  add(r, {"DetailUnlock", {}, "Unlock details", "Layout", Persona::All, {objs("Details", isDetail)},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) layouts::editDetail(c.doc(), id, "Unlock detail", [](DetailView& v) { v.locked = false; });
          }});
  add(r, {"DetailProjection", {}, "The view a detail shows", "Layout", Persona::All, {objs("Details", isDetail), views("View")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto f = layouts::frameOf(*c.doc().get(id));
              layouts::editDetail(c.doc(), id, "Detail view", [&](DetailView& v) {
                notLocked(v);
                const double keep = v.scale;
                const bool was = v.isParallel();
                layouts::setView(v, c.text(1));
                layouts::fit(c.doc(), v, f.width(), f.height());
                if (was && v.isParallel()) v.scale = std::max(keep, 1e-9);
              });
            }
          }});
  add(r, {"DetailDisplay", {}, "How a detail draws the model, on screen and in print", "Layout", Persona::All,
          {objs("Details", isDetail), choice("Display mode", {"Wireframe", "Hidden", "Technical", "Shaded", "Ghosted", "Rendered"}, "Hidden")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) layouts::editDetail(c.doc(), id, "Detail display", [&](DetailView& v) { v.display = c.text(1); });
          }});
  add(r, {"ZoomDetail", {}, "Fit the model in details, at a usual scale", "Layout", Persona::All, {objs("Details", isDetail)},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto f = layouts::frameOf(*c.doc().get(id));
              layouts::editDetail(c.doc(), id, "Zoom detail", [&](DetailView& v) {
                notLocked(v);
                layouts::fit(c.doc(), v, f.width(), f.height());
              });
            }
          }});
  add(r, {"EnterDetail", {"EnableDetail"}, "Work on the model inside a detail (double-clicking it does the same)", "Layout", Persona::All,
          {obj1("Detail", isDetail)},
          [](CommandContext& c) { c.doc().setView({c.doc().get(c.object(0))->space, c.object(0)}); }, false});
  add(r, {"EnablePage", {"LeaveDetail"}, "Go back from a detail to the page", "Layout", Persona::All, {},
          [](CommandContext& c) { c.doc().setView({c.doc().view().layout, 0}); }, false});
  add(r, {"SelDetail", {}, "Select every detail on the page", "Selection", Persona::All, {},
          [](CommandContext& c) {
            std::vector<ObjectId> ids;
            for (auto& o : layouts::detailsOn(c.doc(), c.doc().view().layout))
              if (c.doc().isSelectable(*o)) ids.push_back(o->id);
            c.doc().selectOnly(ids);
            c.resultMessage = std::to_string(ids.size()) + (ids.size() == 1 ? " detail" : " details");
          },
          false});

  // ---- what a detail shows
  add(r, {"HideInDetail", {}, "Hide objects in the active detail only", "Layout", Persona::All, {objs("Objects to hide in this detail")},
          [](CommandContext& c) {
            ObjectId d = activeDetail(c.doc());
            layouts::editDetail(c.doc(), d, "Hide in detail", [&](DetailView& v) {
              for (auto id : c.objects(0)) v.hidden.insert(refObject(id));
            });
            c.doc().clearSelection();
          }});
  add(r, {"HideInOtherDetails", {}, "Hide objects in every other detail of the page, so that they show in the active one only", "Layout", Persona::All,
          {objs("Objects to hide in the other details")},
          [](CommandContext& c) {
            const ObjectId here = activeDetail(c.doc());
            int n = 0;
            for (auto& d : layouts::detailsOn(c.doc(), c.doc().view().layout)) {
              if (d->id == here) continue;
              layouts::editDetail(c.doc(), d->id, "Hide in detail", [&](DetailView& v) {
                for (auto id : c.objects(0)) v.hidden.insert(refObject(id));
              });
              ++n;
            }
            c.resultMessage = n ? "Hidden in " + std::to_string(n) + (n == 1 ? " other detail" : " other details") : "There is no other detail on this page";
          }});
  add(r, {"ShowInDetail", {}, "Show again everything hidden in the active detail", "Layout", Persona::All, {},
          [](CommandContext& c) {
            layouts::editDetail(c.doc(), activeDetail(c.doc()), "Show in detail", [](DetailView& v) { v.hidden.clear(); });
          }});
  InputSpec hidden = objs("Objects to show in this detail");
  hidden.anyState = true;
  add(r, {"ShowSelectedInDetail", {}, "Show some of the objects hidden in the active detail", "Layout", Persona::All, {hidden},
          [](CommandContext& c) {
            layouts::editDetail(c.doc(), activeDetail(c.doc()), "Show in detail", [&](DetailView& v) {
              for (auto id : c.objects(0)) v.hidden.erase(refObject(id));
            });
          }});
  add(r, {"HideLayersInDetail", {}, "Turn off the layers of the picked objects in the active detail only", "Layout", Persona::All,
          {objs("Objects on the layers to hide")},
          [](CommandContext& c) {
            activeDetail(c.doc());
            std::set<LayerId> ids;
            for (auto id : c.objects(0)) ids.insert(c.doc().get(refObject(id))->layer);
            layers::editOverride(c.doc(), c.doc().view(), {ids.begin(), ids.end()}, [](LayerOverride& o) { o.visible = false; });
            c.doc().clearSelection();
          }});
  add(r, {"ShowLayersInDetail", {}, "Turn layers on again in the active detail", "Layout", Persona::All,
          {text("Layers, * for all of them", "*")},
          [](CommandContext& c) {
            activeDetail(c.doc());
            std::vector<LayerId> ids;
            for (auto& l : c.doc().state().layers)
              if (c.text(0) == "*" || layers::matches(c.doc().layerPath(l.id), c.text(0))) ids.push_back(l.id);
            layers::editOverride(c.doc(), c.doc().view(), ids, [](LayerOverride& o) {
              if (o.visible && !*o.visible) o.visible.reset();
            });
          }});

  // ---- title blocks and the page's own words
  add(r, {"AddTitleBlock", {}, "A border and a title block on a layout, filled in from the layout's text, the file and the page", "Layout", Persona::All,
          {text("Layouts: - for the open one, * for all, or names with commas", "-")},
          [](CommandContext& c) {
            for (auto id : manyLayouts(c.doc(), c.text(0)))
              for (auto o : layouts::addTitleBlock(c.doc(), id)) c.created.push_back(o);
            c.resultMessage = "Fill it in with LayoutUserText (one page) or TitleBlock (the whole file)";
          }});
  add(r, {"LayoutUserText", {}, "Words kept with a layout: Title, DrawingNo, Revision ... or any of your own. Texts read them with %<LayoutUserText(\"Title\")>%", "Layout", Persona::All,
          {text("Layouts: - for the open one, * for all, or names with commas", "-"), text("Key"), text("Value (- takes the word away)", "-")},
          [](CommandContext& c) {
            const auto ids = manyLayouts(c.doc(), c.text(0));
            if (ids.empty()) throw GeometryError("there are no layouts yet: -Layout makes one");
            layouts::setUserText(c.doc(), ids, {{c.text(1), c.text(2) == "-" ? "" : c.text(2)}});
          }});
  add(r, {"ExportLayoutUserText", {}, "Write the words of every layout to a CSV file", "Layout", Persona::All, {text("CSV file", "layouts.csv")},
          [](CommandContext& c) {
            std::ofstream f(std::filesystem::u8path(c.text(0)), std::ios::binary);
            f << "\xEF\xBB\xBF" << layouts::userTextCsv(c.doc());     // the mark by which Excel knows the letters
            f.close();
            if (!f) throw GeometryError("could not write " + c.text(0));
            c.resultMessage = "Wrote " + c.text(0);
          },
          false});
  add(r, {"ImportLayoutUserText", {}, "Read the words of layouts from a CSV file with the columns Layout, Key and Value", "Layout", Persona::All, {text("CSV file", "layouts.csv")},
          [](CommandContext& c) {
            std::ifstream f(std::filesystem::u8path(c.text(0)), std::ios::binary);
            if (!f) throw GeometryError("could not open " + c.text(0));
            std::stringstream s;
            s << f.rdbuf();
            const int n = layouts::readUserTextCsv(c.doc(), s.str());
            c.resultMessage = std::to_string(n) + (n == 1 ? " word read" : " words read");
          }});

  // ---- between the page and the model
  InputSpec through = objs("Detail to go through (Enter for the active one, or the only one on the page)", isDetail, 0);
  through.repeat = false;
  add(r, {"ChangeSpace", {}, "Move objects from the model to the page through the active detail, or the other way", "Layout", Persona::All,
          {objs("Objects to move", [](const Object& o) { return notEmpty(o) && !o.detail; }),
           through, choice("Leave a copy where they are", {"No", "Yes"}, "No")},
          [](CommandContext& c) {
            auto& d = c.doc();
            const ViewContext v = d.view();
            if (!v.layout) throw GeometryError("open a layout first");
            ObjectPtr det = v.detail ? d.get(v.detail) : nullptr;
            if (auto picked = c.objects(1); !picked.empty()) det = d.get(refObject(picked[0]));
            else if (!det)
              if (auto all = layouts::detailsOn(d, v.layout); all.size() == 1) det = all[0];
            if (!det || !det->detail) throw GeometryError("there is more than one detail: pick the one to go through");
            gp_Trsf t = throughDetail(*det);
            const bool toPage = v.detail != 0;
            if (!toPage) t.Invert();
            const double k = det->detail->scale;
            std::vector<ObjectId> moved;
            for (auto ref : c.objects(0)) {
              ObjectId id = refObject(ref);
              const auto src = d.get(id);
              Object o = transformedObject(*src, geom::transform({src->shape, src->names}, t), trsfMap(t), nullptr);
              o.space = toPage ? det->space : 0;
              if (o.annotation) {
                // Its size on paper stays, and it still says the model's length.
                o.annotation->height *= toPage ? 1 / k : k;
                o.annotation->measureScale *= toPage ? k : 1 / k;
                o.shape = drafting::build(*o.annotation);
              }
              if (c.text(2) == "Yes") {
                o.id = kNoObject, o.history.reset();
                moved.push_back(d.add(o));
              } else {
                d.replace(id, o);
                moved.push_back(id);
              }
            }
            d.selectOnly(moved);
            d.setView(toPage ? ViewContext{v.layout, 0} : ViewContext{v.layout, det->id});
          }});

  // ---- printing
  auto colour = [](const std::string& t) {
    return t == "DisplayColor" ? layouts::ColorMode::Display : t == "BlackAndWhite" ? layouts::ColorMode::Grayscale : t == "BlackOnly" ? layouts::ColorMode::Black : layouts::ColorMode::Print;
  };
  add(r, {"-Print", {}, "Print layouts at their true size to a PDF, or to SVG, PNG or JPG files", "File", Persona::All,
          {text("File: .pdf, .svg, .png or .jpg"), text("Layouts: * for all, names or numbers with commas, 2-5, - for the open one", "*"),
           choice("Colours", {"PrintColor", "DisplayColor", "BlackAndWhite", "BlackOnly"}, "PrintColor"),
           choice("Files", {"OneFile", "OnePerLayout"}, "OneFile"), paper(num("Dots per inch of pictures and shaded details", "300")),
           text("Paper to fit it on: A3 ... (- for the layout's own size)", "-"), text("Print settings saved under this name (- for none)", "-")},
          [colour](CommandContext& c) {
            auto& d = c.doc();
            if (d.state().layouts.empty()) throw GeometryError("there are no layouts yet: -Layout makes one");
            const auto which = manyLayouts(d, c.text(1));
            layouts::PrintOptions o;
            const bool saved = c.text(6) != "-";
            if (saved) o = layouts::setup(d, c.text(6));
            if (!saved || c.text(2) != "PrintColor") o.color = colour(c.text(2));
            if (!saved || c.number(4) != 300) o.dpi = std::clamp(c.number(4), 72.0, 1200.0);
            const std::string path = printPath(c.text(0));
            std::vector<layouts::Page> pages;
            for (auto& l : d.state().layouts)
              if (std::find(which.begin(), which.end(), l.id) != which.end()) {
                auto p = layouts::draw(d, l.id, o);
                if (c.text(5) != "-") {
                  double w = 0, h = 0;
                  parseSize(c.text(5), p.width >= p.height, w, h);
                  p = layouts::onPaper(p, w, h);
                }
                pages.push_back(std::move(p));
              }
            const std::size_t n = pages.size();
            std::string where = path;
            if (isPdf(path) && c.text(3) == "OneFile") {
              layouts::savePdf(d, pages, path, o);
            } else if (const auto files = layouts::exportPages(d, pages, path, o); files.size() > 1) {
              where = std::to_string(files.size()) + " files, " + files.front() + " to " + files.back();
            }
            c.resultMessage = "Printed " + std::to_string(n) + (n == 1 ? " page to " : " pages to ") + where;
            if (const std::string note = layouts::notes(pages); !note.empty()) c.resultMessage += "\n" + note;
          },
          false});
  add(r, {"-SheetTemplate", {}, "A new page with a border and title block from a template", "Layout", Persona::All,
          {text("Template name", "Engineering"), text("Paper: A4 ... A0 or width x height", "A3"), choice("Orientation", {"Landscape", "Portrait"}, "Landscape")},
          [](CommandContext& c) {
            double w = 0, h = 0;
            parseSize(c.text(1), c.text(2) == "Landscape", w, h);
            try {
              const LayoutId id = sheets::templates::newPage(c.doc(), sheets::templates::find(c.text(0)), w, h, "");
              c.doc().setView({id, 0});
              c.resultMessage = "Made " + c.doc().layout(id)->name;
            } catch (const std::runtime_error& e) {
              throw GeometryError(e.what());
            }
          }});
  add(r, {"-PrintView", {}, "Print a model view to a PDF, SVG, PNG or JPG file: everything in it, on one sheet at a scale", "File", Persona::All,
          {text("File: .pdf, .svg, .png or .jpg"), views("View"), text("Paper: A4, A3 ... or width x height, 420x297 or 17x11in", "A4"), choice("Orientation", {"Landscape", "Portrait"}, "Landscape"),
           paper(num("Scale 1 to (0 = as large as fits)", "0")),
           choice("Display mode", {"Wireframe", "Hidden", "Technical", "Shaded", "Ghosted", "Rendered"}, "Hidden")},
          [](CommandContext& c) {
            layouts::ViewPrint v;
            layouts::setView(v.view, c.text(1));
            v.view.title = c.text(1), v.view.display = c.text(5);
            parseSize(c.text(2), c.text(3) == "Landscape", v.width, v.height);
            v.area = layouts::ViewPrint::Area::Extents, v.scale = std::max(0.0, c.number(4)) / unitToMm(c.doc().state().units);
            BBox all;
            for (auto& [id, o] : c.doc().state().objects)
              if (o->space == 0 && c.doc().isVisible(*o, {})) all.add(geom::boundingBox(o->shape));
            if (!all.valid()) throw GeometryError("there is nothing in the model to print");
            v.view.target = all.center(), v.view.distance = all.diagonal() * 2 + 1;
            const std::string path = printPath(c.text(0));
            const std::vector<layouts::Page> pages = {layouts::drawView(c.doc(), v)};
            layouts::exportPages(c.doc(), pages, path);
            char k[40];
            std::snprintf(k, sizeof k, "1:%.4g", layouts::printedScale(c.doc(), v) * unitToMm(c.doc().state().units));
            c.resultMessage = "Printed the " + c.text(1) + " view to " + path + (v.view.isParallel() ? std::string(" at ") + k : "");
            if (const std::string note = layouts::notes(pages); !note.empty()) c.resultMessage += "\n" + note;
          },
          false});
}

}  // namespace ak
