// Clipping planes: ClippingPlane, EnableClippingPlane, DisableClippingPlane,
// ClippingPlaneProperties and ClippingSections. The viewports do the clipping.
#include <akriti/clipping.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include "command_helpers.hpp"
#include "xform.hpp"

#include <BRepBuilderAPI_MakePolygon.hxx>
#include <TopoDS_Wire.hxx>

#include <cstdio>

namespace ak {

using namespace cmdutil;

namespace {

bool isClip(const Object& o) { return clip::isClippingPlane(o); }

std::string fmt3(const Vec3& v) {
  char b[96];
  std::snprintf(b, sizeof b, "%.3f, %.3f, %.3f", v.x, v.y, v.z);
  return b;
}

std::vector<std::string> splitNames(const std::string& s) {
  std::vector<std::string> out;
  for (std::size_t i = 0; i <= s.size();) {
    std::size_t j = std::min(s.find(',', i), s.size());
    std::string n = s.substr(i, j - i);
    while (!n.empty() && n.front() == ' ') n.erase(0, 1);
    while (!n.empty() && n.back() == ' ') n.pop_back();
    if (!n.empty()) out.push_back(n);
    i = j + 1;
  }
  return out;
}

std::string num2(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.6g", v);
  return b;
}

std::string planes(int n) { return std::to_string(n) + " clipping plane" + (n == 1 ? "" : "s"); }

// The view the command was started in: a detail, or one of the model views. No pane: not known
// (scripts), which stands for every view.
ViewContext viewOf(const Document& doc, const ViewInfo& v) {
  ViewContext c = doc.view();
  c.pane = c.detail ? -1 : v.pane;
  return c;
}
std::string viewWords(const Document& doc, const ViewContext& v, const ViewInfo& info) {
  if (v.detail)
    if (auto d = doc.get(v.detail); d && d->detail) return "the detail " + (d->detail->title.empty() ? "#" + std::to_string(d->id) : d->detail->title);
  return v.pane < 0 ? "every view" : "the " + info.name + " view";
}

void setState(CommandContext& c, bool on) {
  const ViewContext view = viewOf(c.doc(), c.view());
  const auto a = c.a();
  const bool all = a.on("AllViews") || (!view.detail && view.pane < 0);
  if (view.space() != 0 && !all) throw GeometryError("a page itself is not clipped; double-click into a detail first");
  int n = 0;
  for (auto id : a.objects("planes")) {
    if (all) {
      Object o = *c.doc().get(refObject(id));
      o.userText[clip::kKey] = on ? "on" : "off";
      if (o.clip) o.clip->panes.reset();
      c.doc().replace(o.id, o);
      // Details that have a list of their own follow too.
      std::vector<Object> details;
      for (auto& [did, d] : c.doc().state().objects)
        if (d->detail && d->detail->clipping) details.push_back(*d);
      for (auto& d : details) {
        if (on) d.detail->clipping->insert(o.id);
        else d.detail->clipping->erase(o.id);
        c.doc().replace(d.id, d);
      }
    } else {
      clip::setCutsView(c.doc(), refObject(id), view, on);
    }
    ++n;
  }
  c.resultMessage = std::string(on ? "Enabled " : "Disabled ") + planes(n) + " in " + (all ? "every view" : viewWords(c.doc(), view, c.view()));
}

CommandDef stateCommand(const char* name, const char* help, bool on) {
  CommandDef d{name, {}, help, "View", Persona::Model, {objs("Clipping planes", isClip)}, [on](CommandContext& c) { setState(c, on); }};
  d.next = [](const Answers& a) -> std::optional<InputSpec> {
    if (a.has("planes")) return std::nullopt;
    return xf::keyed(objs("Clipping planes", isClip), "planes", {OptionSpec::toggle("AllViews", false, false)});
  };
  return d;
}

const std::vector<std::string> kCuts{"All", "Include", "Exclude"};
const std::vector<std::string> kLabels{"None", "Dot", "Text"};
int placeIn(const std::vector<std::string>& v, const std::string& s) {
  auto it = std::find(v.begin(), v.end(), s);
  return it == v.end() ? 0 : int(it - v.begin());
}

void editPlanes(CommandContext& c, const std::vector<ObjectId>& ids, const std::function<void(ClipOptions&)>& f) {
  for (auto id : ids) {
    Object o = *c.doc().get(refObject(id));
    if (!o.clip) o.clip.emplace();
    f(*o.clip);
    c.doc().replace(o.id, o);
  }
}

std::string describe(const Document& doc, const Object& o) {
  auto p = clip::planeOf(o);
  std::string s = "#" + std::to_string(o.id) + " " + (clip::isEnabled(o) ? "on" : "off") + ", centre " + fmt3(p.origin) +
                  ", cuts away the side towards " + fmt3(p.normal);
  if (p.options.deep) s += ", depth " + num2(p.options.depth) + " " + unitName(doc.state().units);
  if (p.options.cuts != ClipOptions::Cuts::All)
    s += std::string(p.options.cuts == ClipOptions::Cuts::Include ? ", only " : ", all but ") + std::to_string(p.options.objects.size()) +
         " objects and " + std::to_string(p.options.layers.size()) + " layers";
  if (p.options.panes) s += ", in " + std::to_string(p.options.panes->size()) + " of the model views";
  int n = 0;
  for (auto& [id, d] : doc.state().objects) n += d->detail && clip::cutsView(doc, o, {d->space, id});
  if (n) s += ", in " + std::to_string(n) + (n == 1 ? " detail" : " details");
  return s;
}

}  // namespace

void registerClippingCommands(CommandRegistry& r) {
  CommandDef make{"ClippingPlane", {}, "A clipping plane: everything on one side of it is hidden in the views it cuts",
                  "View", Persona::Model, {pt("First corner of the clipping plane"), pt("Other corner")}, {}};
  make.next = [](const Answers& a) -> std::optional<InputSpec> {
    std::vector<OptionSpec> o{OptionSpec::list("Shape", {"Corners", "Center", "Vertical", "3Point"}, "Corners"),
                              OptionSpec::toggle("CustomDepth", false), OptionSpec::number("Depth", "0"),
                              OptionSpec::toggle("AllViews", false)};
    const std::string shape = a.opt("Shape").empty() ? "Corners" : a.opt("Shape");
    if (!a.has("a"))
      return xf::keyed(pt(shape == "Center" ? "Middle of the clipping plane" : shape == "Corners" ? "First corner of the clipping plane"
                                                                                                  : "Start of an edge of the clipping plane"),
                       "a", o);
    if (!a.has("b")) return xf::keyed(pt(shape == "Center" ? "Corner" : shape == "Corners" ? "Other corner" : "End of the edge"), "b", o);
    if (shape == "3Point" && !a.has("c")) return xf::keyed(pt("Point on the opposite side"), "c", o);
    if (shape == "Vertical" && !a.has("c")) {
      auto s = xf::keyed(pt("Height, or a point"), "c", o);
      s.orNumber = true;
      return s;
    }
    return std::nullopt;
  };
  make.run = [](CommandContext& c) {
    const auto a = c.a();
    const std::string shape = a.opt("Shape").empty() ? "Corners" : a.opt("Shape");
    const Plane cp = a.startCPlane;
    const Vec3 up = cp.normal();
    Vec3 p = a.point("a"), q = a.point("b");
    std::vector<Vec3> at;   // corners, turning about the side that is hidden
    if (shape == "Corners" || shape == "Center") {
      // The rectangle lies in a plane parallel to the construction plane, through the first point.
      double x1 = (q - p).dot(cp.xAxis), y1 = (q - p).dot(cp.yAxis), x0 = 0, y0 = 0;
      if (shape == "Center") x0 = -x1, y0 = -y1;
      if (std::abs(x1 - x0) < 1e-9 || std::abs(y1 - y0) < 1e-9) throw GeometryError("the corners must make a rectangle");
      if (x1 < x0) std::swap(x0, x1);
      if (y1 < y0) std::swap(y0, y1);
      auto put = [&](double x, double y) { at.push_back(p + cp.xAxis * x + cp.yAxis * y); };
      put(x0, y0), put(x1, y0), put(x1, y1), put(x0, y1);
    } else {
      Vec3 e = q - p, side;
      if (e.length() < 1e-9) throw GeometryError("the edge needs two different points");
      if (shape == "3Point") {
        side = a.point("c") - p;
        side = side - e * (side.dot(e) / e.dot(e));
      } else {
        double h = a.isNumber("c") ? a.number("c") : (a.point("c") - p).dot(up);
        // A point picked in the same plan view says no height: take its distance from the edge.
        if (!a.isNumber("c") && std::abs(h) < 1e-6) {
          Vec3 w = a.point("c") - p;
          h = (w - e * (w.dot(e) / e.dot(e))).length();
        }
        side = up * h;
        side = side - e * (side.dot(e) / e.dot(e));
      }
      if (side.length() < 1e-9) throw GeometryError("the clipping plane needs a height");
      // Drawn from left to right, a vertical plane shows what is beyond it.
      at = {p, q, q + side, p + side};
    }
    BRepBuilderAPI_MakePolygon poly;
    for (auto& x : at) poly.Add(occ::P(x));
    poly.Close();
    Object obj;
    obj.shape = poly.Wire();
    int n = 1;
    for (auto& [id, o] : c.doc().state().objects) n += clip::isClippingPlane(*o);
    obj.name = "Clipping plane " + std::string(n < 10 ? "0" : "") + std::to_string(n);
    obj.userText[clip::kKey] = "on";
    obj.layer = c.doc().state().currentLayer;
    ClipOptions q2;
    q2.deep = a.on("CustomDepth");
    q2.depth = std::max(0.0, a.num("Depth"));
    ViewContext view = viewOf(c.doc(), c.view());
    const bool everywhere = a.on("AllViews") || (!view.detail && view.pane < 0);
    if (!everywhere) q2.panes.emplace();
    if (q2 != ClipOptions{}) obj.clip = q2;
    ObjectId id = c.doc().add(std::move(obj));
    if (!everywhere) clip::setCutsView(c.doc(), id, view, true);
    c.created.push_back(id);
    c.resultMessage = "Clipping plane made in " + (everywhere ? "every view" : viewWords(c.doc(), view, c.view())) +
                      ". Flip turns it round; its depth, objects and views are in Properties";
  };
  add(r, make);
  add(r, stateCommand("EnableClippingPlane", "Let clipping planes cut the view being worked in, or every view", true));
  add(r, stateCommand("DisableClippingPlane", "Stop clipping planes cutting the view being worked in, or every view (they stay in the model)", false));
  add(r, {"SelClippingPlaneInViewport", {}, "Select the clipping planes that cut the view being worked in", "Selection", Persona::Model, {},
          [](CommandContext& c) {
            const ViewContext view = viewOf(c.doc(), c.view());
            std::vector<ObjectId> ids;
            for (auto& [id, o] : c.doc().state().objects)
              if (clip::isClippingPlane(*o) && clip::cutsView(c.doc(), *o, view) && c.doc().isSelectable(*o)) ids.push_back(id);
            c.doc().selectOnly(ids);
            c.resultMessage = planes(int(ids.size())) + " cut " + viewWords(c.doc(), view, c.view());
          },
          false});
  {
    CommandDef d{"ClippingPlaneProperties", {}, "Change clipping planes from the command line: depth, what they cut, label, side; Enter says how they are",
                 "View", Persona::Model, {objs("Clipping planes", isClip)}, {}};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("planes")) return xf::keyed(objs("Clipping planes", isClip), "planes");
      if (a.has("accept")) return std::nullopt;
      auto o = a.doc.get(refObject(a.object("planes")));
      const ClipOptions q = o && o->clip ? *o->clip : ClipOptions{};
      auto l = OptionSpec::list("ObjectsClipped", kCuts, kCuts[std::size_t(q.cuts)]);
      auto t = OptionSpec::list("Label", kLabels, kLabels[std::size_t(q.label)]);
      l.remember = t.remember = false;
      return xf::accept({OptionSpec::toggle("CustomDepth", q.deep, false), OptionSpec::number("Depth", num2(q.depth), false), l, t,
                         OptionSpec::toggle("Flip", false, false)}, "Set an option, or press Enter when done");
    };
    d.run = [](CommandContext& c) {
      const auto a = c.a();
      auto ids = a.objects("planes");
      auto first = c.doc().get(refObject(ids.front()));
      const ClipOptions was = first->clip.value_or(ClipOptions{});
      ClipOptions to = was;
      to.deep = a.on("CustomDepth"), to.depth = std::max(0.0, a.num("Depth"));
      to.cuts = ClipOptions::Cuts(placeIn(kCuts, a.opt("ObjectsClipped")));
      to.label = ClipOptions::Label(placeIn(kLabels, a.opt("Label")));
      // Only what was changed goes to every plane.
      if (to != was)
        editPlanes(c, ids, [&](ClipOptions& q) {
          if (to.deep != was.deep) q.deep = to.deep;
          if (to.depth != was.depth) q.depth = to.depth;
          if (to.cuts != was.cuts) q.cuts = to.cuts;
          if (to.label != was.label) q.label = to.label;
        });
      if (a.on("Flip"))
        for (auto id : ids) {
          Object o = *c.doc().get(refObject(id));
          o.shape = o.shape.Reversed();
          c.doc().replace(o.id, o);
        }
      for (auto id : ids) c.print(describe(c.doc(), *c.doc().get(refObject(id))));
    };
    add(r, d);
  }
  {
    CommandDef d{"ClippingPlaneObjects", {"SelectiveClipping"}, "Choose the objects a clipping plane cuts, or leaves alone", "View", Persona::Model,
                 {objs("Clipping planes", isClip), objs("Objects")}, {}};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("planes")) return xf::keyed(objs("Clipping planes", isClip), "planes");
      auto cuts = OptionSpec::list("Mode", {"Include", "Exclude"}, "Include");
      auto o = a.doc.get(refObject(a.object("planes")));
      if (o && o->clip && o->clip->cuts == ClipOptions::Cuts::Exclude) cuts.value = "Exclude";
      cuts.remember = false;
      if (!a.has("objects"))
        return xf::keyed(objs("Objects to list", [](const Object& x) { return notEmpty(x) && !isClip(x) && !x.detail; }), "objects",
                         {cuts, OptionSpec::list("Do", {"Add", "Remove", "Replace"}, "Add")});
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      const auto a = c.a();
      auto ids = a.objects("planes");
      const bool exclude = a.opt("Mode") == "Exclude";
      std::size_t n = 0;
      editPlanes(c, ids, [&](ClipOptions& q) {
        q.cuts = exclude ? ClipOptions::Cuts::Exclude : ClipOptions::Cuts::Include;
        if (a.opt("Do") == "Replace") q.objects.clear(), q.layers.clear();
        for (auto id : a.objects("objects")) {
          if (a.opt("Do") == "Remove") q.objects.erase(refObject(id));
          else q.objects.insert(refObject(id));
        }
        n = q.objects.size();
      });
      c.doc().selectOnly(ids);
      c.resultMessage = std::string(exclude ? "The plane cuts all but " : "The plane cuts only ") + std::to_string(n) + (n == 1 ? " object" : " objects") + " and its chosen layers";
    };
    add(r, d);
  }
  add(r, {"ClippingPlaneLayers", {}, "Choose the layers a clipping plane cuts, or leaves alone", "View", Persona::Model,
          {objs("Clipping planes", isClip), choice("What the plane cuts", kCuts, "Include"), text("Layers, with commas (* for all, - for none)", "-")},
          [](CommandContext& c) {
            std::set<LayerId> on;
            const std::string t = c.text(2);
            if (t == "*")
              for (auto& l : c.doc().state().layers) on.insert(l.id);
            else if (t != "-")
              for (auto& name : splitNames(t)) {
                auto* l = c.doc().layerByName(name);
                if (!l) throw GeometryError("there is no layer called " + name);
                on.insert(l->id);
              }
            editPlanes(c, c.objects(0), [&](ClipOptions& q) {
              q.cuts = ClipOptions::Cuts(placeIn(kCuts, c.text(1)));
              q.layers = on;
            });
          }});
  {
    CommandDef d{"ClearClippingSections", {}, "Stop clipping planes cutting the view being worked in, or every view", "View", Persona::Model, {}, {}};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      if (a.has("planes")) return std::nullopt;
      return xf::keyed(objs("Clipping planes; Enter for all of them", isClip, 0), "planes", {OptionSpec::toggle("AllViews", false, false)});
    };
    d.run = [](CommandContext& c) {
      const auto a = c.a();
      auto ids = a.objects("planes");
      if (ids.empty())
        for (auto& [id, o] : c.doc().state().objects)
          if (isClip(*o)) ids.push_back(id);
      const ViewContext view = viewOf(c.doc(), c.view());
      std::vector<ViewContext> views{view};
      if (a.on("AllViews") || (!view.detail && view.pane < 0)) {
        views = {{0, 0, 0}, {0, 0, 1}, {0, 0, 2}, {0, 0, 3}};
        for (auto& [id, o] : c.doc().state().objects)
          if (o->detail) views.push_back({o->space, id});
      } else if (view.space() != 0) {
        throw GeometryError("a page itself is not clipped; double-click into a detail first");
      }
      for (auto id : ids)
        for (auto& v : views)
          if (clip::cutsView(c.doc(), *c.doc().get(refObject(id)), v)) clip::setCutsView(c.doc(), refObject(id), v, false);
      c.resultMessage = "Cleared " + planes(int(ids.size()));
    };
    add(r, d);
  }
  add(r, {"ClippingSections", {}, "Section curves where the clipping planes that are on cut the objects", "View",
          Persona::Model, {},
          [](CommandContext& c) {
            auto cutting = clip::active(c.doc(), 64, viewOf(c.doc(), c.view()));
            if (cutting.empty()) throw GeometryError("no clipping plane is on");
            int n = 0;
            std::vector<std::pair<ObjectId, TopoDS_Shape>> targets;
            for (auto id : c.doc().objectIds()) {
              auto o = c.doc().get(id);
              if (o && !clip::isClippingPlane(*o) && c.doc().isVisible(*o) && hasFaces(*o)) targets.push_back({id, o->shape});
            }
            for (auto& pl : cutting) {
              if (pl.back && pl.options.depth < 1e-6) continue;
              Plane p;
              p.origin = pl.origin;
              Vec3 x = std::abs(pl.normal.z) < 0.9 ? Vec3{0, 0, 1}.cross(pl.normal) : Vec3{1, 0, 0}.cross(pl.normal);
              p.xAxis = x.normalized();
              p.yAxis = pl.normal.cross(p.xAxis).normalized();
              for (auto& [id, s] : targets) {
                if (!clip::cuts(pl, *c.doc().get(id))) continue;
                auto sec = geom::section(s, p);
                if (sec.shape.IsNull()) continue;
                c.addResult(sec);
                ++n;
              }
            }
            c.resultMessage = n ? "Made section curves on " + std::to_string(n) + " object" + (n == 1 ? "" : "s")
                                : "The clipping planes cut nothing";
          }});
}

}  // namespace ak
