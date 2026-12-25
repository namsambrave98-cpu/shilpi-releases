// Commands for render materials. Names follow Rhino's where Rhino has the command.
#include "command_helpers.hpp"

#include <akriti/mapping.hpp>
#include <akriti/materials.hpp>
#include <akriti/procedural.hpp>
#include <akriti/units.hpp>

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

// What a change of material left alone, so that nothing happens without a word.
void sayFacesKept(CommandContext& c) {
  int faces = 0;
  std::set<int> deaf;
  for (auto id : c.objects(0)) {
    auto o = c.doc().get(refObject(id));
    if (!o || isSubRef(id)) continue;
    faces += int(o->faceMaterials.size());
    if (o->block)
      if (auto b = blocks::find(c.doc(), o->block->block); b && std::none_of(b->objects.begin(), b->objects.end(), [](auto& p) { return p->material == kMaterialByParent; }))
        deaf.insert(b->id);
  }
  if (faces) c.print(std::to_string(faces) + " face(s) keep a material of their own; RemoveFaceMaterials takes those away");
  if (!deaf.empty()) c.print("The parts of a block here have materials of their own or of their layers; MaterialByParent makes them follow the block");
}

InputSpec integer(const std::string& prompt, const std::string& def) {
  InputSpec s = num(prompt, def);
  s.kind = InputKind::Integer;
  return s;
}
std::string lowerCase(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
TexSlot slotFromName(const std::string& n) {
  for (int k = 0; k < kTexSlots; ++k)
    if (n == texSlotName(TexSlot(k))) return TexSlot(k);
  return TexSlot::Color;
}
// Asked only if the answer to an earlier choice is none of these, or is one of them.
InputSpec when(InputSpec s, std::size_t choiceAt, const std::string& notFor) {
  s.when = [=](const std::vector<InputValue>& v) {
    auto* t = choiceAt < v.size() ? std::get_if<std::string>(&v[choiceAt]) : nullptr;
    return !t || ("," + notFor + ",").find("," + *t + ",") == std::string::npos;
  };
  return s;
}
InputSpec whenIs(InputSpec s, std::size_t choiceAt, const std::string& only) {
  s.when = [=](const std::vector<InputValue>& v) {
    auto* t = choiceAt < v.size() ? std::get_if<std::string>(&v[choiceAt]) : nullptr;
    return t && ("," + only + ",").find("," + *t + ",") != std::string::npos;
  };
  return s;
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
  // 0..1, or a percentage: 40%. 1 is all of it, so one hundredth has to be said as 1% or 0.01.
  try {
    double v = std::stod(t);
    if (t.find('%') != std::string::npos || v > 1) v /= 100;
    return std::clamp(v, 0.0, 1.0);
  } catch (...) {
    throw GeometryError("give a share from 0 to 1, or a percentage such as 40%");
  }
}

}  // namespace

void registerMaterialCommands(CommandRegistry& r) {
  const char* group = "Render";
  add(r, {"RenderAssignMaterialToObjects", {"AssignMaterial", "RenderMaterial"}, "Give objects a render material (see Materials for the list)", group,
          Persona::All, {objs("Objects"), text("Material (ByLayer = its layer's)", "Teak wood")},
          [](CommandContext& c) {
            const std::string want = c.text(1);
            if (want == "None" || want == "none" || want == "ByLayer") {
              assignMaterial(c.doc(), c.objects(0), "");
              c.print(std::to_string(c.objects(0).size()) + " object(s) go by their layer");
              return sayFacesKept(c);
            }
            std::string id = materialNamed(c, want);
            assignMaterial(c.doc(), c.objects(0), id);
            c.print("Material " + nameOf(c.doc(), id) + " on " + std::to_string(c.objects(0).size()) + " object(s)");
            sayFacesKept(c);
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
          [](CommandContext& c) { assignMaterial(c.doc(), c.objects(0), ""), sayFacesKept(c); }});
  add(r, {"MaterialByParent", {}, "Parts of a block take the material given to the block", group, Persona::All, {objs("Blocks, or objects that will be parts of one")},
          [](CommandContext& c) {
            std::set<int> defs;
            std::vector<ObjectId> loose;
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              if (o->block) defs.insert(o->block->block);
              else loose.push_back(id);
            }
            if (!loose.empty()) assignMaterial(c.doc(), loose, kMaterialByParent);
            for (int d : defs)
              blocks::edit(c.doc(), d, [](BlockDef& b) {
                for (auto& p : b.objects) {
                  Object n = *p;
                  n.material = kMaterialByParent;
                  p = std::make_shared<const Object>(std::move(n));
                }
              });
            if (!defs.empty()) c.print("The parts of " + std::to_string(defs.size()) + " block(s) take the material of each use; give one with RenderAssignMaterialToObjects");
            if (!loose.empty()) c.print(std::to_string(loose.size()) + " object(s) will take the material of the block they become part of");
          }});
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
           choice("Setting", {"Color", "Roughness", "Gloss", "Metallic", "Reflectivity", "Opacity", "Transparency", "IOR", "Clearcoat", "Sheen", "Emission", "EmissionStrength", "SpecularTint", "SheenTint", "Clarity", "Subsurface", "SubsurfaceColor", "Anisotropy", "AnisotropyTurn", "Mix", "Name"}, "Color"),
           text("Value: r,g,b or #rrggbb for a colour; a share from 0 to 1, or a percentage such as 40%")},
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
              else if (k == "SpecularTint") m.specularTint = float(parseShare(v));
              else if (k == "SheenTint") m.sheenTint = float(parseShare(v));
              else if (k == "Clarity") m.opacityRoughness = 1 - float(parseShare(v));
              else if (k == "Subsurface") m.subsurface = float(parseShare(v));
              else if (k == "SubsurfaceColor") m.subsurfaceColor = parseColor(v);
              else if (k == "Anisotropy") m.anisotropy = float(parseShare(v));
              else if (k == "AnisotropyTurn") m.anisotropyTurn = float(parseShare(v));
              else if (k == "Mix") m.mix = float(parseShare(v));
              else if (k == "Name") m.name = freeMaterialName(c.doc(), v);
            });
          }});
  add(r, {"SetMaterialTexture", {}, "Put a picture or a pattern in one of a material's texture slots", group, Persona::All,
          {text("Material"), choice("Slot", {"Color", "Bump", "Roughness", "Metallic", "Opacity", "Emission"}, "Color"),
           text("Picture file or pattern (Wood, Brick, Tiles ...; none = take it off)", "Wood"), sized(num("Width of one repeat", "1000")),
           num("Height (0 = in proportion)", "0")},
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
              const double mm = units::mm(c.doc());   // typed in the model's unit, kept in mm
              t.width = std::max(0.01, c.number(3) * mm), t.height = std::max(0.0, c.number(4) * mm);
              t.alongGrain = patternHasGrain(t.pattern);
              // Everything but the colour is a matter of more or less: white and black.
              t.a = s == TexSlot::Color ? m.base : Color{255, 255, 255};
              if (s != TexSlot::Color) t.b = {0, 0, 0};
              else t.b = {std::uint8_t(m.base.r * 0.6), std::uint8_t(m.base.g * 0.6), std::uint8_t(m.base.b * 0.6)};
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
            t.width = std::max(0.01, c.number(2) * units::mm(c.doc()));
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
  add(r, {"SynchronizeRenderColors", {}, "Give the materials of objects the colour the objects are drawn in; what has none gets a plain one", group, Persona::All, {objs("Objects")},
          [](CommandContext& c) {
            Document& d = c.doc();
            // Objects that share a material and are drawn in different colours need a copy for each colour.
            struct Job { std::string from; Color to; bool layer; LayerId on; std::vector<ObjectId> ids; };
            std::vector<Job> jobs;
            for (auto id : c.objects(0)) {
              const auto o = d.get(id);
              if (o->block || o->light || o->annotation) continue;
              const auto m = materialOf(d, *o);
              const std::string from = m && documentMaterial(d, m->id) ? m->id : m ? ensureMaterial(d, m->name) : "";
              Color col = d.displayColor(*o);
              col.a = 255;
              const bool layer = materialFromLayer(*o) && !o->color;   // both come from the layer: so does the result
              if (m && m->base == col) continue;
              auto it = std::find_if(jobs.begin(), jobs.end(), [&](const Job& j) { return j.from == from && j.to == col && j.layer == layer && (!layer || j.on == o->layer); });
              if (it == jobs.end()) jobs.push_back({from, col, layer, o->layer, {}}), it = jobs.end() - 1;
              it->ids.push_back(id);
            }
            for (auto& j : jobs) {
              std::string mid = j.from;
              const auto users = j.from.empty() ? std::vector<ObjectId>{} : objectsWithMaterial(d, j.from);
              const bool alone = std::all_of(users.begin(), users.end(), [&](ObjectId u) { return std::find(j.ids.begin(), j.ids.end(), u) != j.ids.end(); });
              if (j.from.empty() || !alone) {
                RenderMaterial n;
                if (j.from.empty()) {
                  n = newMaterial("Custom");
                  n.name = "Colour " + std::to_string(j.to.r) + " " + std::to_string(j.to.g) + " " + std::to_string(j.to.b);
                  n.roughness = 0.6f, n.reflectivity = 0.5f;
                } else {
                  n = *documentMaterial(d, j.from);   // glass stays glass, and textures stay
                  n.id.clear();
                }
                n.base = j.to;
                mid.clear();
                for (auto& x : d.state().materials) {
                  RenderMaterial k = n;
                  k.id = x->id, k.name = x->name;
                  if (k == *x) mid = x->id;
                }
                if (mid.empty()) mid = addMaterial(d, n);
                if (j.layer && (j.from.empty() || alone)) assignMaterialToLayer(d, j.on, mid);
                else assignMaterial(d, j.ids, mid);
              } else {
                d.editMaterials("Edit material", [&](Document::State& st) {
                  for (auto& x : st.materials)
                    if (x->id == mid) {
                      RenderMaterial n = *x;
                      n.base = j.to;
                      x = std::make_shared<const RenderMaterial>(std::move(n));
                    }
                });
              }
            }
            c.resultMessage = jobs.empty() ? "These materials have the colour of their objects already" : "Colours of " + std::to_string(jobs.size()) + " material(s) set";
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
  add(r, {"RefreshAllTextures", {}, "Read the pictures from their files again, after they were changed in another program", group, Persona::All, {},
          [](CommandContext& c) {
            const auto n = refreshPictures(c.doc());
            c.print(std::to_string(n.changed) + " picture(s) had changed and are read again" + (n.same ? ", " + std::to_string(n.same) + " are as they were" : ""));
            for (auto& p : n.lost) c.print("No file is there any more for " + p + (c.doc().state().pictures.count(p) ? ", so its copy in the document stays" : ""));
          }});
  add(r, {"ReplacePicture", {"RenderReplaceImageFile"}, "Use another file for a picture, in every material that shows it", group, Persona::All, {text("Picture (its name, or \"missing\" for the first that can't be found)"), text("New file")},
          [](CommandContext& c) {
            std::string name = unquoted(c.text(0));
            if (name == "missing")
              for (auto& p : picturesUsed(c.doc()))
                if (!pictureBytes(c.doc(), p)) { name = p; break; }
            if (name == "missing") throw GeometryError("no picture is missing");
            replacePicture(c.doc(), name, unquoted(c.text(1)));
            c.print("Replaced " + name);
          }});
  add(r, {"SetTextureOption", {}, "Change one setting of a texture in a material by typing it", group, Persona::All,
          {text("Material"), choice("Slot", {"Color", "Bump", "Roughness", "Metallic", "Opacity", "Emission"}, "Color"),
           choice("Setting", {"Amount", "On", "Repeat", "Mirror", "Invert", "Grey", "Smooth", "Gamma", "Multiply", "Gain", "Saturation", "Hue", "LowestValue", "HighestValue", "Mask", "MaskTolerance", "NormalMap", "SeeThrough", "Depth", "Rotation",
                              "OffsetU", "OffsetV", "RepeatU", "RepeatV", "Channel"}, "Amount"),
           text("Value: a number, Yes or No, or for Mask a colour or No")},
          [](CommandContext& c) {
            const std::string k = c.text(2), v = unquoted(c.text(3));
            const bool yes = !(lowerCase(v) == "no" || lowerCase(v) == "off" || v == "0");
            auto value = [&](double lo, double hi) {
              try {
                return std::clamp(std::stod(v), lo, hi);
              } catch (...) {
                throw GeometryError("give a number");
              }
            };
            edit(c, unquoted(c.text(0)), [&](RenderMaterial& m) {
              TextureMap2D& t = m.slot(slotFromName(c.text(1)));
              if (!t.used()) throw GeometryError("there is no texture in that slot; SetMaterialTexture puts one there");
              const double mm = atRealSize(t) ? units::mm(c.doc()) : 1;
              if (k == "Amount") t.amount = parseShare(v);
              else if (k == "On") t.on = yes;
              else if (k == "Repeat") t.repeat = yes;
              else if (k == "Mirror") t.mirror = yes;
              else if (k == "Invert") t.invert = yes;
              else if (k == "Grey") t.grayscale = yes;
              else if (k == "Smooth") t.smooth = yes;
              else if (k == "Gamma") t.gamma = value(0.05, 10);
              else if (k == "Multiply") t.multiply = value(0, 100);
              else if (k == "Gain") t.gain = value(0.01, 0.99);
              else if (k == "Saturation") t.saturation = value(0, 10);
              else if (k == "Hue") t.hue = value(-360, 360);
              else if (k == "LowestValue") t.low = value(0, 1);
              else if (k == "HighestValue") t.high = value(0, 1);
              else if (k == "Mask") {
                t.mask = yes;
                if (yes && lowerCase(v) != "yes") t.maskColor = parseColor(v);
              } else if (k == "MaskTolerance") t.maskTolerance = parseShare(v);
              else if (k == "NormalMap") t.normalMap = yes;
              else if (k == "SeeThrough") t.useAlpha = yes;
              else if (k == "Depth") t.depth = value(0, 1e6) * units::mm(c.doc());
              else if (k == "Rotation") t.rotation = value(-3600, 3600);
              else if (k == "OffsetU") t.offsetU = value(-1e9, 1e9) * mm;
              else if (k == "OffsetV") t.offsetV = value(-1e9, 1e9) * mm;
              else if (k == "RepeatU" || k == "RepeatV") {
                const double n = value(-1e6, 1e6);
                if (n != 0) (k == "RepeatU" ? t.repeatU : t.repeatV) = n;
              } else t.channel = int(value(0, 99999));
            });
          }});
  add(r, {"MaterialFromPictures", {}, "Make a material from a set of pictures; their names say what each is for (colour, roughness, normal ...)", group, Persona::All,
          {text("Picture files, with | between them, or a folder"), sized(num("Width of one repeat", "1000"))},
          [](CommandContext& c) {
            std::vector<std::string> files, left;
            std::string all = unquoted(c.text(0));
            for (std::size_t at = 0; at <= all.size();) {
              const auto end = std::min(all.find('|', at), all.size());
              if (end > at) files.push_back(unquoted(all.substr(at, end - at)));
              at = end + 1;
            }
            Transaction tx(c.doc(), "Material from pictures");
            RenderMaterial m = materialFromPictures(c.doc(), files, left);
            for (auto& t : m.tex) t.width = std::max(0.01, c.number(1) * units::mm(c.doc()));
            const auto id = addMaterial(c.doc(), m);
            std::string used;
            for (int k = 0; k < kTexSlots; ++k)
              if (m.tex[std::size_t(k)].used()) used += (used.empty() ? "" : ", ") + std::string(k ? texSlotName(TexSlot(k)) : "Color") + " " + m.tex[std::size_t(k)].image;
            c.print("Made material " + nameOf(c.doc(), id) + ": " + used);
            for (auto& f : left) c.print("Not used: " + f);
          }});
  add(r, {"DoubleSidedMaterial", {}, "Make a material that shows one material on the front of faces and another on the back", group, Persona::All,
          {text("Material for the front"), text("Material for the back"), text("Name", "Double sided")},
          [](CommandContext& c) {
            RenderMaterial m = newMaterial("DoubleSided");
            m.first = materialNamed(c, unquoted(c.text(0))), m.second = materialNamed(c, unquoted(c.text(1))), m.name = unquoted(c.text(2));
            c.print("Made material " + nameOf(c.doc(), addMaterial(c.doc(), m)));
          }});
  add(r, {"BlendMaterials", {}, "Make a material that mixes two others, evenly or by a picture or pattern", group, Persona::All,
          {text("First material"), text("Second material"), text("How much of the second (0 to 1, or a percentage)", "50%"),
           text("Picture or pattern that says where (white = the second; none = everywhere)", "none"), text("Name", "Blend")},
          [](CommandContext& c) {
            RenderMaterial m = newMaterial("Blend");
            m.first = materialNamed(c, unquoted(c.text(0))), m.second = materialNamed(c, unquoted(c.text(1))), m.mix = float(parseShare(c.text(2))), m.name = unquoted(c.text(4));
            if (const std::string by = unquoted(c.text(3)); lowerCase(by) != "none") {
              auto& t = m.slot(TexSlot::Opacity);
              t.a = {255, 255, 255}, t.b = {0, 0, 0}, t.width = 1000;
              if (auto p = patternFromName(by); p && *p != TexturePattern::Image) t.pattern = *p;
              else t.image = keepPicture(c.doc(), by), t.pattern = TexturePattern::Image;
            }
            c.print("Made material " + nameOf(c.doc(), addMaterial(c.doc(), m)));
          }});
  // ---- decals
  add(r, {"ApplyDecal", {"Decal"}, "Stick a picture on objects, on top of their material: a label, a sign, a logo", group, Persona::All,
          {objs("Objects", cuttable), text("Picture file"), choice("Lay it", {"Planar", "Cylindrical", "Spherical", "UV"}, "Planar"),
           when(pt("Lower left corner of the picture, or the centre of the cylinder's base or of the ball"), 2, "UV"), when(pt("End of the lower side, or a point on the round surface where the picture begins"), 2, "UV"),
           when(pt("Upper side, or the other end of the cylinder"), 2, "UV,Spherical"), whenIs(num("Degrees round", "90"), 2, "Cylindrical,Spherical"), whenIs(num("Degrees up and down", "60"), 2, "Spherical"),
           text("Transparency (0 to 1, or a percentage)", "0%"), choice("Show it on faces", {"Both", "Forward", "Backward"}, "Both")},
          [](CommandContext& c) {
            Transaction tx(c.doc(), "Decal");
            Decal d;
            d.image = keepPicture(c.doc(), unquoted(c.text(1)));
            const std::string how = c.text(2);
            d.transparency = parseShare(c.text(8));
            d.side = c.text(9) == "Forward" ? Decal::Forward : c.text(9) == "Backward" ? Decal::Backward : Decal::Both;
            auto& m = d.place;
            if (how == "Planar") {
              const Vec3 a = c.point(3), x = c.point(4) - a;
              const Vec3 u = x.normalized(), h = c.point(5) - a;
              const Vec3 y = h - u * h.dot(u);
              if (x.length() < 1e-9 || y.length() < 1e-9) throw GeometryError("the three points give the picture no size");
              m.type = MappingType::Planar, m.frame = Plane{a + x * 0.5 + y * 0.5, u, y.normalized()}, m.size = {x.length(), y.length(), std::min(x.length(), y.length())};
            } else if (how == "Cylindrical") {
              const Vec3 a = c.point(3), up = c.point(5) - a, z = up.normalized();
              Vec3 x = c.point(4) - a;
              x = x - z * x.dot(z);
              if (up.length() < 1e-9 || x.length() < 1e-9) throw GeometryError("the points give no cylinder");
              m.type = MappingType::Cylindrical, m.frame = Plane{a + up * 0.5, x.normalized(), z.cross(x.normalized())}, m.size = {2 * x.length(), 2 * x.length(), up.length()};
              d.from = 0, d.to = std::clamp(c.number(6), 0.1, 360.0);
            } else if (how == "Spherical") {
              const Vec3 a = c.point(3), z = c.cplane().normal();
              const Vec3 out = c.point(4) - a;
              Vec3 x = out - z * out.dot(z);
              const double rad = out.length();
              if (rad < 1e-9) throw GeometryError("the points give no ball");
              x = x.length() < rad * 1e-6 ? c.cplane().xAxis : x.normalized();
              m.type = MappingType::Spherical, m.frame = Plane{a, x, z.cross(x)}, m.size = {2 * rad, 2 * rad, 2 * rad};
              const double tilt = std::clamp(c.number(7), 0.1, 180.0) / 2;
              d.from = 0, d.to = std::clamp(c.number(6), 0.1, 360.0), d.low = -tilt, d.high = tilt;
            } else {
              m.type = MappingType::Surface;
            }
            for (auto id : c.objects(0)) mapping::addDecal(c.doc(), id, d);
            c.print("Decal " + d.image + " on " + std::to_string(c.objects(0).size()) + " object(s); Rendered views show it");
          }});
  add(r, {"EditDecal", {}, "Change a decal of objects by typing", group, Persona::All,
          {objs("Objects", cuttable), integer("Decal (1 = the lowest)", "1"),
           choice("Setting", {"Transparency", "Show", "Side", "Picture", "From", "To", "Low", "High", "Raise", "Lower"}, "Transparency"), text("Value", "0")},
          [](CommandContext& c) {
            const std::string k = c.text(2), v = unquoted(c.text(3));
            const std::size_t at = std::size_t(std::max(1, c.integer(1)) - 1);
            Transaction tx(c.doc(), "Edit decal");
            const std::string pic = k == "Picture" ? keepPicture(c.doc(), v) : "";
            int n = 0;
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              if (!o->decals || at >= o->decals->size()) continue;
              auto all = *o->decals;
              auto& d = all[at];
              auto value = [&] {
                try {
                  return std::stod(v);
                } catch (...) {
                  throw GeometryError("give a number of degrees");
                }
              };
              if (k == "Transparency") d.transparency = parseShare(v);
              else if (k == "Show") d.on = !(lowerCase(v) == "no" || lowerCase(v) == "off" || v == "0");
              else if (k == "Side") d.side = lowerCase(v) == "forward" ? Decal::Forward : lowerCase(v) == "backward" ? Decal::Backward : Decal::Both;
              else if (k == "Picture") d.image = pic;
              else if (k == "Raise") { if (at + 1 < all.size()) std::swap(all[at], all[at + 1]); }
              else if (k == "Lower") { if (at) std::swap(all[at], all[at - 1]); }
              else (k == "From" ? d.from : k == "To" ? d.to : k == "Low" ? d.low : d.high) = value();
              mapping::setDecals(c.doc(), id, std::move(all)), ++n;
            }
            if (!n) throw GeometryError("none of these has a decal of that number");
          }});
  add(r, {"RemoveDecal", {}, "Take decals off objects (0 = all of them)", group, Persona::All, {objs("Objects", cuttable), integer("Decal (1 = the lowest, 0 = all)", "0")},
          [](CommandContext& c) {
            const int k = c.integer(1);
            int n = 0;
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              if (!o->decals) continue;
              auto all = *o->decals;
              if (k <= 0) n += int(all.size()), all.clear();
              else if (std::size_t(k) <= all.size()) all.erase(all.begin() + k - 1), ++n;
              else continue;
              mapping::setDecals(c.doc(), id, std::move(all));
            }
            c.print(std::to_string(n) + " decal(s) taken off");
          }});
  add(r, {"DeleteUnusedMaterials", {}, "Delete the materials that no object, block, layer or ground uses", group, Persona::All, {},
          [](CommandContext& c) { c.print(std::to_string(deleteUnusedMaterials(c.doc())) + " material(s) deleted"); }});
}

}  // namespace ak
