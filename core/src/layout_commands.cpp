// Layout commands: pages, details, what each detail shows, and printing to PDF.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/layers.hpp>
#include <akriti/layouts.hpp>

#include "command_helpers.hpp"

#include <gp_Ax3.hxx>

#include <algorithm>
#include <cctype>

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
  if (std::sscanf(t.c_str(), "%lfx%lf", &a, &b) != 2 && std::sscanf(t.c_str(), "%lfX%lf", &a, &b) != 2)
    throw GeometryError("type a size as A3, or as width x height in mm: 420x297");
  w = a, h = b;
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
          {text("Name (- for the next Page number)", "-"), text("Size: A4 to A0, Letter ... or width x height in mm", "A3"),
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
            if (!(w >= 10 && h >= 10)) throw GeometryError("a page must be at least 10 mm on each side");
            c.doc().editState("Layout size", [&](Document::State& s) {
              for (auto& l : s.layouts)
                if (l.id == id) l.width = w, l.height = h;
            });
          }});

  // ---- details
  add(r, {"Detail", {}, "A window on the page that shows the model", "Layout", Persona::All,
          {pt("First corner of the detail"), pt("Other corner"), views("View")},
          [](CommandContext& c) {
            if (!c.doc().view().layout || c.doc().view().detail) throw GeometryError("open a layout first: details sit on a page");
            Vec3 a = c.point(0), b = c.point(1);
            c.created.push_back(layouts::addDetail(c.doc(), c.doc().view().layout, {a.x, a.y, b.x, b.y}, c.text(2)));
          }});
  add(r, {"DetailScale", {}, "The scale of details: a length on the page and what it is in the model", "Layout", Persona::All,
          {objs("Details", isDetail), paper(num("mm on the page", "1")), num("Length in the model")},
          [](CommandContext& c) {
            double p = c.number(1), m = c.number(2);
            if (!(p > 0 && m > 0)) throw GeometryError("both lengths must be more than 0");
            for (auto id : c.objects(0)) {
              if (!c.doc().get(id)->detail->isParallel()) throw GeometryError("a perspective detail has no scale; give it a parallel view");
              layouts::editDetail(c.doc(), id, "Detail scale", [&](DetailView& v) { v.scale = m / p; });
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
                if (v.locked) throw GeometryError("the detail is locked; DetailUnlock frees it");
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
                if (v.locked) throw GeometryError("the detail is locked; DetailUnlock frees it");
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

  // ---- between the page and the model
  InputSpec through = objs("Detail to go through (Enter for the active one, or the only one on the page)", isDetail, 0);
  through.repeat = false;
  add(r, {"ChangeSpace", {}, "Move objects from the model to the page through the active detail, or the other way", "Layout", Persona::All,
          {objs("Objects to move", [](const Object& o) { return notEmpty(o) && !o.detail; }),
           through},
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
              d.replace(id, o);
              moved.push_back(id);
            }
            d.selectOnly(moved);
            d.setView(toPage ? ViewContext{v.layout, 0} : ViewContext{v.layout, det->id});
          }});

  // ---- printing
  add(r, {"-Print", {}, "Print layouts to a PDF file at their true size", "File", Persona::All,
          {text("PDF file"), text("Layouts: * for all, or names with commas (- for the open one)", "*"),
           choice("Colours", {"PrintColor", "DisplayColor", "BlackAndWhite"}, "PrintColor")},
          [](CommandContext& c) {
            auto& d = c.doc();
            std::vector<LayoutId> which;
            if (c.text(1) != "*") {
              std::stringstream ss(c.text(1));
              for (std::string s; std::getline(ss, s, ',');) which.push_back(need(d, s));
            }
            if (d.state().layouts.empty()) throw GeometryError("there are no layouts yet: -Layout makes one");
            layouts::PrintOptions o;
            o.color = c.text(2) == "DisplayColor" ? layouts::ColorMode::Display
                      : c.text(2) == "BlackAndWhite" ? layouts::ColorMode::Grayscale : layouts::ColorMode::Print;
            std::string path = c.text(0);
            if (path.size() < 4 || lower(path.substr(path.size() - 4)) != ".pdf") path += ".pdf";
            layouts::exportPdf(d, which, path, o);
            const std::size_t n = which.empty() ? d.state().layouts.size() : which.size();
            c.resultMessage = "Printed " + std::to_string(n) + (n == 1 ? " page to " : " pages to ") + path;
          },
          false});
  add(r, {"-PrintView", {}, "Print a model view to a PDF file: everything in it, on one sheet at a scale", "File", Persona::All,
          {text("PDF file"), views("View"), text("Paper: A4, A3 ... or width x height in mm", "A4"), choice("Orientation", {"Landscape", "Portrait"}, "Landscape"),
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
            std::string path = c.text(0);
            if (path.size() < 4 || lower(path.substr(path.size() - 4)) != ".pdf") path += ".pdf";
            layouts::savePdf(c.doc(), {layouts::drawView(c.doc(), v)}, path);
            char k[40];
            std::snprintf(k, sizeof k, "1:%.4g", layouts::printedScale(c.doc(), v) * unitToMm(c.doc().state().units));
            c.resultMessage = "Printed the " + c.text(1) + " view to " + path + (v.view.isParallel() ? std::string(" at ") + k : "");
          },
          false});
}

}  // namespace ak
