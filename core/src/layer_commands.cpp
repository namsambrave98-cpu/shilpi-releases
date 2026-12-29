// Layer and print-setting commands: -Layer, LayerState, SetLinetype, SetLinetypeScale,
// SetPrintWidth, SetPrintColor, SetSectionStyle, RenderAssignMaterialToLayer ...
// The Layers panel does the same things through ak::layers.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/layers.hpp>
#include <akriti/io.hpp>
#include <akriti/materials.hpp>

#include "command_helpers.hpp"

#include <algorithm>

namespace ak {

using namespace cmdutil;

namespace {

LayerId need(Document& d, const std::string& name) {
  auto* l = d.layerByName(name);
  if (!l) throw GeometryError("there is no layer called " + name);
  return l->id;
}

std::string linetypeName(Document& d, const std::string& typed) {
  auto* lt = d.linetype(typed);
  if (!lt) {
    std::string all;
    for (auto& s : standardLinetypes()) all += (all.empty() ? "" : ", ") + s.name;
    for (auto& s : d.state().linetypes) all += ", " + s.name;
    throw GeometryError("there is no linetype called " + typed + " (" + all + ")");
  }
  return lt->name;
}

double width(const std::string& typed) {
  auto w = parsePrintWidth(typed);
  if (!w) throw GeometryError("a print width is Default, Hairline, NoPrint or a number of mm");
  return *w;
}

Color hexColor(const std::string& t) {
  if (t.size() != 7 || t[0] != '#') throw GeometryError("type a colour as #rrggbb");
  return Color::fromHex(t);
}

void editPlot(CommandContext& c, const std::vector<ObjectId>& ids, const std::function<void(PlotAttributes&)>& f) {
  for (auto id : ids) {
    Object o = *c.doc().get(refObject(id));
    f(o.plot);
    c.doc().replace(o.id, o);
  }
}

}  // namespace

void registerLayerCommands(CommandRegistry& r) {
  add(r, {"-Layer", {"LayerSet"}, "Make and change layers by typing: what to do, the layer, then the new value", "General",
          Persona::All,
          {choice("What to do", {"New", "Sublayer", "Current", "On", "Off", "Lock", "Unlock", "Color", "Linetype", "PrintColor",
                                 "PrintWidth", "Material", "Rename", "Duplicate", "MoveUnder", "ModelOn", "ModelOff",
                                 "NewDetailOn", "NewDetailOff", "Delete"},
                  "New"),
           text("Layer (Parent::Child)"), text("Value (a colour, linetype, width, material, name or parent layer)", "-")},
          [](CommandContext& c) {
            auto& d = c.doc();
            const std::string what = c.text(0), name = c.text(1), value = c.text(2);
            auto wantValue = [&] {
              if (value == "-") throw GeometryError(what + " needs a value after the layer name");
            };
            if (what == "New") {
              if (d.layerByName(name) && d.layerPath(d.layerByName(name)->id) == name) throw GeometryError("there is already a layer called " + name);
              LayerId id = d.addLayer(name, value == "-" ? Color{0, 0, 0} : hexColor(value));
              c.resultMessage = "Layer " + d.layerPath(id) + " made";
              return;
            }
            LayerId id = need(d, name);
            auto edit = [&](const std::function<void(Layer&)>& f) { layers::edit(d, "Layer", {id}, f); };
            if (what == "Sublayer") {
              LayerId n = layers::create(d, id, value == "-" ? "" : value, d.layer(id)->color);
              c.resultMessage = "Layer " + d.layerPath(n) + " made";
            } else if (what == "Current") {
              if (!d.layerLook(id, {}).visible) throw GeometryError("turn the layer on before making it current");
              d.setCurrentLayer(id);
            } else if (what == "On" || what == "Off") layers::setVisible(d, {id}, what == "On");
            else if (what == "Lock" || what == "Unlock") layers::setLocked(d, {id}, what == "Lock");
            else if (what == "Color") wantValue(), edit([&](Layer& l) { l.color = hexColor(value); });
            else if (what == "Linetype") {
              wantValue();
              std::string lt = linetypeName(d, value);
              edit([&](Layer& l) { l.linetype = lt; });
            } else if (what == "PrintColor") wantValue(), edit([&](Layer& l) { l.printColor = hexColor(value); });
            else if (what == "PrintWidth") {
              wantValue();
              double w = width(value);
              edit([&](Layer& l) { l.printWidth = w; });
            } else if (what == "Material") {
              wantValue();
              std::string m = value == "None" ? "" : ensureMaterial(d, value);
              if (m.empty() && value != "None") throw GeometryError("there is no material called " + value);
              edit([&](Layer& l) { l.material = m; });
            } else if (what == "Rename") wantValue(), layers::rename(d, id, value);
            else if (what == "Duplicate") layers::duplicate(d, {id}, false);
            else if (what == "MoveUnder") {
              wantValue();
              layers::move(d, {id}, value == "Top" ? kNoLayer : need(d, value));
            } else if (what == "ModelOn" || what == "ModelOff") edit([&](Layer& l) { l.modelOn = what == "ModelOn"; });
            else if (what == "NewDetailOn" || what == "NewDetailOff") edit([&](Layer& l) { l.newDetailOn = what == "NewDetailOn"; });
            else if (what == "Delete") layers::remove(d, {id});
          }});
  add(r, {"LayerState", {}, "Save the settings of every layer under a name, and bring them back", "General", Persona::All,
          {choice("What to do", {"Save", "Restore", "Delete", "List", "Import"}, "List"), text("Name of the state (Import: the file to take states from)", "-")},
          [](CommandContext& c) {
            auto& d = c.doc();
            std::string what = c.text(0), name = c.text(1);
            if (what == "List") {
              if (d.state().layerStates.empty()) c.print("No layer states are saved");
              for (auto& s : d.state().layerStates) c.print(s.name + ": " + std::to_string(s.layers.size()) + " layers");
              return;
            }
            if (what == "Import") {   // the states another file has, but for names that are here already
              if (name == "-") throw GeometryError("type the file to take layer states from");
              Document other;
              io::importFile(other, name);
              int n = 0, had = 0;
              d.editState("Import layer states", [&](Document::State& s) {
                for (auto& st : other.state().layerStates) {
                  if (std::any_of(s.layerStates.begin(), s.layerStates.end(), [&](const LayerState& x) { return x.name == st.name; })) ++had;
                  else s.layerStates.push_back(st), ++n;
                }
              });
              if (!n && !had) throw GeometryError("that file holds no layer states");
              c.resultMessage = "Imported " + std::to_string(n) + (n == 1 ? " layer state" : " layer states") +
                                (had ? "; " + std::to_string(had) + " with a name already here " + (had == 1 ? "was" : "were") + " left" : "");
              return;
            }
            if (name == "-") throw GeometryError("type the name of the layer state");
            if (what == "Save") layers::saveState(d, name, d.view());
            else if (what == "Restore")
              c.resultMessage = "Restored " + std::to_string(layers::restoreState(d, name, {}, d.view())) + " layers from " + name;
            else layers::deleteState(d, name);
          }});
  add(r, {"PurgeLayers", {}, "Delete layers that have no objects on them", "General", Persona::All, {},
          [](CommandContext& c) {
            int n = layers::purgeEmpty(c.doc());
            c.resultMessage = "Deleted " + std::to_string(n) + " empty layer" + (n == 1 ? "" : "s");
          }});
  add(r, {"SetLinetype", {}, "Give objects a linetype of their own (ByLayer takes it off)", "Drafting", Persona::All,
          {objs("Objects"), text("Linetype", "ByLayer")},
          [](CommandContext& c) {
            std::string t = c.text(1);
            if (t == "ByLayer") t.clear();
            else t = linetypeName(c.doc(), t);
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(refObject(id));
              o.plot.linetype = t;
              if (o.drafting && t.empty()) o.drafting->linetype = "ByLayer";
              c.doc().replace(o.id, o);
            }
          }});
  add(r, {"SetObjectLinetypeScale", {}, "Make the dashes of some objects longer or shorter", "Drafting", Persona::All,
          {objs("Objects"), num("Scale", "1")},
          [](CommandContext& c) {
            if (c.number(1) <= 0) throw GeometryError("the scale must be more than 0");
            editPlot(c, c.objects(0), [&](PlotAttributes& p) { p.linetypeScale = c.number(1); });
          }});
  add(r, {"SetLinetypeScale", {}, "Scale of every linetype pattern in the model views", "Drafting", Persona::All,
          {num("Model space scale", "1")},
          [](CommandContext& c) {
            double v = c.number(0);
            if (v <= 0) throw GeometryError("the scale must be more than 0");
            c.doc().editState("Linetype scale", [&](Document::State& s) { s.linetypeScale = v; });
          }});
  add(r, {"Linetype", {}, "Make or change a linetype: dash, gap, dash, gap ... in mm (0 is a dot)", "Drafting", Persona::All,
          {text("Name"), text("Pattern, such as 5,2,0,2 (Delete removes it)")},
          [](CommandContext& c) {
            std::string name = c.text(0), pat = c.text(1);
            for (auto& s : standardLinetypes())
              if (s.name == name) throw GeometryError(name + " is a standard linetype; give yours another name");
            if (pat == "Delete") {
              for (auto& l : c.doc().state().layers)
                if (l.linetype == name) throw GeometryError("layer " + c.doc().layerPath(l.id) + " uses it");
              c.doc().editState("Delete linetype", [&](Document::State& s) {
                std::erase_if(s.linetypes, [&](const Linetype& l) { return l.name == name; });
              });
              return;
            }
            Linetype lt{name, parseDashes(pat)};
            c.doc().editState("Linetype", [&](Document::State& s) {
              for (auto& l : s.linetypes)
                if (l.name == name) {
                  l = lt;
                  return;
                }
              s.linetypes.push_back(lt);
            });
          }});
  add(r, {"SetPrintWidth", {}, "Give objects a print width of their own (ByLayer takes it off)", "Drafting", Persona::All,
          {objs("Objects"), text("Width: ByLayer, Default, Hairline, NoPrint or mm", "ByLayer")},
          [](CommandContext& c) {
            std::optional<double> w;
            if (c.text(1) != "ByLayer") w = width(c.text(1));
            editPlot(c, c.objects(0), [&](PlotAttributes& p) { p.printWidth = w; });
          }});
  add(r, {"SetPrintColor", {}, "Give objects a print colour of their own (ByLayer takes it off)", "Drafting", Persona::All,
          {objs("Objects"), text("Colour: ByLayer, ByDisplay or #rrggbb", "ByLayer")},
          [](CommandContext& c) {
            std::string t = c.text(1);
            std::optional<Color> col;
            if (t != "ByLayer" && t != "ByDisplay") col = hexColor(t);
            editPlot(c, c.objects(0), [&](PlotAttributes& p) {
              p.printColorByDisplay = t == "ByDisplay";
              p.printColor = col;
            });
          }});
  auto styleInputs = [] {
    return std::vector<InputSpec>{text("Hatch pattern (None for no hatch)", "Hatch1"), num("Hatch scale", "1"),
                                  num("Hatch angle, degrees", "45"),
                                  choice("Fill behind the hatch", {"None", "Viewport", "White"}, "Viewport"),
                                  num("Outline width, times the object's own", "3")};
  };
  auto styleFrom = [](CommandContext& c, std::size_t at) {
    SectionStyle s;
    std::string h = c.text(at);
    if (h != "None") {
      if (!c.doc().hatch(h)) {
        std::string all;
        for (auto& p : standardHatches()) all += (all.empty() ? "" : ", ") + p.name;
        throw GeometryError("there is no hatch pattern called " + h + " (" + all + ")");
      }
      s.hatch = h;
    }
    s.hatchScale = c.number(at + 1);
    s.hatchAngle = c.number(at + 2);
    if (s.hatchScale <= 0) throw GeometryError("the hatch scale must be more than 0");
    s.background = c.text(at + 3) == "None" ? SectionStyle::Background::None
                                            : c.text(at + 3) == "White" ? SectionStyle::Background::Color
                                                                        : SectionStyle::Background::Viewport;
    if (c.text(at + 3) == "White") s.backgroundColor = Color{255, 255, 255};
    s.boundaryWidthScale = c.number(at + 4);
    s.boundary = s.boundaryWidthScale > 0;
    return s;
  };
  {
    auto in = styleInputs();
    in.insert(in.begin(), objs("Objects or clipping planes"));
    add(r, {"SetSectionStyle", {}, "How objects look where a clipping plane cuts them", "Drafting", Persona::Model, in,
            [styleFrom](CommandContext& c) {
              auto st = styleFrom(c, 1);
              editPlot(c, c.objects(0), [&](PlotAttributes& p) { p.section = st, p.sectionByPlane = false; });
            }});
  }
  {
    auto in = styleInputs();
    in.insert(in.begin(), text("Layer"));
    add(r, {"SetLayerSectionStyle", {}, "How the objects of a layer look where a clipping plane cuts them", "Drafting",
            Persona::Model, in,
            [styleFrom](CommandContext& c) {
              LayerId id = need(c.doc(), c.text(0));
              auto st = styleFrom(c, 1);
              layers::edit(c.doc(), "Section style", {id}, [&](Layer& l) { l.section = st; });
            }});
  }
  add(r, {"SectionStyleSource", {}, "Take objects' section style from their layer or from the clipping plane", "Drafting",
          Persona::Model, {objs("Objects"), choice("Style", {"ByLayer", "ByClippingPlane"}, "ByLayer")},
          [](CommandContext& c) {
            bool plane = c.text(1) == "ByClippingPlane";
            editPlot(c, c.objects(0), [&](PlotAttributes& p) { p.section.reset(), p.sectionByPlane = plane; });
          }});
}

}  // namespace ak
