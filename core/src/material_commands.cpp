// Commands for render materials. Names follow Rhino's where Rhino has the command.
#include "command_helpers.hpp"

#include <akriti/materials.hpp>

#include <algorithm>
#include <cctype>

namespace ak {

using namespace cmdutil;

namespace {

std::string unquoted(std::string s) {
  if (s.size() > 1 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
  return s;
}
bool isFace(const Object& o) { return o.kind() == GeomKind::Surface; }

std::string materialNamed(CommandContext& c, const std::string& name) {
  std::string id = ensureMaterial(c.doc(), name);
  if (id.empty()) throw GeometryError("no material called \"" + name + "\"; type Materials to see the list");
  return id;
}
std::string nameOf(const Document& d, const std::string& id) {
  auto m = documentMaterial(d, id);
  return m ? m->name : "?";
}

// Change a material by name through a function, as one undo step.
void edit(CommandContext& c, const std::string& name, const std::function<void(RenderMaterial&)>& f) {
  std::string id = materialNamed(c, name);
  RenderMaterial m = *documentMaterial(c.doc(), id);
  f(m);
  c.doc().editMaterials("Edit material", [&](Document::State& st) {
    for (auto& x : st.materials)
      if (x->id == id) x = std::make_shared<const RenderMaterial>(m);
  });
}

Color parseColor(const std::string& t) {
  // "#rrggbb" or "r,g,b"
  if (!t.empty() && t[0] == '#') return Color::fromHex(t);
  int r, g, b;
  if (std::sscanf(t.c_str(), "%d,%d,%d", &r, &g, &b) == 3) {
    auto k = [](int v) { return std::uint8_t(std::clamp(v, 0, 255)); };
    return {k(r), k(g), k(b)};
  }
  throw GeometryError("give a colour as r,g,b or #rrggbb");
}
double parseShare(const std::string& t) {
  // 0..1, or a percentage: 40% (Rhino shows percent)
  try {
    double v = std::stod(t);
    if (t.find('%') != std::string::npos || v > 1) v /= 100;
    return std::clamp(v, 0.0, 1.0);
  } catch (...) {
    throw GeometryError("give a number from 0 to 100");
  }
}

}  // namespace

void registerMaterialCommands(CommandRegistry& r) {
  const char* group = "Render";
  add(r, {"RenderAssignMaterialToObjects", {"AssignMaterial", "RenderMaterial"}, "Give objects a render material (see Materials for the list)", group,
          Persona::All, {objs("Objects"), text("Material", "Teak wood")},
          [](CommandContext& c) {
            const std::string want = c.text(1);
            if (want == "None" || want == "none" || want == "ByLayer") {
              assignMaterial(c.doc(), c.objects(0), "");
              c.print(std::to_string(c.objects(0).size()) + " object(s) go by their layer");
              return;
            }
            std::string id = materialNamed(c, want);
            assignMaterial(c.doc(), c.objects(0), id);
            c.print("Material " + nameOf(c.doc(), id) + " on " + std::to_string(c.objects(0).size()) + " object(s)");
          }});
  {
    InputSpec f = objs("Faces", isFace);
    f.acceptFaces = true;
    add(r, {"AssignMaterialToFaces", {}, "Give single faces of a part their own material", group, Persona::All, {f, text("Material", "Teak wood")},
            [](CommandContext& c) {
              std::string id = materialNamed(c, c.text(1));
              assignMaterial(c.doc(), c.objects(0), id);
              c.print("Material " + nameOf(c.doc(), id) + " on " + std::to_string(c.objects(0).size()) + " face(s)");
            }});
  }
  add(r, {"RemoveFaceMaterials", {}, "Take away the materials given to single faces", group, Persona::All, {objs("Objects")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(id);
              if (o.faceMaterials.empty()) continue;
              o.faceMaterials.clear();
              c.doc().replace(id, o);
            }
          }});
  add(r, {"MaterialByLayer", {}, "Objects take the material of their layer", group, Persona::All, {objs("Objects")},
          [](CommandContext& c) { assignMaterial(c.doc(), c.objects(0), ""); }});
  add(r, {"RenderAssignMaterialToLayer", {"AssignMaterialToLayer"}, "Give a layer a render material: objects by layer show it", group, Persona::All,
          {text("Layer", "Default"), text("Material (none = take it off)", "Teak wood")},
          [](CommandContext& c) {
            auto* l = c.doc().layerByName(c.text(0));
            if (!l) throw GeometryError("no layer called \"" + c.text(0) + "\"");
            LayerId lid = l->id;
            std::string lname = l->name, id = (c.text(1) == "none" || c.text(1) == "None") ? "" : materialNamed(c, c.text(1));
            assignMaterialToLayer(c.doc(), lid, id);
            c.print("Layer " + lname + (id.empty() ? " has no material" : ": material " + nameOf(c.doc(), id)));
          }});
  add(r, {"RenderAssignMaterialToLayersOfObjects", {}, "Give the layers of the picked objects a render material", group, Persona::All,
          {objs("Objects"), text("Material", "Teak wood")},
          [](CommandContext& c) {
            std::string id = materialNamed(c, c.text(1));
            std::set<LayerId> ls;
            for (auto o : c.objects(0)) ls.insert(c.doc().get(o)->layer);
            for (auto l : ls) assignMaterialToLayer(c.doc(), l, id);
            c.print("Material " + nameOf(c.doc(), id) + " on " + std::to_string(ls.size()) + " layer(s)");
          }});
  add(r, {"NewMaterial", {"RenderAddMaterial"}, "Make a new render material", group, Persona::All,
          {choice("Type", materialTypes(), "Custom"), text("Name", "Material")},
          [](CommandContext& c) {
            RenderMaterial m = newMaterial(c.text(0));
            m.name = c.text(1);
            std::string id = addMaterial(c.doc(), m);
            c.print("Made material " + nameOf(c.doc(), id));
          }});
  add(r, {"DeleteMaterial", {}, "Delete a render material; what used it goes by layer", group, Persona::All, {text("Material")},
          [](CommandContext& c) {
            auto m = documentMaterial(c.doc(), c.text(0));
            if (!m) throw GeometryError("no material called \"" + c.text(0) + "\" in this document");
            deleteMaterial(c.doc(), m->id);
          }});
  add(r, {"SetMaterial", {}, "Change one setting of a material by typing it", group, Persona::All,
          {text("Material"),
           choice("Setting", {"Color", "Roughness", "Gloss", "Metallic", "Reflectivity", "Opacity", "Transparency", "IOR", "Clearcoat", "Sheen", "Emission", "EmissionStrength", "Name"}, "Color"),
           text("Value")},
          [](CommandContext& c) {
            const std::string k = c.text(1), v = c.text(2);
            edit(c, c.text(0), [&](RenderMaterial& m) {
              if (k == "Color") {
                m.base = parseColor(v);
                m.slot(TexSlot::Color).a = m.base;
              } else if (k == "Emission") m.emission = parseColor(v);
              else if (k == "Roughness") m.roughness = float(parseShare(v));
              else if (k == "Gloss") m.roughness = 1 - float(parseShare(v));
              else if (k == "Metallic") m.metallic = float(parseShare(v));
              else if (k == "Reflectivity") m.reflectivity = float(parseShare(v));
              else if (k == "Opacity") m.opacity = float(parseShare(v));
              else if (k == "Transparency") m.opacity = 1 - float(parseShare(v));
              else if (k == "Clearcoat") m.clearcoat = float(parseShare(v));
              else if (k == "Sheen") m.sheen = float(parseShare(v));
              else if (k == "IOR") m.ior = float(std::clamp(std::atof(v.c_str()), 1.0, 3.0));
              else if (k == "EmissionStrength") m.emissionStrength = float(std::clamp(std::atof(v.c_str()), 0.0, 100.0));
              else if (k == "Name") m.name = freeMaterialName(c.doc(), v);
            });
          }});
  add(r, {"SetMaterialTexture", {}, "Put a picture or a pattern in one of a material's texture slots", group, Persona::All,
          {text("Material"), choice("Slot", {"Color", "Bump", "Roughness", "Metallic", "Opacity", "Emission"}, "Color"),
           text("Picture file or pattern (Wood, Brick, Tiles ...; none = take it off)", "Wood"), sized(num("Width of one repeat", "1000")),
           num("Height (mm, 0 = in proportion)", "0")},
          [](CommandContext& c) {
            std::string what = unquoted(c.text(2));
            TextureMap2D t;
            std::string image;
            if (auto p = patternFromName(what); p && *p != TexturePattern::Image) t.pattern = *p;
            else if (what != "none") image = keepPicture(c.doc(), what);
            edit(c, c.text(0), [&](RenderMaterial& m) {
              TexSlot s = TexSlot::Color;
              for (int i = 0; i < kTexSlots; ++i)
                if (c.text(1) == texSlotName(TexSlot(i))) s = TexSlot(i);
              if (what == "none") {
                m.slot(s) = {};
                return;
              }
              t.width = std::max(0.01, c.number(3)), t.height = std::max(0.0, c.number(4));
              t.alongGrain = patternHasGrain(t.pattern);
              t.a = m.base;
              t.b = {std::uint8_t(m.base.r * 0.6), std::uint8_t(m.base.g * 0.6), std::uint8_t(m.base.b * 0.6)};
              if (t.pattern == TexturePattern::Brick) t.joint = 10;
              if (t.pattern == TexturePattern::Tiles) t.joint = 3;
              if (!image.empty()) t.pattern = TexturePattern::Image, t.image = image;
              m.slot(s) = t;
            });
          }});
  add(r, {"AssignTexture", {}, "Lay a picture (PNG or JPG) on objects at real size, on every side", group, Persona::All,
          {objs("Objects"), text("Image file", ""), sized(num("Width of one repeat", "1000"))},
          [](CommandContext& c) {
            std::string path = unquoted(c.text(1));
            if (path.empty()) throw GeometryError("give the image file, or none to take the texture off");
            if (path == "none") {
              assignMaterial(c.doc(), c.objects(0), "");
              return;
            }
            RenderMaterial m = newMaterial("Custom");
            m.reflectivity = 0.5f, m.roughness = 0.6f;
            auto& t = m.slot(TexSlot::Color);
            t.pattern = TexturePattern::Image;
            t.image = keepPicture(c.doc(), path);
            t.width = std::max(0.01, c.number(2));
            m.name = t.image.substr(0, t.image.find_last_of('.'));
            assignMaterial(c.doc(), c.objects(0), addMaterial(c.doc(), m));
          }});
  add(r, {"Materials", {}, "The document's materials and the built-in ones (opens the panel in the app)", group, Persona::All, {},
          [](CommandContext& c) {
            std::string line;
            for (auto& m : c.doc().state().materials) line += (line.empty() ? "In this document: " : ", ") + m->name;
            if (!line.empty()) c.print(line);
            line.clear();
            std::string g;
            for (auto& m : materialLibrary()) {
              if (m.group != g) {
                if (!line.empty()) c.print(line);
                g = m.group;
                line = g + ": ";
              } else {
                line += ", ";
              }
              line += m.name;
            }
            if (!line.empty()) c.print(line);
          }, false});
  add(r, {"SelRenderColor", {}, "Select objects whose material has a colour (#rrggbb or r,g,b)", "Select", Persona::All, {text("Colour")},
          [](CommandContext& c) {
            Color want{0, 0, 0, 255};
            int R, G, B;
            const std::string t = c.text(0);
            if (std::sscanf(t.c_str(), "%d,%d,%d", &R, &G, &B) == 3)
              want.r = std::uint8_t(std::clamp(R, 0, 255)), want.g = std::uint8_t(std::clamp(G, 0, 255)), want.b = std::uint8_t(std::clamp(B, 0, 255));
            else if (want = Color::fromHex(t, Color{1, 2, 3, 4}); want == Color{1, 2, 3, 4})
              throw GeometryError("type a colour like #cc8844 or 200,140,70");
            std::vector<ObjectId> ids;
            for (auto id : c.doc().objectIds()) {
              auto o = c.doc().get(id);
              auto m = materialOf(c.doc(), *o);
              if (m && c.doc().isSelectable(*o) && m->base.r == want.r && m->base.g == want.g && m->base.b == want.b) ids.push_back(id);
            }
            c.doc().selectOnly(ids);
            c.print(std::to_string(ids.size()) + " object(s) selected");
          },
          false});
  add(r, {"SelMaterialName", {}, "Select objects by the name of their render material", "Select", Persona::All, {text("Material name (* at the end for a start of a name)")},
          [](CommandContext& c) {
            auto low = [](std::string s) {
              for (auto& ch : s) ch = char(std::tolower((unsigned char)ch));
              return s;
            };
            std::string want = low(c.text(0));
            bool start = !want.empty() && want.back() == '*';
            if (start) want.pop_back();
            std::vector<ObjectId> ids;
            for (auto id : c.doc().objectIds()) {
              auto o = c.doc().get(id);
              if (!c.doc().isSelectable(*o)) continue;
              auto m = materialOf(c.doc(), *o);
              if (m && (start ? low(m->name).rfind(want, 0) == 0 : low(m->name) == want)) ids.push_back(id);
            }
            c.doc().selectOnly(ids);
            c.print(std::to_string(ids.size()) + " object(s) selected");
          }, false});
  add(r, {"RenderMergeIdenticalMaterials", {}, "Merge materials that look exactly alike", group, Persona::All, {},
          [](CommandContext& c) {
            int n = mergeIdenticalMaterials(c.doc());
            c.print(n ? std::to_string(n) + " material(s) merged" : "No two materials are alike");
          }});
  add(r, {"SynchronizeRenderColors", {}, "Give objects a plain material of the colour they are drawn in", group, Persona::All, {objs("Objects")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              Color col = c.doc().displayColor(*c.doc().get(id));
              std::string name = "Colour " + std::to_string(col.r) + " " + std::to_string(col.g) + " " + std::to_string(col.b);
              auto m = documentMaterial(c.doc(), name);
              std::string mid = m ? m->id : "";
              if (!m) {
                RenderMaterial n = newMaterial("Custom");
                n.name = name, n.base = col, n.roughness = 0.6f, n.reflectivity = 0.5f;
                mid = addMaterial(c.doc(), n);
              }
              assignMaterial(c.doc(), {id}, mid);
            }
          }});
  auto report = [](CommandContext& c, bool onlyMissing) {
    int n = 0;
    for (auto& p : picturesUsed(c.doc())) {
      auto b = pictureBytes(c.doc(), p);
      if (b && onlyMissing) continue;
      ++n;
      c.print(p + (b ? "  (" + std::to_string((b->size() + 1023) / 1024) + " KB, " + (c.doc().state().pictures.count(p) ? "kept in the document)" : "read from its file)") : "  MISSING"));
    }
    if (!n) c.print(onlyMissing ? "No picture is missing" : "No material uses a picture");
  };
  add(r, {"RenderReportImageFiles", {}, "List the pictures the materials use", group, Persona::All, {}, [report](CommandContext& c) { report(c, false); }, false});
  add(r, {"RenderReportMissingImageFiles", {}, "List pictures that can't be found", group, Persona::All, {}, [report](CommandContext& c) { report(c, true); }, false});
  add(r, {"ExportMaterial", {}, "Save a material with its pictures as a file (.akm)", group, Persona::All, {text("Material"), text("File")},
          [](CommandContext& c) {
            auto m = documentMaterial(c.doc(), c.text(0));
            if (!m) throw GeometryError("no material called \"" + c.text(0) + "\" in this document");
            saveMaterialFile(c.doc(), *m, unquoted(c.text(1)));
            c.print("Saved " + unquoted(c.text(1)));
          }, false});
  add(r, {"ImportMaterial", {}, "Bring in a material file (.akm)", group, Persona::All, {text("File")},
          [](CommandContext& c) {
            std::string id = addMaterial(c.doc(), loadMaterialFile(c.doc(), unquoted(c.text(0))));
            c.print("Added material " + nameOf(c.doc(), id));
          }});
  add(r, {"RefreshAllTextures", {}, "Read the pictures from their files again", group, Persona::All, {},
          [](CommandContext& c) { c.print("Pictures are read again when the views are next drawn"); }, false});
}

}  // namespace ak
