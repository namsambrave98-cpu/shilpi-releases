#include "properties_panel.hpp"

#include "app.hpp"
#include "file_dialog.hpp"
#include "icons3d.hpp"
#include "layers_panel.hpp"
#include "layout_view.hpp"
#include "materials_panel.hpp"
#include "prop_rows.hpp"
#include "render_tools.hpp"
#include "ribbon.hpp"
#include "steel/ui.hpp"

#include <akriti/steel/steel.hpp>
#include <akriti/sculpt/bridge.hpp>
#include <akriti/annotation.hpp>
#include <akriti/bim_view.hpp>
#include <akriti/blocks.hpp>
#include <akriti/drafting.hpp>
#include <akriti/clipping.hpp>
#include <akriti/geometry.hpp>
#include <akriti/hatching.hpp>
#include <akriti/layers.hpp>
#include <akriti/layouts.hpp>
#include <akriti/link/lapin.hpp>
#include <akriti/mesh.hpp>
#include <akriti/subd.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BezierCurve.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

namespace ak::app {

namespace {

constexpr double kPiP = 3.14159265358979323846;

// The floor of each element is the engine's to say: asked when a file's model is opened in Lapin, and
// again on leaving the BIM screen, before the model is taken back.
[[maybe_unused]] const bool kFloorSteps = [] {
  link::onBimOpen([](link::LapinEngine& engine, Document& doc) { bim::setFloors(doc, engine.nodes()); });
  link::onBimLeave([](link::LapinEngine& engine, Document& doc) { bim::setFloors(doc, engine.nodes(), true); });
  return true;
}();

std::string num(double v) {
  if (std::abs(v) < 5e-7) v = 0;
  char b[48];
  std::snprintf(b, sizeof b, "%.6g", v);
  if (std::string(b).find('e') != std::string::npos) std::snprintf(b, sizeof b, std::abs(v) < 1 ? "%.6f" : "%.3f", v);
  return b;
}
// Three decimals; more for what is small in the file's unit (a few mm2 in a file in metres).
std::string fixed(double v, const std::string& unit) {
  char b[64];
  if (v != 0 && std::abs(v) < 0.1) std::snprintf(b, sizeof b, "%.4g", std::abs(v) < 1e-12 ? 0.0 : v);
  else std::snprintf(b, sizeof b, "%.3f", v);
  return b + (" " + unit);
}
// Geometry is kept in the file's unit, so it is shown in that unit, as Length, Area and Volume do.
std::string unitOf(const Document& doc, const char* power = "") { return std::string(unitName(doc.state().units)) + power; }

// What to measure: a SubD shown flat still has the size of its smooth form. Kept while the SubD is there.
const Object& measuredAs(const Object& o) {
  if (!o.subd || !o.subd->cage.flat) return o;
  static std::map<const SubDForm*, std::pair<std::weak_ptr<const SubDForm>, Object>> kept;
  if (auto it = kept.find(o.subd.get()); it != kept.end() && !it->second.first.expired()) return it->second.second;
  std::erase_if(kept, [](auto& k) { return k.second.first.expired(); });
  Object q;
  try {
    q.shape = subd::smoothShape(o);
  } catch (const std::exception&) {
    q.shape = o.shape;
  }
  auto& at = kept[o.subd.get()];
  at.first = o.subd, at.second = std::move(q);
  return at.second;
}
std::string point(const Vec3& p) { return num(p.x) + ", " + num(p.y) + ", " + num(p.z); }

// What an object is, in a word or two.
std::string typeName(const Object& o) {
  if (o.detail) return "detail";
  if (clip::isClippingPlane(o)) return "clipping plane";
  if (o.annotation) return annotation::kindName(o.annotation->kind);
  if (hatching::isHatch(o)) return "hatch";
  if (o.subd) return "SubD";
  if (o.light) return "light";
  if (o.block) return "block";
  switch (o.kind()) {
    case GeomKind::Point: return "point";
    case GeomKind::Curve: return BRep_Tool::IsClosed(o.shape) ? "closed curve" : "curve";
    case GeomKind::Surface: return "surface";
    case GeomKind::PolySurface: return "open polysurface";
    case GeomKind::Solid: return "solid";
    case GeomKind::Mesh: return "mesh";
    default: return geomKindName(o.kind());
  }
}
bool plainGeometry(const Object& o) { return !o.detail && !o.annotation && !o.block && !o.light && !hatching::isHatch(o) && !clip::isClippingPlane(o); }
bool hasFaces(const Object& o) {
  if (!plainGeometry(o)) return false;
  const GeomKind k = o.kind();
  return k == GeomKind::Surface || k == GeomKind::PolySurface || k == GeomKind::Solid || k == GeomKind::Mesh;
}
bool isPlainCurve(const Object& o) { return plainGeometry(o) && o.kind() == GeomKind::Curve; }

// Works out what App::measureAll does not: the smooth form of SubD objects shown flat.
void measureFlat(const std::vector<ObjectPtr>& objs) {
  for (auto& o : objs)
    if (const Object& q = measuredAs(*o); &q != o.get()) {
      if (q.kind() == GeomKind::Solid) measure::volume(q);
      measure::area(q);
    }
}

// The value they all have, or nothing when they differ.
template <class F>
auto shared(const std::vector<ObjectPtr>& objs, F get) -> std::optional<std::decay_t<decltype(get(*objs.front()))>> {
  auto v = get(*objs.front());
  for (auto& o : objs)
    if (!(get(*o) == v)) return std::nullopt;
  return v;
}

bool swatchButton(const char* id, const Color& c) {
  return ImGui::ColorButton(id, {c.r / 255.f, c.g / 255.f, c.b / 255.f, 1}, ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoBorder,
                            {ImGui::GetFrameHeight(), ImGui::GetFrameHeight()});
}

}  // namespace

// ---- typing and changing --------------------------------------------------------------------------

void PropertiesUi::attempt(const std::function<void()>& f) {
  try {
    f();
  } catch (const std::exception& e) {
    a_.print(e.what());
  }
}

void PropertiesUi::change(const Ids& ids, const char* label, const std::function<void(Object&)>& f) {
  attempt([&] {
    Transaction tx(a_.doc_, label);
    for (auto id : ids)
      if (auto o = a_.doc_.get(id)) {
        Object n = *o;
        f(n);
        a_.doc_.replace(id, n);
      }
  });
}

void PropertiesUi::text(const char* id, const std::string& shown, const char* hint, const Ids& ids,
                        std::function<void(const std::string&, const Ids&)> commit) {
  const ImGuiID wid = ImGui::GetID(id);
  std::string buf = typing_.id == wid ? typing_.now : shown;
  ImGui::InputTextWithHint(id, hint, &buf, ImGuiInputTextFlags_AutoSelectAll);
  if (ImGui::IsItemActivated()) typing_ = {wid, buf, shown, ids, commit, 0};
  if (typing_.id != wid) return;
  typing_.now = buf, typing_.frame = ImGui::GetFrameCount();
  if (ImGui::IsItemDeactivated()) {
    const Typing done = std::exchange(typing_, {});
    if (done.now != done.was) done.commit(done.now, done.ids);
  }
}

void PropertiesUi::number(const char* id, double shown, bool same, const Ids& ids, std::function<void(double, const Ids&)> commit) {
  const LengthUnit unit = a_.doc_.state().units;
  text(id, same ? num(shown) : std::string(), "varies", ids, [commit, unit](const std::string& s, const Ids& to) {
    double v = 0;
    if (parseLengthText(s, unit, v)) {
      if (std::isfinite(v)) commit(v, to);
      return;
    }
    char* end = nullptr;
    v = std::strtod(s.c_str(), &end);
    if (end != s.c_str() && std::isfinite(v)) commit(v, to);
  });
}

void PropertiesUi::finishTyping() {
  // The box is gone (something else was picked, or the page changed): what was typed still counts.
  if (!typing_.id || typing_.frame >= ImGui::GetFrameCount() - 1) return;
  const Typing done = std::exchange(typing_, {});
  if (done.now != done.was) done.commit(done.now, done.ids);
}

// ---- the panel --------------------------------------------------------------------------------------

std::vector<PropertiesUi::Page> PropertiesUi::pages(const Picked& p) const {
  std::vector<Page> out;
  if (a_.steelCreating()) return {{"Steel", "SteelBeam"}};
  if (p.objs.empty()) {
    if (!a_.subSel_.empty()) return {{"Object", "Properties"}, {"Material", "Materials"}};
    if (a_.doc_.view().layout && !a_.doc_.view().detail) out.push_back({"Layout", "Layout"});
    out.push_back({"View", "Camera"});
    out.push_back({"File", "Save"});
    return out;
  }
  if (std::all_of(p.objs.begin(), p.objs.end(), [](const ObjectPtr& o) { return o->steel != nullptr; })) out.push_back({"Steel", "SteelBeam"});
  out.push_back({"Object", "Properties"});
  bool faces = false, notes = false, dims = false, hatch = false, lights = false, detail = false, cut = false, block = false, bim = false;
  for (auto& o : p.objs) {
    faces |= o->mapping != nullptr && !o->light;
    if (o->annotation) (drafting::isDimension(*o->annotation) ? dims : notes) = true;
    hatch |= hatching::isHatch(*o) && o->drafting && o->drafting->fill;
    lights |= o->light.has_value();
    detail |= o->detail.has_value();
    cut |= clip::isClippingPlane(*o);
    block |= o->block.has_value();
    bim |= o->bim.has_value();
  }
  if (faces) out.push_back({"Material", "Materials"}), out.push_back({"Texture mapping", "ApplyBoxMapping"});
  if (dims) out.push_back({"Dimension", "Dim"});
  else if (notes) out.push_back({"Text", "Text"});
  if (hatch) out.push_back({"Hatch", "Hatch"});
  if (lights) out.push_back({"Light", "PointLight"});
  if (detail && p.objs.size() == 1) out.push_back({"Detail", "Detail"});
  if (cut) out.push_back({"Clipping plane", "ClippingPlane"});
  if (block) out.push_back({"Block", "BlockManager"});
  out.push_back({"User text", "Table"});
  if (bim || a_.persona_ == Persona::Bim) out.push_back({"BIM", "IfcClass"});
  return out;
}

void PropertiesUi::tabs(const std::vector<Page>& list) {
  const float u = props::px(), b = 30 * u;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float room = ImGui::GetContentRegionAvail().x;
  float x = 0;
  for (auto& pg : list) {
    if (x > 0 && x + b <= room) ImGui::SameLine(0, 2 * u);
    else x = 0;
    x += b + 2 * u;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::PushID(pg.name);
    if (ImGui::InvisibleButton("page", {b, b})) page_ = pg.name;
    const bool on = page_ == pg.name, hot = ImGui::IsItemHovered();
    if (on || hot) dl->AddRectFilled(at, {at.x + b, at.y + b}, ImGui::GetColorU32(on ? ImGuiCol_TabSelected : ImGuiCol_ButtonHovered), 4 * u);
    if (on) dl->AddLine({at.x + 4 * u, at.y + b}, {at.x + b - 4 * u, at.y + b}, IM_COL32(217, 115, 26, 255), 2 * u);
    drawIcon3d(dl, pg.icon, {at.x + b * 0.17f, at.y + b * 0.17f}, b * 0.66f, ImGui::GetColorU32(ImGuiCol_Text), a_.iconAccent());
    if (hot && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", pg.name);
    ImGui::PopID();
  }
  ImGui::Separator();
}

void PropertiesUi::header(const Picked& p) {
  if (page_ == "Steel" && a_.steelCreating()) {
    ImGui::Text("New  ·  %s", toolName(a_.session_.command()->name, "Steel").c_str());
    return;
  }
  if (p.objs.size() == 1) {
    const Object& o = *p.objs[0];
    // A steel piece is named as what it is (Beam, Connection), not as the mesh that shows it.
    std::string what = typeName(o);
    if (page_ == "Steel")
      if (const steel::Entity* e = steel::entityOf(a_.doc_, o.id)) {
        if (const auto* part = e->as<steel::PartData>()) what = part->type;
        else what = e->as<steel::JointData>() ? "Connection" : e->as<steel::BoltData>() ? "Bolt group" : e->as<steel::WeldData>() ? "Weld" : e->as<steel::GridData>() ? "Grid" : "Construction line";
      }
    ImGui::Text("%s  ·  %s", page_.c_str(), what.c_str());
  } else if (p.objs.size() > 1) {
    std::map<std::string, int> kinds;
    for (auto& o : p.objs) ++kinds[typeName(*o)];
    std::string all;
    for (auto& [name, n] : kinds) all += (all.empty() ? "" : ", ") + std::to_string(n) + " " + name + (n == 1 || name == "text" || name.ends_with("h") ? "" : "s");
    ImGui::Text("%s  ·  %zu objects", page_.c_str(), p.objs.size());
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", all.c_str());
    ImGui::PopStyleColor();
  } else {
    ImGui::TextUnformatted(page_.c_str());
  }
}

void PropertiesUi::draw() {
  finishTyping();
  Picked p;
  for (auto id : a_.doc_.selection())
    if (auto o = a_.doc_.get(id)) p.ids.push_back(id), p.objs.push_back(o);
  const auto list = pages(p);
  // On the Structural screen a newly picked steel object shows its steel page first.
  if (a_.persona_ == Persona::Structural && !list.empty() && std::string(list.front().name) == "Steel" && p.ids != lastPicked_) page_ = "Steel";
  lastPicked_ = p.ids;
  // A creation command turns the pane to what it will make, once.
  if (a_.steelCreating()) {
    const std::string now = a_.session_.command()->name;
    if (a_.steelUi().creating != now) a_.steelUi().creating = now, page_ = "Steel";
  } else if (a_.persona_ == Persona::Structural && a_.session_.status() != CommandSession::Status::Collecting) {
    a_.steelUi().creating.clear();
  }
  const std::string wanted = page_;
  const bool there = std::any_of(list.begin(), list.end(), [&](const Page& x) { return page_ == x.name; });
  if (!there) page_ = list.front().name;
  const std::string shown = page_;
  tabs(list);
  // Unless another was clicked, the page asked for stays the one wanted: it is back when something that has it is picked.
  const bool fellBack = !there && page_ == shown;
  header(p);
  ImGui::PushID(page_.c_str());
  if (p.objs.empty() && !a_.subSel_.empty()) {
    if (page_ == "Material") a_.materialsUi_->materialPage({}, faceRefs());
    else partsPage();
  } else if (page_ == "View") {
    if (ViewPanel* v = &a_.views_[std::size_t(a_.activeView_)]; App::modelView(a_.activeView_)) viewRows(*v);
    else ImGui::TextWrapped("Click in a model view to see its settings.");
  } else if (page_ == "Layout") layoutPage();
  else if (page_ == "File") filePage();
  else if (page_ == "Object") objectPage(p);
  else if (page_ == "Material") a_.materialsUi_->materialPage(p.ids, {});
  else if (page_ == "Texture mapping") a_.materialsUi_->mappingPage(p.ids);
  else if (page_ == "Text" || page_ == "Dimension") a_.annotationProperties();
  else if (page_ == "Hatch") hatchPage(p);
  else if (page_ == "Light") {
    Ids lights;
    for (auto& o : p.objs)
      if (o->light) lights.push_back(o->id);
    if (props::section("Light")) a_.lightProperties(lights);
  } else if (page_ == "Detail") a_.layoutsUi_->detailProperties(p.ids[0]);
  else if (page_ == "Clipping plane") {
    for (auto& o : p.objs)
      if (clip::isClippingPlane(*o)) {
        if (props::section("Clipping plane")) a_.clippingProperties(o->id);
        break;
      }
  } else if (page_ == "Block") blockPage(p);
  else if (page_ == "User text") userTextPage(p);
  else if (page_ == "BIM") bimPage(p);
  else if (page_ == "Steel") steelPage(p);
  ImGui::PopID();
  if (fellBack) page_ = wanted;
}

// ---- the Object page ---------------------------------------------------------------------------------

bool PropertiesUi::bimElement(const Picked& p) {
  auto text = [](const Object& o, const char* key) {
    const auto it = o.userText.find(key);
    return it == o.userText.end() ? std::string() : it->second;
  };
  // Picked: one element, whole or in part, and nothing else.
  std::string element;
  for (auto& o : p.objs) {
    const std::string mine = text(*o, bim::kViewElementKey);
    if (!o->userText.count(bim::kViewKey) || mine.empty() || (!element.empty() && mine != element)) return false;
    element = mine;
  }
  if (element.empty() || !props::section("BIM element") || !props::begin("bimelement")) return !element.empty();
  const Object& o = *p.objs.front();
  const std::string cls = text(o, bim::kViewClassKey), floor = text(o, bim::kViewFloorKey);
  const std::string type = cls.rfind("Ifc", 0) == 0 ? cls.substr(3) : cls;
  props::say("Name", o.name.empty() ? "-" : o.name.c_str());
  props::say("Type", type.empty() ? "-" : type.c_str());
  props::say("Floor", floor.empty() ? "-" : floor.c_str());
  if (o.color) {
    props::row("Colour");
    ImGui::ColorButton("##elementcolour", ImVec4(o.color->r / 255.f, o.color->g / 255.f, o.color->b / 255.f, 1), ImGuiColorEditFlags_NoTooltip);
  }
  props::say("ID", element.c_str());
  props::end();
  if (ImGui::Button("Edit in BIM", {-FLT_MIN, 0})) {
    // Lapin takes no word from outside on what to select, so the element is named for the person.
    a_.print("BIM: to edit it, pick " + (o.name.empty() ? type : "\"" + o.name + "\" (" + type + ")") + (floor.empty() ? "" : " on " + floor));
    a_.setPersona(Persona::Bim);
  }
  ImGui::TextWrapped("Shown here as it is in BIM. Change it there.");
  return true;
}

void PropertiesUi::objectPage(const Picked& p) {
  if (bimElement(p)) {
    if (p.objs.size() == 1) geometry(*p.objs[0]);
    return;
  }
  attributes(p);
  arrows(p);
  rendering(p);
  if (props::section("Line and print") && props::begin("print")) {
    a_.layersUi_->objectProperties();
    props::end();
  }
  const bool cuts = std::any_of(p.objs.begin(), p.objs.end(), [](const ObjectPtr& o) { return !o->detail && (hasFaces(*o) || clip::isClippingPlane(*o)); });
  if (cuts && props::section("Section style", false) && props::begin("section")) {
    a_.layersUi_->sectionProperties();
    props::end();
  }
  if (p.objs.size() == 1) geometry(*p.objs[0]);
  else if (props::section("Size", false)) {
    // A volume of many faces takes time, so a big selection is measured only when asked.
    int work = 0;
    for (auto& o : p.objs)
      if (o->kind() == GeomKind::Solid) work += measure::known(measuredAs(*o)) ? 1 : 1 + measure::faces(measuredAs(*o));
    BBox all;
    for (auto& o : p.objs) all.add(measure::box(measuredAs(*o)));
    if (props::begin("size")) {
      const Vec3 s = all.size();
      props::say(("Together (" + unitOf(a_.doc_) + ")").c_str(), (num(s.x) + " × " + num(s.y) + " × " + num(s.z)).c_str());
      if (work > 0 && work <= 300) {
        double vol = 0;
        for (auto& o : p.objs)
          if (o->kind() == GeomKind::Solid) vol += measure::volume(measuredAs(*o));
        props::say("Total volume", fixed(vol, unitOf(a_.doc_, "³")).c_str());
      }
      props::end();
    }
    if (work > 300 && ImGui::Button("Work out the total volume")) {
      a_.measureAll();
      measureFlat(p.objs);
    }
  }
  ImGui::Spacing();
  if (ImGui::Button("Match...")) a_.runShortcut("MatchProperties");
  ImGui::SetItemTooltip("Give these the layer, colour and line style of another object");
  ImGui::SameLine();
  ImGui::BeginDisabled(p.objs.size() != 1);
  if (ImGui::Button("Details...")) detailsOf_ = p.ids[0], detailsOpen_ = true;
  ImGui::EndDisabled();
}

void PropertiesUi::attributes(const Picked& p) {
  if (!props::section("Object") || !props::begin("object")) return;
  Document& doc = a_.doc_;
  const auto& objs = p.objs;
  const Object& first = *objs[0];

  const auto type = shared(objs, [](const Object& o) { return typeName(o); });
  props::say("Type", type ? type->c_str() : "Varies");

  props::row("Name");
  const auto name = shared(objs, [](const Object& o) { return o.name; });
  text("##name", name.value_or(""), name ? "" : "varies", p.ids,
       [this](const std::string& s, const Ids& ids) { change(ids, "Name", [&](Object& o) { o.name = s; }); });

  props::row("Hyperlink");
  const auto link = shared(objs, [](const Object& o) {
    const auto it = o.userText.find("Hyperlink");
    return it == o.userText.end() ? std::string() : it->second;
  });
  text("##link", link.value_or(""), link ? "" : "varies", p.ids, [this](const std::string& s, const Ids& ids) {
    change(ids, "Hyperlink", [&](Object& o) {
      if (s.empty()) o.userText.erase("Hyperlink");
      else o.userText["Hyperlink"] = s;
    });
  });

  props::row("Layer");
  const auto layer = shared(objs, [](const Object& o) { return o.layer; });
  const Layer* l = layer ? doc.layer(*layer) : nullptr;
  if (l) {
    if (swatchButton("##lc", l->color)) a_.showPanel("Layers");
    ImGui::SameLine(0, 4 * props::px());
    ImGui::SetNextItemWidth(-FLT_MIN);
  }
  if (ImGui::BeginCombo("##layer", l ? doc.layerPath(l->id).c_str() : "Varies")) {
    for (auto& ly : doc.state().layers) {
      ImGui::PushID(int(ly.id));
      swatchButton("##s", ly.color);
      ImGui::SameLine();
      if (ImGui::Selectable(doc.layerPath(ly.id).c_str(), layer && *layer == ly.id)) attempt([&] { layers::changeObjectLayer(doc, p.ids, ly.id); });
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }

  props::row("Display colour");
  const auto own = shared(objs, [](const Object& o) { return o.color.has_value(); });
  const auto colour = shared(objs, [&](const Object& o) { return doc.displayColor(o); });
  float c[3] = {0.5f, 0.5f, 0.5f};
  if (const Color k = colour.value_or(doc.displayColor(first)); true) c[0] = k.r / 255.f, c[1] = k.g / 255.f, c[2] = k.b / 255.f;
  const bool picked = ImGui::ColorEdit3("##colour", c, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel);
  if (picked) {
    if (!a_.render_->editing && !doc.inTransaction() && ImGui::IsAnyItemActive()) doc.begin("Colour"), a_.render_->editing = true;
    const Color k{std::uint8_t(std::lround(c[0] * 255)), std::uint8_t(std::lround(c[1] * 255)), std::uint8_t(std::lround(c[2] * 255)), 255};
    change(p.ids, "Colour", [&](Object& o) { o.color = k; });
  }
  ImGui::SameLine();
  ImGui::SetNextItemWidth(-FLT_MIN);
  if (ImGui::BeginCombo("##colourfrom", !own ? "Varies" : *own ? "Its own" : "By layer")) {
    if (ImGui::Selectable("By layer", own && !*own)) change(p.ids, "Colour by layer", [](Object& o) { o.color.reset(); });
    if (ImGui::Selectable("Its own", own && *own)) change(p.ids, "Colour of its own", [&](Object& o) {
        if (!o.color) o.color = doc.displayColor(o);
      });
    ImGui::EndCombo();
  }

  props::row("Display mode");
  const auto mode = shared(objs, [](const Object& o) { return o.plot.display; });
  if (ImGui::BeginCombo("##mode", !mode ? "Varies" : mode->empty() ? "As the view" : mode->c_str())) {
    for (const char* m : {"", "Wireframe", "Shaded", "Ghosted", "Rendered"})
      if (ImGui::Selectable(*m ? m : "As the view", mode && *mode == m)) change(p.ids, "Display mode", [m](Object& o) { o.plot.display = m; });
    ImGui::EndCombo();
  }

  if (std::any_of(objs.begin(), objs.end(), [](const ObjectPtr& o) { return !o->block && (o->kind() == GeomKind::Surface || o->kind() == GeomKind::PolySurface || o->kind() == GeomKind::Solid); })) {
    props::row("Display quality");
    const auto fine = shared(objs, [](const Object& o) { return o.displayQuality; });
    if (ImGui::BeginCombo("##fine", !fine ? "Varies" : fine->empty() ? "As the file" : fine->c_str())) {
      for (const char* q : {"", "Jagged", "Normal", "Smooth"})
        if (ImGui::Selectable(*q ? q : "As the file", fine && *fine == q)) change(p.ids, "Display quality", [q](Object& o) { o.displayQuality = q; });
      ImGui::EndCombo();
    }
  }

  // Which of flat things that lie on each other is seen.
  if (std::any_of(objs.begin(), objs.end(), [](const ObjectPtr& o) { return o->kind() == GeomKind::Curve || o->annotation || hatching::isHatch(*o); })) {
    props::row("Draw order");
    const auto order = shared(objs, [](const Object& o) { return o.plot.drawOrder; });
    number("##order", order.value_or(0), order.has_value(), p.ids, [this](double v, const Ids& ids) {
      change(ids, "Draw order", [&](Object& o) { o.plot.drawOrder = int(std::clamp(v, -1e6, 1e6)); });
    });
  }

  props::row("Group");
  const auto groups = shared(objs, [](const Object& o) { return o.groups; });
  std::string g;
  if (groups)
    for (auto it = groups->rbegin(); it != groups->rend(); ++it) g += (g.empty() ? "" : " > ") + *it;
  const bool grouped = std::any_of(objs.begin(), objs.end(), [](const ObjectPtr& o) { return !o->groups.empty(); });
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(!groups ? "Varies" : g.empty() ? "None" : g.c_str());
  if (grouped) {
    ImGui::SameLine();
    if (ImGui::SmallButton("Ungroup")) a_.runCommandLine("Ungroup");
  } else if (objs.size() > 1) {
    ImGui::SameLine();
    if (ImGui::SmallButton("Group")) a_.runCommandLine("Group");
  }
  props::end();
}

void PropertiesUi::arrows(const Picked& p) {
  if (!std::all_of(p.objs.begin(), p.objs.end(), [](const ObjectPtr& o) { return isPlainCurve(*o); })) return;
  if (!props::section("Curve arrowheads", false) || !props::begin("arrows")) return;
  auto get = [](const Object& o) { return o.drafting && o.drafting->arrows ? *o.drafting->arrows : CurveArrows{}; };
  auto set = [&](const Ids& ids, const std::function<void(CurveArrows&)>& f) {
    change(ids, "Arrowheads", [&](Object& o) {
      CurveArrows a = o.drafting && o.drafting->arrows ? *o.drafting->arrows : CurveArrows{};
      f(a);
      if (!o.drafting) o.drafting.emplace();
      if (a.start.empty() && a.end.empty()) o.drafting->arrows.reset();
      else o.drafting->arrows = a;
    });
  };
  for (const bool atStart : {true, false}) {
    props::row(atStart ? "At the start" : "At the end");
    const auto now = shared(p.objs, [&](const Object& o) { return atStart ? get(o).start : get(o).end; });
    if (ImGui::BeginCombo(atStart ? "##start" : "##end", !now ? "Varies" : now->empty() ? "None" : now->c_str())) {
      auto pick = [&](const std::string& n) { set(p.ids, [&](CurveArrows& a) { (atStart ? a.start : a.end) = n; }); };
      if (ImGui::Selectable("None", now && now->empty())) pick("");
      for (auto& n : annotation::arrowNames())
        if (n != "None" && ImGui::Selectable(n.c_str(), now && *now == n)) pick(n);
      ImGui::EndCombo();
    }
  }
  props::row(("Size (" + unitOf(a_.doc_) + ")").c_str());
  const auto size = shared(p.objs, [&](const Object& o) { return get(o).size; });
  number("##arrowsize", size.value_or(3), size.has_value(), p.ids, [set](double v, const Ids& ids) {
    if (v > 0) set(ids, [&](CurveArrows& a) { a.size = v; });
  });
  props::end();
}

void PropertiesUi::rendering(const Picked& p) {
  std::vector<ObjectPtr> solid;
  Ids ids;
  for (auto& o : p.objs)
    if (hasFaces(*o)) solid.push_back(o), ids.push_back(o->id);
  if (solid.empty()) return;
  if (props::section("Rendering") && props::begin("rendering")) {
    auto tick = [&](const char* label, const char* id, auto get, auto set) {
      props::row(label);
      const auto now = shared(solid, get);
      bool on = now.value_or(true);
      if (!now) ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, true);
      const bool clicked = ImGui::Checkbox(id, &on);
      if (!now) ImGui::PopItemFlag();
      if (clicked) change(ids, label, [&](Object& o) { set(o, on); });
    };
    tick("Casts shadows", "##casts", [](const Object& o) { return o.castsShadows; }, [](Object& o, bool v) { o.castsShadows = v; });
    tick("Takes shadows", "##takes", [](const Object& o) { return o.receivesShadows; }, [](Object& o, bool v) { o.receivesShadows = v; });
    props::end();
  }
  Ids curved;
  std::vector<ObjectPtr> surfaces;
  for (auto& o : solid)
    if (o->kind() != GeomKind::Mesh) surfaces.push_back(o), curved.push_back(o->id);
  if (surfaces.empty() || !props::section("Isocurves") || !props::begin("iso")) return;
  props::row("Show");
  const auto on = shared(surfaces, [](const Object& o) { return o.isocurves > 0; });
  bool shown = on.value_or(false);
  if (!on) ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, true);
  const bool clicked = ImGui::Checkbox("##iso", &shown);
  if (!on) ImGui::PopItemFlag();
  if (clicked) change(curved, "Isocurves", [&](Object& o) { o.isocurves = shown ? std::max(1, o.isocurves) : 0; });
  props::row("Density", !shown && on.has_value());
  const auto d = shared(surfaces, [](const Object& o) { return std::max(1, o.isocurves); });
  number("##density", d.value_or(1), d.has_value(), curved, [this](double v, const Ids& to) {
    change(to, "Isocurve density", [&](Object& o) { o.isocurves = int(std::clamp(std::round(v), 1.0, 50.0)); });
  });
  props::end();
}

void PropertiesUi::geometry(const Object& o) {
  if (o.annotation || o.light || o.detail) return;  // their own pages say what there is
  if (!props::section("Geometry") || !props::begin("geometry")) return;
  const GeomKind k = o.kind();
  if (plainGeometry(o)) {
    if (k == GeomKind::Point) {
      TopTools_IndexedMapOfShape v;
      TopExp::MapShapes(o.shape, TopAbs_VERTEX, v);
      if (v.Extent() == 1) {
        const gp_Pnt q = BRep_Tool::Pnt(TopoDS::Vertex(v(1)));
        props::say("Position", point({q.X(), q.Y(), q.Z()}).c_str());
      } else props::say("Points", std::to_string(v.Extent()).c_str());
    } else if (k == GeomKind::Curve) {
      TopTools_IndexedMapOfShape e;
      TopExp::MapShapes(o.shape, TopAbs_EDGE, e);
      if (e.Extent() == 1 && !BRep_Tool::Degenerated(TopoDS::Edge(e(1)))) {
        BRepAdaptor_Curve c(TopoDS::Edge(e(1)));
        const auto t = c.GetType();
        if (t == GeomAbs_Line) props::say("Kind", "Line");
        else if (t == GeomAbs_Circle) {
          props::say("Kind", std::abs(c.LastParameter() - c.FirstParameter() - 2 * kPiP) < 1e-6 ? "Circle" : "Arc");
          props::say("Radius", fixed(c.Circle().Radius(), unitOf(a_.doc_)).c_str());
          const gp_Pnt q = c.Circle().Location();
          props::say("Centre", point({q.X(), q.Y(), q.Z()}).c_str());
        } else if (t == GeomAbs_Ellipse) {
          props::say("Kind", "Ellipse");
          props::say("Radii", (num(c.Ellipse().MajorRadius()) + " and " + num(c.Ellipse().MinorRadius()) + " " + unitOf(a_.doc_)).c_str());
        } else {
          props::say("Kind", t == GeomAbs_BezierCurve ? "Bezier" : "NURBS curve");
          if (t == GeomAbs_BSplineCurve) {
            props::say("Degree", std::to_string(c.BSpline()->Degree()).c_str());
            props::say("Control points", std::to_string(c.BSpline()->NbPoles()).c_str());
          } else if (t == GeomAbs_BezierCurve) {
            props::say("Degree", std::to_string(c.Bezier()->Degree()).c_str());
          }
        }
      } else props::say("Segments", std::to_string(e.Extent()).c_str());
      props::say("Closed", BRep_Tool::IsClosed(o.shape) ? "Yes" : "No");
      props::say("Length", fixed(measure::length(o), unitOf(a_.doc_)).c_str());
    } else if (k == GeomKind::Mesh) {
      if (auto m = mesh::of(o.shape)) {
        props::say("Vertices", std::to_string(m->v.size()).c_str());
        props::say("Faces", std::to_string(m->f.size()).c_str());
      }
    } else if (!o.subd) {
      TopTools_IndexedMapOfShape f, e;
      TopExp::MapShapes(o.shape, TopAbs_FACE, f);
      TopExp::MapShapes(o.shape, TopAbs_EDGE, e);
      props::say("Faces", std::to_string(f.Extent()).c_str());
      props::say("Edges", std::to_string(e.Extent()).c_str());
      props::say("Closed", k == GeomKind::Solid ? "Yes (watertight)" : "No");
    }
  }
  // Worked out once for a shape. One with many faces waits until it is asked for.
  if (o.subd) props::say("Cage", std::to_string(o.subd->cage.f.size()).append(" faces").c_str());
  const Object& real = measuredAs(o);
  const bool waits = !measure::known(real) && measure::faces(real) > 60;
  const BBox b = waits ? measure::box(real) : measure::exactBox(real);
  if (k != GeomKind::Point) {
    const Vec3 s = b.size();
    props::say(((waits ? "About (" : "Size (") + unitOf(a_.doc_) + ")").c_str(), (num(s.x) + " × " + num(s.y) + " × " + num(s.z)).c_str());
    props::say("Middle", point(b.center()).c_str());
  }
  if (!waits && plainGeometry(o)) {
    if (k == GeomKind::Solid) props::say("Volume", fixed(measure::volume(real), unitOf(a_.doc_, "³")).c_str());
    if (k == GeomKind::Solid || k == GeomKind::Surface || k == GeomKind::PolySurface) props::say("Area", fixed(measure::area(real), unitOf(a_.doc_, "²")).c_str());
  }
  props::end();
  if (waits && ImGui::Button("Measure it exactly")) {
    a_.measureAll();
    if (auto kept = a_.doc_.get(o.id)) measureFlat({kept});
  }
}

// ---- faces and edges picked on their own ----------------------------------------------------------------

std::vector<ObjectId> PropertiesUi::faceRefs() const {
  Ids out;
  for (auto r : a_.subSel_)
    if (isFaceRef(r) && a_.doc_.get(refObject(r))) out.push_back(r);
  return out;
}

void PropertiesUi::partsPage() {
  if (!props::section("Picked parts") || !props::begin("parts")) return;
  int n = 0;
  for (auto r : a_.subSel_) {
    auto o = a_.doc_.get(refObject(r));
    if (!o || ++n > 40) continue;
    const std::string what = std::string(isFaceRef(r) ? "Face " : isVertexRef(r) ? "Vertex " : "Edge ") + std::to_string(refEdge(r));
    std::string of = "of " + (o->name.empty() ? typeName(*o) + " " + std::to_string(o->id) : o->name);
    if (!isVertexRef(r)) {
      TopTools_IndexedMapOfShape m;
      TopExp::MapShapes(o->shape, isFaceRef(r) ? TopAbs_FACE : TopAbs_EDGE, m);
      if (refEdge(r) >= 1 && refEdge(r) <= m.Extent()) attempt([&] {
          Object one;
          one.shape = m(refEdge(r));
          of = (isFaceRef(r) ? fixed(measure::area(one), unitOf(a_.doc_, "²")) : fixed(measure::length(one), unitOf(a_.doc_))) + " " + of;
        });
    }
    props::say(what.c_str(), of.c_str());
  }
  props::end();
  if (n > 40) ImGui::TextDisabled("and %d more", n - 40);
}

// ---- hatch ---------------------------------------------------------------------------------------------

void PropertiesUi::hatchPage(const Picked& p) {
  Document& doc = a_.doc_;
  std::vector<ObjectPtr> hatches;
  Ids ids;
  for (auto& o : p.objs)
    if (hatching::isHatch(*o) && o->drafting && o->drafting->fill) hatches.push_back(o), ids.push_back(o->id);
  if (hatches.empty() || !props::section("Hatch") || !props::begin("hatch")) return;
  auto redo = [this](const Ids& to, const char* label, const std::function<void(Object&)>& f) {
    change(to, label, [&](Object& o) {
      f(o);
      hatching::rebuild(a_.doc_, o);
    });
  };
  props::row("Pattern");
  const auto pat = shared(hatches, [](const Object& o) { return o.drafting->hatch; });
  if (ImGui::BeginCombo("##pattern", pat ? pat->c_str() : "Varies")) {
    for (auto& n : hatching::patterns(doc))
      if (ImGui::Selectable(n.c_str(), pat && *pat == n)) redo(ids, "Hatch pattern", [&](Object& o) { o.drafting->hatch = n; });
    ImGui::EndCombo();
  }
  props::row("Scale");
  const auto scale = shared(hatches, [](const Object& o) { return o.drafting->fill->scale; });
  number("##scale", scale.value_or(1), scale.has_value(), ids, [redo](double v, const Ids& to) {
    if (v > 0) redo(to, "Hatch scale", [&](Object& o) { o.drafting->fill->scale = v; });
  });
  props::row("Rotation (°)");
  const auto angle = shared(hatches, [](const Object& o) { return o.drafting->fill->angle; });
  number("##angle", angle.value_or(0), angle.has_value(), ids, [redo](double v, const Ids& to) {
    redo(to, "Hatch rotation", [&](Object& o) { o.drafting->fill->angle = v; });
  });
  props::row("Background");
  const auto back = shared(hatches, [](const Object& o) { return o.drafting->fill->background.has_value(); });
  bool on = back.value_or(false);
  if (!back) ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, true);
  const bool clicked = ImGui::Checkbox("##back", &on);
  if (!back) ImGui::PopItemFlag();
  if (clicked) redo(ids, "Hatch background", [&](Object& o) {
      if (!on) o.drafting->fill->background.reset();
      else if (!o.drafting->fill->background) o.drafting->fill->background = Color{225, 225, 225};
    });
  if (on) {
    ImGui::SameLine();
    const Color k = hatches[0]->drafting->fill->background.value_or(Color{225, 225, 225});
    float c[3] = {k.r / 255.f, k.g / 255.f, k.b / 255.f};
    if (ImGui::ColorEdit3("##backcolour", c, ImGuiColorEditFlags_NoInputs)) {
      if (!a_.render_->editing && !doc.inTransaction() && ImGui::IsAnyItemActive()) doc.begin("Hatch background"), a_.render_->editing = true;
      const Color n{std::uint8_t(std::lround(c[0] * 255)), std::uint8_t(std::lround(c[1] * 255)), std::uint8_t(std::lround(c[2] * 255)), 255};
      redo(ids, "Hatch background", [&](Object& o) { o.drafting->fill->background = n; });
    }
  }
  props::row("Outline");
  const auto border = shared(hatches, [](const Object& o) { return o.drafting->fill->border; });
  bool drawn = border.value_or(false);
  if (ImGui::Checkbox("##border", &drawn)) redo(ids, "Hatch outline", [&](Object& o) { o.drafting->fill->border = drawn; });
  props::row("Gradient");
  static const char* const kinds[] = {"None", "Linear", "Radial"};
  const auto kind = shared(hatches, [](const Object& o) { return !o.drafting->fill->gradient ? 0 : o.drafting->fill->gradient->kind == HatchGradient::Radial ? 2 : 1; });
  if (ImGui::BeginCombo("##gradient", kind ? kinds[*kind] : "Varies")) {
    for (int k = 0; k < 3; ++k)
      if (ImGui::Selectable(kinds[k], kind && *kind == k)) redo(ids, "Hatch gradient", [&](Object& o) {
          HatchFill& f = *o.drafting->fill;
          if (!k) return f.gradient.reset();
          HatchGradient g = f.gradient.value_or(HatchGradient{HatchGradient::Linear, {{0, doc.displayColor(o)}, {1, {255, 255, 255}}}, {}, {}, 1, false});
          if (!f.gradient || g.kind != (k == 2 ? HatchGradient::Radial : HatchGradient::Linear)) {
            const BBox b = geom::boundingBox(f.region, true);
            g.from = k == 2 ? b.center() : b.min, g.to = b.max;
          }
          g.kind = k == 2 ? HatchGradient::Radial : HatchGradient::Linear;
          f.gradient = g, o.drafting->hatch = "Solid";
        });
    ImGui::EndCombo();
  }
  if (hatches.size() == 1 && hatches[0]->drafting->fill->gradient) {
    const HatchGradient g = *hatches[0]->drafting->fill->gradient;
    auto put = [redo, ids](const HatchGradient& n) { redo(ids, "Hatch gradient", [&](Object& o) { o.drafting->fill->gradient = n; }); };
    props::row("Colours");
    for (std::size_t i = 0; i < g.stops.size(); ++i) {
      const Color k = g.stops[i].second;
      float c[3] = {k.r / 255.f, k.g / 255.f, k.b / 255.f};
      ImGui::PushID(int(i));
      if (i) ImGui::SameLine(0, 3);
      if (ImGui::ColorEdit3("##stop", c, ImGuiColorEditFlags_NoInputs)) {
        if (!a_.render_->editing && !doc.inTransaction() && ImGui::IsAnyItemActive()) doc.begin("Hatch gradient"), a_.render_->editing = true;
        HatchGradient n = g;
        n.stops[i].second = {std::uint8_t(std::lround(c[0] * 255)), std::uint8_t(std::lround(c[1] * 255)), std::uint8_t(std::lround(c[2] * 255)), 255};
        put(n);
      }
      ImGui::PopID();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("+") && g.stops.size() < 12) {
      HatchGradient n = g;
      n.stops.push_back({1, g.stops.back().second});
      for (std::size_t i = 0; i < n.stops.size(); ++i) n.stops[i].first = double(i) / double(n.stops.size() - 1);
      put(n);
    }
    ImGui::SameLine(0, 3);
    if (ImGui::SmallButton("-") && g.stops.size() > 2) {
      HatchGradient n = g;
      n.stops.pop_back();
      for (std::size_t i = 0; i < n.stops.size(); ++i) n.stops[i].first = double(i) / double(n.stops.size() - 1);
      put(n);
    }
    props::row("Repeat");
    number("##repeat", g.repeat, true, ids, [put, g](double v, const Ids&) {
      HatchGradient n = g;
      if (v > 0 && v <= 1000) n.repeat = v, put(n);
    });
    props::row("Back and forth");
    if (bool r = g.reflect; ImGui::Checkbox("##reflect", &r)) {
      HatchGradient n = g;
      n.reflect = r;
      put(n);
    }
  }
  props::end();
  if (hatches.size() == 1) props::say("Follows", hatches[0]->drafting->fill->source ? "the curves it was made from" : "nothing: it stands alone");
  if (hatches.size() == 1 && ImGui::Button("Move the pattern's start")) a_.startCommand("HatchBase");
}

// ---- blocks ---------------------------------------------------------------------------------------------

void PropertiesUi::blockPage(const Picked& p) {
  Document& doc = a_.doc_;
  std::vector<ObjectPtr> uses;
  Ids ids;
  for (auto& o : p.objs)
    if (o->block) uses.push_back(o), ids.push_back(o->id);
  if (uses.empty()) return;
  const auto which = shared(uses, [](const Object& o) { return o.block->block; });
  const auto def = which ? blocks::find(doc, *which) : nullptr;
  // How a use sits: where, turned how and how large. Read from its matrix and put back.
  struct Sits {
    Vec3 at, turn, size;
  };
  auto sits = [](const Object& o) {
    const auto& m = o.block->at;
    Vec3 x{m[0], m[4], m[8]}, y{m[1], m[5], m[9]}, z{m[2], m[6], m[10]};
    Sits s{{m[3], m[7], m[11]}, {}, {x.length(), y.length(), z.length()}};
    if (blocks::mirrored(m)) s.size.x = -s.size.x, x = x * -1.0;
    s.turn = props::anglesOf(x, y);
    return s;
  };
  auto place = [this](const Ids& to, const char* label, const std::function<void(Sits&)>& f, auto read) {
    change(to, label, [&](Object& o) {
      Sits s = read(o);
      f(s);
      Vec3 x, y;
      props::axesOf(s.turn, x, y);
      const Vec3 z = x.cross(y);
      x = x * s.size.x, y = y * s.size.y;
      const Vec3 w = z * s.size.z;
      o.block->at = {x.x, y.x, w.x, s.at.x, x.y, y.y, w.y, s.at.y, x.z, y.z, w.z, s.at.z};
      o.shape = blocks::use(a_.doc_, o.block->block, o.block->at).shape;
    });
  };
  if (props::section("Block") && props::begin("block")) {
    props::row("Block");
    if (ImGui::BeginCombo("##which", def ? def->name.c_str() : "Varies")) {
      for (auto& b : blocks::sorted(doc))
        if (ImGui::Selectable(b->name.c_str(), def && def->id == b->id))
          change(ids, "Swap block", [&](Object& o) {
            o.block->block = b->id;
            o.shape = blocks::use(doc, b->id, o.block->at).shape;
          });
      ImGui::EndCombo();
    }
    if (def) {
      props::say("Made of", (std::to_string(def->objects.size()) + (def->objects.size() == 1 ? " object" : " objects")).c_str());
      if (!def->description.empty()) props::say("Description", def->description.c_str());
      if (!def->url.empty()) props::say("Link", def->url.c_str());
      props::say("Copies placed", std::to_string(blocks::uses(doc, def->id).size()).c_str());
    }
    props::end();
  }
  if (props::section("Placement") && props::begin("placement")) {
    auto three = [&](const char* label, auto get) {
      for (int k = 0; k < 3; ++k) {
        static const char* axis[] = {"X", "Y", "Z"};
        props::row((std::string(label) + " " + axis[k]).c_str());
        const auto v = shared(uses, [&](const Object& o) {
          Sits s = sits(o);
          const Vec3 q = get(s);
          return std::round((k == 0 ? q.x : k == 1 ? q.y : q.z) * 1e6) / 1e6;
        });
        ImGui::PushID(label);
        ImGui::PushID(k);
        number("##v", v.value_or(0), v.has_value(), ids, [place, sits, get, k, label](double value, const Ids& to) {
          if (std::string(label) == "Scale" && std::abs(value) < 1e-9) return;
          place(to, label, [&](Sits& s) {
            Vec3& q = get(s);
            (k == 0 ? q.x : k == 1 ? q.y : q.z) = value;
          }, sits);
        });
        ImGui::PopID();
        ImGui::PopID();
      }
    };
    three("Position", [](Sits& s) -> Vec3& { return s.at; });
    three("Turned", [](Sits& s) -> Vec3& { return s.turn; });
    three("Scale", [](Sits& s) -> Vec3& { return s.size; });
    props::end();
  }
  ImGui::BeginDisabled(uses.size() != 1);
  if (ImGui::Button("Edit block")) a_.runCommandLine("BlockEdit #" + std::to_string(ids[0]));
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Block manager")) a_.showBlocks_ = true;
}

// ---- user text and BIM ------------------------------------------------------------------------------------

void PropertiesUi::userTextPage(const Picked& p) {
  std::set<std::string> keys;
  for (auto& o : p.objs)
    for (auto& [k, v] : o->userText)
      if (k != sculpt::kGroupsKey) keys.insert(k);
  if (!props::section("User text")) return;
  if (!keys.empty() && ImGui::BeginTable("text", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch, 0.4f);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.6f);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
    ImGui::TableHeadersRow();
    for (auto& k : keys) {
      ImGui::PushID(k.c_str());
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(-FLT_MIN);
      text("##key", k, "", p.ids, [this, k](const std::string& to, const Ids& ids) {
        if (to.empty()) return;
        change(ids, "User text key", [&](Object& o) {
          auto it = o.userText.find(k);
          if (it == o.userText.end()) return;
          const std::string v = it->second;
          o.userText.erase(it);
          o.userText[to] = v;
        });
      });
      ImGui::TableNextColumn();
      const auto v = shared(p.objs, [&](const Object& o) {
        auto it = o.userText.find(k);
        return it == o.userText.end() ? std::string("\x01") : it->second;
      });
      const bool same = v && *v != "\x01";
      ImGui::SetNextItemWidth(-FLT_MIN);
      text("##value", same ? *v : std::string(), same ? "" : "varies", p.ids,
           [this, k](const std::string& to, const Ids& ids) { change(ids, "User text", [&](Object& o) { o.userText[k] = to; }); });
      ImGui::TableNextColumn();
      if (ImGui::Button("x", {ImGui::GetFrameHeight(), 0})) change(p.ids, "Remove user text", [&](Object& o) { o.userText.erase(k); });
      ImGui::SetItemTooltip("Remove");
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  static std::string key, value;
  const float w = ImGui::GetContentRegionAvail().x;
  ImGui::SetNextItemWidth(w * 0.35f);
  ImGui::InputTextWithHint("##k", "key", &key);
  ImGui::SameLine();
  ImGui::SetNextItemWidth(-48 * props::px());
  const bool enter = ImGui::InputTextWithHint("##v", "value", &value, ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::SameLine();
  if ((ImGui::Button("Add") || enter) && !key.empty()) {
    change(p.ids, "Add user text", [&](Object& o) { o.userText[key] = value; });
    key.clear(), value.clear();
  }
}

void PropertiesUi::bimPage(const Picked& p) {
  if (!props::section("BIM") || !props::begin("bim")) return;
  auto field = [&](const char* label, const char* id, std::string BimComponent::* m) {
    props::row(label);
    const auto v = shared(p.objs, [&](const Object& o) { return o.bim.value_or(BimComponent{}).*m; });
    text(id, v.value_or(""), v ? "" : "varies", p.ids, [this, m, label](const std::string& s, const Ids& ids) {
      change(ids, label, [&](Object& o) {
        BimComponent b = o.bim.value_or(BimComponent{});
        b.*m = s;
        o.bim = b;
      });
    });
  };
  field("IFC class", "##class", &BimComponent::ifcClass);
  field("Level", "##level", &BimComponent::level);
  field("Material", "##bimmat", &BimComponent::material);
  props::end();
}

// ---- with nothing picked --------------------------------------------------------------------------------

void PropertiesUi::viewRows(ViewPanel& v) {
  if (props::section("Viewport") && props::begin("viewport")) {
    props::row("Title");
    ImGui::InputText("##title", &v.title);
    const float dpi = ImGui::GetIO().DisplayFramebufferScale.x;
    props::say("Size", (std::to_string(int(v.size.x * dpi)) + " × " + std::to_string(int(v.size.y * dpi)) + " pixels").c_str());
    const bool turned = v.cam.kind == render::ViewKind::Perspective;
    const bool flat = !turned || v.cam.parallel;
    props::row("Projection");
    if (ImGui::BeginCombo("##projection", flat ? "Parallel" : "Perspective")) {
      if (ImGui::Selectable("Parallel", flat) && !flat) a_.runShortcut("Parallel");
      if (ImGui::Selectable("Perspective", !flat) && flat) a_.runShortcut("Perspective");
      ImGui::EndCombo();
    }
    props::row("Display");
    const char* mode = v.opt.rendered ? "Rendered" : v.opt.xray ? "Ghosted" : v.opt.shaded ? "Shaded" : "Wireframe";
    if (ImGui::BeginCombo("##display", mode)) {
      for (const char* m : {"Wireframe", "Shaded", "Ghosted", "Rendered"})
        if (ImGui::Selectable(m, std::string(mode) == m)) a_.displayModeCommand(std::string("SetDisplayMode ") + m);
      ImGui::EndCombo();
    }
    props::row("Grid");
    ImGui::Checkbox("##grid", &v.opt.grid);
    props::row("Axes");
    ImGui::Checkbox("##axes", &v.opt.axes);
    props::row("Locked");
    ImGui::Checkbox("##locked", &v.locked);
    props::end();
  }
  // Moving the camera keeps the step for UndoView, as dragging in the view does.
  auto look = [&](const Vec3& eye, const Vec3& target) {
    const Vec3 d = eye - target;
    if (d.length() < 1e-6 || v.locked) return;
    a_.saveView(v);
    v.cam.target = target;
    if (v.cam.kind != render::ViewKind::Perspective) return;
    v.cam.distance = d.length();
    v.cam.yawDeg = std::atan2(d.y, d.x) * 180 / kPiP;
    v.cam.pitchDeg = std::clamp(std::asin(std::clamp(d.z / d.length(), -1.0, 1.0)) * 180 / kPiP, -89.5, 89.5);
  };
  const Vec3 eye = v.cam.eye(), target = v.cam.target;
  auto xyz = [&](const char* label, const Vec3& q, const std::function<void(const Vec3&)>& set) {
    static const char* axis[] = {"X", "Y", "Z"};
    for (int k = 0; k < 3; ++k) {
      props::row((std::string(label) + " " + axis[k]).c_str());
      ImGui::PushID(label);
      ImGui::PushID(k);
      number("##v", k == 0 ? q.x : k == 1 ? q.y : q.z, true, {}, [set, q, k](double value, const Ids&) {
        Vec3 n = q;
        (k == 0 ? n.x : k == 1 ? n.y : n.z) = value;
        set(n);
      });
      ImGui::PopID();
      ImGui::PopID();
    }
  };
  if (props::section("Camera") && props::begin("camera")) {
    if (v.cam.kind == render::ViewKind::Perspective && !v.cam.parallel) {
      props::row("Lens length (mm)");
      const double lens = 12.0 / std::tan(v.cam.fovYDeg * kPiP / 360);
      // A lens is in mm in every file.
      text("##lens", num(std::round(lens * 100) / 100), "", {}, [&v](const std::string& s, const Ids&) {
        double mm = 0;
        if (parseLengthText(s, LengthUnit::Millimetre, mm) && mm > 1 && mm < 1000) v.cam.fovYDeg = 2 * std::atan(12.0 / mm) * 180 / kPiP;
      });
    }
    props::row("Tilt (°)");
    number("##tilt", v.cam.rollDeg, true, {}, [&v](double d, const Ids&) { v.cam.rollDeg = std::remainder(d, 360.0); });
    if (v.cam.kind == render::ViewKind::Perspective) xyz("Location", eye, [&, target](const Vec3& q) { look(q, target); });
    xyz("Target", target, [&, eye, target](const Vec3& q) { look(v.cam.kind == render::ViewKind::Perspective ? eye : q + (eye - target), q); });
    props::end();
  }
  if (props::section("Picture behind the view", false)) {
    const bool has = a_.photos_.count(v.title) > 0;
    ImGui::TextDisabled(has ? "A picture is behind this view." : "No picture.");
    if (ImGui::Button("Place...")) a_.runCommandLine("BackgroundBitmap Place");
    ImGui::SameLine();
    if (ImGui::Button("In grey...")) a_.runCommandLine("BackgroundBitmap Gray");
    ImGui::SameLine();
    ImGui::BeginDisabled(!has);
    if (ImGui::Button("Remove")) a_.photos_.erase(v.title);
    ImGui::EndDisabled();
  }
}

void PropertiesUi::layoutPage() {
  Document& doc = a_.doc_;
  const Layout* l = doc.layout(doc.view().layout);
  if (!l) return;
  Layout n = *l;
  if (!props::section("Layout") || !props::begin("layout")) return;
  const Ids page{ObjectId(n.id)};
  props::row("Name");
  text("##name", n.name, "", page, [this](const std::string& s, const Ids& of) {
    if (!s.empty()) attempt([&] { layouts::rename(a_.doc_, LayoutId(of[0]), s); });
  });
  auto size = [&](const char* label, const char* id, double Layout::* m, double least) {
    props::row(label);
    // So is paper.
    text(id, num(n.*m), "", page, [this, m, least](const std::string& s, const Ids& of) {
      double v = 0;
      if (!parseLengthText(s, LengthUnit::Millimetre, v) || !std::isfinite(v)) return;
      attempt([&] {
        const double to = std::max(least, v);
        if (least > 0) layouts::checkSize(to, to);
        Transaction tx(a_.doc_, "Layout properties");
        a_.doc_.editState("Layout properties", [&](Document::State& s) {
          for (auto& x : s.layouts)
            if (x.id == LayoutId(of[0])) x.*m = to;
        });
        layouts::refreshTexts(a_.doc_);
      });
    });
  };
  size("Width (mm)", "##w", &Layout::width, 10);
  size("Height (mm)", "##h", &Layout::height, 10);
  size("Left margin", "##ml", &Layout::marginLeft, 0);
  size("Right margin", "##mr", &Layout::marginRight, 0);
  size("Top margin", "##mt", &Layout::marginTop, 0);
  size("Bottom margin", "##mb", &Layout::marginBottom, 0);
  props::end();
  if (ImGui::Button("Print...")) a_.runCommandLine("Print");
  ImGui::SameLine();
  if (ImGui::Button("Text and more...")) a_.runCommandLine("LayoutProperties");
}

void PropertiesUi::filePage() {
  Document& doc = a_.doc_;
  if (props::section("File") && props::begin("file")) {
    props::say("Name", a_.currentPath_.empty() ? "Not saved yet" : a_.currentPath_.c_str());
    props::say("Objects", std::to_string(doc.objectCount()).c_str());
    props::say("Layers", std::to_string(doc.state().layers.size()).c_str());
    const Layer* cur = doc.layer(doc.state().currentLayer);
    props::say("Current layer", cur ? doc.layerPath(cur->id).c_str() : "");
    props::say("Units", unitName(doc.state().units));
    char tol[32];
    std::snprintf(tol, sizeof tol, "%g %s", doc.state().absoluteTolerance, unitName(doc.state().units));
    props::say("Tolerance", tol);
    props::end();
  }
  if (ImGui::Button("Units and tolerance...")) a_.optionsAt("Units");
  ImGui::Spacing();
  ImGui::TextDisabled("Pick an object to see and change its properties.");
}

// ---- details ------------------------------------------------------------------------------------------------

void PropertiesUi::windows() {
  finishTyping();
  detailsWindow();
}

void PropertiesUi::detailsWindow() {
  if (!detailsOpen_) return;
  auto o = a_.doc_.get(detailsOf_);
  if (!o) {
    detailsOpen_ = false;
    return;
  }
  ImGui::SetNextWindowSize({420 * props::px(), 380 * props::px()}, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  if (ImGui::Begin("Object details", &detailsOpen_, ImGuiWindowFlags_NoCollapse)) {
    std::string s = "Object " + std::to_string(o->id) + "\nType: " + typeName(*o) + "\n";
    if (!o->name.empty()) s += "Name: " + o->name + "\n";
    const Layer* l = a_.doc_.layer(o->layer);
    s += "Layer: " + (l ? a_.doc_.layerPath(l->id) : std::string("?")) + "\n";
    if (o->subd) s += subd::describe(o->subd->cage) + "\n";
    else if (plainGeometry(*o)) s += measure::describe(*o) + "\n";
    const BBox b = measure::box(measuredAs(*o));
    s += "Box from " + point(b.min) + " to " + point(b.max) + " " + unitOf(a_.doc_) + "\n";
    if (!o->groups.empty()) {
      s += "Groups:";
      for (auto& g : o->groups) s += " " + g;
      s += "\n";
    }
    if (o->history) s += "Made by " + o->history->command + " with history\n";
    for (auto& [k, v] : o->userText)
      if (k != sculpt::kGroupsKey) s += k + " = " + v + "\n";
    if (!o->names.faces.empty()) {
      s += "Face names:\n";
      for (std::size_t i = 0; i < o->names.faces.size() && i < 500; ++i) s += "  F" + std::to_string(i + 1) + "  " + o->names.faces[i] + "\n";
    }
    if (ImGui::Button("Copy")) ImGui::SetClipboardText(s.c_str());
    ImGui::BeginChild("all", {0, 0}, ImGuiChildFlags_Borders);
    ImGui::TextUnformatted(s.c_str());
    ImGui::EndChild();
  }
  ImGui::End();
}

}  // namespace ak::app
